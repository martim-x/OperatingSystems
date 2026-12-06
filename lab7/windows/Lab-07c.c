#include <windows.h>
#include <inttypes.h>
#include <stdio.h>

int main(void)
{
    HANDLE timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    if (!timer) { fprintf(stderr, "CreateWaitableTimer: %lu\n", GetLastError()); return 1; }
    LARGE_INTEGER due;
    due.QuadPart = -30000000LL;
    int ok = SetWaitableTimer(timer, &due, 3000, NULL, NULL, FALSE) != 0;
    if (!ok) fprintf(stderr, "SetWaitableTimer: %lu\n", GetLastError());
    volatile uint64_t iterations = 0;
    for (unsigned second = 3; ok && second <= 15;) {
        for (unsigned i = 0; i < 4096; ++i) ++iterations;
        DWORD wait = WaitForSingleObject(timer, 0);
        if (wait == WAIT_TIMEOUT) continue;
        if (wait != WAIT_OBJECT_0) {
            fprintf(stderr, "WaitForSingleObject: %lu\n", GetLastError());
            ok = 0;
            break;
        }
        printf("wall=%us iterations=%" PRIu64 "\n", second, iterations);
        ok = fflush(stdout) == 0;
        second += 3;
    }
    if (!CancelWaitableTimer(timer)) ok = 0;
    CloseHandle(timer);
    return ok ? 0 : 1;
}
