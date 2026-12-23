/* Test clocks on made-up chips: the real src/testclk.c with loads whose work follows from
   the clocks, on a clock of its own. Does it find where each chip ends, does it leave a
   clock alone that does nothing, and is everything back afterwards? The same for undervolts,
   with the real src/undervolt.c: which clock fails, and what is left when Windows goes down.

   make sim     (runs it under wine off Windows) */

#include "phawx.h"
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <setjmp.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL testclk_test.c:%d: %s\n", __LINE__, #c); } } while (0)

/* ---------- a chip ---------- */

static struct {
    int cpu_end, cpu_all, gpu_end, gpu_tdp, unc_end;    /* the clocks they really get to */
    int deaf_cpu, deaf_gpu, no_power, no_gpu_load;
    int cap_cpu, cap_gpu, cap_unc, tdp;
    int temp, stop_at;                                  /* ms after which the user presses Stop */
    int real, heavy;                                    /* the TDP slows everything, as on a real chip; how heavy the GPU's load is, % */
    int awake;                                          /* mW that any load costs beside its own */
    int card_mw, card_mute, fade;                       /* a graphics card's own limit; its power is not told; MHz lost per second */
    int gauge, lag;                                     /* only the battery's gauge is there; ms the reading lags behind */
    int busy_from, busy_to, busy_pct, busy_every;       /* another program, in ms */
    int own_unc, own_turbo;                             /* the user's limits in the chip */
    int uv, uv_top, uv_mid, uv_one, down;               /* the undervolt; how deep it goes at most clocks, at 70 %, with one core; Windows goes down */
    int mclk;
} m;
static double T, work, noise = 1, slow_mw;
static int kind = -1, sets, resets, ld_core, errors;
static uint64_t rng = 88172645463325252ull;
static double nr(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return ((double)(rng >> 11) / 9007199254740992.0 - 0.5) * 2; }

static double busy(void)
{
    double t = m.busy_every ? fmod(T, m.busy_every) : T;
    return m.busy_pct && t >= m.busy_from && t < m.busy_to ? m.busy_pct / 100.0 : 0;
}

static double part(double *rate, double *gpu_mw, double scale)
{
    double cpu = m.deaf_cpu ? 5000 : m.cap_cpu, gpu = m.deaf_gpu ? 2000 : m.cap_gpu, u = fmin(m.cap_unc, m.unc_end);
    double p = 2000 + 300 * u / 1000;
    if (m.own_unc) u = fmin(u, m.own_unc);
    if (m.own_turbo) cpu = fmin(cpu, m.own_turbo);
    *rate = *gpu_mw = 0;
    cpu *= scale; gpu *= scale;
    if (kind >= 0) p += m.awake;
    if (kind == LD_CORE) { cpu = fmin(cpu, m.cpu_end); *rate = cpu; p += 1000 * cpu / 1000 * pow(0.7 + fmax(0, cpu - 1400) * 0.00015, 2); }
    if (kind == LD_CORES) {
        cpu = fmin(cpu, m.cpu_all);
        *rate = cpu * 8;
        p += 8 * (300 + 900 * cpu / 1000 * pow(0.7 + fmax(0, cpu - 1600) * 0.00018, 2));
    }
    if (kind == LD_GPU) {
        gpu = fmin(gpu, m.real || m.tdp > 15000 ? m.gpu_end : m.gpu_tdp);
        if (m.fade) gpu = fmin(gpu, m.gpu_end - m.fade * T / 1000);
        *rate = gpu;
        *gpu_mw = 1200 + (m.heavy ? m.heavy : 100) * 60.0 * gpu / 1000 * pow(0.65 + fmax(0, gpu - 900) * 0.0004, 2);
        p += *gpu_mw;
    }
    if (kind == LD_COPY) *rate = 90e9 * fmin(1, u / (m.unc_end * 0.8));
    if (kind == LD_WALK) *rate = 1e9 / (60 + 30000.0 / u);
    if (kind == LD_GCOPY) *rate = 400e9 * fmin(1, m.mclk / 9000.0);
    if (kind >= LD_VCORE && kind != LD_GCOPY) *rate = 100;
    return p;
}

/* the chip slows itself until it is within its limits */
static int card_held;
static double draw(double *rate)
{
    double g, p = part(rate, &g, 1), f = 1;
    card_held = 0;
    for (; f > 0.05 && ((m.real && p > m.tdp) || (m.card_mw && g > m.card_mw)); f -= 0.004) {
        card_held = m.card_mw && g > m.card_mw;
        p = part(rate, &g, f);
    }
    if (m.card_mw && f < 1) card_held = 1;
    return p;
}

/* too little voltage: at which clocks it shows */
static int unstable(void)
{
    if (kind == LD_VCORES) { int mid = m.cap_cpu > 3000 && m.cap_cpu < 4000; return m.uv < (mid ? m.uv_mid : m.uv_top); }
    return kind == LD_VCORE && m.uv < m.uv_one;
}
static jmp_buf bsod;

int  ld_begin(int k, int v, int i) { (void)i; if ((k == LD_GPU || k == LD_GCOPY) && m.no_gpu_load) return -1; kind = k; ld_core = v; errors = 0; work = 1; return 0; }
double ld_done(void) { return work; }
void ld_end(void) { kind = -1; }
void ld_abandon(void) { }
void ld_forget(void) { }
int  ld_errors(void) { return errors; }
double ld_others(void) { return busy() * 8; }
int  ld_ram_speed(void) { return 7500; }

