#include <windows.h>
#include <mmsystem.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#pragma comment(lib, "winmm.lib")
typedef uint64_t (*clock_fn)(void);
static uint64_t c_tick(void){return GetTickCount64();}
static uint64_t c_qpc(void){LARGE_INTEGER x; QueryPerformanceCounter(&x); return (uint64_t)x.QuadPart;}
static uint64_t c_file(void){FILETIME t; GetSystemTimeAsFileTime(&t); return ((uint64_t)t.dwHighDateTime<<32)|t.dwLowDateTime;}
static uint64_t c_precise(void){FILETIME t; GetSystemTimePreciseAsFileTime(&t); return ((uint64_t)t.dwHighDateTime<<32)|t.dwLowDateTime;}
static uint64_t c_timeget(void){return (uint64_t)timeGetTime();}
static uint64_t c_tsc(void){return (uint64_t)__rdtsc();}
static int report_step(const char *name, clock_fn fn, LONGLONG hz,
                       double ns_per_tick, int wrap32)
{
    LARGE_INTEGER start, end;
    if (!QueryPerformanceCounter(&start)) return 0;
    uint64_t prev = fn(), best = UINT64_MAX;
    unsigned changes = 0, backsteps = 0;
    for (unsigned i = 0; changes < 200; ++i) {
        if ((i & 4095U) == 0) {
            if (!QueryPerformanceCounter(&end)) return 0;
            if (end.QuadPart - start.QuadPart >= 5 * hz) break;
        }
        uint64_t now = fn();
        if (now == prev) continue;
        if (now < prev && !wrap32) {
            ++backsteps;
        } else {
            uint64_t d = wrap32 ? (uint32_t)(now - prev) : now - prev;
            if (d && d < best) best = d;
            ++changes;
        }
        prev = now;
    }
    if (!QueryPerformanceCounter(&end) || best == UINT64_MAX) return 0;
    printf("step clock=%s raw=%llu changes=%u back=%u", name, (unsigned long long)best, changes, backsteps);
    if (ns_per_tick > 0) printf(" min_ns=%.3f", (double)best * ns_per_tick);
    printf(" ms=%.0f\n", 1000.0 * (double)(end.QuadPart - start.QuadPart) / (double)hz);
    return changes >= 100;
}

static uint64_t empty(void) { return 0; }
static LONGLONG batch(clock_fn volatile fn, unsigned n)
{
    volatile uint64_t sink = 0;
    LARGE_INTEGER start, end;
    if (!QueryPerformanceCounter(&start)) return -1;
    for (unsigned i = 0; i < n; ++i) sink += fn();
    if (!QueryPerformanceCounter(&end)) return -1;
    (void)sink;
    return end.QuadPart - start.QuadPart;
}

static int report_cost(const char *name, clock_fn fn, double qpc_freq, FILE *raw)
{
    const unsigned n = 2000000;
    LONGLONG sorted[11];
    for (unsigned i = 0; i < 11; ++i) {
        LONGLONG first = batch((i % 2) ? fn : empty, n);
        LONGLONG second = batch((i % 2) ? empty : fn, n);
        if (first < 0 || second < 0) return 0;
        LONGLONG clock = (i % 2) ? first : second;
        LONGLONG control = (i % 2) ? second : first;
        if (raw != NULL && fprintf(raw, "%s,%u,%s,%u,%lld,%lld\n", name, i + 1,
                                   (i % 2) ? "clock" : "control", n, clock, control) < 0) return 0;
        LONGLONG net = clock - control;
        unsigned j = i;
        while (j > 0 && sorted[j - 1] > net) { sorted[j] = sorted[j - 1]; --j; }
        sorted[j] = net;
    }
    double scale = 1e9 / qpc_freq / n;
    printf("overhead clock=%s ns_per_call=%.3f range=%.3f..%.3f pairs=11\n",
           name, (double)sorted[5] * scale, (double)sorted[0] * scale, (double)sorted[10] * scale);
    return 1;
}
int main(int argc, char **argv)
{
    if (argc != 1 && (argc != 3 || strcmp(argv[1], "--raw") != 0)) {
        fputs("usage: Lab-07clocks [--raw FILE]\n", stderr);
        return 2;
    }
    LARGE_INTEGER f;
    if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0) return 1;
    const double hz = (double)f.QuadPart;
    FILE *raw = NULL;
    if (argc == 3 && fopen_s(&raw, argv[2], "w") != 0) { perror("raw csv"); return 1; }
    if (raw != NULL && fputs("clock,pair,first,calls,clock_ticks,control_ticks\n", raw) == EOF) {
        fclose(raw);
        return 1;
    }
    const struct { const char *name; clock_fn fn; double ns; int wrap; } clocks[] = {
        {"GetTickCount64", c_tick, 1e6, 0}, {"QPC", c_qpc, 1e9 / hz, 0},
        {"GetSystemTimeAsFileTime", c_file, 100, 0},
        {"GetSystemTimePreciseAsFileTime", c_precise, 100, 0},
        {"timeGetTime", c_timeget, 1e6, 1}, {"RDTSC", c_tsc, 0, 0}
    };
    printf("qpc_hz=%lld\n", f.QuadPart);
    int ok = 1;
    for (size_t i = 0; i < _countof(clocks); ++i) {
        if (!report_step(clocks[i].name, clocks[i].fn, f.QuadPart, clocks[i].ns, clocks[i].wrap)) ok = 0;
    }
    for (size_t i = 0; ok && i < _countof(clocks); ++i) {
        ok = report_cost(clocks[i].name, clocks[i].fn, hz, raw);
    }
    if (raw != NULL && fclose(raw) != 0) ok = 0;
    if (!ok) fputs("Incomplete clock measurement\n", stderr);
    return ok && fflush(stdout) == 0 ? 0 : 1;
}
