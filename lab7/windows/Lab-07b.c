#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

int main(void)
{
    LARGE_INTEGER start, frequency, now;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&start)) {
        fputs("Could not read the performance counter\n", stderr);
        return 1;
    }

    volatile unsigned long long iterations = 0;
    int checkpoint = 5;
    for (;;) {
        ++iterations;
        if ((iterations & 4095ULL) != 0) {
            continue;
        }
        if (!QueryPerformanceCounter(&now)) {
            fputs("Could not read the performance counter\n", stderr);
            return 1;
        }
        if (now.QuadPart - start.QuadPart < checkpoint * frequency.QuadPart) {
            continue;
        }
        if (printf("wall=%ds iterations=%llu\n", checkpoint, iterations) < 0 || fflush(stdout) == EOF) {
            return 1;
        }
        if (checkpoint == 15) {
            return 0;
        }
        checkpoint += 5;
    }
}
