#define _DEFAULT_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static void checkpoint(const char *label)
{
    puts(label);
    fflush(stdout);
    (void)getchar();
}

static void checked(int result, const char *operation)
{
    if (result == -1) {
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || (size_t)page > SIZE_MAX / 256) {
        fputs("Invalid page size\n", stderr);
        return EXIT_FAILURE;
    }
    size_t half = (size_t)page * 128;
    unsigned char *base = mmap(NULL, 2 * half, PROT_NONE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        perror("mmap");
        return EXIT_FAILURE;
    }
    unsigned char *upper = base + half;
    printf("PID=%ld page=%ld base=%p upper=%p\n", (long)getpid(), page,
           (void *)base, (void *)upper);
    checkpoint("1 reserve");
    checked(mprotect(upper, half, PROT_READ | PROT_WRITE), "mprotect RW");
    checkpoint("2 read-write");
    volatile uint32_t *values = (volatile uint32_t *)upper;
    const size_t count = half / sizeof(*values);
    for (size_t i = 0; i < count; ++i)
        values[i] = (uint32_t)i;
    checkpoint("3 filled");
    checked(mprotect(upper, half, PROT_READ), "mprotect R");
    if (values[0] != 0 || values[count - 1] != count - 1)
        return EXIT_FAILURE;
    checkpoint("4 read-only");
    checked(munmap(upper, half), "munmap upper");
    checkpoint("5 upper unmapped");
    checked(munmap(base, half), "munmap lower");
    checkpoint("6 all unmapped");
    return EXIT_SUCCESS;
}
