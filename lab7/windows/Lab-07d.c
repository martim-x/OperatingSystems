#include <windows.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

struct child { HANDLE process; DWORD pid; unsigned long seconds; LARGE_INTEGER start; };

static int start_child(struct child *c, const wchar_t *path)
{
    wchar_t cmd[32768];
    if (swprintf_s(cmd, _countof(cmd), L"\"%ls\" --seconds %lu", path, c->seconds) < 0) return 0;
    STARTUPINFOW si = {0};
    PROCESS_INFORMATION pi = {0};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    const DWORD ids[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    HANDLE streams[3] = {NULL, NULL, NULL};
    int ok = 1;
    HANDLE self = GetCurrentProcess();
    for (size_t i = 0; i < _countof(ids); ++i) {
        HANDLE h = GetStdHandle(ids[i]);
        if (!DuplicateHandle(self, h, self, &streams[i], 0, TRUE, DUPLICATE_SAME_ACCESS)) {
            ok = 0;
            break;
        }
    }
    si.hStdInput = streams[0];
    si.hStdOutput = streams[1];
    si.hStdError = streams[2];
    if (ok) ok = QueryPerformanceCounter(&c->start) &&
                 CreateProcessW(path, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    if (!ok) fprintf(stderr, "Could not start Lab-07x: %lu\n", GetLastError());
    for (size_t i = 0; i < _countof(streams); ++i) if (streams[i] != NULL) CloseHandle(streams[i]);
    if (!ok) return 0;
    c->process = pi.hProcess;
    c->pid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    printf("started pid=%lu requested=%lus\n", c->pid, c->seconds);
    fflush(stdout);
    return 1;
}

static int reap(struct child children[2], DWORD count, LONGLONG frequency)
{
    HANDLE pending[2] = {children[0].process, children[1].process};
    int ok = 1;
    while (count > 0) {
        DWORD index = WaitForMultipleObjects(count, pending, FALSE, INFINITE);
        if (index >= count) {
            fprintf(stderr, "WaitForMultipleObjects: %lu\n", GetLastError());
            for (DWORD i = 0; i < count; ++i) CloseHandle(pending[i]);
            return 0;
        }
        HANDLE done = pending[index];
        pending[index] = pending[--count];
        struct child *c = &children[children[0].process == done ? 0 : 1];
        LARGE_INTEGER end;
        DWORD code;
        if (!GetExitCodeProcess(done, &code) || !QueryPerformanceCounter(&end)) {
            ok = 0;
        } else {
            double elapsed = (double)(end.QuadPart - c->start.QuadPart) / (double)frequency;
            printf("finished pid=%lu requested=%lus elapsed=%.3f exit=%lu\n", c->pid, c->seconds, elapsed, code);
            fflush(stdout);
            if (code != 0) ok = 0;
        }
        CloseHandle(done);
    }
    return ok;
}

int wmain(int argc, wchar_t **argv)
{
    struct child children[2] = {0};
    children[0].seconds = 60;
    children[1].seconds = 120;
    if (argc != 1 && argc != 3) { fputs("usage: Lab-07d [seconds1 seconds2]\n", stderr); return 2; }
    for (int i = 1; i < argc; ++i) {
        wchar_t *end;
        errno = 0;
        unsigned long n = wcstoul(argv[i], &end, 10);
        if (*argv[i] < L'0' || *argv[i] > L'9' || *end || errno == ERANGE || n == 0 || n > 86400) return 2;
        children[i - 1].seconds = n;
    }
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return 1;
    wchar_t path[32768];
    DWORD n = GetModuleFileNameW(NULL, path, (DWORD)_countof(path));
    if (!n || n >= (DWORD)_countof(path)) return 1;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash || wcscpy_s(slash + 1, _countof(path) - (size_t)(slash + 1 - path), L"Lab-07x.exe") != 0) return 1;
    DWORD count = 0;
    while (count < 2 && start_child(&children[count], path)) ++count;
    return reap(children, count, frequency.QuadPart) && count == 2 ? 0 : 1;
}
