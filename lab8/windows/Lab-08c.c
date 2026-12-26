#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

static BOOL HeapInfo(HANDLE heap)
{
    if (!heap) {
        puts("heap destroyed: no regions");
        return TRUE;
    }
    PROCESS_HEAP_ENTRY e = {0};
    SIZE_T committed = 0, uncommitted = 0;
    while (HeapWalk(heap, &e)) {
        if (e.wFlags & PROCESS_HEAP_REGION) {
            committed += e.Region.dwCommittedSize;
            uncommitted += e.Region.dwUnCommittedSize;
        }
        const char *type = e.wFlags & PROCESS_HEAP_REGION ? "region" :
            e.wFlags & PROCESS_HEAP_ENTRY_BUSY ? "busy" :
            e.wFlags & PROCESS_HEAP_UNCOMMITTED_RANGE ? "uncommitted" : "free";
        printf("%p bytes=%lu %s\n", e.lpData, e.cbData, type);
    }
    DWORD error = GetLastError();
    if (error != ERROR_NO_MORE_ITEMS) {
        fprintf(stderr, "HeapWalk failed: %lu\n", error);
        return FALSE;
    }
    printf("total=%zu committed=%zu uncommitted=%zu\n", committed + uncommitted, committed, uncommitted);
    return TRUE;
}

static void pause_at(void)
{
    puts("Press Enter to continue.");
    fflush(stdout);
    (void)getchar();
}

int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--alternate") != 0)) return 2;
    unsigned n = argc == 2 ? 5 : 10;
    SIZE_T bytes = argc == 2 ? 1048576 : 524288;
    HANDLE heap = HeapCreate(0, 1048576, 8388608);
    if (!heap) return 1;
    uint32_t *blocks[10] = {0};
    int result = 1;
    printf("PID=%lu blocks=%u bytes=%zu\n", GetCurrentProcessId(), n, bytes);
    if (!HeapInfo(heap)) goto done;
    pause_at();
    unsigned allocated = 0;
    for (; allocated < n; ++allocated) {
        blocks[allocated] = HeapAlloc(heap, 0, bytes);
        printf("allocation %u: %p\n", allocated + 1, (void *)blocks[allocated]);
        if (!HeapInfo(heap)) goto done;
        pause_at();
        if (!blocks[allocated]) break;
    }
    SIZE_T words = bytes / sizeof(uint32_t);
    for (unsigned i = 0; i < allocated; ++i) {
        volatile uint32_t *block = blocks[i];
        for (SIZE_T j = 0; j < words; ++j) block[j] = (uint32_t)j;
    }
    printf("filled=%u of %u\n", allocated, n);
    pause_at();
    for (unsigned i = 0; i < allocated; ++i) {
        if (!HeapFree(heap, 0, blocks[i])) goto done;
    }
    if (!HeapInfo(heap)) goto done;
    pause_at();
    result = allocated == n || argc == 2 ? 0 : 1;
done:
    if (!HeapDestroy(heap)) return 1;
    heap = NULL;
    if (!HeapInfo(heap)) return 1;
    pause_at();
    return result;
}