static void t_sleep(DWORD ms)
{
    double r;
    draw(&r);
    double p = draw(&r);
    slow_mw = m.lag ? slow_mw + (p - slow_mw) * (1 - exp(-(double)ms / m.lag)) : p;
    T += ms;
    work += r * (1 - busy()) * ms / 1000.0 * (1 + nr() * 0.004 * noise);
    if (unstable() && !errors) { errors = 1; if (m.down) longjmp(bsod, 1); }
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
static wchar_t toast[160];
void ui_toast(const wchar_t *s) { lstrcpynW(toast, s, 160); }
/* ui.c's trial of a change in the menu: goes back to what was there, unless kept */
static struct { ph_ctl *c; int32_t was; int had; } on_trial;
int ui_mode_trial(void) { return on_trial.c != NULL; }
void ui_mode_revert(void)
{
    ph_ctl *c = on_trial.c;
    on_trial.c = NULL;
    if (c && on_trial.had) ph_ctl_apply(c, on_trial.was);
    else if (c) ph_ctl_reset(c);
}
static int lim_calls;
void autotdp_limits_of_gpu(void);
int cfg_one_set(ph_ctl *c, int side, int *most) { (void)c; (void)side; (void)most; return 0; }
void input_menu_open(int o) { (void)o; }
static int auto_on, auto_starts;
int autotdp_running(void) { return auto_on; }
void autotdp_stop(void) { auto_on = 0; }
int autotdp_start(void) { auto_starts++; auto_on = 1; return testclk_running() ? -1 : 0; }
/* the settings file, and the journal: of the two only what outlives a restart is there after one */
static struct { char k[48], v[200]; } ini[32];
static const char *cfg_of(const char *k) { for (int i = 0; i < 32; i++) if (ini[i].k[0] && !strcmp(ini[i].k, k)) return ini[i].v; return ""; }
int cfg_get_str(const char *s, const char *k, char *o, int n) { (void)s; lstrcpynA(o, cfg_of(k), n); return o[0] != 0; }
int cfg_set_str(const char *s, const char *k, const char *v)
{
    int at = -1;
    (void)s;
    for (int i = 31; i >= 0; i--) if (!strcmp(ini[i].k, k)) { at = i; break; } else if (!ini[i].k[0]) at = i;
    for (int i = 0; i < 32; i++) if (!strcmp(ini[i].k, k)) at = i;
    if (!v || !v[0]) { if (!strcmp(ini[at].k, k)) ini[at].k[0] = 0; return 0; }
    lstrcpynA(ini[at].k, k, 48);
    lstrcpynA(ini[at].v, v, 200);
    return 0;
}
void cfg_del_like(const char *s, const char *h) { (void)s; for (int i = 0; i < 32; i++) if (!strncmp(ini[i].k, h, strlen(h))) ini[i].k[0] = 0; }
int cfg_get_int(const char *s, const char *k, int d) { const char *v = cfg_of(k); (void)s; return v[0] ? atoi(v) : d; }
void cfg_set_int(const char *s, const char *k, int v) { char b[16]; ph_snprintf(b, 16, "%d", v); cfg_set_str(s, k, b); }
void cfg_mark_dirty(void) {}
void cfg_save(void) {}
void wp_commit(void) {}
static struct { int boot; DWORD n; wchar_t name[32]; BYTE d[4096]; } jr[8];
static int jr_at(int boot, const wchar_t *n) { for (int i = 0; i < 8; i++) if (jr[i].n && jr[i].boot == boot && !lstrcmpW(jr[i].name, n)) return i; return -1; }
int jr_get(int boot, const wchar_t *n, void *d, DWORD sz) { int i = jr_at(boot, n); if (i < 0 || jr[i].n > sz) return 0; memcpy(d, jr[i].d, jr[i].n); return (int)jr[i].n; }
void jr_put(int boot, const wchar_t *n, const void *d, DWORD sz)
{
    int i = jr_at(boot, n);
    if (!sz) { if (i >= 0) jr[i].n = 0; return; }
    for (int k = 0; i < 0 && k < 8; k++) if (!jr[k].n) i = k;
    jr[i].boot = boot; jr[i].n = sz; lstrcpyW(jr[i].name, n); memcpy(jr[i].d, d, sz);
}
void jr_flush(void) {}
void ph_lock(CRITICAL_SECTION *c) { EnterCriticalSection(c); }
int ph_cpu_temp(int *c) { *c = m.temp; return m.temp ? 0 : -1; }
static ph_clk k_gpu;
int ph_power_read(ph_power *p)
{
    double r, g, all = draw(&r);
    if (m.lag) all = slow_mw;
    all *= 1 + nr() * 0.01 * noise;
    p->sys_mw = p->gpu_mw = p->pkg_mw = p->parts_mw = -1;
    if (m.no_power) return -1;
    if (m.gauge) { p->sys_mw = (int)all + 5000; return 0; }
    part(&r, &g, 1);
    int card = k_gpu.vendor && !k_gpu.igpu;
    if (card && kind != LD_GPU) g = 500;
    if (card && m.card_mw && g > m.card_mw) g = m.card_mw;
    p->pkg_mw = (int)(card && kind == LD_GPU ? 2000 + m.awake : all);
    if (card && !m.card_mute) p->gpu_mw = (int)g;
    p->parts_mw = p->pkg_mw + (p->gpu_mw > 0 ? p->gpu_mw : 0);
    return 0;
}

static int s_cpu(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_cpu = v; sets++; return 0; }
static int s_gpu(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_gpu = v; sets++; return 0; }
static int s_unc(ph_clk *d, int v) { CHECK(v >= d->min_mhz && v <= d->max_mhz); m.cap_unc = v; sets++; return 0; }
static int r_c(ph_clk *d) { m.cap_cpu = d->max_mhz; resets++; return 0; }
static int r_g(ph_clk *d) { m.cap_gpu = d->max_mhz; resets++; return 0; }
static int r_u(ph_clk *d) { m.cap_unc = d->max_mhz; resets++; return 0; }
static ph_clk k_cpu = { .name = L"c", .min_mhz = 400, .max_mhz = 5100, .step_mhz = 100, .set_max = s_cpu, .reset = r_c };
static ph_clk k_gpu = { .name = L"g", .min_mhz = 400, .max_mhz = 2800, .step_mhz = 50, .set_max = s_gpu, .reset = r_g };
static int g_held(ph_clk *d) { double r; (void)d; draw(&r); return card_held ? HB_POWER : 0; }
static int g_cur(ph_clk *d, int *mhz) { (void)d; *mhz = m.deaf_gpu ? 2000 : m.cap_gpu; return 0; }
static const unsigned int mem_list[] = { 10500, 9500, 5000, 810 };
static int s_mem(ph_clk *d, int v) { (void)d; m.mclk = v; return 0; }
static int r_mem(ph_clk *d) { (void)d; m.mclk = 10500; return 0; }
static ph_clk k_mem = { .name = L"m", .min_mhz = 810, .max_mhz = 10500, .set_max = s_mem, .reset = r_mem, .list = mem_list, .nlist = 4, .vendor = 0x10DE };
static int has_mem;
ph_clk *ph_mem_clk(void) { return has_mem ? &k_mem : NULL; }
int ph_gpu_clk_count(void) { return 1; }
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
static int st_turbo(ph_ctl *c, int32_t v) { (void)c; m.own_turbo = v; return 0; }
static int st_unc(ph_ctl *c, int32_t v) { (void)c; m.own_unc = v; return 0; }
static int eager_n, eager[8];     /* what was set of the user's EPP and Calm CPU, in that order */
static int st_eager(ph_ctl *c, int32_t v) { if (eager_n < 8) eager[eager_n++] = (c->type == CT_TOGGLE ? 1000 : 0) + v; return 0; }
enum { T_CC, T_CF, T_GC, T_GF, T_UC, T_UF, T_FIX, T_TDP, T_CM, T_TURBO, T_UNC, T_EPP, T_CALM, T_TCTL, T_N };
static int applied;
static int st_own(ph_ctl *c, int32_t v) { (void)c; (void)v; applied++; return 0; }
#define SL(k, mx) { .key = k, .type = CT_SLIDER, .max = mx, .set = st_plain }
static ph_ctl tab[T_N] = {
    SL("auto.cpuceil", 5100), SL("auto.cpufloor", 5100), SL("auto.gpuceil", 2800), SL("auto.gpufloor", 2800), SL("auto.uncceil", 4000),
    SL("auto.uncfloor", 4000), { .key = "gpu.igpufix", .type = CT_TOGGLE, .max = 1, .set = st_fix },
    { .key = "cpu.tdp", .min = 4000, .max = 60000, .ask = 30000, .set = st_tdp, .get = gt_tdp, .def = 15000 },
    { .key = "auto.cpumax", .type = CT_SLIDER, .max = 5100, .set = st_own },
    { .key = "cpu.turbo_p", .type = CT_SLIDER, .max = 5100, .set = st_turbo }, { .key = "cpu.uncmax", .type = CT_SLIDER, .max = 4000, .set = st_unc },
    { .key = "power.epp", .type = CT_SLIDER, .max = 100, .set = st_eager }, { .key = "power.calm", .type = CT_TOGGLE, .max = 1, .set = st_eager },
    { .key = "cpu.tctl", .type = CT_SLIDER, .min = 45, .max = 100, .set = st_plain },
};
/* the test may only just have allowed this GPU, and its rows are written after this */
void autotdp_limits_of_gpu(void) { lim_calls += !k_gpu.off && !tab[T_GC].active && !tab[T_GF].active ? 1 : 100; }
ph_ctl *ph_ctl_find(const char *k) { for (int i = 0; i < T_N; i++) if (!strcmp(tab[i].key, k)) return &tab[i]; return NULL; }
ph_ctl *ph_tdp_ctl(void) { return &tab[T_TDP]; }
int ph_ctl_apply(ph_ctl *c, int32_t v) { int r = c->set(c, v); if (!r) { c->val = v; c->active = 1; } return r; }
void ph_ctl_reset(ph_ctl *c) { c->active = 0; c->val = c->def; if (c->release) c->release(c); else c->set(c, c->def); }
void ph_register_ctls(ph_ctl *c, int n) { (void)c; (void)n; }
static ph_ctl *quick[4];          /* undervolt.c: its row, the question after a crash, the value it offers */
static int n_quick;
void ph_register_ctl(ph_ctl *c) { if (n_quick < 4) quick[n_quick++] = c; }

static void chip(void)
{
    memset(&m, 0, sizeof m);
    m.cpu_end = 4630; m.cpu_all = 3900; m.gpu_end = 2230; m.gpu_tdp = 1500; m.unc_end = 3400;
    m.tdp = 15000;
    m.cap_cpu = 5100; m.cap_gpu = 2800; m.cap_unc = 4000;
    for (int i = 0; i < T_N; i++) { tab[i].active = 0; tab[i].val = tab[i].def; }
    k_gpu.off = k_gpu.fixed = has_unc = has_mem = 0;
    k_gpu.vendor = 0x1002; k_gpu.igpu = 1; k_gpu.held = NULL; k_gpu.cur = NULL;
    memset(ini, 0, sizeof ini);
    rec_read();
    slow_mw = 2000; m.mclk = 10500;
    auto_on = auto_starts = sets = 0;
    T = 1000;
}

static int tdp0 = 15000;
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
    CHECK(m.cap_cpu == 5100 && m.cap_gpu == 2800 && m.cap_unc == 4000 && m.tdp == (tab[T_TDP].active ? tab[T_TDP].val : tdp0) && m.mclk == 10500);
    testclk_nav(IN_BACK);
    CHECK(!testclk_open());
    return (T - t) / 1000;
}

