/* Test clocks on made-up chips: the real src/testclk.c with loads whose work follows from
   the clocks, on a clock of its own. Does it find where each chip ends, does it leave a
   clock alone that does nothing, and is everything back afterwards?

   make sim     (runs it under wine off Windows) */

#include "phawx.h"
#include <stdio.h>
#include <stdarg.h>
#include <math.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL testclk_test.c:%d: %s\n", __LINE__, #c); } } while (0)

/* ---------- a chip ---------- */

static struct {
    int cpu_end, cpu_all, gpu_end, gpu_tdp, unc_end;    /* the clocks they really get to */
    int deaf_cpu, deaf_gpu, no_power, no_gpu_load;
    int cap_cpu, cap_gpu, cap_unc, tdp;
    int temp, stop_at;                                  /* ms after which the user presses Stop */
} m;
static double T, work, noise = 1;
static int kind = -1, sets, resets;
static uint64_t rng = 88172645463325252ull;
static double nr(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return ((double)(rng >> 11) / 9007199254740992.0 - 0.5) * 2; }

static double draw(double *rate)
{
    double cpu = m.deaf_cpu ? 5000 : m.cap_cpu, gpu = m.deaf_gpu ? 2000 : m.cap_gpu, u = fmin(m.cap_unc, m.unc_end);
    double p = 2000 + 300 * u / 1000;
    *rate = 0;
    if (kind == LD_CORE) { cpu = fmin(cpu, m.cpu_end); *rate = cpu; p += 1000 * cpu / 1000 * pow(0.7 + fmax(0, cpu - 1400) * 0.00015, 2); }
    if (kind == LD_CORES) {
        cpu = fmin(cpu, m.cpu_all);
        *rate = cpu * 8;
        p += 8 * (300 + 900 * cpu / 1000 * pow(0.7 + fmax(0, cpu - 1600) * 0.00018, 2));
    }
    if (kind == LD_GPU) {
        gpu = fmin(gpu, m.tdp > 15000 ? m.gpu_end : m.gpu_tdp);
        *rate = gpu;
        p += 1200 + 6000 * gpu / 1000 * pow(0.65 + fmax(0, gpu - 900) * 0.0004, 2);
    }
    if (kind == LD_COPY) *rate = 90e9 * fmin(1, u / (m.unc_end * 0.8));
    if (kind == LD_WALK) *rate = 1e9 / (60 + 30000.0 / u);
    return p;
}

int  ld_begin(int k, int v, int i) { (void)v; (void)i; if (k == LD_GPU && m.no_gpu_load) return -1; kind = k; work = 1; return 0; }
double ld_done(void) { return work; }
void ld_end(void) { kind = -1; }
void ld_abandon(void) { }
int  ld_ram_speed(void) { return 7500; }

static void t_sleep(DWORD ms)
{
    double r;
    draw(&r);
    T += ms;
    work += r * ms / 1000.0 * (1 + nr() * 0.004 * noise);
    if (m.stop_at && T > m.stop_at) { testclk_nav(IN_BACK); m.stop_at = 0; }
}
double ph_qpc_ms(void) { return T; }
uint64_t ph_ms(void) { return (uint64_t)T; }

static DWORD WINAPI dummy(LPVOID p) { (void)p; return 0; }
static LPTHREAD_START_ROUTINE todo;
static HANDLE t_thread(LPSECURITY_ATTRIBUTES a, SIZE_T s, LPTHREAD_START_ROUTINE f, LPVOID p, DWORD fl, LPDWORD id)
{
    (void)p;
    todo = f;               /* run by go(), on this thread */
    return CreateThread(a, s, dummy, NULL, fl, id);
}
/* a window without a screen: the machine that runs this may have none */
static HWND t_window(DWORD ex, LPCWSTR c, LPCWSTR n, DWORD st, int x, int y, int w, int h, HWND p, HMENU mn, HINSTANCE i, LPVOID l)
{
    (void)ex; (void)p;
    return CreateWindowExW(0, c, n, st, x, y, w, h, HWND_MESSAGE, mn, i, l);
}
#undef CreateWindowExW
#define CreateWindowExW t_window
#define Sleep t_sleep
#define CreateThread t_thread
#include "../src/testclk.c"
#undef Sleep
#undef CreateThread

/* ---------- the rest of the app ---------- */

