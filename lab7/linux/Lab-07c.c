#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <sys/timerfd.h>
#include <unistd.h>

int main(void)
{
    int fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd < 0) { perror("timerfd_create"); return 1; }
    const struct itimerspec schedule = {{3, 0}, {3, 0}};
    if (timerfd_settime(fd, 0, &schedule, NULL) < 0) {
        perror("timerfd_settime"); close(fd); return 1;
    }
    volatile uint64_t iterations = 0;
    unsigned ticks = 0;
    int ok = 1;
    while (ticks < 5 && ok) {
        for (unsigned i = 0; i < 4096; ++i) ++iterations;
        uint64_t expirations;
        ssize_t n = read(fd, &expirations, sizeof(expirations));
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n != (ssize_t)sizeof(expirations)) {
            fputs("timerfd: could not read expirations\n", stderr);
            ok = 0;
            break;
        }
        unsigned room = 5 - ticks;
        ticks += expirations >= room ? room : (unsigned)expirations;
        if (expirations > 1) fprintf(stderr, "timerfd: %" PRIu64 " expirations coalesced\n", expirations);
        printf("wall=%us iterations=%" PRIu64 "\n", ticks * 3, iterations);
        ok = fflush(stdout) == 0;
    }
    close(fd);
    return ok ? 0 : 1;
}