#define V(i) (tab[i].active ? tab[i].val : 0)
static int near_(int v, int want, int by) { return v >= want - by && v <= want + by; }

/* a line of the result says this */
static int find(const wchar_t *w) { for (int i = 0; i < nlines; i++) if (wcsstr(lines[i], w)) return 1; return 0; }

/* chips that a limit, a program or the reading stands in the way of */
static void more(void)
{
    printf("  limits, other programs, readings\n");
    /* the fixed clock under a TDP that keeps the chip from half of its top */
    for (int w = 5; w <= 20; w += 5) for (int h = 100; h <= 220; h += 40) for (int read = 0; read < 2; read++) {
        chip(); k_gpu.fixed = k_gpu.off = m.real = 1; m.heavy = h; tdp0 = m.tdp = w * 1000; g_plat.on_ac = 0;
        if (read) k_gpu.cur = g_cur;
        go(); g_plat.on_ac = 1; tdp0 = 15000;
        CHECK(V(T_FIX) == 1 || (w == 5 && find(L"GPU: could not be tested, the TDP is too low")));
        CHECK(!V(T_GC) && !(w == 5 && V(T_CC) && V(T_CC) < 4500));     /* and what the TDP ends is not where the chip ends */
        chip(); k_gpu.fixed = k_gpu.off = m.real = 1; m.heavy = h; tdp0 = m.tdp = w * 1000; m.deaf_gpu = 1; g_plat.on_ac = 0;
        if (read) k_gpu.cur = g_cur;
        go(); g_plat.on_ac = 1; tdp0 = 15000;
        CHECK(!V(T_FIX));
    }
    /* what a low TDP found holds for that TDP */
    chip(); m.real = 1; m.heavy = 160; tab[T_TDP].ask = 20000; testclk_register_ctls(); go();
    int c = V(T_GC);
    CHECK(c && c < 2200 && testclk_ceil_ok(1, c) && !strncmp(cfg_of("tc.result"), "2 20000 ", 8));
    T += 5000; ph_ctl_apply(&tab[T_TDP], 21000); CHECK(testclk_ceil_ok(1, c));
    T += 5000; ph_ctl_apply(&tab[T_TDP], 30000); CHECK(!testclk_ceil_ok(1, c) && testclk_ceil_ok(1, c - 50) && testclk_ceil_ok(1, 0));
    rec_read(); T += 5000; CHECK(!testclk_ceil_ok(1, c));                   /* also after a restart of the program */
    CHECK(testclk_ceil_ok(0, V(T_CC)) == 0);
    T += 5000; ph_ctl_apply(&tab[T_TDP], 15000); CHECK(testclk_ceil_ok(1, c));
    k_gpu.name = L"another"; CHECK(!testclk_ceil_ok(1, c) && testclk_ceil_ok(0, V(T_CC))); k_gpu.name = L"g";
    wchar_t b[64];
    fmt_when(NULL, 0, b, 64); CHECK(wcsstr(b, L"TDP 20 W")); rows[R_GPU].fmt(&rows[R_GPU], 0, b, 64); CHECK(wcsstr(b, L" to "));
    CHECK(!(rows[R_FORGET].flags & CF_HIDDEN) && (rows[R_HINT].flags & CF_HIDDEN));
    rows[R_FORGET].set(&rows[R_FORGET], 1);
    CHECK(!V(T_GC) && !V(T_CC) && !V(T_CF) && !cfg_of("tc.result")[0] && (rows[R_FORGET].flags & CF_HIDDEN) && testclk_ceil_ok(1, c));
    tab[T_TDP].ask = 30000; testclk_register_ctls();
    /* a TDP that cannot be read: no end of the GPU is known to be its own */
    chip(); m.real = 1; m.heavy = 160; tab[T_TDP].flags |= CF_HIDDEN; go(); tab[T_TDP].flags = 0;
    CHECK(!V(T_GC) && V(T_CC) && find(L"cannot be read"));
    /* a graphics card at its own power limit, and one that is not */
    for (int w = 5000; w <= 60000; w += 55000) {
        chip(); k_gpu.igpu = 0; m.card_mw = w; k_gpu.held = g_held; go();
        CHECK(w == 5000 ? !V(T_GC) && find(L"its power limit held it back") : near_(V(T_GC), 2250, 75));
        CHECK(V(T_GF));
    }
    /* its power is not told: no floor for it, whatever the package does */
    chip(); k_gpu.igpu = 0; k_gpu.held = g_held; m.card_mute = 1; go();
    CHECK(V(T_GC) && !V(T_GF) && V(T_CF));
    /* the battery's gauge is no reading to judge by, and neither is one that comes late */
    chip(); m.gauge = 1; m.lag = 5000; go(); CHECK(!V(T_GF) && !V(T_CF) && V(T_CC));
    chip(); m.lag = 3000; go(); CHECK((!V(T_GF) || V(T_GF) <= 1300) && (!V(T_CF) || V(T_CF) <= 2100));
    chip(); m.lag = 500; go(); CHECK(V(T_GF) && V(T_CF));
    /* what every load wakes is not the clock's to pay */
    chip(); go(); int g0 = V(T_GF), c0 = V(T_CF);
    for (int w = 3000; w <= 10000; w += 3500) { chip(); m.awake = w; go(); CHECK(near_(V(T_GF), g0, 100) && near_(V(T_CF), c0, 300)); }
    /* a card that gets slower and slower without a word */
    chip(); k_gpu.igpu = 0; k_gpu.held = g_held; m.fade = 10; go();
    CHECK(!V(T_GC) && find(L"too hot"));
    /* a run that cannot confirm anything takes the old results away */
    chip(); has_unc = 1; go(); CHECK(V(T_GC) && V(T_CC) && V(T_UC));
    m.deaf_cpu = m.deaf_gpu = 1; m.temp = 0; go(); CHECK(!V(T_GC) && !V(T_GF) && !V(T_CC) && !V(T_CF) && V(T_UC));
    chip(); go(); CHECK(V(T_GC) && V(T_CC)); m.temp = 99; go(); CHECK(!V(T_GC) && !V(T_CC));
    /* another program, now and then: the right result or none, and it is said */
    int none = 0;
    for (int i = 0; i < 40; i++) {
        chip(); rng += (uint64_t)i * 7919; has_unc = 1;
        m.busy_pct = 10 + i % 3 * 10; m.busy_every = 23000; m.busy_from = i * 500 % 14000; m.busy_to = m.busy_from + 9000;
        go();
        CHECK(!V(T_CC) || near_(V(T_CC), 4650, 150));
        CHECK(!V(T_GC) || near_(V(T_GC), 2250, 125));
        CHECK(V(T_CF) <= 2100 && V(T_GF) <= 1300);
        CHECK(!V(T_UC) || near_(V(T_UC), 3400, 700));
        if (!V(T_CC) || !V(T_GC)) { none++; CHECK(find(L"another program was busy")); }
    }
    CHECK(none > 10);
    /* one that ends in time costs nothing but time */
    chip(); m.busy_pct = 30; m.busy_from = 0; m.busy_to = 16000; go(); CHECK(near_(V(T_CC), 4650, 100) && near_(V(T_GC), 2250, 75));
    /* the user's turbo and uncore limits are not the chip's */
    chip(); has_unc = 1; ph_ctl_apply(&tab[T_TURBO], 3000); ph_ctl_apply(&tab[T_UNC], 2000); go();
    CHECK(near_(V(T_CC), 4650, 100) && V(T_UC) > 2700 && m.own_turbo == 3000 && m.own_unc == 2000 && V(T_TURBO) == 3000);
    /* the memory of a graphics card */
    chip(); has_mem = 1; go(); CHECK(find(L"GPU memory: 9500 MHz"));
}

