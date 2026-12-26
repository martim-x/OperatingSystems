#define _DEFAULT_SOURCE
#include <obstack.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define obstack_chunk_alloc malloc
#define obstack_chunk_free free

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
    struct obstack heap;
    obstack_init(&heap);
    printf("PID=%ld heap=%p\n", (long)getpid(), (void *)heap.chunk);
    for (size_t i = 0; i < BLOCKS; ++i) {
        blocks[i] = obstack_alloc(&heap, BYTES);
        printf("block[%zu]=%p bytes=%d\n", i, (void *)blocks[i], BYTES);
    }
    pause_at("1 allocated");
    for (size_t i = 0; i < BLOCKS; ++i) {
        volatile uint32_t *block = blocks[i];
        for (size_t j = 0; j < count; ++j) block[j] = (uint32_t)j;
    }
    printf("first=%u last=%u\n", (unsigned)blocks[0][0], (unsigned)blocks[BLOCKS - 1][count - 1]);
    pause_at("2 filled");
    for (size_t i = BLOCKS; i > 0; --i) obstack_free(&heap, blocks[i - 1]);
    printf("remaining storage=%zu bytes\n", (size_t)obstack_memory_used(&heap));
    pause_at("3 freed");
    obstack_free(&heap, NULL);
    pause_at("4 private heap destroyed");
    return EXIT_SUCCESS;
}
