#include <windows.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_prime(uint64_t n)
{
    if (n % 2 == 0) return n == 2;
    for (uint64_t d = 3; d <= n / d; d += 2) if (n % d == 0) return 0;
    return n >= 2;
}

int main(int argc, char **argv)
{
    uint64_t limit = 10;
    int timed = 0;
    if (argc != 1) {
        if (argc != 3 || (strcmp(argv[1], "--count") && strcmp(argv[1], "--seconds"))) {
            fputs("usage: Lab-07x [--count N | --seconds N]\n", stderr);
            return 2;
        }
        timed = strcmp(argv[1], "--seconds") == 0;
        char *end;
        errno = 0;
        limit = (uint64_t)strtoull(argv[2], &end, 10);
        if (*argv[2] < '0' || *argv[2] > '9' || *end || errno == ERANGE || limit == 0 ||
            limit > (timed ? 86400 : 1000000)) return 2;
    }
    const uint64_t shown = timed ? 5 : limit;
    const DWORD pid = GetCurrentProcessId();
    if (timed) { printf("pid=%lu: first %" PRIu64 " primes\n", pid, shown); fflush(stdout); }
    LARGE_INTEGER start, now, freq;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 || !QueryPerformanceCounter(&start)) return 1;
    uint64_t found = 0;
    for (uint64_t n = 2; timed || found < limit; ++n) {
        if (is_prime(n)) {
            ++found;
            if (found <= shown) printf("prime[%" PRIu64 "]=%" PRIu64 "\n", found, n);
            if (timed && found == shown) fflush(stdout);
        }
        if (timed && (n & 1023) == 0) {
            if (!QueryPerformanceCounter(&now)) return 1;
            if ((double)(now.QuadPart - start.QuadPart) / (double)freq.QuadPart >= (double)limit) break;
        }
    }
    if (!QueryPerformanceCounter(&now)) return 1;
    printf("elapsed=%.6f seconds primes=%" PRIu64 " pid=%lu displayed=%" PRIu64 "\n",
           (double)(now.QuadPart - start.QuadPart) / (double)freq.QuadPart, found, pid, found < shown ? found : shown);
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : 1;
}
