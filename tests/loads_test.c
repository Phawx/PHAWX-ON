/* The checked loads of the undervolt test, for real: the same numbers every time on a sound
   CPU, and a single wrong bit is noticed. The GPU's part only where there is one to load.

   make sim     (runs it under wine off Windows) */
#include "phawx.h"
#include <stdio.h>
#include <stdlib.h>
#include "../src/loads.c"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL loads_test.c:%d: %s\n", __LINE__, #c); } } while (0)

ph_platform g_plat;
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
int ph_core_cpu(int i) { return i < g_plat.nlogical ? i : -1; }
double ph_qpc_ms(void) { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return (double)a.QuadPart * 1000 / (double)f.QuadPart; }
void cpuidex(uint32_t l, uint32_t s, uint32_t r[4]) { __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(l), "c"(s)); }

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("Checked loads\n");
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g_plat.nlogical = (int)si.dwNumberOfProcessors;
    g_plat.ncores = g_plat.nlogical < 2 ? 1 : 2;
    static const int kind[] = { LD_VCORE, LD_VCORES, LD_VMEM };
    for (int i = 0; i < 3; i++) {
        CHECK(!ld_begin(kind[i], 0, 0));
        Sleep(400);
        double n = ld_done();
        CHECK(n > 0 && !ld_errors());
        ld_end();
        printf("  load %d: %.0f\n", kind[i], n);
    }
    /* both ways of computing it end at their own number, twice */
    double *m = VirtualAlloc(NULL, VEC_KB, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint64_t a = block_sse(m), b = block_sse(m), t0 = GetTickCount64();
    CHECK(a == b && a);
    if (block == block_avx) CHECK(block_avx(m) == block_sum && block_sum);
    CHECK(GetTickCount64() - t0 < 200);
    /* one bit in the last digit of one number, half way: chaos carries it into all of them */
    block_seed(m);
    double x = m[5], y = m[5] + 1e-15;
    for (int i = 0; i < 100; i++) { x = 3.99 * (x - x * x); y = 3.99 * (y - y * y); }
    if (getenv("V")) printf("  %g %g\n", x, y);
    CHECK(x > 0 && x < 1 && y > 0 && y < 1 && (x > y ? x - y : y - x) > 1e-6);
    /* a core that gives another result */
    block_sum ^= 1;
    CHECK(!ld_begin(LD_VCORES, 0, 0));
    Sleep(200);
    CHECK(ld_errors() > 0);
    ld_end();
    ld_forget();
    CHECK(!ld_begin(LD_VCORE, 0, 0) && !ld_errors());
    /* what others do: nothing much here, and what this program does is not counted */
    ld_others();
    Sleep(400);
    double o = ld_others();
    CHECK(o >= 0 && o <= g_plat.nlogical);
    ld_end();
    if (!ld_begin(LD_VGPU, 0, 0)) {
        Sleep(500);
        printf("  GPU: %.0f, %d wrong\n", ld_done(), ld_errors());
        CHECK(ld_done() > 0 && !ld_errors());
        ld_end();
        if (gpu_sum) {
            gpu_sum[5] += 1;
            CHECK(!ld_begin(LD_VGPU, 0, 0));
            Sleep(300);
            CHECK(ld_errors() > 0);
            ld_end();
        }
        CHECK(!ld_begin(LD_GCOPY, 0, 0));
        Sleep(500);
        printf("  GPU memory: %.1f GB\n", ld_done() / 1e9);
        CHECK(ld_done() > 0 && !ld_errors());
        ld_end();
    } else printf("  no GPU to load here\n");
    printf("Checked loads: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
