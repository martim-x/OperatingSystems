#pragma warning(push)
#pragma warning(disable:4324) /* WDK alignment annotations */
#include <fltKernel.h>
#pragma warning(pop)
#include "messages.h"
#define LAB_TAG 'fL9L'
#define LAB_NAME_CHARS 48
C_ASSERT(sizeof(IO_ERROR_LOG_PACKET) + LAB_NAME_CHARS * sizeof(WCHAR) < ERROR_LOG_MAXIMUM_SIZE);
static PFLT_FILTER LabFilter;
static PDRIVER_OBJECT LabDriver;
static const UNICODE_STRING LabScope = RTL_CONSTANT_STRING(L"\\Lab09-mf-Test\\");
typedef struct _LAB_CLEANUP {
    WCHAR Name[LAB_NAME_CHARS];
    BOOLEAN DeletePending;
} LAB_CLEANUP, *PLAB_CLEANUP;
DRIVER_INITIALIZE DriverEntry;

/* Name and metadata queries may recurse into the file system. */
static BOOLEAN LabCanQuery(VOID)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL &&
           !KeAreAllApcsDisabled() && IoGetTopLevelIrp() == NULL;
}

/* Read names only; accept immediate children of explicitly named directory. */
static BOOLEAN LabGetName(PFLT_CALLBACK_DATA Data, PCFLT_RELATED_OBJECTS Objects,
                          WCHAR Name[LAB_NAME_CHARS])
{
    PFLT_FILE_NAME_INFORMATION info = NULL;
    BOOLEAN directory = TRUE, ok = FALSE;
    UNICODE_STRING relative, tail;
    USHORT chars, i;
    NTSTATUS status;
    RtlZeroMemory(Name, LAB_NAME_CHARS * sizeof(WCHAR));
    if (!LabCanQuery() ||
        Objects->FileObject == NULL ||
        FlagOn(Objects->FileObject->Flags, FO_VOLUME_OPEN))
        return FALSE;
    status = FltGetFileNameInformation(Data,
        FLT_FILE_NAME_NORMALIZED | FLT_FILE_NAME_QUERY_DEFAULT, &info);
    if (!NT_SUCCESS(status)) return FALSE;
    if (!NT_SUCCESS(FltParseFileNameInformation(info)) ||
        info->Name.Length <= info->Volume.Length || info->Name.Buffer == NULL)
        goto done;
    relative.Buffer = info->Name.Buffer + info->Volume.Length / sizeof(WCHAR);
    relative.Length = relative.MaximumLength =
        (USHORT)(info->Name.Length - info->Volume.Length);
    /* Exact spelling rejects similar paths even on case-sensitive directories. */
    if (!RtlPrefixUnicodeString(&LabScope, &relative, FALSE) ||
        relative.Length <= LabScope.Length) goto done;
    tail.Buffer = relative.Buffer + LabScope.Length / sizeof(WCHAR);
    tail.Length = tail.MaximumLength = (USHORT)(relative.Length - LabScope.Length);
    chars = tail.Length / sizeof(WCHAR);
    for (i = 0; i < chars; ++i) {
        WCHAR ch = tail.Buffer[i];
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch < 32) goto done;
    }
    status = FltIsDirectory(Objects->FileObject, Objects->Instance, &directory);
    if (!NT_SUCCESS(status) || directory) goto done;
    if (chars >= LAB_NAME_CHARS) {
        RtlCopyMemory(Name, tail.Buffer, (LAB_NAME_CHARS - 4) * sizeof(WCHAR));
        Name[LAB_NAME_CHARS-4] = L'.';
        Name[LAB_NAME_CHARS-3] = L'.';
        Name[LAB_NAME_CHARS-2] = L'.';
    } else RtlCopyMemory(Name, tail.Buffer, tail.Length);
    ok = TRUE;
done:
    FltReleaseFileNameInformation(info);
    return ok;
}

/* System log supplies TimeCreated; operation is in the message resource. */
static VOID LabLog(NTSTATUS Code, UCHAR Major, PCWSTR Name)
{
    size_t chars = 0, bytes;
    PIO_ERROR_LOG_PACKET packet;
    while (chars < LAB_NAME_CHARS && Name[chars] != L'\0') ++chars;
    if (chars == LAB_NAME_CHARS) return;
    /* Allocate the full documented header, then the terminated insertion string. */
    bytes = sizeof(IO_ERROR_LOG_PACKET) +
            (chars + 1) * sizeof(WCHAR);
    if (bytes >= ERROR_LOG_MAXIMUM_SIZE || bytes > MAXUCHAR) return;
    packet = IoAllocateErrorLogEntry(LabDriver, (UCHAR)bytes);
    if (packet == NULL) return; /* Never obstruct application I/O. */
    RtlZeroMemory(packet, bytes);
    packet->MajorFunctionCode = Major;
    packet->ErrorCode = Code;
    packet->FinalStatus = STATUS_SUCCESS;
    packet->NumberOfStrings = 1;
    packet->StringOffset = (USHORT)sizeof(IO_ERROR_LOG_PACKET);
    RtlCopyMemory((PUCHAR)packet + packet->StringOffset,
                  Name, (chars + 1) * sizeof(WCHAR));
    IoWriteErrorLogEntry(packet);
}

static FLT_PREOP_CALLBACK_STATUS LabPreCreate(PFLT_CALLBACK_DATA Data,
    PCFLT_RELATED_OBJECTS Objects, PVOID *CompletionContext)
{
    UNREFERENCED_PARAMETER(Data); UNREFERENCED_PARAMETER(Objects);
    *CompletionContext = NULL;
    return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}

