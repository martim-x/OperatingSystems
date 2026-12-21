#include <stdint.h>
#include <stdio.h>
#include <windows.h>

static void pause_at(const char *label)
{
    puts(label);
    fflush(stdout);
    (void)getchar();
}

int main(void)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    SIZE_T half = (SIZE_T)si.dwPageSize * 128;
    unsigned char *base = VirtualAlloc(NULL, 2 * half, MEM_RESERVE, PAGE_NOACCESS);
    const char *op = "reserve";
    if (!base) goto error;
    unsigned char *upper = base + half;
    printf("PID=%lu page=%lu base=%p upper=%p\n", GetCurrentProcessId(), si.dwPageSize,
           (void *)base, (void *)upper);
    pause_at("1 reserved");
    op = "commit";
    if (!VirtualAlloc(upper, half, MEM_COMMIT, PAGE_READWRITE)) goto error;
    pause_at("2 committed");
    volatile uint32_t *values = (volatile uint32_t *)upper;
    for (SIZE_T i = 0; i < half / sizeof(*values); ++i) values[i] = (uint32_t)i;
    pause_at("3 filled");
    DWORD old;
    op = "protect";
    if (!VirtualProtect(upper, half, PAGE_READONLY, &old)) goto error;
    pause_at("4 read-only");
    op = "decommit";
    if (!VirtualFree(upper, half, MEM_DECOMMIT)) goto error;
    pause_at("5 decommitted");
    op = "release";
    if (!VirtualFree(base, 0, MEM_RELEASE)) goto error;
    pause_at("6 released");
    return 0;
error:
    fprintf(stderr, "%s failed: %lu\n", op, GetLastError());
    if (base) (void)VirtualFree(base, 0, MEM_RELEASE);
    return 1;
}