/* ---------- undervolts ---------- */

static int uv_puts, uv_lost;
static int uv_hw(ph_uv *u, int v) { (void)u; m.uv = v; uv_puts++; return 0; }
static int uv_dead(ph_uv *u) { (void)u; return uv_lost; }
static ph_uv k_uv = { .key = "cpu.uv", .label = L"CPU undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv_hw, .gone = uv_dead };

/* the iGPU's, where a case has two rows */
static int uv2_v, uv2_puts, two;
static int uv2_hw(ph_uv *u, int v) { (void)u; uv2_v = v; uv2_puts++; return 0; }
static ph_uv k_uv2 = { .key = "gpu.uv", .label = L"iGPU undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv2_hw,
                       .load = UL_GPU, .vendor = 0x1002, .igpu = 1 };

/* a start of the program; windows: after a restart of Windows */
static void begins(int windows)
{
    if (windows) for (int i = 0; i < 8; i++) if (jr[i].boot) jr[i].n = 0;
    if (windows) m.uv = 0;
    int32_t v = k_uv.row.val, v2 = k_uv2.row.val; uint8_t on = k_uv.row.active, on2 = k_uv2.row.active;
    n_quick = 0;
    uv_start();
    uv_register(&k_uv);
    if (two) { uv_register(&k_uv2); uv2_v = 0; }
    m.uv = 0;
    uv_register_ctls();
    testclk_register_ctls();
    k_uv.row.val = v; k_uv.row.active = on;
    if (on) k_uv.row.set(&k_uv.row, v);
    if (!two) return;
    k_uv2.row.val = v2; k_uv2.row.active = on2;
    if (on2) k_uv2.row.set(&k_uv2.row, v2);
}

static int search(int act)
{
    CHECK(rows[act].set(&rows[act], 1) == 0 && testclk_running());
    if (setjmp(bsod)) {
        /* what a restart does to this window */
        kind = -1; c_cpu = c_gpu = c_unc = c_mem = NULL; n_mine = 0;
        m.cap_cpu = 5100; m.tdp = 15000;
        CloseHandle(worker_h); worker_h = NULL;
        InterlockedExchange(&state, TC_DONE);
        testclk_nav(IN_BACK);
        return 0;
    }
    todo(NULL);
    MSG x;
    while (PeekMessageW(&x, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&x);
    CHECK(!testclk_running() && testclk_open() && kind == -1 && m.cap_cpu == 5100);
    CHECK(jr_at(JR_ANY, L"UndervoltTest") < 0);
    return 1;
}

static void uv_chip(void)
{
    chip(); m.uv_top = -100; m.uv_mid = -72; m.uv_one = -88; m.down = 0;
    memset(jr, 0, sizeof jr);
    memset(&k_uv.row, 0, sizeof k_uv.row);
    memset(&k_uv2.row, 0, sizeof k_uv2.row);
    g_plat.ncores = 8;
    begins(0);
}

/* what the menu does with a change (ui.c, apply_val): the question is answered with yes, and a trial begins */
static int menu(ph_uv *u, int v)
{
    ph_ctl *c = &u->row;
    int32_t x = v, was = c->val;
    int a = uv_ask(c, &x), had = c->active;
    if (a == UVA_ASK) uv_ask_yes(c);
    if (ph_ctl_apply(c, x)) return -1;
    if (a) { on_trial.c = c; on_trial.was = was; on_trial.had = had; }
    return a;
}

/* a yes is for one value on one row, and a row that is off after a failure cannot go deeper */
static void after_a_failure(void)
{
    ph_ctl *allow, *offer;
    wchar_t b[96];
    printf("  undervolts, after one failed\n");
    /* a card that is not there when the others are allowed again: it still waits when it comes back */
    uv_chip(); ph_ctl_apply(&k_uv.row, -30);
    static const struct { char key[24]; int32_t v; } e[2] = { { "cpu.uv", -30 }, { "gpu.uv", -60 } };
    jr_put(JR_ANY, L"Undervolt", e, sizeof e);
    begins(1); CHECK(uv_waiting() && !m.uv); quick[1]->set(quick[1], 1); CHECK(m.uv == -30 && !uv_waiting());
    two = 1; k_uv2.row.val = -60; k_uv2.row.active = 1;
    begins(0); allow = quick[2]; CHECK(m.uv == -30 && !uv2_v && !(allow->flags & CF_HIDDEN));
    allow->set(allow, 1); CHECK(uv2_v == -60 && (allow->flags & CF_HIDDEN));
    /* both were in use when Windows went down, and there is an offer from a search for the CPU */
    uv_chip(); allow = quick[2]; offer = quick[3];
    ph_ctl_apply(&k_uv.row, -90); ph_ctl_apply(&k_uv2.row, -100);
    cfg_set_int("global", "cpu.uv", -90); cfg_set_int("global", "gpu.uv", -100);
    cfg_set_str("global", "uv.found", "cpu.uv -45 -70 -80 3500");
    begins(1); CHECK(uv_waiting() && !m.uv && !uv2_v && !(offer->flags & CF_HIDDEN));
    uv_puts = uv2_puts = 0;
    offer->set(offer, 1);
    CHECK(m.uv == -45 && uv_puts == 1 && !uv2_v && !uv2_puts && !(allow->flags & CF_HIDDEN));
    CHECK(cfg_get_int("global", "cpu.uv", 0) == -45);           /* at once, with the mark gone */
    k_uv2.row.sub(&k_uv2.row, b, 96); CHECK(wcsstr(b, L"went down at") && wcsstr(b, L"100 mV"));
    allow->sub(allow, b, 96); CHECK(wcsstr(b, L"others are off"));
    begins(0); CHECK(m.uv == -45 && !uv2_v && uv_waiting() && !(allow->flags & CF_HIDDEN));
    begins(1); CHECK(!m.uv && !uv2_v);                          /* and down again: the new one waits too */
    allow->set(allow, 1); CHECK(m.uv == -45 && uv2_v == -100 && !uv_waiting() && (allow->flags & CF_HIDDEN));
    /* the only one that waited: nothing is left to ask */
    uv_chip(); ph_ctl_apply(&k_uv.row, -90); cfg_set_str("global", "uv.found", "cpu.uv -45 -70 -80 3500"); begins(1);
    offer->set(offer, 1); CHECK(m.uv == -45 && !uv_waiting() && (allow->flags & CF_HIDDEN));
    /* an offer that is as deep as what Windows went down with since is none */
    uv_chip(); ph_ctl_apply(&k_uv.row, -30); cfg_set_str("global", "uv.found", "cpu.uv -45 -70 -80 3500"); begins(1);
    CHECK(uv_waiting() && (offer->flags & CF_HIDDEN));
    /* waiting: only back, nothing deeper is "kept" that never ran, on neither row */
    uv_chip(); ph_ctl_apply(&k_uv.row, -30); uv_ask_yes(&k_uv.row); begins(1); toast[0] = 0;
    for (int i = 0; i < 3; i++) { CHECK(menu(&k_uv, k_uv.row.val - 25) < 0 && !on_trial.c); }
    CHECK(k_uv.row.val == -30 && !m.uv && wcsstr(toast, L"Use undervolts again"));
    CHECK(menu(&k_uv2, -25) < 0 && !k_uv2.row.active && menu(&k_uv, -30 + 5) == UVA_NO && k_uv.row.val == -25 && !m.uv);
    CHECK(menu(&k_uv, -30) < 0 && k_uv.row.val == -25);
    allow->set(allow, 1); CHECK(m.uv == -25 && menu(&k_uv, -50) == UVA_TRY && m.uv == -50); on_trial.c = NULL;
    /* after a failed test: as deep or deeper is refused, less is not */
    uv_chip(); ph_ctl_apply(&k_uv.row, -80); uv_ask_yes(&k_uv.row);
    CHECK(search(R_UTEST) && why == END_FAILED && k_uv.bad == -80); testclk_nav(IN_BACK);
    CHECK(menu(&k_uv, -85) < 0 && !m.uv && k_uv.row.val == -80 && k_uv.bad == -80 && wcsstr(toast, L"80 mV failed"));
    CHECK(menu(&k_uv, -50) == UVA_NO && m.uv == -50 && !k_uv.bad && !on_trial.c);
    /* the search proves the user's own value too deep: it is not set again, and the page says so */
    uv_chip(); ph_ctl_apply(&k_uv.row, -90); CHECK(search(R_FIND) && u_good == -70 && m.uv == 0 && k_uv.bad == -80 && find(L"Your own value is deeper"));
    testclk_nav(IN_BACK); CHECK(m.uv == 0 && !(allow->flags & CF_HIDDEN)); begins(0); CHECK(m.uv == 0);
    CHECK(menu(&k_uv, -85) < 0 && k_uv.row.val == -90);         /* still as deep as what failed */
    offer->set(offer, 1); CHECK(m.uv == -45 && !k_uv.bad && (allow->flags & CF_HIDDEN));
    uv_chip(); ph_ctl_apply(&k_uv.row, -75); CHECK(search(R_FIND) && m.uv == 0 && k_uv.bad == -80); testclk_nav(IN_BACK);
    uv_chip(); ph_ctl_apply(&k_uv.row, -70); CHECK(search(R_FIND) && m.uv == -70 && !k_uv.bad && !find(L"Your own")); testclk_nav(IN_BACK);
    /* the same where Windows went down: between the last that held and what failed is no proof either.
       The other row was off meanwhile, so it is not to blame */
    for (int v = -75; v <= -70; v += 5) {
        uv_chip(); m.down = 1; ph_ctl_apply(&k_uv.row, v); cfg_set_int("global", "cpu.uv", v); ph_ctl_apply(&k_uv2.row, -50);
        CHECK(!search(R_FIND)); begins(1);
        CHECK(m.uv == (v == -75 ? 0 : -70) && k_uv.bad == (v == -75 ? -80 : 0) && uv2_v == -50 && !uv_waiting() && !(offer->flags & CF_HIDDEN));
    }
    /* the graphics driver is reset while a deeper one is on trial: the end of the trial sets nothing */
    for (int seen = 0; seen < 2; seen++) {
        uv_chip(); ph_ctl_apply(&k_uv.row, -50); uv_ask_yes(&k_uv.row); CHECK(menu(&k_uv, -75) == UVA_TRY && m.uv == -75 && on_trial.c);
        uv_lost = 1;
        if (seen) { uv_check(); CHECK(!on_trial.c); } else ui_mode_revert();        /* noticed at once, or only then */
        uv_lost = 0;
        CHECK(m.uv == 0 && k_uv.bad == -75 && k_uv.row.val == -50 && !(allow->flags & CF_HIDDEN));
        k_uv.row.set(&k_uv.row, -50); CHECK(m.uv == 0);
        allow->set(allow, 1); CHECK(m.uv == -50 && !k_uv.bad);
    }
    /* asleep: the message about the screens comes before the one about waking up */
    uv_chip(); ph_ctl_apply(&k_uv.row, -60); uv_slept(); uv_lost = 1; uv_check(); CHECK(!k_uv.bad && m.uv == -60); uv_lost = 0;
    /* an iGPU whose clock cannot be set ran at one clock, and that is what the page says */
    uv_chip(); k_gpu.off = k_gpu.fixed = 1; rows[R_PART].val = 1;
    CHECK(search(R_FIND) && why == END_FOUND && find(L"at one clock only") && find(L"turn on iGPU clock control") && !find(L"every clock at")); testclk_nav(IN_BACK);
    k_gpu.off = 0;
    CHECK(search(R_FIND) && why == END_FOUND && find(L"passed at every clock") && !find(L"one clock only")); testclk_nav(IN_BACK);
    rows[R_PART].val = 0;
}

/* what the faulty test of 1.7.0 left in the settings */
static void from_170(void)
{
    static const struct { const char *was; int cc, cf, gc, gf, cc2, cf2, gc2, gf2, says; } t[] = {
        { "2000 0 0 6400",       2000, 1400, 0,    0,   0,    0,    0,    0,   1 },
        { "4600 2200 3400 6400", 4600, 1400, 1800, 700, 0,    0,    1800, 700, 1 },     /* the GPU's was set by hand since */
        { "5100 2800 0 6400",    0,    1400, 0,    0,   0,    0,    0,    0,   1 },     /* no end found, a floor only */
        { "4600 2200 0 6400",    4000, 1400, 1800, 700, 4000, 1400, 1800, 700, 0 },
        { "2 15000 20261222 1400 2000 0 0 0 0 6400 0 g", 2000, 1400, 0, 0, 2000, 1400, 0, 0, 0 },
    };
    wchar_t b[96];
    printf("  results of 1.7.0\n");
    for (int i = 0; i < PH_ARRAY(t); i++) {
        const int v[4] = { t[i].cc, t[i].cf, t[i].gc, t[i].gf }, to[4] = { t[i].cc2, t[i].cf2, t[i].gc2, t[i].gf2 };
        chip(); cfg_set_str("global", "tc.result", t[i].was); testclk_register_ctls();
        for (int k = 0; k < 4; k++) if (v[k]) { ph_ctl_apply(&tab[T_CC + k], v[k]); cfg_set_int("global", tab[T_CC + k].key, v[k]); }
        CHECK(testclk_cfg_loaded() == t[i].says);
        for (int k = 0; k < 4; k++) CHECK(V(T_CC + k) == to[k] && cfg_get_int("global", tab[T_CC + k].key, 0) == to[k]);
        for (int go = 0; go < 2; go++) {            /* the page goes on saying so, the start does not */
            rows[R_HINT].fmt(&rows[R_HINT], 0, b, 96);
            CHECK(!wcsstr(b, L"Test again") == !t[i].says);
            testclk_register_ctls(); CHECK(!testclk_cfg_loaded());
        }
    }
    chip(); cfg_set_str("global", "tc.result", "1"); testclk_register_ctls(); testclk_cfg_loaded();
    go(); CHECK(V(T_CC) && cfg_of("tc.result")[0] == '2' && !testclk_cfg_loaded() && !old_test);
}

static void undervolts(void)
{
    ph_ctl *allow, *offer;
    printf("  undervolts\n");
    /* it goes down until the clock that takes the least fails, and keeps away from that */
    uv_chip(); allow = quick[1]; offer = quick[2];
    double t = T;
    CHECK(search(R_FIND) && why == END_FOUND && u_good == -70 && u_bad == -80 && u_mhz == 3500);
    printf("  -70 mV held, -80 failed at %d MHz, uses %d, in %.0f s\n", u_mhz, u_found, (T - t) / 1000);
    CHECK(u_found == -45 && m.uv == 0 && !k_uv.row.active && !(offer->flags & CF_HIDDEN));       /* nothing before the yes */
    testclk_nav(IN_LEFT); testclk_nav(IN_OK);
    CHECK(!testclk_open() && m.uv == -45 && k_uv.row.active && k_uv.row.val == -45 && (offer->flags & CF_HIDDEN));
    /* a user who says no keeps what was there, and the offer waits */
    CHECK(search(R_FIND)); testclk_nav(IN_OK);
    CHECK(m.uv == -45 && !(offer->flags & CF_HIDDEN)); uv_forget(); CHECK(offer->flags & CF_HIDDEN);
    /* the check of what is in use */
    CHECK(search(R_UTEST) && why == END_HELD && find(L"passed") && m.uv == -45); testclk_nav(IN_BACK);
    ph_ctl_apply(&k_uv.row, -80);
    CHECK(search(R_UTEST) && why == END_FAILED && find(L"3500 MHz") && m.uv == 0 && k_uv.bad == -80 && !(allow->flags & CF_HIDDEN)); testclk_nav(IN_BACK);
    k_uv.row.set(&k_uv.row, -80); CHECK(m.uv == 0);                         /* a profile or the charger does not bring it back */
    begins(0); CHECK(m.uv == 0 && k_uv.bad == -80);                         /* nor a new start */
    ph_ctl_apply(&k_uv.row, -50); CHECK(m.uv == -50 && !k_uv.bad && (allow->flags & CF_HIDDEN));
    /* a core that fails only when it runs alone */
    uv_chip(); m.uv_mid = -150; m.uv_top = -150; m.uv_one = -55;
    CHECK(search(R_FIND) && u_good == -50 && u_core == 1); testclk_nav(IN_BACK);
    /* nothing to gain, and a PC that is wrong without one */
    uv_chip(); m.uv_mid = -15; CHECK(search(R_FIND) && why == END_NOROOM && m.uv == 0); testclk_nav(IN_BACK);
    uv_chip(); m.uv_top = m.uv_mid = 5; CHECK(search(R_FIND) && why == END_UNSOUND && m.uv == 0); testclk_nav(IN_BACK);
    /* Stop */
    uv_chip(); ph_ctl_apply(&k_uv.row, -30); m.stop_at = 60000; CHECK(search(R_FIND) && why == END_USER && m.uv == -30 && find(L"Nothing was changed")); testclk_nav(IN_BACK);
    /* Windows goes down: the next start blames that value, offers one with room, and sets nothing */
    uv_chip(); m.down = 1; CHECK(!search(R_FIND));
    begins(1);
    CHECK(!uv_waiting() && m.uv == 0 && !(offer->flags & CF_HIDDEN) && (allow->flags & CF_HIDDEN));
    wchar_t b[80];
    offer->sub(offer, b, 80); CHECK(wcsstr(b, L"70 mV held") && wcsstr(b, L"80 mV failed at 3500 MHz"));
    begins(0); CHECK(!(offer->flags & CF_HIDDEN));
    offer->set(offer, 1); CHECK(m.uv == -45 && k_uv.row.val == -45 && (offer->flags & CF_HIDDEN));
    /* ... and the user's own value that is as deep as what failed waits as well */
    uv_chip(); m.down = 1; ph_ctl_apply(&k_uv.row, -90); cfg_set_int("global", "cpu.uv", -90); CHECK(!search(R_FIND));
    begins(1); CHECK(!uv_waiting() && k_uv.bad == -80 && m.uv == 0 && !(offer->flags & CF_HIDDEN) && !(allow->flags & CF_HIDDEN));
    /* the program alone was ended */
    uv_chip(); m.down = 1; CHECK(!search(R_FIND)); begins(0); CHECK(!uv_waiting() && m.uv == 0 && !(offer->flags & CF_HIDDEN));
    /* what failed is named, not what the row was changed to since */
    uv_chip(); ph_ctl_apply(&k_uv.row, -150); begins(1);
    CHECK(uv_waiting() && m.uv == 0); k_uv.row.sub(&k_uv.row, b, 80); CHECK(wcsstr(b, L"150 mV"));
    ph_ctl_apply(&k_uv.row, -50); k_uv.row.sub(&k_uv.row, b, 80); CHECK(wcsstr(b, L"150 mV") && m.uv == 0);
    allow->set(allow, 1); CHECK(m.uv == -50 && !uv_waiting());
    /* the graphics driver was reset: noticed before the value is set again, and by itself */
    uv_chip(); ph_ctl_apply(&k_uv.row, -60); uv_lost = 1; k_uv.row.set(&k_uv.row, -60);
    CHECK(m.uv == 0 && k_uv.bad == -60 && !(allow->flags & CF_HIDDEN)); k_uv.row.sub(&k_uv.row, b, 80); CHECK(wcsstr(b, L"driver was reset at"));
    uv_lost = 0; k_uv.row.set(&k_uv.row, -60); CHECK(m.uv == 0); allow->set(allow, 1); CHECK(m.uv == -60);
    /* sleep drops it too, and that is no fault */
    uv_slept(); uv_lost = 1; k_uv.row.set(&k_uv.row, -60); uv_lost = 0; CHECK(m.uv == -60 && !k_uv.bad);
    /* the menu: one stage at a time, a question for the first one and for more than that, and all of it on trial */
    uv_chip();
    int32_t v = -200;
    CHECK(uv_ask(&k_uv.row, &v) == UVA_ASK && v == -25); v = -5; CHECK(uv_ask(&k_uv.row, &v) == UVA_ASK && v == -5);
    uv_ask_yes(&k_uv.row); v = -10; CHECK(uv_ask(&k_uv.row, &v) == UVA_TRY && v == -10);
    ph_ctl_apply(&k_uv.row, -25); v = -200; CHECK(uv_ask(&k_uv.row, &v) == UVA_ASK && v == -50);
    v = -30; CHECK(uv_ask(&k_uv.row, &v) == UVA_TRY && v == -30); v = -10; CHECK(uv_ask(&k_uv.row, &v) == UVA_NO && v == -10);
    ph_ctl_reset(&k_uv.row); uv_forget(); v = -5; CHECK(uv_ask(&k_uv.row, &v) == UVA_ASK);
    CHECK(!(k_uv.row.flags & CF_PROFILE));                                  /* the same in every game */
}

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
        if (s < 2) printf("  CPU %d-%d, GPU %d-%d, uncore %d-%d in %.0f s; %s\n", V(T_CF), V(T_CC), V(T_GF), V(T_GC), V(T_UF), V(T_UC), t, cfg_of("tc.result"));
        CHECK(near_(V(T_CC), 4650, 100) && V(T_CC) >= 4600);        /* where one core ends, not all of them */
        CHECK(V(T_CF) >= 1000 && V(T_CF) <= 2100);
        CHECK(near_(V(T_GC), 2250, 75) && V(T_GC) >= 2200);         /* with the TDP out of the way, not the 1500 at 15 W */
        CHECK(V(T_GF) >= 560 && V(T_GF) <= 1300);
        CHECK(near_(V(T_UC), 3400, 700) && V(T_UF) > 0 && V(T_UF) < V(T_UC));
        CHECK(auto_starts == (s & 1) && t < 170);
    }
    /* the user's own TDP comes back */
    chip(); ph_ctl_apply(&tab[T_TDP], 8000); go();
    CHECK(m.tdp == 8000 && tab[T_TDP].active);
    chip(); ph_ctl_apply(&tab[T_TDP], 45000); go();
    CHECK(m.tdp == 45000);
    /* on battery the TDP is left alone */
    chip(); g_plat.on_ac = 0; go(); g_plat.on_ac = 1;
    CHECK(!V(T_GC) && V(T_CC) && m.tdp == 15000);           /* the 1500 MHz of 15 W are not where the GPU ends */
    CHECK(find(L"TDP is too low"));
    /* a limit of the user's own is taken off, and set again */
    chip(); ph_ctl_apply(&tab[T_CM], 3000); applied = 0; go();
    CHECK(applied == 2 && V(T_CM) == 3000);
    /* so are the settings that keep Windows from going up, and Calm CPU comes back after the ones it leaves alone */
    chip(); ph_ctl_apply(&tab[T_CALM], 1); ph_ctl_apply(&tab[T_EPP], 80); eager_n = 0; go();
    CHECK(eager_n == 4 && eager[0] == 0 && eager[1] == 1000 && eager[2] == 80 && eager[3] == 1001 && V(T_EPP) == 80 && V(T_CALM) == 1);
    /* a temperature limit of the user's own stays, and at that limit it is as hot as it gets */
    chip(); ph_ctl_apply(&tab[T_TCTL], 75); m.temp = 74; go(); CHECK(!V(T_CC) && !V(T_GC) && find(L"too hot") && V(T_TCTL) == 75);
    chip(); m.temp = 74; go(); CHECK(V(T_CC) && V(T_GC));
    /* the rows are those of the GPU that was tested before anything is written */
    chip(); k_gpu.fixed = k_gpu.off = 1; lim_calls = 0; go(); CHECK(lim_calls == 1 && V(T_GC));
    /* a clock that nothing listens to is no rail */
    chip(); m.deaf_cpu = m.deaf_gpu = 1; go();
    CHECK(!V(T_CC) && !V(T_CF) && !V(T_GC) && !V(T_GF) && !cfg_of("tc.result")[0]);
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
    CHECK(V(T_FIX) == 1 && !k_gpu.off && near_(V(T_GC), 2250, 75) && fixed_used);
    chip(); k_gpu.fixed = k_gpu.off = 1; m.deaf_gpu = 1; go();
    CHECK(V(T_FIX) == 0 && k_gpu.off && !V(T_GC));
    /* it was allowed before, and one more test sees that it no longer is followed: no rail */
    chip(); k_gpu.fixed = 1; m.deaf_gpu = 1; go();
    CHECK(!V(T_GC) && !V(T_FIX));
    /* Stop, at any moment: nothing is changed */
    for (int t = 1500; t < 95000; t += 2900) {
        chip(); has_unc = 1; m.stop_at = t; k_gpu.fixed = k_gpu.off = t & 1; auto_on = 1; go();
        for (int i = 0; i < T_TDP; i++) if (V(i)) { CHECK(!"changed after Stop"); break; }
        CHECK(auto_on && auto_starts == 1);
        CHECK(!fixed_used == !find(L"The iGPU stays at a fixed clock"));
    }
    /* too hot throughout: slower, and no ends that are the cooler's */
    chip(); m.temp = 99; double t = go();
    printf("  too hot all the time: %.0f s\n", t);
    CHECK(!V(T_CC) && !V(T_GC) && t < 240);
    more();
    undervolts();
    after_a_failure();
    from_170();
    printf("Test clocks: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