ph_platform g_plat = { .on_ac = 1 };
void ph_log(const char *f, ...) { va_list a; va_start(a, f); if (getenv("V")) { vprintf(f, a); putchar('\n'); } va_end(a); }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...) { va_list a; va_start(a, f); int r = _vsnwprintf(b, (size_t)n, f, a); va_end(a); b[n - 1] = 0; return r; }
int ph_snprintf(char *b, int n, const char *f, ...) { va_list a; va_start(a, f); int r = _vsnprintf(b, (size_t)n, f, a); va_end(a); b[n - 1] = 0; return r; }
void ui_show(int s) { (void)s; }
void ui_refresh(void) {}
void ui_toast(const wchar_t *s) { (void)s; }
void input_menu_open(int o) { (void)o; }
static int auto_on, auto_starts;
int autotdp_running(void) { return auto_on; }
void autotdp_stop(void) { auto_on = 0; }
int autotdp_start(void) { auto_starts++; auto_on = 1; return testclk_running() ? -1 : 0; }
static char cfg[160];
int cfg_get_str(const char *s, const char *k, char *o, int n) { (void)s; (void)k; lstrcpynA(o, cfg, n); return cfg[0] != 0; }
int cfg_set_str(const char *s, const char *k, const char *v) { (void)s; (void)k; lstrcpynA(cfg, v ? v : "", sizeof cfg); return 0; }
void cfg_mark_dirty(void) {}
int ph_cpu_temp(int *c) { *c = m.temp; return m.temp ? 0 : -1; }
int ph_power_read(ph_power *p)
{
    double r;
    p->sys_mw = p->gpu_mw = -1;
    p->pkg_mw = p->parts_mw = m.no_power ? -1 : (int)(draw(&r) * (1 + nr() * 0.01 * noise));
    return m.no_power ? -1 : 0;
}

static int s_cpu(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_cpu = v; sets++; return 0; }
static int s_gpu(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_gpu = v; sets++; return 0; }
static int s_unc(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_unc = v; sets++; return 0; }
static int r_c(ph_clk *d) { m.cap_cpu = d->max_mhz; resets++; return 0; }
static int r_g(ph_clk *d) { m.cap_gpu = d->max_mhz; resets++; return 0; }
static int r_u(ph_clk *d) { m.cap_unc = d->max_mhz; resets++; return 0; }
static ph_clk k_cpu = { .name = L"c", .min_mhz = 400, .max_mhz = 5100, .step_mhz = 100, .set_max = s_cpu, .reset = r_c };
static ph_clk k_gpu = { .name = L"g", .min_mhz = 400, .max_mhz = 2800, .step_mhz = 50, .set_max = s_gpu, .reset = r_g };
static ph_clk k_unc = { .name = L"u", .min_mhz = 800, .max_mhz = 4000, .step_mhz = 100, .set_max = s_unc, .reset = r_u };
static int has_unc;
ph_clk *ph_cpu_clk(void) { return &k_cpu; }
ph_clk *ph_gpu_clk(void) { return k_gpu.off ? NULL : &k_gpu; }
ph_clk *ph_gpu_clk_at(int i) { return i ? NULL : &k_gpu; }
ph_clk *ph_unc_clk(void) { return has_unc ? &k_unc : NULL; }

