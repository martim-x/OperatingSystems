#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int is_prime(uint64_t n)
{
    if (n % 2 == 0) return n == 2;
    for (uint64_t d = 3; d <= n / d; d += 2) if (n % d == 0) return 0;
    return n >= 2;
}

static double elapsed(struct timespec start, struct timespec end)
{
    return (double)(end.tv_sec - start.tv_sec) + (double)(end.tv_nsec - start.tv_nsec) / 1e9;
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
    if (timed) { printf("pid=%ld: first %" PRIu64 " primes\n", (long)getpid(), shown); fflush(stdout); }
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) { perror("clock_gettime"); return 1; }
    uint64_t found = 0;
    for (uint64_t n = 2; timed || found < limit; ++n) {
        if (is_prime(n)) {
            ++found;
            if (found <= shown) printf("prime[%" PRIu64 "]=%" PRIu64 "\n", found, n);
            if (timed && found == shown) fflush(stdout);
        }
        if (timed && (n & 1023) == 0) {
            if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) { perror("clock_gettime"); return 1; }
            if (elapsed(start, now) >= (double)limit) break;
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) { perror("clock_gettime"); return 1; }
    printf("elapsed=%.6f seconds primes=%" PRIu64 " pid=%ld displayed=%" PRIu64 "\n",
           elapsed(start, now), found, (long)getpid(), found < shown ? found : shown);
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : 1;
}
