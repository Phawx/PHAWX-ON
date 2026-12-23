/* The real cpu/smu.c on a mailbox in memory: which message goes to which mailbox for each chip,
   and the iGPU clocks AMD rates the handheld chips for. The numbers here are from RyzenAdj's
   lib/api.c and AMD's product pages, not from the file that is tested. */

#include <stdio.h>
#include <stdlib.h>
#include "phawx.h"
#define SYNCHRONIZE 0
#define MUTEX_MODIFY_STATE 0
#define LeaveCriticalSection(c) ((void)(c))
static HANDLE CreateMutexW(void *a, BOOL b, const wchar_t *n) { (void)a; (void)b; (void)n; return NULL; }
static HANDLE OpenMutexW(DWORD a, BOOL b, const wchar_t *n) { (void)a; (void)b; (void)n; return NULL; }
static void ReleaseMutex(HANDLE h) { (void)h; }
static void SwitchToThread(void) {}
#include "../src/cpu/smu.c"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

ph_platform g_plat = { .vendor = VENDOR_AMD };
void ph_log(const char *f, ...) { (void)f; }
double ph_qpc_ms(void) { static double t; return t += 1; }
void ph_lock(CRITICAL_SECTION *c) { (void)c; }
int ph_take(HANDLE m) { (void)m; return 0; }
int drv_ok(void) { return 1; }
int drv_mem_rd32(uint64_t pa, uint32_t *v) { (void)pa; (void)v; return -1; }

/* the registers behind the index and data ports: a message is taken when its number is written */
static struct { uint32_t a, v; } reg[64];
static uint32_t idx, last_box, last_msg, last_arg;
static uint32_t *at(uint32_t a)
{
    for (int i = 0; i < 64; i++) { if (!reg[i].a) reg[i].a = a; if (reg[i].a == a) return &reg[i].v; }
    abort();
}
int drv_pci_rd(uint32_t bdf, uint32_t off, uint32_t *v) { (void)bdf; *v = off == 0xB8 ? idx : *at(idx); return 0; }
int drv_pci_wr(uint32_t bdf, uint32_t off, uint32_t v)
{
    (void)bdf;
    if (off == 0xB8) { idx = v; return 0; }
    *at(idx) = v;
    for (int k = 0; k < 2; k++)
        if (mb && idx == mb->m[k].msg) { last_box = (uint32_t)k; last_msg = v; last_arg = *at(mb->m[k].arg); *at(mb->m[k].rsp) = 1; }
    return 0;
}

static void chip(uint32_t f, uint32_t m, const wchar_t *name)
{
    g_plat.family = f;
    g_plat.model = m;
    lstrcpynW(g_plat.cpu_name, name, 64);
    memset(reg, 0, sizeof reg);
    mb = detect_set();
    for (int k = 0; mb && k < 2; k++) *at(mb->m[k].rsp) = 1;
    smu_init();
}

int main(void)
{
    /* one core's Curve Optimizer count */
    static const struct { uint32_t f, m; int box; uint32_t msg; } co[] = {
        { 0x17, 0x60, 0, 0x54 }, { 0x19, 0x50, 0, 0x54 }, { 0x19, 0x44, 0, 0x4B }, { 0x19, 0x74, 0, 0x4B }, { 0x17, 0x90, 0, 0x4B },
        { 0x1A, 0x24, 0, 0x4B }, { 0x1A, 0x60, 0, 0x4B }, { 0x1A, 0x70, 0, 0x4B }, { 0x19, 0x61, 1, 0x06 }, { 0x1A, 0x44, 1, 0x06 },
    };
    for (int i = 0; i < PH_ARRAY(co); i++) {
        chip(co[i].f, co[i].m, L"");
        CHECK(smu_has(S_CO_PER) && smu_set(S_CO_PER, smu_co_one(0, 4, -10)) == 0);
        CHECK((int)last_box == co[i].box && last_msg == co[i].msg && last_arg == 0x40FFF6);
    }
    CHECK(smu_co_one(1, 7, -25) == 0x1070FFE7 && smu_co_one(0, 11, 0) == 0xB00000);
    CHECK(smu_co(-10) == 0xFFFF6);
    chip(0x17, 0xA0, L"");
    CHECK(!smu_has(S_CO_PER));                      /* Mendocino */
    /* the iGPU's highest clock */
    static const struct { uint32_t f, m; const wchar_t *n; int mhz; } g[] = {
        { 0x1A, 0x24, L"AMD Ryzen AI 9 HX 370 w/ Radeon 890M", 2900 }, { 0x1A, 0x24, L"AMD Ryzen AI 9 365 w/ Radeon 880M", 2900 },
        { 0x1A, 0x24, L"AMD Ryzen Z2 Extreme", 2900 }, { 0x1A, 0x24, L"AMD Ryzen AI Z2 Extreme", 2900 },
        { 0x19, 0x75, L"AMD Ryzen Z2", 2700 }, { 0x19, 0x44, L"AMD Ryzen Z2 Go", 2200 }, { 0x17, 0x90, L"AMD Ryzen Z2 A", 1800 },
        { 0x17, 0x90, L"AMD Custom APU 0405", 1600 }, { 0x19, 0x74, L"AMD Ryzen Z1 Extreme", 2700 }, { 0x19, 0x78, L"AMD Ryzen Z1", 2500 },
        { 0x19, 0x44, L"AMD Ryzen 7 6800U with Radeon Graphics", 2200 }, { 0x1A, 0x60, L"AMD Ryzen AI 7 350", 3000 },
    };
    for (int i = 0; i < PH_ARRAY(g); i++) {
        chip(g[i].f, g[i].m, g[i].n);
        if (smu_gfx_top() != g[i].mhz) printf("  %ls: %d\n", g[i].n, smu_gfx_top());
        CHECK(smu_gfx_top() == g[i].mhz);
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
