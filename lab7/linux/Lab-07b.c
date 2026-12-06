#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <time.h>

static long long elapsed_ns(struct timespec start, struct timespec end)
{
    return ((long long)end.tv_sec - start.tv_sec) * 1000000000LL + end.tv_nsec - start.tv_nsec;
}

int main(void)
{
    struct timespec wall_start, cpu_start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &wall_start) ||
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu_start)) {
        perror("clock_gettime");
        return 1;
    }

    volatile unsigned long long iterations = 0;
    int checkpoint = 5;
    for (;;) {
        ++iterations;
        if ((iterations & 4095ULL) != 0) {
            continue;
        }
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now)) {
            perror("clock_gettime");
            return 1;
        }
        if (elapsed_ns(cpu_start, now) < checkpoint * 1000000000LL) {
            continue;
        }
        if (printf("cpu=%ds iterations=%llu\n", checkpoint, iterations) < 0 || fflush(stdout) == EOF) {
            return 1;
        }
        if (checkpoint == 15) {
            break;
        }
        checkpoint += 5;
    }

    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        perror("clock_gettime");
        return 1;
    }
    if (printf("wall=%.3fs\n", (double)elapsed_ns(wall_start, now) / 1000000000.0) < 0) {
        return 1;
    }
    return fflush(stdout) == EOF;
}
