#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

struct child { pid_t pid; unsigned long seconds; struct timespec start; };

static int start_child(struct child *c, const char *path)
{
    char seconds[32];
    snprintf(seconds, sizeof(seconds), "%lu", c->seconds);
    if (clock_gettime(CLOCK_MONOTONIC, &c->start) != 0) { perror("clock_gettime"); return 0; }
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 0; }
    if (pid == 0) {
        execl(path, path, "--seconds", seconds, (char *)NULL);
        perror("exec Lab-07x");
        _exit(127);
    }
    c->pid = pid;
    printf("started pid=%ld requested=%lus\n", (long)pid, c->seconds);
    fflush(stdout);
    return 1;
}

static int reap(struct child children[2], int count)
{
    int ok = 1;
    while (count-- > 0) {
        int status;
        pid_t pid;
        do { pid = waitpid(-1, &status, 0); } while (pid < 0 && errno == EINTR);
        if (pid < 0) { perror("waitpid"); return 0; }
        struct child *c = &children[children[0].pid == pid ? 0 : 1];
        struct timespec end;
        if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) { perror("clock_gettime"); ok = 0; continue; }
        double elapsed = (double)(end.tv_sec - c->start.tv_sec) +
                         (double)(end.tv_nsec - c->start.tv_nsec) / 1e9;
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        printf("finished pid=%ld requested=%lus elapsed=%.3f exit=%d\n", (long)pid, c->seconds, elapsed, code);
        fflush(stdout);
        if (code != 0) ok = 0;
    }
    return ok;
}

int main(int argc, char **argv)
{
    struct child children[2] = {{.seconds = 60}, {.seconds = 120}};
    if (argc != 1 && argc != 3) { fputs("usage: Lab-07d [seconds1 seconds2]\n", stderr); return 2; }
    for (int i = 1; i < argc; ++i) {
        char *end;
        errno = 0;
        unsigned long value = strtoul(argv[i], &end, 10);
        if (*argv[i] < '0' || *argv[i] > '9' || *end || errno == ERANGE || value == 0 || value > 86400) return 2;
        children[i - 1].seconds = value;
    }
    char path[PATH_MAX];
    const char name[] = "Lab-07x";
    ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n < 0) { perror("readlink"); return 1; }
    if ((size_t)n == sizeof(path) - 1) return 1;
    path[n] = '\0';
    char *slash = strrchr(path, '/');
    if (!slash || (size_t)(slash + 1 - path) + sizeof(name) > sizeof(path)) return 1;
    memcpy(slash + 1, name, sizeof(name));
    int count = 0;
    while (count < 2 && start_child(&children[count], path)) ++count;
    return reap(children, count) && count == 2 ? 0 : 1;
}
