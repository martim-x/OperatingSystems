#include <stdio.h>
#include <windows.h>

int global_init = 1;
int global_zero;
static int global_static_init = 2;
static int global_static_zero;

static void sample(void) {}

int main(int argc, char **argv)
{
    int local_init = 3;
    int local_uninit;
    static int local_static_init = 4;
    static int local_static_zero;
    printf("PID=%lu\n", GetCurrentProcessId());
    printf("function=%p\nmain=%p\n", (void *)sample, (void *)main);
    printf("global_init=%p\nglobal_zero=%p\n", (void *)&global_init, (void *)&global_zero);
    printf("global_static_init=%p\nglobal_static_zero=%p\n", (void *)&global_static_init, (void *)&global_static_zero);
    printf("local_init=%p\nlocal_uninit=%p\n", (void *)&local_init, (void *)&local_uninit);
    printf("local_static_init=%p\nlocal_static_zero=%p\n", (void *)&local_static_init, (void *)&local_static_zero);
    printf("argc=%p\nargv=%p\n", (void *)&argc, (void *)&argv);
    puts("Press Enter to exit.");
    fflush(stdout);
    (void)getchar();
    return 0;
}
