/* MiniOS 2.0 Native C Benchmark (BENCH.MEX)
 * 100% original MIT code. Built with MiniOS SDK v1 (--slim -O1 --mex).
 *
 * Replaces c/pylib/bench.py with a fast native Ring-3 CPU/RAM/I/O benchmark.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <minios.h>

static uint8_t g_buf_a[65536];
static uint8_t g_buf_b[65536];

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    struct minios_sysinfo si;
    int sw = 0, sh = 0;
    minios_screen_size(&sw, &sh);
    (void)minios_sysinfo(&si);

    printf("=== MiniOS 2.0 Native C Benchmark (BENCH.MEX) ===\n");
    printf("Video   : %dx%d  ABI v%u\n", sw, sh, (unsigned)minios_abi_version());
    printf("Memory  : %u/%u frames free (%u KB avail)  KHeap %u B\n",
           (unsigned)si.free_frames, (unsigned)si.total_frames,
           (unsigned)(si.free_frames * 4u), (unsigned)si.heap_used);

    /* 1. Integer ALU throughput */
    uint32_t t0 = minios_ticks_ms();
    uint32_t acc = 0x12345678u;
    for (uint32_t i = 0; i < 4000000u; i++) {
        acc = (acc + (i ^ (i >> 3))) * 1664525u + 1013904223u;
    }
    uint32_t dt_int = minios_ticks_ms() - t0;
    if (dt_int == 0) dt_int = 1;
    printf("Int ALU : 4,000,000 iters in %u ms (%u Kops/s) chk=%04x\n",
           (unsigned)dt_int, (unsigned)(4000000u / dt_int), (unsigned)(acc & 0xFFFFu));

    /* 2. Memory copy bandwidth (8 MiB = 128 * 64 KiB) */
    for (uint32_t i = 0; i < sizeof(g_buf_a); i++)
        g_buf_a[i] = (uint8_t)(i & 255u);
    t0 = minios_ticks_ms();
    for (int k = 0; k < 128; k++)
        memcpy(g_buf_b, g_buf_a, sizeof(g_buf_a));
    uint32_t dt_mem = minios_ticks_ms() - t0;
    if (dt_mem == 0) dt_mem = 1;
    printf("Memcpy  : 8 MiB in %u ms (%u MB/s) chk=%u\n",
           (unsigned)dt_mem, (unsigned)(8000u / dt_mem), (unsigned)g_buf_b[12345]);

    /* 3. Syscall round-trip latency */
    t0 = minios_ticks_ms();
    uint32_t ssum = 0;
    for (int k = 0; k < 2000; k++)
        ssum += (uint32_t)minios_getpid();
    uint32_t dt_sys = minios_ticks_ms() - t0;
    if (dt_sys == 0) dt_sys = 1;
    printf("Syscall : 2,000 getpid() in %u ms (%u Kcalls/s) chk=%u\n",
           (unsigned)dt_sys, (unsigned)(2000u / dt_sys), (unsigned)(ssum & 0xFFFFu));

    printf("[bench-mex] PASS\n");
    fflush(stdout);
    return 0;
}
