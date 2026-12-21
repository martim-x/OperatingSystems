#define _DEFAULT_SOURCE
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void pause_at(const char *stage)
{
    puts(stage);
    fflush(stdout);
    (void)getchar();
}

int main(void)
{
    enum { BLOCKS = 10, BYTES = 512 * 1024 };
    uint32_t *blocks[BLOCKS] = {0};
    const size_t count = BYTES / sizeof(uint32_t);
    printf("PID=%ld\n", (long)getpid());
    for (size_t i = 0; i < BLOCKS; ++i) {
        blocks[i] = malloc(BYTES);
        if (!blocks[i]) {
            perror("malloc");
            while (i > 0) free(blocks[--i]);
            return EXIT_FAILURE;
        }
        printf("block[%zu]=%p bytes=%d\n", i, (void *)blocks[i], BYTES);
    }
    pause_at("1 allocated");
    for (size_t i = 0; i < BLOCKS; ++i) {
        volatile uint32_t *block = blocks[i];
        for (size_t j = 0; j < count; ++j) block[j] = (uint32_t)j;
    }
    printf("first=%u last=%u\n", (unsigned)blocks[0][0], (unsigned)blocks[BLOCKS - 1][count - 1]);
    pause_at("2 filled");
    for (size_t i = 0; i < BLOCKS; ++i) free(blocks[i]);
    pause_at("3 freed");
    printf("malloc_trim=%d\n", malloc_trim(0));
    pause_at("4 trimmed; process exit releases the remaining heap");
    return EXIT_SUCCESS;
}
