/* The real rows that change hardware and Windows, on a registry, power plan and AMD SMU in
   memory: does each go back to what was there before, and only that. Built with the native
   compiler from the unchanged src files (Makefile, HWTEST).

   make test */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "phawx.h"
#include "cpu/smu.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------- what the rows need from the rest of Phawx ON ---------- */

ph_platform g_plat = { .vendor = VENDOR_AMD, .nlogical = 8, .ncores = 8, .ncores0 = 4, .ncores1 = 4, .hybrid = 1, .epp = 1, .on_ac = 1 };
HWND g_main;
extern ph_backend bk_amd, bk_inteltune, bk_winpower, bk_tweaks;
static ph_backend none = { .id = "none" };
ph_backend bk_drv, bk_intel, bk_nvidia, bk_amdgpu, bk_intelgpu, bk_display, bk_devices, bk_hwinfo, bk_plugins, bk_wake;
static uint64_t now_ms = 100000;
static wchar_t toast[128];
uint64_t ph_ms(void) { return now_ms; }
double ph_qpc_ms(void) { return (double)now_ms; }
int platform_on_ac(void) { return g_plat.on_ac; }
static int auto_epp;                /* AutoTDP holds the EPP rows */
int autotdp_owns(const ph_ctl *c) { return auto_epp && c->key && strstr(c->key, "epp") != NULL; }
/* config.c's part: which set of values is in force */
int cfg_dc_in(void) { return !g_plat.on_ac; }
int cfg_dc_get(const ph_ctl *c, int set, int32_t *v)
{
    if (c->dc && set != cfg_dc_in()) {
        *v = set ? c->dc_val : c->ac_val;
        return set ? 1 : c->ac_active;
    }
    *v = c->val;
    return c->active;
}
void ui_toast(const wchar_t *m) { lstrcpynW(toast, m, 128); }
int ui_mode_trial(void) { return 0; }
void ui_mode_revert(void) { }
int cfg_one_set(ph_ctl *c, int side, int *most) { (void)c; (void)side; (void)most; return 0; }
void cfg_del_like(const char *sec, const char *head) { (void)sec; (void)head; }
void ph_log(const char *fmt, ...) {}
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
static int hyperv;                 /* 1 Windows runs on Microsoft's hypervisor, 2 as a guest on it, 3 on somebody else's */
void cpuidex(uint32_t l, uint32_t s, uint32_t r[4])
{
    static const uint32_t name[4] = { 0x40000006, 0x7263694D, 0x666F736F, 0x76482074 };
    memset(r, 0, 16);
    if (l == 1) r[2] = hyperv ? 0x80000000u : 0;
    if (l == 0x40000000) { memcpy(r, name, 16); if (hyperv == 3) r[1]++; }
    if (l == 0x40000003) r[1] = hyperv == 1 ? 1 : 2;
}
static int said(const wchar_t *w)  /* a line on a page says this */
{
    wchar_t b[96];
    for (int i = 0; i < ph_ctl_count(); i++) { ph_ctl *c = ph_ctl_at(i); if (c->type == CT_STATUS && c->fmt && !(c->flags & CF_HIDDEN)) { c->fmt(c, 0, b, 96); if (wcsstr(b, w)) return 1; } }
    return 0;
}
/* the settings file */
static int saves;
static struct { char k[48]; char v[96]; } ini[64];
static int ini_at(const char *k, int add)
{
    for (int i = 0; i < 64; i++) if (ini[i].k[0] && !strcmp(ini[i].k, k)) return i;
    for (int i = 0; add && i < 64; i++) if (!ini[i].k[0]) { snprintf(ini[i].k, 48, "%s", k); return i; }
    return -1;
}
int cfg_set_str(const char *s, const char *k, const char *v)
{
    int i = ini_at(k, v != NULL);
    if (i < 0) return 0;
    if (v) snprintf(ini[i].v, 96, "%s", v);
    else ini[i].k[0] = 0;
    return 0;
}
int cfg_get_str(const char *s, const char *k, char *o, int n) { int i = ini_at(k, 0); snprintf(o, (size_t)n, "%s", i < 0 ? "" : ini[i].v); return i >= 0; }
int cfg_get_int(const char *s, const char *k, int def) { int i = ini_at(k, 0); return i < 0 ? def : atoi(ini[i].v); }
void cfg_set_int(const char *s, const char *k, int v) { char b[16]; snprintf(b, 16, "%d", v); cfg_set_str(s, k, b); }
int testclk_running(void) { return 0; }
int testclk_cycling(void) { return 0; }
void uv_log_watch(int on) { (void)on; }
void ui_refresh(void) {}
static int gpu_low, gpu_free, loads;         /* the iGPU follows the driver again, whatever the SMU was told */
int ld_begin(int kind, int vendor, int igpu) { loads++; return 0; }
void ld_end(void) {}
int ld_ram_speed(void) { return 2933; }
void cfg_mark_dirty(void) {}
void cfg_save(void) { saves++; }
static int gm_asked;
void ph_game_mode_epp(volatile LONG v[2]) { gm_asked++; v[0] = 0; v[1] = 0; }
static int auto_on;
int autotdp_running(void) { return auto_on; }
static int clks_changed;
void autotdp_clks_changed(void) { clks_changed++; }
int32_t ph_ask_above(int32_t start, int32_t rated) { return start; }
int ph_snprintf(char *b, int n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(b, (size_t)n, f, a); va_end(a); return r; }
void ph_set_core_reader(int (*fn)(int *, int *, int)) {}
static int (*pkg_power)(int *);
void ph_set_power_reader(int k, int (*fn)(int *)) { if (k == PWR_PKG) pkg_power = fn; }
int ph_core_aperf(int *m, int max) { return -1; }
void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n) {}
void fmt_mhz(const ph_ctl *c, int32_t v, wchar_t *b, int n) {}
void fmt_pct(const ph_ctl *c, int32_t v, wchar_t *b, int n) {}
void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n) {}
int ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...)
{
    wchar_t f[256];
    int k = 0;
    for (const wchar_t *p = fmt; *p && k < 250; p++) {
        f[k++] = *p;
        if (p[0] == L'%' && p[1] == L's') f[k++] = L'l';
    }
    f[k] = 0;
    va_list ap;
    va_start(ap, fmt);
    int r = vswprintf(b, (size_t)n, f, ap);
    va_end(ap);
    return r;
}

/* ---------- a registry ---------- */

typedef struct { wchar_t key[200], name[260]; DWORD type, n; BYTE d[16384]; int vol, used; } rval;
#define NRV 128
#define NRK 96
static rval rv[NRV];
static wchar_t rkey[NRK][200];       /* open handles and existing keys: root digit + path */
static int rk_vol[NRK], rk_used[NRK], reg_writes;

static int key_find(HKEY root, const wchar_t *path, int add, int vol)
{
    wchar_t k[200];
    k[0] = (wchar_t)(L'0' + (intptr_t)root);
    lstrcpynW(k + 1, path, 199);
    for (int i = 0; i < NRK; i++) if (rk_used[i] && !wcscasecmp(rkey[i], k)) return i;
    for (int i = 0; add && i < NRK; i++) if (!rk_used[i]) { rk_used[i] = 1; rk_vol[i] = vol; lstrcpyW(rkey[i], k); return i; }
    return -1;
}
static rval *val_find(int k, const wchar_t *name, int add)
{
    for (int i = 0; k >= 0 && i < NRV; i++)
        if (rv[i].used && !wcscasecmp(rv[i].key, rkey[k]) && !wcscasecmp(rv[i].name, name)) return &rv[i];
    for (int i = 0; k >= 0 && add && i < NRV; i++)
        if (!rv[i].used) { rv[i].used = 1; rv[i].vol = rk_vol[k]; lstrcpyW(rv[i].key, rkey[k]); lstrcpynW(rv[i].name, name, 260); return &rv[i]; }
    return NULL;
}
LONG RegGetValueW(HKEY root, const wchar_t *path, const wchar_t *name, DWORD fl, DWORD *type, void *d, DWORD *sz)
{
    rval *v = val_find(key_find(root, path, 0, 0), name, 0);
    if (!v || (v->type == REG_BINARY ? !(fl & RRF_RT_REG_BINARY) : !(fl & RRF_RT_REG_DWORD))) return 2;
    if (v->n > *sz) return 234;
    memcpy(d, v->d, v->n);
    *sz = v->n;
    return 0;
}
LONG RegCreateKeyExW(HKEY root, const wchar_t *path, DWORD r, wchar_t *cls, DWORD opt, DWORD sam, void *sa, HKEY *k, DWORD *disp)
{
    int i = key_find(root, path, 1, opt == REG_OPTION_VOLATILE);
    *k = (HKEY)(intptr_t)(100 + i);
    return i < 0;
}
LONG RegOpenKeyExW(HKEY root, const wchar_t *path, DWORD opt, DWORD sam, HKEY *k)
{
    int i = key_find(root, path, 0, 0);
    *k = (HKEY)(intptr_t)(100 + i);
    return i < 0 ? 2 : 0;
}
#define KI(k) ((int)(intptr_t)(k) - 100)
LONG RegSetValueExW(HKEY k, const wchar_t *name, DWORD r, DWORD type, const BYTE *d, DWORD n)
{
    rval *v = val_find(KI(k), name, 1);
    if (!v || n > sizeof v->d) return 1;
    v->type = type;
    v->n = n;
    memcpy(v->d, d, n);
    reg_writes++;
    return 0;
}
LONG RegDeleteValueW(HKEY k, const wchar_t *name)
{
    rval *v = val_find(KI(k), name, 0);
    if (!v) return 2;
    v->used = 0;
    return 0;
}
static int vals_in(int k) { int n = 0; for (int i = 0; k >= 0 && i < NRV; i++) n += rv[i].used && !wcscasecmp(rv[i].key, rkey[k]); return n; }
LONG RegQueryInfoKeyW(HKEY k, wchar_t *c, DWORD *cn, DWORD *r, DWORD *subs, DWORD *a, DWORD *b, DWORD *vals, DWORD *x, DWORD *y, DWORD *z, FILETIME *t)
{
    *subs = 0;
    *vals = (DWORD)vals_in(KI(k));
    return 0;
}
LONG RegDeleteKeyW(HKEY root, const wchar_t *path)
{
    int k = key_find(root, path, 0, 0);
    if (k < 0) return 2;
    for (int i = 0; i < NRV; i++) if (rv[i].used && !wcscasecmp(rv[i].key, rkey[k])) rv[i].used = 0;
    rk_used[k] = 0;
    return 0;
}
LONG RegFlushKey(HKEY k) { return 0; }
LONG RegCloseKey(HKEY k) { return 0; }

int reg_get_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD *v)
{
    DWORD sz = sizeof *v;
    return RegGetValueW(root, path, name, RRF_RT_REG_DWORD, NULL, v, &sz) ? -1 : 0;
}
static int reg_put(HKEY root, const wchar_t *path, const wchar_t *name, DWORD type, const void *d, DWORD n)
{
    HKEY k;
    return RegCreateKeyExW(root, path, 0, NULL, 0, 0, NULL, &k, NULL) || RegSetValueExW(k, name, 0, type, d, n) ? -1 : 0;
}
int reg_set_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD v) { return reg_put(root, path, name, REG_DWORD, &v, 4); }
int reg_set_bin(HKEY root, const wchar_t *path, const wchar_t *name, const void *d, DWORD n) { return reg_put(root, path, name, REG_BINARY, d, n); }
int reg_del_value(HKEY root, const wchar_t *path, const wchar_t *name)
{
    HKEY k;
    return RegOpenKeyExW(root, path, 0, 0, &k) || RegDeleteValueW(k, name) ? -1 : 0;
}
int reg_get_str(HKEY root, const wchar_t *path, const wchar_t *name, wchar_t *out, DWORD cch) { lstrcpynW(out, L"22631", (int)cch); return 0; }
static long dw(HKEY root, const wchar_t *path, const wchar_t *name) { DWORD v; return reg_get_dword(root, path, name, &v) ? -1 : (long)v; }

/* the journal's keys that are left */
static int journal(void)
{
    return (key_find(HKEY_LOCAL_MACHINE, L"Software\\PhawxON", 0, 0) >= 0) + (key_find(HKEY_LOCAL_MACHINE, L"Software\\PhawxON.Boot", 0, 0) >= 0);
}

/* ---------- a power plan and the power mode ---------- */

static struct { GUID s, g; DWORD v[2]; int set; } pv[256];
static int npv, win11, saver;       /* saver: the effective mode is another one than the one set */
static GUID mode[2], plan = { 0x381b4222, 0, 0, { 0 } };
static const GUID EFF = { 0x961cc777, 0x2547, 0x4f9d, { 0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a } };

static const DWORD own_epp = 0x36687f9e;     /* the one setting that the power modes have a value for */
static int is_mode_guid(const GUID *s) { return s->Data1 == 0x961cc777 || s->Data1 == 0xded574b5; }
static int deaf;                              /* the power modes take no other value */

static DWORD *pws(const GUID *s, const GUID *g)
{
    if (is_mode_guid(s) && g->Data1 != own_epp) s = &plan;      /* not set there: the plan's */
    for (int i = 0; i < npv; i++) if (IsEqualGUID(&pv[i].s, s) && IsEqualGUID(&pv[i].g, g)) return pv[i].v;
    pv[npv].s = *s;
    pv[npv].g = *g;
    pv[npv].v[0] = pv[npv].v[1] = g->Data1 == 0x0cc5b647 ? 10 : g->Data1 == 0x36687f9e ? is_mode_guid(s) ? 70 : 33 : g->Data1 == 0xea062031 ? 100 : 0;
    return pv[npv++].v;
}
static DWORD *pw(const GUID *g) { return pws(&plan, g); }
DWORD PowerGetActiveScheme(HKEY r, GUID **g) { *g = malloc(sizeof plan); **g = plan; return 0; }
static int plan_sets;
static int nplans = 1;              /* Balanced alone, or also B and C */
static const GUID PLANS[3] = { { 0x381b4222, 0, 0, { 0 } }, { 0xbbbbbbbb, 0, 0, { 0 } }, { 0xcccccccc, 0, 0, { 0 } } };
DWORD PowerSetActiveScheme(HKEY r, const GUID *g)
{
    int k = 0;
    while (k < 3 && !IsEqualGUID(g, &PLANS[k])) k++;
    if (k >= 3) return 2;
    plan_sets++;
    plan = *g;
    return 0;
}
DWORD PowerEnumerate(HKEY r, const GUID *s, const GUID *u, int what, ULONG i, UCHAR *b, DWORD *n)
{
    if ((int)i >= nplans) return 259;
    memcpy(b, &PLANS[i], sizeof(GUID));
    return 0;
}
DWORD PowerReadFriendlyName(HKEY r, const GUID *s, const GUID *u, const GUID *g, UCHAR *b, DWORD *n)
{
    lstrcpyW((wchar_t *)b, s->Data1 == 0x381b4222 ? L"Balanced" : L" Quiet ");
    return 0;
}
DWORD PowerReadACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v) { *v = pws(s, g)[0]; return 0; }
DWORD PowerReadDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v) { *v = pws(s, g)[1]; return 0; }
DWORD PowerWriteACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v) { if (!deaf || !is_mode_guid(s)) pws(s, g)[0] = v; return 0; }
DWORD PowerWriteDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v) { if (!deaf || !is_mode_guid(s)) pws(s, g)[1] = v; return 0; }
static int no_aoac, no_s3 = 1, no_hiber, reduced;
BOOLEAN GetPwrCapabilities(SYSTEM_POWER_CAPABILITIES *c)
{
    memset(c, 1, sizeof *c);
    c->spare2[2] = !no_aoac;
    c->SystemS3 = !no_s3;
    c->HiberFilePresent = !no_hiber;
    c->spare3[0] = reduced ? 1 : 2;             /* HiberFileType: winnt.h's HIBERFILE_TYPE_REDUCED and _FULL */
    return TRUE;
}
/* the old calls work on the source in use; this machine's ABI passes a GUID by value differently
   from x64 Windows, where both kinds get a pointer */