static FLT_POSTOP_CALLBACK_STATUS LabPostCreate(PFLT_CALLBACK_DATA Data,
    PCFLT_RELATED_OBJECTS Objects, PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
{
    WCHAR name[LAB_NAME_CHARS];
    UNREFERENCED_PARAMETER(CompletionContext);
    if (!FlagOn(Flags, FLTFL_POST_OPERATION_DRAINING) &&
        NT_SUCCESS(Data->IoStatus.Status) && Data->IoStatus.Status != STATUS_REPARSE &&
        Data->IoStatus.Information == FILE_CREATED && LabGetName(Data, Objects, name))
        LabLog(LAB09_CREATE, IRP_MJ_CREATE, name);
    return FLT_POSTOP_FINISHED_PROCESSING;
}

static FLT_PREOP_CALLBACK_STATUS LabPreCleanup(PFLT_CALLBACK_DATA Data,
    PCFLT_RELATED_OBJECTS Objects, PVOID *CompletionContext)
{
    WCHAR name[LAB_NAME_CHARS];
    FILE_STANDARD_INFORMATION standard;
    PLAB_CLEANUP entry;
    BOOLEAN deletePending;
    NTSTATUS status;
    *CompletionContext = NULL;
    if (!LabGetName(Data, Objects, name) || !LabCanQuery())
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    /* Capture name before cleanup; DeletePending indicates intent only. */
    RtlZeroMemory(&standard, sizeof(standard));
    status = FltQueryInformationFile(Objects->Instance, Objects->FileObject,
        &standard, sizeof(standard), FileStandardInformation, NULL);
    deletePending = (BOOLEAN)(NT_SUCCESS(status) && standard.DeletePending);
    entry = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*entry), LAB_TAG);
    if (entry == NULL) return FLT_PREOP_SUCCESS_NO_CALLBACK;
    RtlCopyMemory(entry->Name, name, sizeof(entry->Name));
    entry->DeletePending = (BOOLEAN)
        (deletePending ||
        FlagOn(Objects->FileObject->Flags, FO_DELETE_ON_CLOSE));
    *CompletionContext = entry;
    return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}
static FLT_POSTOP_CALLBACK_STATUS LabPostCleanup(PFLT_CALLBACK_DATA Data,
    PCFLT_RELATED_OBJECTS Objects, PVOID CompletionContext, FLT_POST_OPERATION_FLAGS Flags)
{
    PLAB_CLEANUP entry = (PLAB_CLEANUP)CompletionContext;
    UNREFERENCED_PARAMETER(Objects);
    if (entry != NULL) {
        if (!FlagOn(Flags, FLTFL_POST_OPERATION_DRAINING) &&
            NT_SUCCESS(Data->IoStatus.Status))
            LabLog(entry->DeletePending ? LAB09_DELETE_PENDING : LAB09_CLEANUP,
                   IRP_MJ_CLEANUP, entry->Name);
        ExFreePoolWithTag(entry, LAB_TAG);
    }
    return FLT_POSTOP_FINISHED_PROCESSING;
}
static NTSTATUS LabInstanceSetup(PCFLT_RELATED_OBJECTS Objects, FLT_INSTANCE_SETUP_FLAGS Flags,
    DEVICE_TYPE VolumeDeviceType, FLT_FILESYSTEM_TYPE VolumeFilesystemType)
{
    UNREFERENCED_PARAMETER(Objects);
    if (FlagOn(Flags, FLTFL_INSTANCE_SETUP_AUTOMATIC_ATTACHMENT) ||
        VolumeDeviceType != FILE_DEVICE_DISK_FILE_SYSTEM ||
        VolumeFilesystemType != FLT_FSTYPE_NTFS)
        return STATUS_FLT_DO_NOT_ATTACH;
    return STATUS_SUCCESS;
}
static NTSTATUS LabInstanceQueryTeardown(PCFLT_RELATED_OBJECTS Objects,
    FLT_INSTANCE_QUERY_TEARDOWN_FLAGS Flags)
{
    UNREFERENCED_PARAMETER(Objects); UNREFERENCED_PARAMETER(Flags);
    return STATUS_SUCCESS;
}
static NTSTATUS LabUnload(FLT_FILTER_UNLOAD_FLAGS Flags)
{
    UNREFERENCED_PARAMETER(Flags);
    FltUnregisterFilter(LabFilter);
    LabFilter = NULL;
    return STATUS_SUCCESS;
}
static const FLT_OPERATION_REGISTRATION LabOperations[] = {
    {IRP_MJ_CREATE, 0, LabPreCreate, LabPostCreate, NULL},
    {IRP_MJ_CLEANUP, 0, LabPreCleanup, LabPostCleanup, NULL},
    {IRP_MJ_OPERATION_END}
};
static const FLT_REGISTRATION LabRegistration = {
    sizeof(FLT_REGISTRATION), FLT_REGISTRATION_VERSION, 0,
    NULL, LabOperations, LabUnload, LabInstanceSetup, LabInstanceQueryTeardown,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    NTSTATUS status;
    UNREFERENCED_PARAMETER(RegistryPath);
    LabDriver = DriverObject;
    status = FltRegisterFilter(DriverObject, &LabRegistration, &LabFilter);
    if (!NT_SUCCESS(status)) return status;
    status = FltStartFiltering(LabFilter);
    if (!NT_SUCCESS(status)) {
        FltUnregisterFilter(LabFilter);
        LabFilter = NULL;
    }
    return status;
}