static int st_plain(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
static int st_tdp(ph_ctl *c, int32_t v) { (void)c; m.tdp = v; return 0; }
static int gt_tdp(ph_ctl *c, int32_t *v) { (void)c; *v = m.tdp; return 0; }
static int st_fix(ph_ctl *c, int32_t v) { (void)c; k_gpu.off = !v; return 0; }
enum { T_CC, T_CF, T_GC, T_GF, T_UC, T_UF, T_FIX, T_TDP, T_CM, T_N };
static int applied;
static int st_own(ph_ctl *c, int32_t v) { (void)c; (void)v; applied++; return 0; }
#define SL(k, mx) { .key = k, .type = CT_SLIDER, .max = mx, .set = st_plain }
static ph_ctl tab[T_N] = {
    SL("auto.cpuceil", 5100), SL("auto.cpufloor", 5100), SL("auto.gpuceil", 2800), SL("auto.gpufloor", 2800), SL("auto.uncceil", 4000),
    SL("auto.uncfloor", 4000), { .key = "gpu.igpufix", .type = CT_TOGGLE, .max = 1, .set = st_fix },
    { .key = "cpu.tdp", .min = 4000, .max = 60000, .ask = 30000, .set = st_tdp, .get = gt_tdp, .def = 15000 },
    { .key = "auto.cpumax", .type = CT_SLIDER, .max = 5100, .set = st_own },
};
ph_ctl *ph_ctl_find(const char *k) { for (int i = 0; i < T_N; i++) if (!strcmp(tab[i].key, k)) return &tab[i]; return NULL; }
ph_ctl *ph_tdp_ctl(void) { return &tab[T_TDP]; }
int ph_ctl_apply(ph_ctl *c, int32_t v) { c->val = v; c->active = 1; return c->set(c, v); }
void ph_ctl_reset(ph_ctl *c) { c->active = 0; c->val = c->def; c->set(c, c->def); }
void ph_register_ctls(ph_ctl *c, int n) { (void)c; (void)n; }

static void chip(void)
{
    memset(&m, 0, sizeof m);
    m.cpu_end = 4630; m.cpu_all = 3900; m.gpu_end = 2230; m.gpu_tdp = 1500; m.unc_end = 3400;
    m.tdp = 15000;
    m.cap_cpu = 5100; m.cap_gpu = 2800; m.cap_unc = 4000;
    for (int i = 0; i < T_N; i++) { tab[i].active = 0; tab[i].val = tab[i].def; }
    k_gpu.off = k_gpu.fixed = has_unc = 0;
    cfg[0] = 0;
    auto_on = auto_starts = sets = 0;
    T = 1000;
}

static double go(void)
{
    double t = T;
    CHECK(rows[1].set(&rows[1], 1) == 0 && testclk_open());
    if (testclk_running()) {
        CHECK(!auto_on);
        todo(NULL);
        MSG x;
        while (PeekMessageW(&x, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&x);
    }
    CHECK(!testclk_running() && testclk_open());
    /* whatever happened: every clock free, the TDP as it was */
    CHECK(m.cap_cpu == 5100 && m.cap_gpu == 2800 && m.cap_unc == 4000 && m.tdp == (tab[T_TDP].active ? tab[T_TDP].val : 15000));
    testclk_nav(IN_BACK);
    CHECK(!testclk_open());
    return (T - t) / 1000;
}

#define V(i) (tab[i].active ? tab[i].val : 0)
static int near_(int v, int want, int by) { return v >= want - by && v <= want + by; }

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    testclk_register_ctls();
    printf("Test clocks\n");
    for (int s = 0; s < 40; s++) {
        chip();
        rng += (uint64_t)s * 104729;
        has_unc = 1;
        auto_on = s & 1;
        double t = go();
        if (s < 2) printf("  CPU %d-%d, GPU %d-%d, uncore %d-%d in %.0f s; %s\n", V(T_CF), V(T_CC), V(T_GF), V(T_GC), V(T_UF), V(T_UC), t, cfg);
        CHECK(near_(V(T_CC), 4650, 100) && V(T_CC) >= 4600);        /* where one core ends, not all of them */
        CHECK(V(T_CF) >= 1000 && V(T_CF) <= 2100);
        CHECK(near_(V(T_GC), 2250, 75) && V(T_GC) >= 2200);         /* with the TDP out of the way, not the 1500 at 15 W */
        CHECK(V(T_GF) >= 560 && V(T_GF) <= 1300);
        CHECK(near_(V(T_UC), 3400, 700) && V(T_UF) > 0 && V(T_UF) < V(T_UC));
        CHECK(auto_starts == (s & 1) && t < 150);
    }
    /* the user's own TDP comes back */
    chip(); ph_ctl_apply(&tab[T_TDP], 8000); go();
    CHECK(m.tdp == 8000 && tab[T_TDP].active);
    chip(); ph_ctl_apply(&tab[T_TDP], 45000); go();
    CHECK(m.tdp == 45000);
    /* on battery the TDP is left alone */
    chip(); g_plat.on_ac = 0; go(); g_plat.on_ac = 1;
    CHECK(!V(T_GC) && V(T_CC) && m.tdp == 15000);           /* the 1500 MHz of 15 W are not where the GPU ends */
    chip(); ph_ctl_apply(&tab[T_GC], 2250); g_plat.on_ac = 0; go(); g_plat.on_ac = 1;
    CHECK(V(T_GC) == 2250);                                 /* and what the charger found stays */
    /* a limit of the user's own is set again */
    chip(); ph_ctl_apply(&tab[T_CM], 3000); applied = 0; go();
    CHECK(applied == 1 && V(T_CM) == 3000);
    /* a clock that nothing listens to is no rail */
    chip(); m.deaf_cpu = m.deaf_gpu = 1; go();
    CHECK(!V(T_CC) && !V(T_CF) && !V(T_GC) && !V(T_GF) && !cfg[0]);
    /* no power reading: ceilings only */
    chip(); m.no_power = 1; go();
    CHECK(near_(V(T_CC), 4650, 100) && !V(T_CF) && V(T_GC) && !V(T_GF));
    /* the GPU cannot be loaded */
    chip(); m.no_gpu_load = 1; go();
    CHECK(V(T_CC) && !V(T_GC) && !V(T_GF));
    /* a chip that reaches its listed clock needs no ceiling */
    chip(); m.cpu_end = 5400; go();
    CHECK(!V(T_CC) && V(T_CF));
    /* the fixed iGPU clock: allowed only where the chip follows it */
    chip(); k_gpu.fixed = k_gpu.off = 1; go();
    CHECK(V(T_FIX) == 1 && !k_gpu.off && near_(V(T_GC), 2250, 75));
    chip(); k_gpu.fixed = k_gpu.off = 1; m.deaf_gpu = 1; go();
    CHECK(V(T_FIX) == 0 && k_gpu.off && !V(T_GC));
    /* it was allowed before, and one more test sees that it no longer is followed: no rail */
    chip(); k_gpu.fixed = 1; m.deaf_gpu = 1; go();
    CHECK(!V(T_GC));
    /* Stop, at any moment: nothing is changed */
    for (int t = 1500; t < 95000; t += 2900) {
        chip(); has_unc = 1; m.stop_at = t; k_gpu.fixed = k_gpu.off = t & 1; auto_on = 1; go();
        for (int i = 0; i < T_TDP; i++) if (V(i)) { CHECK(!"changed after Stop"); break; }
        CHECK(auto_on && auto_starts == 1);
    }
    /* too hot throughout: slower, and no ends that are the cooler's */
    chip(); m.temp = 99; double t = go();
    printf("  too hot all the time: %.0f s\n", t);
    CHECK(!V(T_CC) && !V(T_GC) && t < 240);
    printf("Test clocks: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