static DWORD m_set(const GUID *g) { mode[!g_plat.on_ac] = *g; return 0; }
static DWORD m_get(GUID *g) { *g = saver ? EFF : mode[!g_plat.on_ac]; return 0; }
static DWORD m_actual(GUID *g) { *g = mode[!g_plat.on_ac]; return 0; }
static DWORD s0(const GUID *g) { mode[0] = *g; return 0; }
static DWORD s1(const GUID *g) { mode[1] = *g; return 0; }
static DWORD g0(GUID *g) { *g = mode[0]; return 0; }
static DWORD g1(GUID *g) { *g = mode[1]; return 0; }
FARPROC GetProcAddress(HMODULE m, const char *n)
{
    if (!strcmp(n, "PowerSetActiveOverlayScheme")) return (FARPROC)m_set;
    if (!strcmp(n, "PowerGetEffectiveOverlayScheme")) return (FARPROC)m_get;
    if (!strcmp(n, "PowerGetActualOverlayScheme")) return (FARPROC)m_actual;
    if (!win11) return NULL;
    if (!strcmp(n, "PowerSetUserConfiguredACPowerMode")) return (FARPROC)s0;
    if (!strcmp(n, "PowerSetUserConfiguredDCPowerMode")) return (FARPROC)s1;
    if (!strcmp(n, "PowerGetUserConfiguredACPowerMode")) return (FARPROC)g0;
    if (!strcmp(n, "PowerGetUserConfiguredDCPowerMode")) return (FARPROC)g1;
    return NULL;
}
HMODULE GetModuleHandleW(const wchar_t *n) { return (HMODULE)1; }
HMODULE LoadLibraryExW(const wchar_t *n, HANDLE f, DWORD fl) { return NULL; }
HANDLE LocalFree(HANDLE p) { free(p); return NULL; }
DWORD WaitForSingleObject(HANDLE h, DWORD ms) { return 0; }
DWORD GetActiveProcessorCount(WORD g) { return 8; }
BOOL GetSystemTimes(FILETIME *a, FILETIME *b, FILETIME *c) { return FALSE; }
PTP_TIMER CreateThreadpoolTimer(PTP_TIMER_CALLBACK cb, PVOID ctx, void *env) { return (PTP_TIMER)1; }
void SetThreadpoolTimer(PTP_TIMER t, FILETIME *due, DWORD period, DWORD window) {}
void WaitForThreadpoolTimerCallbacks(PTP_TIMER t, BOOL cancel) {}
void CloseThreadpoolTimer(PTP_TIMER t) {}

/* ---------- an SMU and the registers of cpu/amd.c ---------- */

static int32_t smu_v[S_COUNT];
static int smu_n, table = 1;
static const int32_t smu_factory[S_COUNT] = { [S_STAPM_LIMIT] = 15000, [S_FAST_LIMIT] = 30000, [S_SLOW_LIMIT] = 25000,
    [S_APU_SLOW_LIMIT] = 24000, [S_STAPM_TIME] = 275, [S_SLOW_TIME] = 5, [S_TCTL_TEMP] = 100 };
static int smu_fam = AF_PHOENIX;
int smu_detect(void) { return smu_fam; }
static int smu_old;                 /* the memory's clock */
static int co_last, co_val, smu_co_of[8], co_junk;   /* each core's count; a message with bits set that public tools leave at 0 */
static int smu_new;                 /* also the fixed iGPU clock and Curve Optimizer */
int smu_has(int s)
{
    if (s == S_POWER_SAVING || s == S_MAX_PERF) return smu_new;
    if (s == S_MAX_FCLK) return smu_old;
    if (s >= S_GFX_CLK) return smu_new && s != S_VRMGFX_CUR;
    return s != S_MAX_GFXCLK && s != S_MIN_GFXCLK && s < S_POWER_SAVING;
}
int smu_gfx_top(void) { return 2800; }
static int32_t smu_most = 1 << 30, smu_least;   /* the chip takes no more than this, and as a power limit no less */
static int32_t smu_tab[S_COUNT];     /* the power table, only as new as the last transfer */
static int deny = -1;                /* a message this chip never takes */
static int sfail, slost, co_bad;     /* so many messages are refused, or done without an answer; the core (from 1) that takes no count */
int smu_init(void) { memcpy(smu_tab, smu_v, sizeof smu_v); return 0; }
int smu_set(int s, uint32_t v)
{
    if (s == deny) return -1;
    if (sfail) { sfail--; return -1; }
    if (slost) { slost--; return -2; }
    if (s == S_CO_PER && co_bad && v >> 20 == (uint32_t)co_bad - 1) return -1;
    if (s == S_CO_ALL) for (int i = 0; i < 8; i++) smu_co_of[i] = (int)(v << 12) >> 12;
    if (s == S_CO_PER) { co_last = (int)(v >> 20); co_val = (int16_t)v; if (v & 0xF0000) co_junk = 1; if (v >> 20 > 7) return 0; smu_co_of[v >> 20] = (int16_t)v; smu_n++; return 0; }
    smu_v[s] = (int32_t)v < smu_most ? (int32_t)v : smu_most; smu_n++;
    if (s <= S_APU_SLOW_LIMIT && smu_v[s] < smu_least) smu_v[s] = smu_least;
    return 0;
}
int smu_pm_ok(void) { return table; }
int smu_pm_refresh(void) { memcpy(smu_tab, smu_v, sizeof smu_v); return table ? 0 : -1; }
int smu_pm_now(void) { return smu_pm_refresh(); }
int smu_tctl(int *c) { *c = 50; return 0; }
int smu_pm_cores(float *g, float *c, int max) { return -1; }
int smu_pm_get(int f, float *v)
{
    if (!table) return -1;
    switch (f) {
    case PM_STAPM_LIM: *v = (float)smu_tab[S_STAPM_LIMIT] / 1000; return 0;
    case PM_FAST_LIM: *v = (float)smu_tab[S_FAST_LIMIT] / 1000; return 0;
    case PM_SLOW_LIM: *v = (float)smu_tab[S_SLOW_LIMIT] / 1000; return 0;
    case PM_APU_SLOW_LIM: *v = (float)smu_tab[S_APU_SLOW_LIMIT] / 1000; return 0;
    case PM_TCTL_LIM: *v = (float)smu_tab[S_TCTL_TEMP]; return 0;
    }
    *v = 10;
    return 0;
}
static uint64_t hwcr = 0x0100, cstate = 0x404040;
/* CPPC of 8 threads: highest 200, nominal 150 = 3300 MHz, lowest nonlinear 70, lowest 20 */
#define REQ0 0x000014C8ull
static uint64_t cppc[8] = { REQ0, REQ0, REQ0, REQ0, REQ0, REQ0, REQ0, REQ0 };
static int cppc_all(int max) { for (int i = 0; i < 8; i++) if ((int)(cppc[i] & 0xFF) != max) return 0; return 1; }
static int joules;                   /* the energy counter runs at this many watts, 0 = there is none */
static int cppc_rd(uint32_t r, int cpu, uint64_t *v)
{
    if (joules && r == 0xC0010299) { *v = 0xA0A03; return 0; }
    if (joules && r == 0xC001029B) { static int e; *v = (uint32_t)(0xFFFFF000u + now_ms * 1024 / 1000 * (uint64_t)joules + (uint64_t)(e++ & 1)); return 0; }
    if (r == 0xC00102B0) *v = 0xC8964614;
    else if (r == 0xC00102B1) *v = 1;
    else if (r == 0xC00102B3 && cpu < 8) *v = cppc[cpu];
    else if (r == 0xC0010064) *v = 1ull << 63 | 8 << 8 | 132;
    else return -1;
    return 0;
}

/* the clock registers of a hybrid Intel chip, and its overclocking mailbox */
#define TURBO0 0x2A2A2C2E2E303030ull    /* 4800 MHz with up to 3 cores busy, 4200 with all */
#define UNC0   0x0828ull                /* 800 to 4000 MHz */
static uint64_t i_turbo = TURBO0, i_turbo_e = 0x2020202224242424ull, i_unc = UNC0, i_box;
static int i_uv[6], i_locked, i_uvlocked, i_writes;
static int intel_rd(uint32_t r, uint64_t *v)
{
    if (r == 0x1AD) *v = i_turbo;
    else if (r == 0x650) *v = i_turbo_e;
    else if (r == 0x620) *v = i_unc;
    else if (r == 0x150) *v = i_box;
    else return -1;
    return 0;
}
int drv_wrmsr(uint32_t r, uint64_t v)
{
    if (r == 0x150) {
        int pl = (int)(v >> 40) & 7, op = (int)(v >> 32) & 0xFF;
        if (!(v >> 63) || pl > 5) return -1;
        if (op == 0x11 && !i_uvlocked) { i_uv[pl] = (int)(v >> 21) & 0x7FF; i_writes++; }
        i_box = (uint64_t)i_uv[pl] << 21;
        return 0;
    }
    if (i_locked) return -1;
    if (r == 0x1AD) i_turbo = v;
    else if (r == 0x650) i_turbo_e = v;
    else if (r == 0x620) i_unc = v;
    else return -1;
    i_writes++;
    return 0;
}
int drv_ok(void) { return 1; }
int drv_rdmsr(uint32_t r, uint64_t *v) { return drv_rdmsr_cpu(r, 0, v); }
int drv_rdmsr_cpu(uint32_t r, int cpu, uint64_t *v)
{
    if (r == 0xC0010015) *v = hwcr;
    else if (r == 0xC0010296) *v = cstate;
    else return cppc_rd(r, cpu, v) ? intel_rd(r, v) : 0;
    return 0;
}
int drv_wrmsr_cpu(uint32_t r, int cpu, uint64_t v)
{
    if (r == 0xC00102B3 && cpu < 8) { cppc[cpu] = v; return 0; }
    return drv_rmw_all(r, ~0ull, v);
}
int drv_rmw_all(uint32_t r, uint64_t m, uint64_t v)
{
    uint64_t *p = r == 0xC0010015 ? &hwcr : r == 0xC0010296 ? &cstate : NULL;
    if (!p) return -1;
    *p = (*p & ~m) | (v & m);
    return 0;
}

static int igpu_now(int *mhz, int *pct) { *mhz = gpu_free ? 1900 : smu_v[S_GFX_CLK] < gpu_low ? gpu_low : smu_v[S_GFX_CLK]; *pct = 99; return 0; }

/* ---------- helpers ---------- */

static int set(const char *key, int32_t v) { return ph_ctl_apply(ph_ctl_find(key), v); }
static void reset(const char *key) { ph_ctl_reset(ph_ctl_find(key)); }
static const wchar_t *sub_of(const char *key) { static wchar_t b[96]; ph_ctl *c = ph_ctl_find(key); b[0] = 0; if (c->sub) c->sub(c, b, 96); return b; }
static int smu_clean(void) { return !memcmp(smu_v, smu_factory, sizeof smu_v); }

/* the app was ended: what the next one's init sees is the journal. The rows' state goes with it. */
static void restart(ph_backend *b)
{
    for (int i = 0; i < ph_ctl_count(); i++) { ph_ctl *c = ph_ctl_at(i); c->active = 0; c->flags &= (uint16_t)~(1u << 15); }
    b->init();
}

