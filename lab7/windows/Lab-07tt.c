#include <windows.h>
#include <mmsystem.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "winmm.lib")

static int compare(const void *a, const void *b)
{
    const double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int measure(unsigned long n, double *samples, FILE *raw, LONGLONG frequency)
{
    static const DWORD delays[] = {1, 5, 10, 15, 20};
    printf("mode,delay_ms,count,min_ms,max_ms,mean_ms,median_ms\n");
    for (int mode = 0; mode < 2; ++mode) {
        if (mode && timeBeginPeriod(1) != TIMERR_NOERROR) return 1;
        int ok = 1;
        const char *name = mode ? "period1" : "normal";
        for (size_t j = 0; j < sizeof(delays) / sizeof(*delays) && ok; ++j) {
            double sum = 0.0;
            for (unsigned long i = 0; i < n; ++i) {
                LARGE_INTEGER start, end;
                if (!QueryPerformanceCounter(&start)) { ok = 0; break; }
                Sleep(delays[j]);
                if (!QueryPerformanceCounter(&end)) { ok = 0; break; }
                samples[i] = 1000.0 * (double)(end.QuadPart - start.QuadPart) / (double)frequency;
                sum += samples[i];
            }
            if (!ok) break;
            if (raw != NULL) {
                for (unsigned long i = 0; i < n; ++i) {
                    if (fprintf(raw, "%s,%lu,%lu,%.9f\n", name, delays[j], i + 1, samples[i]) < 0) {
                        ok = 0;
                        break;
                    }
                }
            }
            if (!ok) break;
            qsort(samples, n, sizeof(*samples), compare);
            const double median = (n % 2) ? samples[n / 2] : (samples[n / 2 - 1] + samples[n / 2]) / 2.0;
            printf("%s,%lu,%lu,%.6f,%.6f,%.6f,%.6f\n", name, delays[j], n,
                   samples[0], samples[n - 1], sum / (double)n, median);
            if (fflush(stdout) != 0) ok = 0;
        }
        if (mode && timeEndPeriod(1) != TIMERR_NOERROR) ok = 0;
        if (!ok) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    unsigned long n = 1000;
    const char *path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
            char *end;
            const char *arg = argv[++i];
            errno = 0;
            n = strtoul(arg, &end, 10);
            if (*arg < '0' || *arg > '9' || *end || errno == ERANGE || n < 2 || n > 1000000) return 2;
        } else if (strcmp(argv[i], "--raw") == 0 && i + 1 < argc && path == NULL) {
            path = argv[++i];
        } else {
            fputs("usage: Lab-07tt [--count N] [--raw FILE]\n", stderr);
            return 2;
        }
    }
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return 1;
    double *samples = malloc((size_t)n * sizeof(*samples));
    if (samples == NULL) { perror("malloc"); return 1; }
    FILE *raw = NULL;
    int result = 1;
    if (path == NULL || fopen_s(&raw, path, "w") == 0) {
        if (raw == NULL || fputs("mode,delay_ms,iteration,elapsed_ms\n", raw) >= 0)
            result = measure(n, samples, raw, frequency.QuadPart);
        if (raw != NULL && fclose(raw) != 0) result = 1;
    } else {
        perror("raw csv");
    }
    free(samples);
    if (result != 0) fputs("Lab-07tt: measurement or output failed\n", stderr);
    return result;
}
