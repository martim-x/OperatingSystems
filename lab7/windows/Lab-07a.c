#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static LONGLONG ticks(FILETIME value)
{
    ULARGE_INTEGER encoded;
    encoded.LowPart = value.dwLowDateTime;
    encoded.HighPart = value.dwHighDateTime;
    return (LONGLONG)encoded.QuadPart;
}

int main(void)
{
    SYSTEMTIME utc, local;
    FILETIME utc_value, local_value;
    WCHAR line[64];
    CHAR utf8[96];
    DWORD written, mode;

    GetSystemTime(&utc);
    if (!SystemTimeToTzSpecificLocalTimeEx(NULL, &utc, &local) ||
        !SystemTimeToFileTime(&utc, &utc_value) ||
        !SystemTimeToFileTime(&local, &local_value)) {
        return 1;
    }

    LONGLONG offset = (ticks(local_value) - ticks(utc_value)) / 600000000LL;
    UINT magnitude = (UINT)(offset < 0 ? -offset : offset);
    DWORD length = (DWORD)wsprintfW(line, L"%04u\u2013%02u\u2013%02u\u2013T\u2013%02u:%02u:%02u%c%02u:%02u\r\n",
        (UINT)local.wYear, (UINT)local.wMonth, (UINT)local.wDay,
        (UINT)local.wHour, (UINT)local.wMinute, (UINT)local.wSecond,
        offset < 0 ? '-' : '+', magnitude / 60, magnitude % 60);
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetConsoleMode(output, &mode)) {
        return WriteConsoleW(output, line, length, &written, NULL) && written == length ? 0 : 1;
    }
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, (int)length, utf8, sizeof utf8, NULL, NULL);
    return bytes > 0 && WriteFile(output, utf8, (DWORD)bytes, &written, NULL) &&
        written == (DWORD)bytes ? 0 : 1;
}