static void windows_restarts(void) { RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON.Boot"); }

/* ---------- tests ---------- */

static void test_amd(void)
{
    printf("AMD limits\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    CHECK(bk_amd.init() == 0 && smu_n == 0);
    /* the TDP is a cap: all four limits take it, and all of them go back with it */
    CHECK(set("cpu.tdp", 20000) == 0 && smu_v[S_STAPM_LIMIT] == 20000 && smu_v[S_SLOW_LIMIT] == 20000 && smu_v[S_FAST_LIMIT] == 20000 && smu_v[S_APU_SLOW_LIMIT] == 20000);
    CHECK(set("cpu.tdp", 40000) == 0 && smu_v[S_FAST_LIMIT] == 40000 && smu_v[S_APU_SLOW_LIMIT] == 40000);
    /* bursts only where the user asks for them, and never less than the TDP */
    CHECK(set("cpu.tdp", 8000) == 0 && set("cpu.tdpboost", 25000) == 0 && smu_v[S_FAST_LIMIT] == 25000 && smu_v[S_SLOW_LIMIT] == 8000);
    CHECK(set("cpu.tdpboost", 5000) == 0 && smu_v[S_FAST_LIMIT] == 8000);
    reset("cpu.tdpboost");
    CHECK(set("cpu.slow", 12000) == 0 && smu_v[S_FAST_LIMIT] == 12000 && smu_v[S_SLOW_LIMIT] == 12000 && smu_v[S_STAPM_LIMIT] == 8000);
    reset("cpu.slow");
    CHECK(smu_v[S_FAST_LIMIT] == 8000 && smu_v[S_SLOW_LIMIT] == 8000);
    reset("cpu.tdp");
    CHECK(smu_clean());
    /* one reset leaves the others */
    set("cpu.tdp", 10000); set("cpu.tdpboost", 12000); set("cpu.slow", 11000);
    CHECK(smu_v[S_FAST_LIMIT] == 12000 && smu_v[S_SLOW_LIMIT] == 11000);
    reset("cpu.slow");
    CHECK(smu_v[S_SLOW_LIMIT] == 10000 && smu_v[S_STAPM_LIMIT] == 10000);
    reset("cpu.tdp");
    CHECK(smu_v[S_STAPM_LIMIT] == 15000 && smu_v[S_SLOW_LIMIT] == 25000 && smu_v[S_FAST_LIMIT] == 12000);
    reset("cpu.tdpboost");
    CHECK(smu_clean());
    set("cpu.tctl", 90); set("cpu.apuslow", 9000); set("cpu.cpb", 0);
    CHECK(smu_v[S_TCTL_TEMP] == 90 && (hwcr & (1u << 25)));
    reset("cpu.tctl"); reset("cpu.apuslow"); reset("cpu.cpb");
    CHECK(smu_clean() && hwcr == 0x0100 && journal() == 0);
    /* back to its own original, not the TDP's value, also where AutoTDP holds that */
    set("cpu.tdp", 9000); set("cpu.tctl", 80);
    reset("cpu.tctl");
    CHECK(smu_v[S_TCTL_TEMP] == 100 && smu_v[S_STAPM_LIMIT] == 9000);
    set("cpu.stapmtime", 100); set("cpu.slowtime", 10);
    reset("cpu.stapmtime"); reset("cpu.slowtime");
    CHECK(smu_v[S_STAPM_TIME] == 100 && smu_v[S_SLOW_TIME] == 10);      /* stay: they cannot be read */
    smu_v[S_STAPM_TIME] = 275; smu_v[S_SLOW_TIME] = 5;
    reset("cpu.tdp");
    set("cpu.tctl", 80);
    ph_tdp_clk()->set_max(ph_tdp_clk(), 9000);
    reset("cpu.tctl");
    CHECK(smu_v[S_TCTL_TEMP] == 100 && smu_v[S_STAPM_LIMIT] == 9000);
    ph_tdp_clk()->reset(ph_tdp_clk());
    CHECK(smu_clean());
    bk_amd.shutdown();
    windows_restarts();
    now_ms += 60000;
    restart(&bk_amd);
    int n = smu_n;
    bk_amd.shutdown();
    CHECK(smu_n == n);          /* nothing left to put back */
    /* a time constant cannot be read: the row says that it stays */
    ph_ctl *t = ph_ctl_find("cpu.stapmtime");
    set("cpu.stapmtime", 100);
    reset("cpu.stapmtime");
    CHECK(smu_v[S_STAPM_TIME] == 100 && (t->flags >> 15) && t->sub);
    CHECK(!wcsstr(sub_of("cpu.tdp"), L"restarts"));
    smu_v[S_STAPM_TIME] = 275;
    /* firmware sends its own after plugging in */
    set("cpu.tdp", 10000);
    smu_v[S_STAPM_LIMIT] = 28000;
    now_ms += 5000;
    bk_amd.tick();
    CHECK(smu_v[S_STAPM_LIMIT] == 10000);
    /* ended with the TDP set: the next run puts it back */
    set("cpu.cpb", 0);
    restart(&bk_amd);
    CHECK(smu_v[S_STAPM_LIMIT] == 15000 && smu_v[S_SLOW_LIMIT] == 25000 && hwcr == 0x0100);
    set("cpu.tdp", 8000);
    bk_amd.shutdown();
    CHECK(smu_v[S_STAPM_LIMIT] == 15000 && smu_v[S_SLOW_LIMIT] == 25000);
    /* a chip without a readable table (Van Gogh): said beforehand and after a reset */
    table = 0;
    restart(&bk_amd);
    CHECK(ph_ctl_find("cpu.tdp")->sub != NULL);
    set("cpu.tdp", 8000);
    reset("cpu.tdp");
    CHECK(smu_v[S_STAPM_LIMIT] == 8000 && (ph_ctl_find("cpu.tdp")->flags >> 15));
    bk_amd.shutdown();
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON.Boot");       /* Windows restarts */
    table = 1;
}

static void test_amd_new(void)
{
    printf("AMD: one iGPU clock, Curve Optimizer\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    smu_new = 1;
    g_plat.hybrid = 0;
    restart(&bk_amd);
    /* there, but nothing uses it before the user turns it on */
    ph_ctl *t = ph_ctl_find("gpu.igpufix"), *r = ph_ctl_find("gpu.igpuclk");
    CHECK(t && r && (r->flags & CF_HIDDEN) && ph_gpu_clk_count() == 1 && !ph_gpu_clk() && ph_gpu_clk_at(0)->fixed);
    CHECK(smu_v[S_GFX_CLK] == 0);
    set("gpu.igpufix", 1);
    ph_clk *d = ph_gpu_clk();
    CHECK(d && d->max_mhz == 2800 && !(r->flags & CF_HIDDEN) && clks_changed == 1 && smu_v[S_GFX_CLK] == 0);
    CHECK(d->set_max(d, 900) == 0 && smu_v[S_GFX_CLK] == 900);
    CHECK(d->reset(d) == 0 && smu_v[S_GFX_CLK] == 2800);        /* no way back but the top */
    set("gpu.igpuclk", 1200);
    CHECK(smu_v[S_GFX_CLK] == 1200);
    d->set_max(d, 700); d->reset(d);
    CHECK(smu_v[S_GFX_CLK] == 1200);
    reset("gpu.igpuclk");
    CHECK(smu_v[S_GFX_CLK] == 2800);
    /* sleep ends it: nothing is owed after that */
    bk_amd.resume();
    smu_v[S_GFX_CLK] = 0;
    d->reset(d);
    CHECK(smu_v[S_GFX_CLK] == 0);
    /* a run that was ended left it low */
    d->set_max(d, 500);
    restart(&bk_amd);
    CHECK(smu_v[S_GFX_CLK] == 2800 && journal());               /* still fixed, and known to be */
    bk_amd.resume();
    CHECK(journal() == 0);
    set("gpu.igpufix", 1);
    ph_gpu_clk()->refused(ph_gpu_clk());
    CHECK(!ph_gpu_clk() && !t->active && (r->flags & CF_HIDDEN));

    /* boost off, the temperature limit and the firmware's profile may differ per game and on battery */
    ph_ctl *m = ph_ctl_find("cpu.smumode");
    int32_t v;
    CHECK((m->flags & CF_PROFILE) && (ph_ctl_find("cpu.cpb")->flags & CF_PROFILE) && (ph_ctl_find("cpu.tctl")->flags & CF_PROFILE));
    g_plat.on_ac = 0;
    CHECK(m->get(m, &v) == 0 && v == 0);
    set("cpu.smumode", 0); set("cpu.cpb", 0); set("cpu.tctl", 80);
    /* plugged in, where all three are at Default (cfg_dc_power) */
    g_plat.on_ac = 1;
    smu_v[S_MAX_PERF] = 7;
    now_ms += 60000;
    reset("cpu.smumode"); reset("cpu.cpb"); reset("cpu.tctl");
    CHECK(smu_v[S_MAX_PERF] == 0 && hwcr == 0x0100 && smu_v[S_TCTL_TEMP] == 100 && journal() == 0);
    CHECK(m->get(m, &v) == 0 && v == 1);

    /* one core's own count, beside the one for all */
    set("cpu.co3", -20);
    CHECK(smu_co_of[2] == -20 && !smu_co_of[1] && journal());
    set("cpu.co", -5);
    CHECK(smu_co_of[2] == -20 && smu_co_of[1] == -5);
    reset("cpu.co");
    CHECK(smu_co_of[2] == -20 && !smu_co_of[1] && journal());
    set("cpu.co", -5); reset("cpu.co3");
    CHECK(smu_co_of[2] == -5 && journal());
    reset("cpu.co");
    CHECK(!smu_co_of[2] && !smu_co_of[0] && !uv_any() && journal() == 0);
    /* a core that refuses: the value for all is not in force on some of them, and core 3 keeps its own */
    set("cpu.co3", -20); set("cpu.co", -5);
    co_bad = 6;
    CHECK(set("cpu.co", -15) != 0 && uv_any() && ph_ctl_find("cpu.co")->val == -5);
    for (int i = 0; i < 8; i++) CHECK(smu_co_of[i] == (i == 2 ? -20 : -5));
    co_bad = 0;
    reset("cpu.co"); sfail = 1;
    CHECK(set("cpu.co", -15) != 0 && !smu_co_of[0] && smu_co_of[2] == -20 && !ph_ctl_find("cpu.co")->active);
    reset("cpu.co3");
    CHECK(!smu_co_of[2] && !smu_co_of[0] && !uv_any() && journal() == 0);
    set("cpu.co3", -20); bk_amd.shutdown();
    CHECK(!smu_co_of[2] && journal() == 0);
    set("cpu.co3", -20); restart(&bk_amd); uv_register_ctls();
    CHECK(!smu_co_of[2] && journal() == 0);
    set("cpu.co", -15);
    CHECK(smu_v[S_CO_ALL] == 0xFFFF1 && uv_any());
    set("gpu.co", -5);
    CHECK(smu_v[S_CO_GFX] == 0xFFFFB);
    reset("cpu.co"); reset("gpu.co");
    CHECK(smu_v[S_CO_ALL] == 0 && smu_v[S_CO_GFX] == 0 && !uv_any() && journal() == 0);
    set("cpu.co", -10);
    bk_amd.shutdown();
    CHECK(smu_v[S_CO_ALL] == 0 && journal() == 0);
    /* Phawx ON was ended: the next run clears it */
    set("cpu.co", -10);
    uv_start();
    CHECK(!uv_waiting());
    restart(&bk_amd);
    uv_register_ctls();
    CHECK(smu_v[S_CO_ALL] == 0 && journal() == 0);
    /* Windows went down with it: it waits for the user */
    set("cpu.co", -30);
    windows_restarts();
    smu_v[S_CO_ALL] = smu_v[S_CO_GFX] = 0;
    uv_start();
    CHECK(uv_waiting() && saves);
    restart(&bk_amd);
    uv_register_ctls();
    ph_ctl *w = ph_ctl_find("uv.allow");
    CHECK(w && !(w->flags & CF_HIDDEN) && journal() == 0);
    ph_ctl *co = ph_ctl_find("cpu.co");             /* as it is read from the settings */
    co->val = -30; co->active = 1;
    set("cpu.co", -30);
    CHECK(smu_v[S_CO_ALL] == 0 && !uv_any() && journal() == 0);
    /* and still does after one more restart, without a crash in between */
    uv_start();
    CHECK(uv_waiting());
    set("cpu.co", -20);
    w->set(w, 1);
    CHECK(smu_v[S_CO_ALL] == 0xFFFEC && !uv_waiting() && (w->flags & CF_HIDDEN));
    bk_amd.shutdown();
    CHECK(smu_v[S_CO_ALL] == 0 && journal() == 0);
    reset("cpu.co");
    smu_new = 0;
    g_plat.hybrid = 1;
    smu_v[S_GFX_CLK] = 0;
    /* the old chips' memory clock: half of 2933 MT/s is what "no limit" sends */
    smu_old = 1;
    ph_ctl *f = ph_ctl_find("cpu.fclk");
    f->flags &= (uint16_t)~CF_HIDDEN;
    restart(&bk_amd);
    CHECK(f && !(f->flags & CF_HIDDEN) && f->max == 1466 && !smu_v[S_MAX_FCLK]);
    set("cpu.fclk", 800); CHECK(smu_v[S_MAX_FCLK] == 800 && journal());
    reset("cpu.fclk"); CHECK(smu_v[S_MAX_FCLK] == 1466 && journal() == 0);
    set("cpu.fclk", 800); bk_amd.shutdown(); CHECK(smu_v[S_MAX_FCLK] == 1466 && journal() == 0);
    set("cpu.fclk", 800); restart(&bk_amd); CHECK(smu_v[S_MAX_FCLK] == 1466 && journal() == 0);
    smu_old = 0;
    smu_v[S_MAX_FCLK] = 0;
}

static void test_intel(void)
{
    printf("Intel turbo, uncore and voltage\n");
    g_plat.vendor = VENDOR_INTEL;
    CHECK(bk_inteltune.init() == 0);
    CHECK(i_turbo == TURBO0 && i_unc == UNC0 && !i_uv[0] && !i_uv[1] && !i_uv[2] && journal() == 0);
    set("cpu.turbo_p", 4400);
    CHECK(i_turbo == 0x2A2A2C2C2C2C2C2Cull);        /* lower ones stay */
    set("cpu.turbo_p", 4600);
    CHECK(i_turbo == 0x2A2A2C2E2E2E2E2Eull);        /* and it starts from the original again */
    set("cpu.turbo_e", 2000);
    CHECK(i_turbo_e == 0x1414141414141414ull);
    reset("cpu.turbo_p"); reset("cpu.turbo_e");
    CHECK(i_turbo == TURBO0 && i_turbo_e == 0x2020202224242424ull && journal() == 0);
    /* by the number of busy cores: the lower one of the two counts, and there are as many as P-cores */
    set("cpu.turbo_1", 4000);
    CHECK(i_turbo == 0x2A2A2C2E2E303028ull);
    set("cpu.turbo_p", 4300);
    CHECK(i_turbo == 0x2A2A2B2B2B2B2B28ull);
    set("cpu.turbo_4", 3000); reset("cpu.turbo_1"); reset("cpu.turbo_p");
    CHECK(i_turbo == 0x2A2A2C2E1E303030ull && journal());
    CHECK((ph_ctl_find("cpu.turbo_5")->flags & CF_HIDDEN) && !(ph_ctl_find("cpu.turbo_4")->flags & CF_HIDDEN));
    reset("cpu.turbo_4");
    CHECK(i_turbo == TURBO0 && journal() == 0);
    /* the uncore: the row's limit and AutoTDP's, the lower one counts */
    ph_clk *u = ph_unc_clk();
    CHECK(u && u->max_mhz == 4000 && u->min_mhz == 800);
    set("cpu.uncmax", 3000);
    CHECK(i_unc == 0x081E);
    u->set_max(u, 1800);
    CHECK(i_unc == 0x0812);
    u->set_max(u, 3600);
    CHECK(i_unc == 0x081E);
    set("cpu.uncmin", 2000);
    u->set_max(u, 1600);
    CHECK(i_unc == 0x1010);                         /* never a minimum above the maximum */
    u->reset(u);
    CHECK(i_unc == 0x141E);
    reset("cpu.uncmin"); reset("cpu.uncmax");
    CHECK(i_unc == UNC0 && journal() == 0);
    /* voltages: core and cache together */
    set("cpu.uv", -100);
    CHECK(i_uv[0] == (-102 & 0x7FF) && i_uv[2] == i_uv[0] && !i_uv[1] && !i_uv[3]);
    set("gpu.uv", -50);
    CHECK(i_uv[1] == (-51 & 0x7FF));
    /* the cache with an offset of its own, and without it again with the cores */
    set("cpu.uv_cache", -40);
    CHECK(i_uv[0] == (-102 & 0x7FF) && i_uv[2] == (-41 & 0x7FF));
    set("cpu.uv", -60);
    CHECK(i_uv[0] == (-61 & 0x7FF) && i_uv[2] == (-41 & 0x7FF));
    reset("cpu.uv");
    CHECK(!i_uv[0] && i_uv[2] == (-41 & 0x7FF) && journal());
    set("cpu.uv", -100); reset("cpu.uv_cache");
    CHECK(i_uv[2] == (-102 & 0x7FF));
    /* the planes that sources do not agree on are rows of their own */
    set("cpu.uv_sa", -20); set("cpu.uv_io", -30); set("cpu.uv_e", -40);
    CHECK(i_uv[3] == (-20 & 0x7FF) && i_uv[4] == (-31 & 0x7FF) && i_uv[5] == (-41 & 0x7FF));
    reset("cpu.uv_sa"); reset("cpu.uv_io"); reset("cpu.uv_e");
    CHECK(!i_uv[3] && !i_uv[4] && !i_uv[5]);
    CHECK(!(ph_ctl_find("cpu.uv")->flags & CF_PROFILE));
    /* ended: all of it goes back at the next start */
    u->set_max(u, 1000);
    set("cpu.turbo_p", 3000);
    u->set_max(u, 1200);
    uv_start();
    CHECK(!uv_waiting());
    restart(&bk_inteltune);
    uv_register_ctls();
    CHECK(i_turbo == TURBO0 && i_unc == UNC0 && !i_uv[0] && !i_uv[1] && !i_uv[2] && journal() == 0);
    set("cpu.uv", -80); set("cpu.turbo_p", 3000); set("cpu.uncmax", 2000);
    bk_inteltune.shutdown();
    CHECK(i_turbo == TURBO0 && i_unc == UNC0 && !i_uv[0] && !i_uv[2] && journal() == 0);
    /* ended while it was 1.7.0, which knew five planes: here -60 mV on the cores and cache, over the firmware's -10 */
    int32_t old[] = { -10, 0, -10, 0, 0, 5 };
    jr_put(JR_BOOT, L"IntelVolts", old, sizeof old);
    i_uv[0] = i_uv[2] = -61 & 0x7FF;
    restart(&bk_inteltune);
    CHECK(i_uv[0] == (-10 & 0x7FF) && i_uv[2] == (-10 & 0x7FF) && !i_uv[1] && !i_uv[4] && journal() == 0);
    /* the firmware had an undervolt of its own: that is what "back" means */
    i_uv[0] = i_uv[2] = -31 & 0x7FF;
    restart(&bk_inteltune);
    CHECK(ph_ctl_find("cpu.uv")->def == -30);
    set("cpu.uv", -60);
    CHECK(i_uv[0] == (-61 & 0x7FF));
    reset("cpu.uv");
    CHECK(i_uv[0] == (-31 & 0x7FF) && i_uv[2] == (-31 & 0x7FF) && journal() == 0);
    i_uv[0] = i_uv[2] = 0;
    restart(&bk_inteltune);
    /* locked while it runs: a value that did not take is no value, and the row goes */
    set("cpu.uv", -20);
    i_uvlocked = 1;
    CHECK(set("cpu.uv", -40) != 0 && uv_at(0));
    i_uvlocked = 0;
    reset("cpu.uv");
    CHECK(!i_uv[0] && journal() == 0);
    /* locked by the firmware: no rows, no domain, nothing written */
    i_locked = i_uvlocked = 1;
    i_writes = 0;
    ph_ctl_find("cpu.turbo_p")->flags &= (uint16_t)~CF_HIDDEN;
    restart(&bk_inteltune);
    CHECK(!i_writes && (ph_ctl_find("cpu.turbo_p")->flags & CF_HIDDEN) && (ph_ctl_find("cpu.uncmax")->flags & CF_HIDDEN));
    CHECK(journal() == 0);
    /* closed while Windows runs on its own hypervisor: that may be why, and it is said; on a real PC only, and only where it is closed */
    CHECK(!said(L"(VBS)"));
    hyperv = 2; restart(&bk_inteltune); CHECK(!said(L"(VBS)"));
    hyperv = 3; restart(&bk_inteltune); CHECK(!said(L"(VBS)"));
    hyperv = 1; i_uvlocked = 0; restart(&bk_inteltune); CHECK(!said(L"(VBS)"));
    i_uvlocked = 1; restart(&bk_inteltune); CHECK(said(L"No undervolt: Windows' security (VBS) may block it") && said(L"leaves that on"));
    hyperv = 0;
    i_locked = i_uvlocked = 0;
    g_plat.vendor = VENDOR_AMD;
}

/* what the firmware does with the limits when the charger comes or goes */
static void firmware(int stapm, int fast, int slow)
{
    smu_v[S_STAPM_LIMIT] = stapm;
    smu_v[S_FAST_LIMIT] = fast;
    smu_v[S_SLOW_LIMIT] = slow;
}
static int all_limits(int v)
{
    return smu_v[S_STAPM_LIMIT] == v && smu_v[S_FAST_LIMIT] == v && smu_v[S_SLOW_LIMIT] == v && smu_v[S_APU_SLOW_LIMIT] == v;
}
static int limits(int stapm, int fast, int slow)
{
    return smu_v[S_STAPM_LIMIT] == stapm && smu_v[S_FAST_LIMIT] == fast && smu_v[S_SLOW_LIMIT] == slow;
}
static void amd_secs(int n) { while (n--) { now_ms += 1000; bk_amd.tick(); } }

static void test_amd_source(void)
{
    ph_ctl *t = ph_ctl_find("cpu.tdp");
    int32_t v;
    printf("AMD limits that firmware changes with the power source\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    restart(&bk_amd);
    /* started on battery, a game with a TDP of its own on the charger */
    firmware(28000, 40000, 35000);
    now_ms += 60000;
    set("cpu.tdp", 20000);
    CHECK(all_limits(20000));
    now_ms += 60000;
    reset("cpu.tdp");
    CHECK(limits(28000, 40000, 35000));
    /* at Default the row, and the hotkey's first step, show what the chip has now */
    firmware(18000, 30000, 25000);
    now_ms += 60000;
    CHECK(t->get(t, &v) == 0 && v == 18000);
    /* the charger comes while the TDP is set: ours again, and Default knows the new value */
    set("cpu.tdp", 9000);
    firmware(28000, 40000, 35000);
    amd_secs(5);
    CHECK(all_limits(9000));
    now_ms += 60000;
    reset("cpu.tdp");
    CHECK(limits(28000, 40000, 35000) && journal() == 0);
    /* a TDP equal to what the chip had, also at the start, is watched too */
    firmware(28000, 40000, 35000);
    restart(&bk_amd);
    now_ms += 60000;
    set("cpu.tdp", 28000);
    firmware(15000, 30000, 25000);
    amd_secs(5);
    CHECK(all_limits(28000));
    now_ms += 60000;
    bk_amd.shutdown();
    CHECK(limits(15000, 30000, 25000) && journal() == 0);
    /* the chip takes less than was asked, and the user goes lower at any moment after that */
    for (int s = 1; s <= 14; s++) {
        memcpy(smu_v, smu_factory, sizeof smu_v);
        now_ms += 60000;
        restart(&bk_amd);
        smu_most = 54000;
        set("cpu.tdp", 65000);
        amd_secs(s);
        set("cpu.tdp", 20000);
        amd_secs(6);
        set("cpu.tdp", 18000);
        amd_secs(6);
        reset("cpu.tdp");
        CHECK(!memcmp(smu_v, smu_factory, sizeof smu_v) && journal() == 0);
        smu_most = 1 << 30;
        bk_amd.shutdown();
    }
    firmware(15000, 30000, 25000);
    /* the chip takes less than was asked: that is no original, also after a kill */
    now_ms += 60000;
    restart(&bk_amd);
    smu_most = 54000;
    set("cpu.tdp", 65000);
    toast[0] = 0;
    amd_secs(12);
    CHECK(toast[0] && t->get(t, &v) == 0 && v == 54000);
    restart(&bk_amd);
    CHECK(limits(15000, 30000, 25000));
    set("cpu.tdp", 65000);
    amd_secs(12);
    reset("cpu.tdp");
    CHECK(limits(15000, 30000, 25000) && journal() == 0);
    smu_most = 1 << 30;
    bk_amd.shutdown();
}

/* ---------- values that somebody else changes, with the menu closed ---------- */

static int front, on_screen;        /* a program is in front, and covers the screen */
static DWORD input_t;
static int plan_timer;
static UINT w_timer;                /* the main window's timer for the watch, 0 = none */
int ph_fg_app(DWORD *pid, wchar_t *exe, int n) { return front ? FG_APP : FG_SHELL; }
HWND GetForegroundWindow(void) { return (HWND)2; }
BOOL GetWindowRect(HWND h, RECT *r) { *r = (RECT){ 0, 0, 1920, on_screen ? 1080 : 700 }; return TRUE; }
HANDLE MonitorFromWindow(HWND h, DWORD f) { return (HANDLE)3; }
BOOL GetMonitorInfoW(HANDLE m, MONITORINFO *mi) { mi->rcMonitor = (RECT){ 0, 0, 1920, 1080 }; return TRUE; }
DWORD GetTickCount(void) { return (DWORD)now_ms; }
BOOL GetLastInputInfo(LASTINPUTINFO *li) { li->dwTime = input_t; return TRUE; }
BOOL PostMessageW(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == WM_TIMER && w >= TM_WATCH) ph_watch_tick((int)w - TM_WATCH); return TRUE; }
UINT SetCoalescableTimer(HWND h, UINT id, UINT ms, void *f, DWORD tol) { if (id == TM_WATCH) w_timer = ms; return id; }
static void watch_for(int ms) { while (w_timer && ms > 0) { now_ms += w_timer; ms -= (int)w_timer; ph_watch_tick(WT_TIMER); } }

static void test_watch(void)
{
    printf("limits that somebody else changes\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    g_main = (HWND)1;
    g_plat.on_ac = 1;
    watch_for(60000);
    input_t = (DWORD)now_ms;
    now_ms += 60000;
    input_t = (DWORD)now_ms;
    restart(&bk_amd);
    CHECK(!w_timer);                             /* nothing set: nothing wakes the PC */
    set("cpu.tdp", 9000);
    CHECK(w_timer == 5000);
    firmware(28000, 40000, 35000);
    watch_for(10000);
    CHECK(all_limits(9000));
    /* slower on battery without a game, and when nobody is there */
    g_plat.on_ac = 0;
    watch_for(5000);
    CHECK(w_timer == 30000);
    front = on_screen = 1;
    watch_for(30000);
    CHECK(w_timer == 5000);
    on_screen = 0;
    auto_on = 1;
    watch_for(5000);
    CHECK(w_timer == 5000);
    auto_on = front = 0;
    g_plat.on_ac = 1;
    watch_for(5000);
    CHECK(w_timer == 5000);
    now_ms += 200000;
    watch_for(5000);
    CHECK(w_timer == 30000);
    input_t = (DWORD)now_ms;
    /* a vendor's tool that insists: three tries, one word to the user, then peace */
    watch_for(100000);
    toast[0] = 0;
    int n = smu_n;
    for (int i = 0; i < 40; i++) { firmware(28000, 40000, 35000); input_t = (DWORD)now_ms; watch_for(5000); }
    CHECK(toast[0] && smu_n - n <= 3 * 4 && smu_v[S_STAPM_LIMIT] == 28000);
    /* tried again a good while later */
    toast[0] = 0;
    now_ms += 700000;
    watch_for(60000);
    CHECK(all_limits(9000) && !toast[0]);
    reset("cpu.tdp");
    watch_for(60000);
    CHECK(!w_timer);
    /* the temperature limit too */
    now_ms += 60000;
    set("cpu.tctl", 80);
    CHECK(w_timer);
    smu_v[S_TCTL_TEMP] = 95;
    watch_for(30000);
    CHECK(smu_v[S_TCTL_TEMP] == 80);
    now_ms += 60000;
    reset("cpu.tctl");
    watch_for(60000);
    CHECK(!w_timer && smu_v[S_TCTL_TEMP] == 95);       /* what the firmware set since is the original */
    /* insisted on: three tries, one word that names it, and again after the rest. The TDP is watched meanwhile */
    set("cpu.tctl", 80); set("cpu.tdp", 9000);
    toast[0] = 0;
    for (int i = 0; i < 40; i++) { smu_v[S_TCTL_TEMP] = 100; input_t = (DWORD)now_ms; watch_for(5000); }
    CHECK(wcsstr(toast, L"temperature") && smu_v[S_TCTL_TEMP] == 100);
    firmware(28000, 40000, 35000);
    watch_for(10000);
    CHECK(all_limits(9000) && smu_v[S_TCTL_TEMP] == 100);
    toast[0] = 0;
    now_ms += 700000;
    watch_for(60000);
    CHECK(smu_v[S_TCTL_TEMP] == 80 && all_limits(9000) && !toast[0]);
    now_ms += 60000;
    /* a release that the chip refuses is made up for, and the row stops saying that the change stays */
    ph_ctl *t = ph_ctl_find("cpu.tdp");
    sfail = 4;
    reset("cpu.tdp");
    CHECK(!sfail && smu_v[S_STAPM_LIMIT] == 9000 && (t->flags >> 15));
    watch_for(60000);
    CHECK(limits(28000, 40000, 35000) && !(t->flags >> 15));
    reset("cpu.tctl");
    watch_for(60000);
    CHECK(!w_timer && journal() == 0);
    memcpy(smu_v, smu_factory, sizeof smu_v);
    now_ms += 60000;
    restart(&bk_amd);
    /* a chip without a readable table: sent again now and then */
    table = 0;
    restart(&bk_amd);
    set("cpu.tdp", 8000);
    firmware(28000, 40000, 35000);
    watch_for(60000);
    CHECK(limits(8000, 8000, 8000));
    bk_amd.shutdown();
    windows_restarts();
    table = 1;
}

/* the TDP as a clock domain, which AutoTDP lowers where there is no GPU clock */
static void test_tdp_clk(void)
{
    ph_ctl *t = ph_ctl_find("cpu.tdp");
    printf("TDP domain\n");
    auto_on = 1;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    now_ms += 60000;
    restart(&bk_amd);
    ph_clk *d = ph_tdp_clk();
    CHECK(d && d->min_mhz == 3000 && d->max_mhz == 15000 && d->step_mhz == 500 && d->fine_mhz == 250);
    /* every limit of the chip, and the rows stay as they are */
    CHECK(d->set_max(d, 9250) == 0 && all_limits(9250) && !t->active);
    CHECK(d->set_max(d, 40000) == 0 && all_limits(15000));       /* never above the TDP in force */
    d->set_max(d, 8000);
    /* the firmware changes them with the power source: AutoTDP's value again, theirs is the original */
    firmware(12000, 22000, 18000);
    watch_for(20000);
    CHECK(all_limits(8000) && d->max_mhz == 12000);
    now_ms += 60000;
    CHECK(d->reset(d) == 0 && limits(12000, 22000, 18000) && smu_v[S_APU_SLOW_LIMIT] == 24000 && journal() == 0);
    /* a limit that is lower stays as it is: AutoTDP never raises one */
    now_ms += 60000;
    smu_v[S_STAPM_LIMIT] = 30000; smu_v[S_FAST_LIMIT] = 40000; smu_v[S_SLOW_LIMIT] = 35000;
    restart(&bk_amd);
    CHECK(d->max_mhz == 30000 && d->set_max(d, 30000) == 0 && limits(30000, 30000, 30000) && smu_v[S_APU_SLOW_LIMIT] == 24000);
    CHECK(d->set_max(d, 20000) == 0 && all_limits(20000) && d->reset(d) == 0 && limits(30000, 40000, 35000) && smu_v[S_APU_SLOW_LIMIT] == 24000);
    now_ms += 60000;
    smu_v[S_STAPM_LIMIT] = 12000; smu_v[S_FAST_LIMIT] = 22000; smu_v[S_SLOW_LIMIT] = 18000;
    restart(&bk_amd);
    /* the user's TDP is the most, also when it changes meanwhile; reset gives it back */
    set("cpu.tdp", 20000); set("cpu.tdpboost", 25000);
    CHECK(d->max_mhz == 20000);
    d->set_max(d, 11000);
    CHECK(all_limits(11000) && t->val == 20000);
    CHECK(set("cpu.tdp", 10000) == 0 && d->max_mhz == 10000 && all_limits(10000));
    d->set_max(d, 7000);
    CHECK(d->reset(d) == 0 && limits(10000, 25000, 10000));
    now_ms += 60000;
    reset("cpu.tdp"); reset("cpu.tdpboost");
    CHECK(limits(12000, 22000, 18000) && journal() == 0);
    /* ended while AutoTDP held it: the next run puts it back */
    d->set_max(d, 6000);
    restart(&bk_amd);
    CHECK(limits(12000, 22000, 18000) && smu_v[S_APU_SLOW_LIMIT] == 24000 && journal() == 0);
    now_ms += 60000;
    d->set_max(d, 6000);
    bk_amd.shutdown();
    CHECK(limits(12000, 22000, 18000) && journal() == 0);
    /* The rows say what the user or the firmware has, so that a step up never starts from what AutoTDP holds */
    ph_ctl *b = ph_ctl_find("cpu.tdpboost");
    int32_t v, w;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    now_ms += 60000;
    restart(&bk_amd);
    d->set_max(d, 5000);
    CHECK(all_limits(5000) && !t->get(t, &v) && v == 15000 && !b->get(b, &w) && w == 30000);
    set("cpu.tdp", 12000);
    CHECK(all_limits(5000) && !t->get(t, &v) && v == 12000 && !b->get(b, &w) && w == 12000);
    reset("cpu.tdp");
    /* All of the TDP: the firmware's bursts above it cost watts that no frame needs, the user's own rows count */
    CHECK(d->set_max(d, d->max_mhz) == 0 && all_limits(15000));
    set("cpu.boostplus", 5000);
    d->set_max(d, 5000);
    CHECK(d->set_max(d, d->max_mhz) == 0 && smu_v[S_STAPM_LIMIT] == 15000 && smu_v[S_FAST_LIMIT] == 20000);
    reset("cpu.boostplus");
    CHECK(d->set_max(d, 5000) == 0);
    /* the chip refuses when AutoTDP lets go: it says so, and the watch makes up for it */
    now_ms += 60000;
    sfail = 4;
    CHECK(d->reset(d) != 0 && all_limits(5000) && !t->get(t, &v) && v == 15000);
    watch_for(60000);
    CHECK(smu_clean() && journal() == 0 && d->reset(d) == 0);
    watch_for(60000);
    CHECK(!w_timer);
    d->set_max(d, 5000);
    sfail = 4;
    d->reset(d);
    CHECK(d->reset(d) == 0 && smu_clean());         /* the bursts too */
    /* no answer, and it was not done: what is found there then is no original of the firmware */
    now_ms += 60000;
    d->set_max(d, 5000);
    slost = 4;
    d->reset(d);
    watch_for(60000);
    CHECK(smu_clean() && journal() == 0);
    now_ms += 60000;
    set("cpu.tdp", 20000);
    slost = 4;
    set("cpu.tdp", 10000);
    watch_for(60000);
    now_ms += 60000;
    reset("cpu.tdp");
    CHECK(smu_clean() && journal() == 0);
    /* it refuses for an hour: asked less and less often */
    d->set_max(d, 5000);
    sfail = 1000;
    d->reset(d);
    for (int i = 0; i < 720; i++) { input_t = (DWORD)now_ms; watch_for(5000); }
    CHECK(1000 - sfail < 70 && all_limits(5000));
    sfail = 0;
    watch_for(70000);
    CHECK(smu_clean() && journal() == 0);
    /* a chip that never takes one of the limits: the others go down and back, and that is all there is to do */
    static const int one[] = { S_APU_SLOW_LIMIT, S_FAST_LIMIT, S_SLOW_LIMIT };
    for (int i = 0; i < 3; i++) {
        now_ms += 60000;
        deny = one[i];
        set("cpu.tdp", 20000);
        CHECK(d->set_max(d, 8000) == 0 && smu_v[S_STAPM_LIMIT] == 8000);
        CHECK(d->reset(d) == 0 && d->reset(d) == 0 && smu_v[S_STAPM_LIMIT] == 20000);
        deny = -1;
        reset("cpu.tdp");
        CHECK(smu_clean());
    }
    bk_amd.shutdown();
    /* no TDP known: nothing to lower */
    table = 0;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    restart(&bk_amd);
    CHECK(!ph_tdp_clk());
    set("cpu.tdp", 15000);
    CHECK(ph_tdp_clk() && d->set_max(d, 6000) == 0 && all_limits(6000) && d->reset(d) == 0 && all_limits(15000));
    reset("cpu.tdp");
    /* a chip that does not tell its limits: nothing is known until the user sets one, so nothing is lowered */
    smu_fam = AF_VANGOGH;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    lstrcpyW(g_plat.maker, L"AYANEO");
    restart(&bk_amd);
    CHECK(!ph_tdp_clk() && !d->rated && smu_clean());
    set("cpu.tdp", 9000);
    CHECK(ph_tdp_clk() == d && d->max_mhz == 9000 && !d->rated && d->set_max(d, 5000) == 0 && d->reset(d) == 0 && all_limits(9000));
    reset("cpu.tdp");
    bk_amd.shutdown();
    /* a Steam Deck has 15 W: that counts until the user sets one, and is what it goes back to */
    lstrcpyW(g_plat.maker, L"Valve");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    restart(&bk_amd);
    CHECK(ph_tdp_clk() == d && d->max_mhz == 15000 && d->rated && !t->active);
    CHECK(d->set_max(d, 7000) == 0 && all_limits(7000) && d->reset(d) == 0 && all_limits(15000));
    CHECK(d->set_max(d, 6000) == 0);
    bk_amd.shutdown();
    CHECK(all_limits(15000));
    restart(&bk_amd);
    set("cpu.tdp", 9000);
    CHECK(d->max_mhz == 9000 && !d->rated && d->set_max(d, 20000) == 0 && all_limits(9000));
    d->reset(d);
    reset("cpu.tdp");
    g_plat.maker[0] = 0;
    smu_fam = AF_PHOENIX;
    auto_on = 0;
    bk_amd.shutdown();
    windows_restarts();
    table = 1;
}

/* what an ended 1.7.0 left: 15 settings, without the core's own Curve Optimizer count in the middle */
static void test_amd_old(void)
{
    struct { uint64_t cc6; uint32_t wrote; int32_t cpb, v[30]; } j = { ~0ull, 0, 1, { 0 } };
    printf("AMD: what 1.7.0 and 1.6.0 left\n");
    for (int n = 15; n >= 11; n -= 4) {
        memcpy(smu_v, smu_factory, sizeof smu_v);
        for (int i = 0; i < 7; i++) { j.v[i] = smu_factory[i]; j.v[n + i] = 0; }
        j.wrote = 1u << S_STAPM_LIMIT | 1u << S_TCTL_TEMP;
        j.v[n + S_STAPM_LIMIT] = 9000; j.v[n + S_TCTL_TEMP] = 75;
        smu_v[S_STAPM_LIMIT] = 9000; smu_v[S_TCTL_TEMP] = 75;
        if (n == 15) { j.wrote |= 1u << 12 | 1u << 14; j.v[n + 12] = -20; smu_v[S_CO_ALL] = 0xFFFEC; j.v[14] = -1; j.v[n + 14] = 9000; }
        hwcr |= 1u << 25;
        jr_put(JR_BOOT, L"Smu", &j, (DWORD)(16 + 8 * n));
        smu_new = n == 15;
        restart(&bk_amd);
        CHECK(smu_v[S_STAPM_LIMIT] == 15000 && smu_v[S_TCTL_TEMP] == 100 && smu_v[S_CO_ALL] == 0 && hwcr == 0x0100);
        CHECK(ph_ctl_find("cpu.tdp")->def == 15000);
        bk_amd.shutdown();
        windows_restarts();
    }
    smu_new = 0;
    /* of no known length: nothing is made of it */
    jr_put(JR_BOOT, L"Smu", &j, 16 + 8 * 13);
    int n = smu_n;
    restart(&bk_amd);
    CHECK(smu_n == n);
    windows_restarts();
}

/* one highest TDP on battery, a boost that follows the TDP, and insisting */
static void test_amd_how(void)
{
    printf("AMD: what the limits are made of\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    now_ms += 60000;
    restart(&bk_amd);
    set("cpu.tdp", 20000); set("cpu.tdpboost", 12000);
    CHECK(smu_v[S_FAST_LIMIT] == 20000 && wcsstr(sub_of("cpu.tdpboost"), L"20 W is used"));
    reset("cpu.tdpboost");
    set("cpu.boostplus", 5000);
    CHECK(smu_v[S_FAST_LIMIT] == 25000 && smu_v[S_SLOW_LIMIT] == 20000);
    set("cpu.tdp", 8000);
    CHECK(limits(8000, 13000, 8000));
    set("cpu.dcmax", 10000);
    CHECK(limits(8000, 13000, 8000));
    g_plat.on_ac = 0;
    ph_apply_all(0);
    CHECK(limits(8000, 10000, 8000));
    set("cpu.tdp", 20000);                          /* a game's own */
    CHECK(all_limits(10000) && wcsstr(sub_of("cpu.tdp"), L"10 W at most") && ph_tdp_clk()->max_mhz == 10000);
    now_ms += 60000;
    reset("cpu.tdp"); reset("cpu.boostplus");
    CHECK(all_limits(10000));
    /* the charger: the firmware has set what it wants there, and that stays */
    g_plat.on_ac = 1;
    firmware(28000, 40000, 35000);
    smu_v[S_APU_SLOW_LIMIT] = 30000;
    now_ms += 60000;
    ph_apply_all(0);
    CHECK(limits(28000, 40000, 35000) && smu_v[S_APU_SLOW_LIMIT] == 30000 && journal() == 0);
    reset("cpu.dcmax");
    CHECK(limits(28000, 40000, 35000) && journal() == 0);
    /* or it has not: then what was there before goes back */
    memcpy(smu_v, smu_factory, sizeof smu_v);
    g_plat.on_ac = 0;
    now_ms += 60000;
    restart(&bk_amd);
    set("cpu.dcmax", 10000);
    CHECK(all_limits(10000));
    g_plat.on_ac = 1;
    now_ms += 60000;
    ph_apply_all(0);
    CHECK(smu_clean() && journal() == 0);
    reset("cpu.dcmax");
    /* a chip that does not tell its TDP: both wait for one */
    table = 0;
    restart(&bk_amd);
    g_plat.on_ac = 0;
    CHECK(set("cpu.dcmax", 10000) == 0 && set("cpu.boostplus", 3000) == 0 && smu_clean() && wcsstr(sub_of("cpu.dcmax"), L"once a TDP"));
    set("cpu.tdp", 6000);
    CHECK(limits(6000, 9000, 6000));
    set("cpu.tdp", 9000);
    CHECK(limits(9000, 10000, 9000));
    g_plat.on_ac = 1;
    ph_apply_all(0);
    CHECK(limits(9000, 12000, 9000));
    bk_amd.shutdown();
    windows_restarts();
    table = 1;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    /* the maker's software in a game: three tries and a rest, or no rest at all */
    now_ms += 60000;
    restart(&bk_amd);
    watch_for(60000);
    front = on_screen = 1;
    set("cpu.tdp", 9000);
    CHECK(set("cpu.keep", 1) == 0);
    toast[0] = 0;
    int ours = 0;
    for (int i = 0; i < 60; i++) { firmware(28000, 40000, 35000); watch_for(4000); ours += smu_v[S_STAPM_LIMIT] == 9000; }
    CHECK(ours >= 58 && !toast[0] && w_timer == 1000);
    watch_for(70000);
    CHECK(w_timer == 5000);
    front = on_screen = 0;                          /* on the desktop there is a rest again */
    ours = 0;
    for (int i = 0; i < 60; i++) { firmware(28000, 40000, 35000); input_t = (DWORD)now_ms; watch_for(5000); ours += smu_v[S_STAPM_LIMIT] == 9000; }
    CHECK(ours < 10 && wcsstr(toast, L"Keep my limits"));
    set("cpu.keep", 0);
    now_ms += 60000;
    reset("cpu.tdp");
    bk_amd.shutdown();
    windows_restarts();
    memcpy(smu_v, smu_factory, sizeof smu_v);
    /* cool and quiet */
    now_ms += 60000;
    restart(&bk_amd);
    CHECK(set("cpu.tctl", 40) == 0 && smu_v[S_TCTL_TEMP] == 45 && wcsstr(sub_of("cpu.tctl"), L"slower"));
    reset("cpu.tctl");
    CHECK(smu_clean());
    bk_amd.shutdown();
    watch_for(60000);
    /* a package counter where there is no table, also over its 32 bits */
    int mw = 0;
    table = 0;
    joules = 12;
    g_plat.family = 0x17;
    pkg_power = NULL;
    restart(&bk_amd);
    CHECK(pkg_power != NULL);
    if (!pkg_power) return;
    CHECK(pkg_power(&mw) != 0);
    for (int i = 0; i < 40; i++) { now_ms += 1000; CHECK(!pkg_power(&mw) && mw > 11900 && mw < 12100); }
    now_ms += 60000;
    CHECK(pkg_power(&mw) != 0);                     /* too long ago */
    bk_amd.shutdown();
    windows_restarts();
    joules = 0;
    pkg_power = NULL;
    restart(&bk_amd);
    CHECK(!pkg_power);
    g_plat.family = 0;
    table = 1;
    bk_amd.shutdown();
    windows_restarts();
}

/* ten minutes in a game: how often the timer fires, and what goes to the chip; every ms somebody else writes stapm, 0 = never */
static int wakes, sends;
static void play(int every, int stapm)
{
    uint64_t end = now_ms + 600000, next = now_ms + (uint64_t)every;
    int n = smu_n;
    for (wakes = 0; now_ms < end; wakes++) {
        uint64_t t = now_ms + w_timer;
        for (; every && next <= t; next += (uint64_t)every) { now_ms = next; firmware(stapm, stapm + 12000, stapm + 7000); }
        now_ms = t;
        ph_watch_tick(WT_TIMER);
    }
    sends = smu_n - n;
}

/* "Keep my limits in games": on battery by itself, only against a higher value, and for nothing where nobody fights */
static void test_keep(void)
{
    printf("AMD: limits held against the maker's software\n");
    ph_ctl *k = ph_ctl_find("cpu.keep");
    CHECK(k && k->type == CT_CHOICE && k->def == 2 && !lstrcmpW(k->choices[0], L"Off") && !lstrcmpW(k->choices[1], L"Always") && !lstrcmpW(k->choices[2], L"On battery"));
    int free_wakes = 0;
    /* who writes: nobody; nobody, but the chip takes no more than 28 W, or no less than 8; one higher value; one lower, on battery and on the charger */
    static const struct { int most, least, tdp, every, stapm; } c[] = {
        { 1 << 30, 0, 9000, 0, 0 }, { 28000, 0, 35000, 0, 0 }, { 1 << 30, 8000, 5000, 0, 0 }, { 1 << 30, 0, 9000, 4000, 28000 }, { 1 << 30, 0, 20000, 4000, 9000 },
    };
    for (int ac = 0; ac < 2; ac++) for (int keep = 0; keep < 3; keep++) for (int i = 0; i < PH_ARRAY(c); i++) {
        g_plat.on_ac = ac;
        memcpy(smu_v, smu_factory, sizeof smu_v);
        now_ms += 60000;
        restart(&bk_amd);
        watch_for(60000);
        front = on_screen = 1;
        smu_most = c[i].most; smu_least = c[i].least;
        set("cpu.keep", keep);
        set("cpu.tdp", c[i].tdp);
        toast[0] = 0;
        play(c[i].every, c[i].stapm);
        int on = keep == 1 || (keep == 2 && !ac);
        if (!ac && !keep) printf("  case %d, off: %d wake-ups, %d messages\n", i, wakes, sends);
        if (!ac && keep == 2) printf("  case %d, on battery: %d wake-ups, %d messages\n", i, wakes, sends);
        if (!i && !keep && !ac) free_wakes = wakes;
        if (i < 3) CHECK(wakes == free_wakes && sends < 24 && w_timer == 5000);     /* nobody fights: nothing more than without the row */
        if (!i) CHECK(!sends && all_limits(9000));
        if (i == 3) CHECK(on ? wakes > 500 && !toast[0] && w_timer == 1000 : wakes <= free_wakes && sends < 30 && wcsstr(toast, L"Keep my limits"));
        if (i == 4) CHECK(wakes <= free_wakes && sends < 30 && smu_v[S_STAPM_LIMIT] == 9000);     /* a lower one is somebody's wish */
        /* left alone on the charger; unplugged in the middle of the game, ours counts at the next look */
        if (i == 3 && ac && keep == 2) { g_plat.on_ac = 0; watch_for(5000); CHECK(smu_v[S_STAPM_LIMIT] == 9000); }
        smu_most = 1 << 30; smu_least = 0;
        reset("cpu.tdp"); reset("cpu.keep");
        front = on_screen = 0;
        bk_amd.shutdown();
        windows_restarts();
    }
    g_plat.on_ac = 1;
    memcpy(smu_v, smu_factory, sizeof smu_v);
    now_ms += 60000;
    watch_for(60000);
}

/* the fixed iGPU clock after a driver restart: let go of only where it is seen to have ended */
static void test_igpu_free(void)
{
    printf("AMD: a driver restart and the fixed iGPU clock\n");
    memcpy(smu_v, smu_factory, sizeof smu_v);
    smu_new = 1;
    now_ms += 60000;
    restart(&bk_amd);
    watch_for(60000);
    ph_set_igpu_reader(igpu_now);
    gpu_free = 0;
    ph_igpu_restart(0); ph_igpu_restart(1);
    CHECK(!loads && !smu_v[S_GFX_CLK] && !w_timer);         /* it was never used */
    set("gpu.igpufix", 1);
    ph_clk *d = ph_gpu_clk();
    d->set_max(d, 1200); d->reset(d);
    CHECK(smu_v[S_GFX_CLK] == 2800);
    /* it does not end: the highest clock again, as before */
    ph_igpu_restart(0);
    CHECK(smu_v[S_GFX_CLK] == 800 && loads == 1);
    ph_igpu_restart(1);
    CHECK(w_timer == 1000);
    watch_for(20000);
    CHECK(smu_v[S_GFX_CLK] == 2800 && journal() && wcsstr(toast, L"at 2800 MHz until sleep") && !w_timer);
    /* it does: nothing is sent any more, not on exit either */
    ph_igpu_restart(0);
    gpu_free = 1;
    ph_igpu_restart(1);
    watch_for(20000);
    CHECK(journal() == 0 && wcsstr(toast, L"its own clock"));
    smu_v[S_GFX_CLK] = 1;
    bk_amd.shutdown();
    CHECK(smu_v[S_GFX_CLK] == 1);
    /* a chip that takes no clock that low proves nothing */
    restart(&bk_amd);
    gpu_free = 0;
    gpu_low = 1000;
    set("gpu.igpufix", 1);
    d->set_max(d, 1200); d->reset(d);
    ph_igpu_restart(0);
    CHECK(smu_v[S_GFX_CLK] == 2800);
    ph_igpu_restart(1);
    watch_for(20000);
    CHECK(smu_v[S_GFX_CLK] == 2800 && journal());
    gpu_low = 0;
    /* a clock that is set meanwhile counts */
    ph_igpu_restart(0);
    gpu_free = 1;
    ph_igpu_restart(1);
    d->set_max(d, 1500);
    watch_for(20000);
    CHECK(smu_v[S_GFX_CLK] == 1500 && journal());
    d->reset(d);
    set("gpu.igpufix", 0);
    bk_amd.shutdown();
    ph_set_igpu_reader(NULL);
    smu_new = 0;
    gpu_free = 0;
    memcpy(smu_v, smu_factory, sizeof smu_v);
}

static void source(int ac) { g_plat.on_ac = ac; ph_apply_all(0); bk_amd.tick(); }      /* main.c, when the charger comes or goes */

/* where the fixed iGPU clock stands between games: at the top on the charger, at 70 % of it on battery */
static void test_igpu_rest(void)
{
    printf("AMD: the fixed iGPU clock between games\n");
    static ph_ctl rs = { .key = "radeon.restart", .label = L"Restart GPU driver", .type = CT_ACTION, .flags = CF_ADVANCED };
    ph_register_ctl(&rs);
    memcpy(smu_v, smu_factory, sizeof smu_v);
    smu_new = 1;
    g_plat.on_ac = 0;
    now_ms += 60000;
    restart(&bk_amd);
    set("gpu.igpufix", 1);
    ph_clk *d = ph_gpu_clk();
    CHECK(!smu_v[S_GFX_CLK] && (rs.flags & CF_ADVANCED) && wcsstr(sub_of("gpu.igpuclk"), L"1950 MHz on battery, 2800"));     /* not used yet */
    auto_on = 1;
    d->set_max(d, 900);
    CHECK(smu_v[S_GFX_CLK] == 900 && wcsstr(sub_of("gpu.igpufix"), L"At a fixed clock"));
    source(1); source(0);
    CHECK(smu_v[S_GFX_CLK] == 900);                             /* a game is held: AutoTDP's, whatever the charger does */
    d->reset(d);
    CHECK(smu_v[S_GFX_CLK] == 1950 && wcsstr(sub_of("gpu.igpufix"), L"At 1950 MHz. Restart GPU driver"));
    auto_on = 0;
    /* what the text names can be pressed */
    bk_amd.tick();
    CHECK(!(rs.flags & CF_ADVANCED) && smu_v[S_GFX_CLK] == 1950);
    /* the charger, and back; also while AutoTDP waits for the next game */
    for (int i = 0; i < 2; i++) {
        auto_on = i;
        source(1); CHECK(smu_v[S_GFX_CLK] == 2800 && d->rest(d) == 2800);
        source(0); CHECK(smu_v[S_GFX_CLK] == 1950 && d->rest(d) == 1950);
    }
    auto_on = 0;
    /* a clock of the user's own stays, on both; Default is the one between games again */
    set("gpu.igpuclk", 2500);
    source(1); CHECK(smu_v[S_GFX_CLK] == 2500);
    source(0); CHECK(smu_v[S_GFX_CLK] == 2500 && d->rest(d) == 2500);
    d->set_max(d, 700); d->reset(d); CHECK(smu_v[S_GFX_CLK] == 2500);
    reset("gpu.igpuclk"); CHECK(smu_v[S_GFX_CLK] == 1950);
    /* the program was ended in a game */
    d->set_max(d, 500);
    restart(&bk_amd);
    CHECK(smu_v[S_GFX_CLK] == 1950 && journal());
    source(1); CHECK(smu_v[S_GFX_CLK] == 2800);
    /* sleep ends it, and nothing brings it back by itself */
    bk_amd.resume();
    smu_v[S_GFX_CLK] = 0;
    source(0);
    CHECK(!smu_v[S_GFX_CLK] && (rs.flags & CF_ADVANCED) && journal() == 0);
    /* at the exit it is the highest: nobody is there to raise it on the charger */
    set("gpu.igpufix", 1);
    d->set_max(d, 800); d->reset(d); CHECK(smu_v[S_GFX_CLK] == 1950);
    bk_amd.shutdown();
    CHECK(smu_v[S_GFX_CLK] == 2800 && journal() == 0);
    reset("gpu.igpufix");
    g_plat.on_ac = 1;
    smu_new = 0;
    memcpy(smu_v, smu_factory, sizeof smu_v);
}

/* which chips have a count per core, and what goes out for core 10 of one with two blocks */
static void test_co_cores(void)
{
    static const struct { int fam, n, hybrid, rows, last; } c[] = {
        { AF_STRIX, 12, 1, 12, 0xB }, { AF_STRIX, 8, 1, 0, 0 }, { AF_KRACKAN, 8, 1, 8, 7 }, { AF_KRACKAN, 6, 1, 0, 0 },
        { AF_STRIXHALO, 16, 0, 16, 0x107 }, { AF_DRAGON, 8, 0, 8, 7 }, { AF_DRAGON, 12, 0, 0, 0 }, { AF_FIRE, 16, 0, 16, 0x107 },
        { AF_PHOENIX, 8, 0, 8, 7 }, { AF_PHOENIX, 8, 1, 0, 0 }, { AF_VANGOGH, 4, 0, 4, 3 },
    };
    printf("AMD: Curve Optimizer per core\n");
    int nc = g_plat.ncores, hy = g_plat.hybrid;
    smu_new = 1;
    for (int i = 0; i < PH_ARRAY(c); i++) {
        char k[16];
        smu_fam = c[i].fam; g_plat.ncores = c[i].n; g_plat.hybrid = c[i].hybrid;
        restart(&bk_amd);
        snprintf(k, sizeof k, "cpu.co%d", c[i].rows);
        co_last = -1;
        if (c[i].rows) { CHECK(set(k, -7) == 0 && co_last == c[i].last && co_val == -7); reset(k); }
        else { CHECK(set("cpu.co", -7) == 0 && co_last == -1); reset("cpu.co"); }
        bk_amd.shutdown();
        CHECK(journal() == 0);
    }
    CHECK(!co_junk);
    smu_fam = AF_PHOENIX; g_plat.ncores = nc; g_plat.hybrid = hy;
    smu_new = 0;
    memcpy(smu_v, smu_factory, sizeof smu_v);
}

static const GUID EPP0 = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63 } },
                  EPP1 = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x64 } },
                  MIN0 = { 0x0cc5b647, 0xc1df, 0x4637, { 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83 } },
                  MAX0 = { 0xea062031, 0x0e34, 0x4ff1, { 0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x28 } },
                  FREQ0 = { 0x75b0ae3f, 0xbce0, 0x45a7, { 0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x00 } },
                  FREQ1 = { 0x75b0ae3f, 0xbce0, 0x45a7, { 0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x01 } },
                  BOOSTM = { 0xbe337238, 0x0d82, 0x4146, { 0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7 } },
                  HIBER = { 0x9d7815a6, 0x7ee4, 0x497e, { 0x88, 0x88, 0x51, 0x5a, 0x05, 0xf0, 0x23, 0x64 } },
                  HINT = { 0x619b7505, 0x003b, 0x4e82, { 0xb7, 0xa6, 0x4d, 0xd2, 0x9c, 0x30, 0x09, 0x71 } },
                  LATEPP = { 0x4b70f900, 0xcdd9, 0x4e66, { 0xaa, 0x26, 0xae, 0x84, 0x17, 0xf9, 0x81, 0x73 } },
                  LATEPP1 = { 0x4b70f900, 0xcdd9, 0x4e66, { 0xaa, 0x26, 0xae, 0x84, 0x17, 0xf9, 0x81, 0x74 } },
                  INCTHR = { 0x06cadf0e, 0x64ed, 0x448a, { 0x89, 0x27, 0xce, 0x7b, 0xf9, 0x0e, 0xb3, 0x5d } },
                  THRMAX = { 0xbc5038f7, 0x23e0, 0x4960, { 0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec } };

typedef struct { GUID scheme, sub, set; DWORD ac, dc; } jrec;       /* as 1.5.0 had it */

/* the CPU max clock row of autotdp.c */
static int set_cpumax(ph_ctl *c, int32_t v) { ph_clk *d = ph_cpu_clk(); return v > 0 ? d->set_max(d, v) : d->reset(d); }
static ph_ctl cpumax = { .key = "auto.cpumax", .type = CT_SLIDER, .max = 6000, .step = 100, .set = set_cpumax };

/* ended with values in the power plan: the next run has the journal and what Windows holds */
static void killed(void)
{
    static rval r[NRV];
    static wchar_t k[NRK][200];
    int u[NRK], n = npv;
    GUID m[2] = { mode[0], mode[1] };
    static BYTE p[sizeof pv];
    memcpy(r, rv, sizeof r); memcpy(k, rkey, sizeof k); memcpy(u, rk_used, sizeof u); memcpy(p, pv, sizeof p);
    bk_winpower.shutdown();
    memcpy(rv, r, sizeof r); memcpy(rkey, k, sizeof k); memcpy(rk_used, u, sizeof u); memcpy(pv, p, sizeof p);
    npv = n;
    memcpy(mode, m, sizeof m);
}

static void test_plan(void)
{
    printf("power plan\n");
    /* the old journal, which any program could write: one real entry, one of another setting, one out of range */
    static const GUID bad = { 0x12345678, 1, 2, { 3 } };
    jrec j[3] = { { plan, GUID_SUB_PROCESSOR_, EPP0, 40, 60 }, { plan, bad, bad, 1, 1 }, { plan, GUID_SUB_PROCESSOR_, MAX0, 100, 4000 } };
    reg_set_bin(HKEY_CURRENT_USER, L"Software\\PhawxON", L"PowerRestore", j, sizeof j);
    pw(&bad); pw(&MAX0);
    CHECK(bk_winpower.init() == 0);
    CHECK(pw(&EPP0)[0] == 40 && pw(&EPP0)[1] == 60 && pw(&bad)[0] == 0 && pw(&MAX0)[1] == 100);
    CHECK(key_find(HKEY_CURRENT_USER, L"Software\\PhawxON", 0, 0) < 0 && journal() == 0);
    /* the EPP of all cores is still set after that of the P-cores went back, and the E-cores keep theirs */
    set("cpu.epp_p", 20); set("cpu.epp_e", 60); set("power.epp", 80);
    CHECK(pw(&EPP0)[0] == 60 && pw(&EPP1)[0] == 20);
    reset("cpu.epp_p");
    CHECK(pw(&EPP1)[0] == 80 && pw(&EPP0)[0] == 60);
    reset("cpu.epp_e"); reset("power.epp");
    CHECK(pw(&EPP0)[0] == 40 && pw(&EPP0)[1] == 60 && pw(&EPP1)[0] == 33);
    set("cpu.cores_e", 2); set("cpu.parkmin", 30);
    reset("cpu.cores_e");
    CHECK(pw(&MAX0)[0] == 100 && pw(&MIN0)[0] == 30);
    int32_t v;
    ph_ctl *c = ph_ctl_find("cpu.cores_e");
    CHECK(c->get(c, &v) == 0 && v == 4);                                /* "Default (4 of 4)" at once */
    /* a clock cap set through AutoTDP's domain leaves with it */
    ph_clk *d = ph_cpu_clk();
    set("cpu.cores_e", 3);
    d->set_max(d, 1500);
    CHECK(pw(&FREQ0)[0] == 1500);
    d->reset(d);
    CHECK(pw(&FREQ0)[0] == 0 && pw(&MAX0)[0] == 75);
    reset("cpu.cores_e"); reset("cpu.parkmin");
    CHECK(pw(&MAX0)[0] == 100 && pw(&MIN0)[0] == 10 && journal() == 0);
    /* the CPU max clock is still in force after a row on the same setting went back */
    ph_register_ctl(&cpumax);
    set("auto.cpumax", 2000); set("cpu.freqcap_p", 2500); set("cpu.freqcap", 3000);
    CHECK(pw(&FREQ0)[0] == 2000 && pw(&FREQ1)[0] == 2000);       /* the lower of the two, whichever came last */
    set("cpu.freqcap", 1500);
    CHECK(pw(&FREQ0)[0] == 1500 && pw(&FREQ1)[0] == 2000);
    set("auto.cpumax", 1800);
    CHECK(pw(&FREQ0)[0] == 1500 && pw(&FREQ1)[0] == 1800);
    ph_apply_all(0);
    CHECK(pw(&FREQ0)[0] == 1500 && pw(&FREQ1)[0] == 1800);
    /* they are ceilings for AutoTDP too, each for its kind of core */
    auto_on = 1;
    d->set_max(d, 1700);
    CHECK(pw(&FREQ0)[0] == 1500 && pw(&FREQ1)[0] == 1700);
    d->set_max(d, 1200);
    CHECK(pw(&FREQ0)[0] == 1200 && pw(&FREQ1)[0] == 1200);
    auto_on = 0;
    ph_apply_all(0);
    CHECK(pw(&FREQ0)[0] == 1500 && pw(&FREQ1)[0] == 1800);
    set("auto.cpumax", 2000); set("cpu.freqcap", 3000);
    reset("cpu.freqcap");
    CHECK(pw(&FREQ0)[0] == 2000 && pw(&FREQ1)[0] == 2000);
    reset("cpu.freqcap_p");
    CHECK(pw(&FREQ1)[0] == 2000);
    reset("auto.cpumax");
    CHECK(pw(&FREQ0)[0] == 0 && pw(&FREQ1)[0] == 0 && journal() == 0);
    /* the plan is switched under a clock cap: it leaves every plan, but not what a row set in one */
    static const GUID plan_b = { 0xbbbbbbbb, 0, 0, { 0 } };
    const GUID plan_a = plan;
    set("cpu.freqcap_p", 2500);
    d->set_max(d, 1500);
    plan = plan_b;
    d->set_max(d, 1500);
    d->reset(d);
    CHECK(pws(&plan_a, &FREQ0)[0] == 0 && pws(&plan_b, &FREQ0)[0] == 0 && pws(&plan_b, &FREQ1)[0] == 2500);
    d->reset(d);
    plan = plan_a;
    reset("cpu.freqcap_p");
    CHECK(pws(&plan_a, &FREQ1)[0] == 0 && pws(&plan_b, &FREQ1)[0] == 0 && journal() == 0);
    /* ended, and the user changes one of the values in Windows: only that one is theirs */
    set("power.boost", 3); set("power.maxstate", 50); set("cpu.cores_e", 2);
    d->set_max(d, 1500);
    d->set_max(d, 1400);
    killed();
    pw(&BOOSTM)[0] = 4;
    restart(&bk_winpower);
    CHECK(pw(&BOOSTM)[0] == 4 && pw(&BOOSTM)[1] == 0 && pw(&THRMAX)[0] == 0 && pw(&MAX0)[0] == 100 && pw(&FREQ0)[0] == 0 && journal() == 0);
}

/* choosing the plan itself */
static void test_choose(void)
{
    ph_ctl *p = ph_ctl_find("power.plan");
    int32_t v;
    printf("choosing a power plan\n");
    restart(&bk_winpower);
    CHECK(p->flags & CF_HIDDEN);                                /* one plan: nothing to choose */
    nplans = 3;
    p->flags &= (uint16_t)~CF_HIDDEN;
    p->step = 0; p->min = 0;
    restart(&bk_winpower);
    ph_watch_plan();
    CHECK(!(p->flags & CF_HIDDEN) && p->max == 2 && p->def == 0 && p->by_name);
    CHECK(!wcscmp(p->choices[1], L"Quiet") && !wcscmp(p->choices[2], L"Quiet 2"));
    /* the rows' values go along, and all of it goes back */
    pw(&BOOSTM)[0] = pw(&BOOSTM)[1] = 2;
    pws(&PLANS[1], &BOOSTM)[0] = pws(&PLANS[1], &BOOSTM)[1] = 1;
    set("power.boost", 3);
    CHECK(set("power.plan", 1) == 0 && IsEqualGUID(&plan, &PLANS[1]) && !p->get(p, &v) && v == 1);
    CHECK(pws(&PLANS[0], &BOOSTM)[0] == 2 && pws(&PLANS[1], &BOOSTM)[0] == 3);
    set("power.plan", 2);
    reset("power.plan");
    CHECK(IsEqualGUID(&plan, &PLANS[0]) && pw(&BOOSTM)[0] == 3 && pws(&PLANS[1], &BOOSTM)[0] == 1);
    set("power.plan", 1);
    bk_winpower.shutdown();
    CHECK(IsEqualGUID(&plan, &PLANS[0]) && pw(&BOOSTM)[0] == 2 && pws(&PLANS[1], &BOOSTM)[0] == 1 && journal() == 0);
    /* a profile without one: the row went to Default on its own */
    p->active = 0;
    set("power.plan", 1);
    p->active = 0;
    bk_winpower.tick();
    CHECK(IsEqualGUID(&plan, &PLANS[0]) && journal() == 0);
    /* ended: the next run puts it back */
    reset("power.boost");
    set("power.plan", 1);
    killed();
    plan = PLANS[1];
    restart(&bk_winpower);
    CHECK(IsEqualGUID(&plan, &PLANS[0]) && journal() == 0);
    /* another program switches: that one stays, and is what Default goes back to after the next choice */
    set("power.plan", 1);
    plan = PLANS[2];
    reset("power.plan");
    CHECK(IsEqualGUID(&plan, &PLANS[2]) && journal() == 0);
    set("power.plan", 1);
    bk_winpower.shutdown();
    CHECK(IsEqualGUID(&plan, &PLANS[2]) && journal() == 0);
    p->active = 0;
    plan = PLANS[0];
    nplans = 1;
}

/* the power mode's own value counts where it has one, and another plan or mode takes the rows along */
static void test_moves(void)
{
    static const GUID plan_b = { 0xbbbbbbbb, 0, 0, { 0 } }, PERF = { 0xded574b5, 0x45a0, 0x4f42, { 0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38 } };
    const GUID plan_a = plan;
    int32_t v;
    ph_ctl *e = ph_ctl_find("power.epp");
    printf("power modes and plans\n");
    win11 = 1;
    mode[0] = EFF; mode[1] = (GUID){ 0 };
    restart(&bk_winpower);
    ph_watch_plan();                                            /* Windows calls once when it is asked to */
    pw(&EPP0)[0] = pw(&EPP0)[1] = pw(&EPP1)[0] = pw(&EPP1)[1] = 33;
    CHECK(e->get(e, &v) == 0 && v == 70);                       /* what counts now, not what the plan has */
    set("power.epp", 20); set("cpu.cores_e", 2);
    CHECK(pw(&EPP0)[0] == 20 && pws(&EFF, &EPP0)[0] == 20 && pws(&EFF, &EPP1)[0] == 20 && !e->sub);
    CHECK(pw(&MAX0)[0] == 50);
    reset("power.epp");
    CHECK(pw(&EPP0)[0] == 33 && pws(&EFF, &EPP0)[0] == 70 && pws(&EFF, &EPP0)[1] == 70);
    /* AutoTDP's writes too */
    wp_set_epp(-1, 0);
    CHECK(pw(&EPP0)[0] == 0 && pws(&EFF, &EPP0)[0] == 0);
    bk_winpower.shutdown();
    CHECK(pw(&EPP0)[0] == 33 && pws(&EFF, &EPP0)[0] == 70 && pw(&MAX0)[0] == 100 && journal() == 0);
    /* ended: the next run gives the mode its value back */
    set("power.epp", 20);
    killed();
    CHECK(pws(&EFF, &EPP0)[0] == 20);
    restart(&bk_winpower);
    CHECK(pw(&EPP0)[0] == 33 && pws(&EFF, &EPP0)[0] == 70 && journal() == 0);
    /* another mode is chosen in Windows */
    set("power.epp", 20);
    mode[0] = PERF;
    ph_watch_plan();
    CHECK(pws(&EFF, &EPP0)[0] == 70 && pws(&PERF, &EPP0)[0] == 20 && pw(&EPP0)[0] == 20);
    mode[0] = (GUID){ 0 };
    ph_watch_plan();
    CHECK(pws(&PERF, &EPP0)[0] == 70 && pw(&EPP0)[0] == 20);
    /* a mode that keeps its own value: the row says so */
    deaf = 1;
    mode[0] = EFF;
    ph_watch_plan();
    wp_commit();
    CHECK(e->sub != NULL);
    /* Windows calls after each write, too: that must not start another one */
    int k = plan_sets;
    ph_watch_plan();
    wp_commit();
    CHECK(plan_sets == k);
    deaf = 0;
    set("power.epp", 20);
    CHECK(e->sub == NULL && pws(&EFF, &EPP0)[0] == 20);
    /* another plan is active: the old one gets its values back */
    set("power.hibernate", 7200);
    set("cpu.cores_e", 2);
    plan = plan_b;
    ph_watch_plan();
    CHECK(pws(&plan_a, &EPP0)[0] == 33 && pws(&plan_a, &MAX0)[0] == 100 && pws(&plan_a, &HIBER)[0] == 0);
    CHECK(pws(&plan_b, &EPP0)[0] == 20 && pws(&plan_b, &MAX0)[0] == 50 && pws(&plan_b, &HIBER)[0] == 7200);
    plan = plan_a;
    ph_watch_plan();
    CHECK(pws(&plan_b, &EPP0)[0] == 33 && pws(&plan_b, &HIBER)[0] == 0 && pw(&EPP0)[0] == 20 && pw(&HIBER)[1] == 7200);
    reset("cpu.cores_e"); reset("power.hibernate"); reset("power.epp");
    CHECK(pw(&EPP0)[0] == 33 && journal() == 0);
    /* the CPU max clock goes along too, and the lower of it and a cap of its own counts there too */
    set("auto.cpumax", 2000); set("cpu.freqcap", 3000);
    plan = plan_b;
    ph_watch_plan();
    CHECK(pw(&FREQ0)[0] == 2000 && pw(&FREQ1)[0] == 2000 && pws(&plan_a, &FREQ0)[0] == 0);
    plan = plan_a;
    ph_watch_plan();
    CHECK(pw(&FREQ0)[0] == 2000 && pw(&FREQ1)[0] == 2000 && pws(&plan_b, &FREQ0)[0] == 0);
    reset("cpu.freqcap"); reset("auto.cpumax");
    CHECK(pw(&FREQ0)[0] == 0 && journal() == 0);
    /* what AutoTDP holds is its own to put back first (plan_check, at most 2 s later) */
    auto_on = auto_epp = 1;
    wp_set_epp(-1, 0);
    plan = plan_b;
    ph_watch_plan();
    CHECK(pws(&plan_a, &EPP0)[0] == 0 && plan_timer);
    pws(&plan_a, &EPP0)[0] = pws(&plan_a, &EPP0)[1] = 45;       /* the user's row, as AutoTDP found it at its start */
    now_ms += 4000;
    ph_watch_tick(WT_PLAN);
    CHECK(pws(&plan_a, &EPP0)[0] == 33 && !plan_timer);
    plan = plan_a;
    ph_watch_plan();
    auto_on = auto_epp = 0;
    wp_write_owned(&GUID_SUB_PROCESSOR_, &EPP0, 33, 33, e);     /* pw_restore: the row's again, which is at Default */
    wp_write_owned(&GUID_SUB_PROCESSOR_, &EPP1, 33, 33, e);
    wp_commit();
    CHECK(pw(&EPP0)[0] == 33 && pws(&EFF, &EPP0)[0] == 70 && journal() == 0);
    /* input and app starts under AutoTDP. The hint's EPP is the one in force, never the 0 that asks for speed */
    pw(&HINT)[0] = 99;
    wp_latency_hint(1);
    CHECK(pw(&HINT)[0] == 0 && pw(&LATEPP)[0] == 70 && pw(&LATEPP)[1] == 70);       /* the power mode's own 70 counts */
    wp_set_epp(-1, 50); CHECK(pw(&LATEPP)[0] == 50 && pw(&LATEPP1)[1] == 50);
    wp_set_epp(-1, 80); CHECK(pw(&LATEPP)[0] == 80 && pw(&LATEPP1)[1] == 80);
    wp_latency_hint(0);
    CHECK(pw(&HINT)[0] == 99 && pw(&LATEPP)[0] == 0 && pw(&LATEPP1)[1] == 0);
    wp_write_owned(&GUID_SUB_PROCESSOR_, &EPP0, 33, 33, e); wp_write_owned(&GUID_SUB_PROCESSOR_, &EPP1, 33, 33, e); wp_commit();
    CHECK(journal() == 0);
    /* Windows' own profile has another EPP than the plan: the row says so once that is seen twice, and no longer than it is so */
    wchar_t b[96];
    set("power.epp", 50); e->sub = NULL; gm_asked = 0;
    wp_epp_seen(0); CHECK(!e->sub && !gm_asked); wp_epp_seen(50); wp_epp_seen(0); CHECK(!e->sub);
    wp_epp_seen(1); CHECK(e->sub && gm_asked == 1); e->sub(e, b, 96); CHECK(wcsstr(b, L"Game Mode puts 1 %")); wp_epp_seen(20); e->sub(e, b, 96); CHECK(wcsstr(b, L"used 20 %"));
    wp_epp_seen(45); CHECK(!e->sub && gm_asked == 1);
    reset("power.epp");
    set("power.lathint_perf", 50);
    wp_latency_hint(1);
    CHECK(pw(&HINT)[0] == 50);
    wp_latency_hint(0);
    reset("power.lathint_perf");
    CHECK(pw(&HINT)[0] == 99 && journal() == 0);
    /* the calm set: whole, but for what has a row of its own, and gone with one press */
    pw(&BOOSTM)[0] = pw(&BOOSTM)[1] = 2; pw(&INCTHR)[0] = 30; pw(&INCTHR)[1] = 60;
    set("power.boost", 4);
    set("power.calm", 1);
    CHECK(pw(&BOOSTM)[0] == 4 && pw(&INCTHR)[0] == 90 && pw(&INCTHR)[1] == 90 && pw(&HINT)[0] == 0);
    reset("power.boost");
    CHECK(pw(&BOOSTM)[0] == 3);
    wp_latency_hint(1); wp_latency_hint(0);
    CHECK(pw(&HINT)[0] == 0);
    set("power.calm", 0);
    CHECK(pw(&BOOSTM)[0] == 2 && pw(&INCTHR)[0] == 30 && pw(&INCTHR)[1] == 60 && pw(&HINT)[0] == 99 && journal() == 0);
    set("power.calm", 1);
    reset("power.calm");
    CHECK(pw(&BOOSTM)[0] == 2 && pw(&INCTHR)[1] == 60 && journal() == 0);
    bk_winpower.shutdown();
    win11 = 0;
    mode[0] = mode[1] = (GUID){ 0 };
}

/* a sleeping PC is unplugged without Phawx ON: both values are in the plan */
static void test_sources(void)
{
    ph_ctl *h = ph_ctl_find("power.hibernate");
    printf("sleep rows for the charger and the battery\n");
    restart(&bk_winpower);
    pw(&HIBER)[0] = 0; pw(&HIBER)[1] = 10800;
    CHECK((h->flags & CF_PROFILE) && h->two_src);
    /* a value for the battery only: the charger's stays Windows' own */
    h->dc = 1; h->dc_val = 3600;
    wp_sources(h);
    CHECK(pw(&HIBER)[0] == 0 && pw(&HIBER)[1] == 3600);
    wp_commit();
    CHECK(pw(&HIBER)[1] == 3600);
    set("power.hibernate", 7200);
    CHECK(pw(&HIBER)[0] == 7200 && pw(&HIBER)[1] == 3600);
    reset("power.hibernate");
    wp_sources(h);
    CHECK(pw(&HIBER)[0] == 0 && pw(&HIBER)[1] == 3600);
    /* from the settings file, or a game's profile: the tick after ph_apply_all */
    h->dc_val = 1800;
    bk_winpower.tick();
    CHECK(pw(&HIBER)[0] == 0 && pw(&HIBER)[1] == 1800);
    h->dc = 0;
    bk_winpower.tick();
    CHECK(pw(&HIBER)[0] == 0 && pw(&HIBER)[1] == 10800 && journal() == 0);
    /* the SSD's deeper sleep and its power limit, and the sleep after a wake-up that nobody made */
    static const struct { const char *key; GUID g; int v; } r[] = {
        { "power.nvmeidle2", { 0xd3d55efd, 0xc1ff, 0x424e, { 0x9d, 0xc3, 0x44, 0x1b, 0xe7, 0x83, 0x30, 0x10 } }, 500 },
        { "power.nvmelat2", { 0xdbc9e238, 0x6de9, 0x49e3, { 0x92, 0xcd, 0x8c, 0x2b, 0x49, 0x46, 0xb4, 0x72 } }, 200 },
        { "power.diskmax", { 0x51dea550, 0xbb38, 0x4bc4, { 0x99, 0x1b, 0xea, 0xcf, 0x37, 0xbe, 0x5e, 0xc8 } }, 50 },
        { "power.unattend", { 0x7bc4a2f9, 0xd8fc, 0x4469, { 0xb0, 0x7b, 0x33, 0xeb, 0x78, 0x5a, 0xac, 0xa0 } }, 60 },
        { "power.devidle", { 0x4faab71a, 0x92e5, 0x4726, { 0xb5, 0x31, 0x22, 0x45, 0x59, 0x67, 0x2d, 0x19 } }, 1 },
    };
    for (int i = 0; i < PH_ARRAY(r); i++) {
        DWORD was = pw(&r[i].g)[1];
        CHECK(set(r[i].key, r[i].v) == 0 && (int)pw(&r[i].g)[0] == r[i].v && (int)pw(&r[i].g)[1] == r[i].v);
        reset(r[i].key);
        CHECK(pw(&r[i].g)[1] == was && journal() == 0);
    }
    /* one value for both, as before */
    set("power.hibernate", 7200);
    CHECK(pw(&HIBER)[0] == 7200 && pw(&HIBER)[1] == 7200);
    reset("power.hibernate");
    CHECK(pw(&HIBER)[0] == 0 && pw(&HIBER)[1] == 10800 && journal() == 0);
    bk_winpower.shutdown();
}

/* "Fix standby drain": its settings are those of rows at Default; a row of the user's own is stronger */
static int fix_set(ph_ctl *c, int32_t on) { if (on) c->active = 1; return wp_standby(c, on); }
static ph_ctl fix = { .key = "sleep.fix", .label = L"Fix", .type = CT_TOGGLE, .page = PG_SLEEP, .order = 11, .set = fix_set };
static void test_standby(void)
{
    static const GUID NET = { 0xf15576e8, 0x98b7, 0x4186, { 0xb9, 0x44, 0xea, 0xfa, 0x66, 0x44, 0x02, 0xd9 } },
                      USB = { 0xd4e98f31, 0x5ffe, 0x4ce1, { 0xbe, 0x31, 0x1b, 0x38, 0xb3, 0x84, 0xc0, 0x09 } },
                      HYB = { 0x94ac6d29, 0x73ce, 0x41a6, { 0x80, 0x9f, 0x63, 0x63, 0xba, 0x21, 0xb4, 0x7e } },
                      UNA = { 0x7bc4a2f9, 0xd8fc, 0x4469, { 0xb0, 0x7b, 0x33, 0xeb, 0x78, 0x5a, 0xac, 0xa0 } };
    ph_ctl *h = ph_ctl_find("power.hibernate");
    printf("less drain while asleep, in one switch\n");
    ph_register_ctl(&fix);
    pw(&HIBER)[0] = 0; pw(&HIBER)[1] = 10800;
    pw(&NET)[0] = 1; pw(&NET)[1] = 2; pw(&USB)[0] = 2; pw(&USB)[1] = 2; pw(&HYB)[0] = 1; pw(&HYB)[1] = 1; pw(&UNA)[0] = 30; pw(&UNA)[1] = 120;
    restart(&bk_winpower);
    set("sleep.fix", 1); wp_commit();
#define V(g, a, b) (pw(&g)[0] == (a) && pw(&g)[1] == (b))
    CHECK(V(HIBER, 0, 3600) && V(NET, 0, 0) && V(USB, 2, 3) && V(HYB, 1, 1) && V(UNA, 30, 60));
    ph_apply_all(0); CHECK(V(HIBER, 0, 3600) && V(NET, 0, 0));
    /* a row set under it, and back at Default */
    set("power.hibernate", 7200); CHECK(V(HIBER, 7200, 7200)); wp_commit(); ph_apply_all(0); CHECK(V(HIBER, 7200, 7200));
    reset("power.hibernate"); CHECK(V(HIBER, 0, 3600));
    /* one for the battery only, chosen before the switch was used */
    set("sleep.fix", 0); CHECK(V(HIBER, 0, 10800) && V(NET, 1, 2) && V(USB, 2, 2) && V(UNA, 30, 120) && journal() == 0);
    h->dc = 1; h->dc_val = 1800; wp_sources(h); set("sleep.fix", 1); CHECK(V(HIBER, 0, 1800) && V(NET, 0, 0));
    h->dc = 0; bk_winpower.tick(); reset("sleep.fix"); CHECK(V(HIBER, 0, 10800) && V(NET, 1, 2) && journal() == 0);
    /* a sleep that is shorter already is not made longer */
    pw(&HIBER)[1] = 900; set("sleep.fix", 1); CHECK(V(HIBER, 0, 900)); reset("sleep.fix"); pw(&HIBER)[1] = 10800;
    /* ended: the next start gives it all back */
    set("sleep.fix", 1); killed(); fix.active = 0; restart(&bk_winpower); CHECK(V(HIBER, 0, 10800) && V(NET, 1, 2) && V(USB, 2, 2) && journal() == 0);
    /* no hibernation; the old kind of sleep */
    no_hiber = 1; set("sleep.fix", 1); CHECK(V(HIBER, 0, 10800) && V(NET, 0, 0)); reset("sleep.fix"); no_hiber = 0;
    CHECK(ph_sleep_caps() & PC_HIBER); reduced = 1; CHECK((ph_sleep_caps() & (PC_HIBER | PC_REDUCED)) == PC_REDUCED); reduced = 0;
    no_aoac = 1; no_s3 = 0; set("sleep.fix", 1); CHECK(V(HIBER, 0, 3600) && V(NET, 1, 2) && V(HYB, 1, 0)); reset("sleep.fix"); no_aoac = 0; no_s3 = 1;
    wchar_t b[32]; h->fmt(h, 0, b, 32); CHECK(!wcscmp(b, L"Windows decides")); no_aoac = 1; h->fmt(h, 0, b, 32); CHECK(!wcscmp(b, L"Never")); no_aoac = 0;
    CHECK(journal() == 0);
}

static void ac(int on) { g_plat.on_ac = on; ph_ctl *c = ph_ctl_find("power.mode"); if (c->active) c->set(c, c->val); wp_commit(); }

static void test_mode(void)
{
    printf("power mode per power source\n");
    /* before Windows 11: the source that is not in use waits */
    mode[1] = EFF;
    set("power.mode", 2);
    ac(0);
    CHECK(mode[0].Data1 == 0xded574b5 && mode[1].Data1 == 0xded574b5);
    reset("power.mode");
    CHECK(IsEqualGUID(&mode[1], &EFF) && mode[0].Data1 == 0xded574b5 && journal() == 1);
    ac(1);
    CHECK(mode[0].Data1 == 0 && journal() == 0);
    /* the user's own choice since then is the original the next time */
    mode[0] = EFF;
    set("power.mode", 2);
    reset("power.mode");
    CHECK(IsEqualGUID(&mode[0], &EFF));
    /* exit on battery, the next run on the charger */
    mode[0] = (GUID){ 0 };
    set("power.mode", 2);
    ac(0);
    bk_winpower.shutdown();
    CHECK(IsEqualGUID(&mode[1], &EFF) && journal() == 1);
    g_plat.on_ac = 1;
    restart(&bk_winpower);
    CHECK(mode[0].Data1 == 0 && IsEqualGUID(&mode[1], &EFF) && journal() == 0);
    /* the same, but the user picks another plugged-in mode before that run */
    set("power.mode", 2);
    ac(0);
    bk_winpower.shutdown();
    g_plat.on_ac = 1;
    mode[0] = EFF;
    restart(&bk_winpower);
    CHECK(IsEqualGUID(&mode[0], &EFF) && journal() == 0);
    /* battery saver shows another mode than the one that is set: that is no choice */
    mode[0] = (GUID){ 0 };
    set("power.mode", 2);
    killed();
    saver = 1;
    restart(&bk_winpower);
    saver = 0;
    CHECK(mode[0].Data1 == 0 && journal() == 0);
    bk_winpower.shutdown();
}

#define VKM L"SOFTWARE\\Microsoft\\Input\\Settings\\ControllerProcessor\\ControllerToVKMapping"
#define GB L"Software\\Microsoft\\GameBar"
#define MM L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"
#define GFX L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers"

static void test_tweaks(void)
{
    printf("Windows switches\n");
    g_plat.ncores = 8;
    g_plat.nlogical = 16;
    reg_set_dword(HKEY_LOCAL_MACHINE, GFX, L"HwSchMode", 1);
    CHECK(bk_tweaks.init() == 0);
    /* Microsoft says nothing about AMD there; what an earlier version did can still be undone */
    g_plat.vendor = VENDOR_AMD;
    CHECK(!ph_ctl_find("sys.nosmt"));
    reg_set_dword(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride", 8264);
    restart(&bk_tweaks);
    CHECK(ph_ctl_find("sys.nosmt"));
    reg_del_value(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride");
    g_plat.vendor = VENDOR_INTEL;
    restart(&bk_tweaks);
    ph_ctl *p = ph_ctl_find("sys.padkeys");
    CHECK(p && set("sys.padkeys", 0) == 0 && dw(HKEY_LOCAL_MACHINE, VKM, L"Enabled") == 0);
    reset("sys.padkeys");
    CHECK(dw(HKEY_LOCAL_MACHINE, VKM, L"Enabled") == -1 && journal() == 0);
    ph_ctl *g = ph_ctl_find("sys.gamemode"), *h = ph_ctl_find("sys.hags");
    /* a value that was not there is removed again */
    CHECK(set("sys.gamemode", 0) == 0 && dw(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled") == 0);
    reset("sys.gamemode");
    CHECK(dw(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled") == -1 && journal() == 0);
    /* the Guide button and Game Bar; the clock in UTC is only there or not there */
    CHECK(set("sys.guidebar", 0) == 0 && dw(HKEY_CURRENT_USER, GB, L"UseNexusForGameBarEnabled") == 0);
    reset("sys.guidebar");
    CHECK(dw(HKEY_CURRENT_USER, GB, L"UseNexusForGameBarEnabled") == -1);
#define TZ L"SYSTEM\\CurrentControlSet\\Control\\TimeZoneInformation"
    CHECK(set("sys.utc", 1) == 0 && dw(HKEY_LOCAL_MACHINE, TZ, L"RealTimeIsUniversal") == 1);
    reset("sys.utc");
    CHECK(dw(HKEY_LOCAL_MACHINE, TZ, L"RealTimeIsUniversal") == -1 && journal() == 0);
    ph_ctl *ms = ph_ctl_find("sys.nomodernstandby");
    CHECK(ms && ms->page == PG_SLEEP && (ms->desc && wcsstr(ms->desc, L"no other kind of sleep")));      /* the question says what can happen */
    /* on exit it goes back and stays saved; what needs a Windows restart stays, and can be undone in a later run */
    set("sys.gamemode", 0);
    set("sys.hags", 1);
    CHECK(!(g->flags & CF_NOSAVE) && (h->flags & CF_NOSAVE) && h->sub);
    if (bk_tweaks.shutdown) bk_tweaks.shutdown();
    CHECK(dw(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled") == -1 && dw(HKEY_LOCAL_MACHINE, GFX, L"HwSchMode") == 2);
    restart(&bk_tweaks);
    CHECK(h->active && h->val == 1 && !g->active);
    reset("sys.hags");
    CHECK(dw(HKEY_LOCAL_MACHINE, GFX, L"HwSchMode") == 1 && journal() == 0);
    /* changed in Windows since: that one is the user's */
    set("sys.gamemode", 0);
    reg_set_dword(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled", 1);
    reset("sys.gamemode");
    CHECK(dw(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled") == 1);
    set("sys.hags", 1);
    reg_set_dword(HKEY_LOCAL_MACHINE, GFX, L"HwSchMode", 1);
    ph_apply_all(0);        /* sleep, the charger, a profile */
    CHECK(dw(HKEY_LOCAL_MACHINE, GFX, L"HwSchMode") == 1);
    restart(&bk_tweaks);
    CHECK(!h->active && journal() == 0);
    /* ended: the next start puts it back */
    set("sys.gamemode", 0);
    restart(&bk_tweaks);
    CHECK(dw(HKEY_CURRENT_USER, GB, L"AutoGameModeEnabled") == 1 && journal() == 0);
    /* a value that scripts set to 0 is taken out, and only then there is a row */
#define MSL L"SYSTEM\\CurrentControlSet\\Control\\Power\\ModernSleep"
    CHECK(!ph_ctl_find("sleep.actions"));
    reg_set_dword(HKEY_LOCAL_MACHINE, MSL, L"EnabledActions", 0);
    restart(&bk_tweaks);
    CHECK(set("sleep.actions", 1) == 0 && dw(HKEY_LOCAL_MACHINE, MSL, L"EnabledActions") == -1);
    bk_tweaks.shutdown(); restart(&bk_tweaks);
    CHECK(ph_ctl_find("sleep.actions")->active && dw(HKEY_LOCAL_MACHINE, MSL, L"EnabledActions") == -1);
    reset("sleep.actions");
    CHECK(dw(HKEY_LOCAL_MACHINE, MSL, L"EnabledActions") == 0 && journal() == 0);
    reg_del_value(HKEY_LOCAL_MACHINE, MSL, L"EnabledActions");
    restart(&bk_tweaks);
    set("sleep.netforce", 1);
    CHECK(dw(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"EnforceDisconnectedStandby") == 1);
    reset("sleep.netforce");
    CHECK(dw(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"EnforceDisconnectedStandby") == -1 && journal() == 0);
    /* SMT: off means as it was, also where somebody has chosen the protections */
    ph_ctl *t = ph_ctl_find("sys.nosmt");
    CHECK(t && t->desc && wcsstr(t->desc, L"protection"));      /* the question says what comes with it */
    CHECK(t && set("sys.nosmt", 1) == 0 && dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride") == 8264 && dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverrideMask") == 3);
    restart(&bk_tweaks);
    CHECK(t->active && t->val == 1);
    CHECK(set("sys.nosmt", 0) == 0 && dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride") == -1 && dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverrideMask") == -1);
    reg_set_dword(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride", 72);
    reg_set_dword(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverrideMask", 3);
    set("sys.nosmt", 1);
    reset("sys.nosmt");
    CHECK(dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverride") == 72 && dw(HKEY_LOCAL_MACHINE, MM, L"FeatureSettingsOverrideMask") == 3 && journal() == 0);
}

/* ---------- fans ---------- */

static int f_duty = -1, f_fail, f_temp = 50, timer;     /* f_duty -1 = the firmware has it */
UINT SetTimer(HWND h, UINT id, UINT ms, void *f) { if (id == TM_WATCH + WT_PLAN) plan_timer = 1; else timer = 1; return id; }
BOOL KillTimer(HWND h, UINT id) { if (id == TM_WATCH) w_timer = 0; else if (id == TM_WATCH + WT_PLAN) plan_timer = 0; else timer = 0; return TRUE; }
static int t_duty(ph_fan *f, int pct) { if (f_fail) return -1; f_duty = pct; return 0; }
static int t_auto(ph_fan *f) { if (f_fail) return -1; f_duty = -1; return 0; }
static int t_temp(int *c) { *c = f_temp; return f_temp ? 0 : -1; }
static void secs(int n) { while (n--) { now_ms += 1000; if (timer) fans_tick(); } }

static void test_fans(void)
{
    static ph_fan f = { .name = L"fan", .min_pct = 10, .duty = t_duty, .autom = t_auto };
    printf("fans\n");
    g_main = (HWND)1;
    ph_set_cpu_temp_reader(t_temp);
    fan_curve_add(&f, "t.curve", 1, 0);
    fan_release(&f);
    CHECK(!timer && f_duty == -1);
    CHECK(fan_use(&f, FM_CURVE, 0) == 0 && timer && f_duty == 35);
    /* the change to another mode fails: the curve goes on */
    f_fail = 1;
    CHECK(fan_use(&f, FM_MANUAL, 20) == -1);
    f_fail = 0;
    f_temp = 90;
    secs(1);
    CHECK(f_duty == 100);
    /* no temperature and no answer from the controller: handing back is tried until it works */
    f_temp = 0; f_fail = 1;
    secs(8);
    f_fail = 0;
    secs(1);
    CHECK(f_duty == -1);
    f_temp = 50;
    secs(1);
    CHECK(f_duty == 35);
    /* a manual speed gives way to a hot CPU, until it is clearly cooler */
    CHECK(fan_use(&f, FM_MANUAL, 20) == 0 && f_duty == 20 && timer);
    f_temp = 95; secs(1); CHECK(f_duty == 100);
    CHECK(fan_use(&f, FM_MANUAL, 25) == 0);
    f_temp = 90; secs(1); CHECK(f_duty == 100);
    f_temp = 80; secs(1); CHECK(f_duty == 25);
    /* a manual speed without a temperature: the firmware sees to it, until it can be read again */
    f_temp = 0; secs(4); CHECK(f_duty == 25);
    secs(1); CHECK(f_duty == -1);
    secs(20); CHECK(f_duty == -1);
    f_temp = 50; secs(1); CHECK(f_duty == 25);
    /* sleep: the firmware's, and nothing takes it back before the rows are set again */
    fans_sleep();
    CHECK(f_duty == -1);
    secs(3); CHECK(f_duty == -1);
    CHECK(fan_use(&f, FM_MANUAL, 25) == 0 && f_duty == 25);
    fan_use(&f, FM_CURVE, 0); f_temp = 70; secs(1);
    CHECK(f_duty == 65);
    fans_sleep();
    CHECK(f_duty == -1);
    now_ms += 3600000;
    CHECK(fan_use(&f, FM_CURVE, 0) == 0);
    secs(1);
    CHECK(f_duty == 65);
    fans_sleep(); secs(59); CHECK(f_duty == -1);        /* it did not sleep after all */
    secs(2); CHECK(f_duty == 65);
    fan_use(&f, FM_FULL, 0);
    f_temp = 0; secs(10); CHECK(f_duty == 100);
    fans_sleep(); CHECK(f_duty == -1 && timer);
    fan_use(&f, FM_FULL, 0); CHECK(f_duty == 100);
    f_temp = 50;
    /* nothing to do: no timer */
    CHECK(fan_use(&f, FM_FULL, 0) == 0 && f_duty == 100 && !timer);
    f_fail = 1;
    fan_release(&f);
    CHECK(f_duty == 100 && timer);
    f_fail = 0;
    secs(1);
    CHECK(f_duty == -1 && !timer);
}

/* the CPU's limit in the CPPC register, which Windows writes anew with its power settings */
static void test_cppc(void)
{
    printf("AMD CPU clock limit\n");
    g_plat.vendor = VENDOR_AMD;
    g_plat.cppc = 1;
    restart(&bk_amd);
    ph_clk *c = ph_cpu_clk();
    watch_for(60000);
    CHECK(c && c->max_mhz == 4400 && !w_timer);
    CHECK(c->set_max(c, 2200) == 0 && cppc_all(100) && w_timer);
    for (int i = 0; i < 8; i++) cppc[i] = REQ0;
    /* a commit of the power plan says so */
    set("power.boost", 1);
    wp_commit();
    CHECK(w_timer == 400);
    watch_for(400);
    CHECK(cppc_all(100) && w_timer >= 5000);
    cppc[0] = REQ0;                              /* and whenever else */
    watch_for(5000);
    CHECK(cppc_all(100));
    reset("power.boost");
    CHECK(c->reset(c) == 0 && cppc[3] == REQ0 && journal() == 0);
    watch_for(60000);
    CHECK(!w_timer && cppc[0] == REQ0);
    /* the EPP the cores really have in a game: 128 of 255 is the plan's 50 %, 0 is what costs the most */
    ph_ctl *e = ph_ctl_find("power.epp");
    set("power.epp", 50); e->sub = NULL; c->set_max(c, 1000);
    for (int i = 0; i < 8; i++) cppc[i] = (cppc[i] & 0xFFFFFFull) | 128u << 24;
    auto_on = 1; watch_for(200000); CHECK(!e->sub);
    cppc[3] &= 0xFFFFFFull; watch_for(60000); CHECK(!e->sub); watch_for(130000); CHECK(e->sub);
    cppc[3] |= 128u << 24; watch_for(130000); CHECK(!e->sub);
    auto_on = 0; cppc[3] &= 0xFFFFFFull; watch_for(200000); CHECK(!e->sub);         /* outside a game it does not matter */
    reset("power.epp");
    for (int i = 0; i < 8; i++) cppc[i] = (cppc[i] & 0xFFFFFFull) | (REQ0 & ~0xFFFFFFull);
    bk_amd.shutdown();
    CHECK(cppc[5] == REQ0);
}

int main(void)
{
    bk_drv = bk_intel = bk_nvidia = bk_amdgpu = bk_intelgpu = bk_display = bk_devices = bk_hwinfo = bk_plugins = bk_wake = none;
    test_fans();
    test_amd();
    test_amd_source();
    test_watch();
    test_tdp_clk();
    test_amd_new();
    test_amd_old();
    test_amd_how();
    test_keep();
    test_igpu_free();
    test_igpu_rest();
    test_co_cores();
    test_intel();
    test_plan();
    test_mode();
    test_moves();
    test_choose();
    test_sources();
    test_standby();
    test_tweaks();
    test_cppc();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
