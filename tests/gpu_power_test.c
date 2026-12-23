/* A discrete Radeon or Arc card counts in AutoTDP's power reading: the real src/gpu/amd.c
   (its ADL path), src/gpu/intel.c and src/power.c on made-up driver libraries. Built three
   times, since the backends share names: PART 1 = Intel, 2 = AMD, 0 = the checks.

   make sim     (runs it under wine off Windows) */

#include "phawx.h"

extern int test_busy_mw, test_load;     /* what the card draws; its load in %, -1 = not told */
extern int arc_old, arc_mhz, arc_max, arc_waived;       /* the Arc card takes the first offset calls; its offset; its clock limit; the waiver */

#if PART
static HMODULE t_load(const wchar_t *n, HANDLE f, DWORD fl);
static FARPROC t_sym(HMODULE m, const char *n);
#define LoadLibraryExW t_load
#define GetProcAddress t_sym
#define FreeLibrary(m) t_free(m)
static inline BOOL t_free(HMODULE m) { return m != NULL; }
#endif

#if PART == 1
#include "../src/gpu/intel.c"

/* an integrated GPU and an Arc card; the energy counter runs at the made-up draw */
static ctl_result_t c_init(ctl_init_args_t *a, ctl_api_handle_t *h) { (void)a; *h = (void *)1; return 0; }
static ctl_result_t c_close(ctl_api_handle_t h) { (void)h; return 0; }
static ctl_result_t c_enum(ctl_api_handle_t h, uint32_t *n, ctl_device_adapter_handle_t *d)
{
    (void)h;
    *n = 2;
    if (d) { d[0] = (void *)1; d[1] = (void *)2; }
    return 0;
}
static ctl_result_t c_props(ctl_device_adapter_handle_t d, ctl_device_adapter_properties_t *p)
{
    p->device_type = CTL_DEVICE_TYPE_GRAPHICS;
    p->pci_vendor_id = 0x8086;
    p->graphics_adapter_properties = d == (void *)1;
    lstrcpyA(p->name, d == (void *)1 ? "Graphics" : "Arc");
    return 0;
}
static ctl_result_t c_tele(ctl_device_adapter_handle_t d, ctl_power_telemetry_t *t)
{
    double s = (double)ph_ms() / 1000.0;
    ctl_oc_telemetry_item_t i = { true, CTL_UNITS_UNKNOWN, CTL_DATA_TYPE_DOUBLE, { .datadouble = s } };
    t->timeStamp = i;
    i.value.datadouble = s * (d == (void *)1 ? 7777 : test_busy_mw) / 1000.0;
    t->gpuEnergyCounter = i;
    return 0;
}
/* the Arc card's clock and its offset: a card that wants the second pair of calls refuses the first */
static ctl_result_t c_doms(ctl_device_adapter_handle_t d, uint32_t *n, ctl_freq_handle_t *h) { *n = d == (void *)2; if (h && *n) h[0] = (void *)3; return 0; }
static ctl_result_t c_fprops(ctl_freq_handle_t h, ctl_freq_properties_t *p) { (void)h; p->type = CTL_FREQ_DOMAIN_GPU; p->canControl = true; p->min = 300; p->max = 2400; return 0; }
static ctl_result_t c_frange(ctl_freq_handle_t h, ctl_freq_range_t *r) { (void)h; r->min = 300; r->max = arc_max; return 0; }
static ctl_result_t c_fset(ctl_freq_handle_t h, const ctl_freq_range_t *r) { (void)h; arc_max = (int)r->max; return 0; }
static ctl_result_t c_oc(ctl_device_adapter_handle_t d, ctl_oc_properties_t *p)
{
    (void)d;
    p->bSupported = p->gpuFrequencyOffset.bSupported = p->gpuFrequencyOffset.bRelative = true;
    p->gpuFrequencyOffset.units = CTL_UNITS_FREQUENCY_MHZ;
    p->gpuFrequencyOffset.max = 300;
    return 0;
}
static ctl_result_t c_waive(ctl_device_adapter_handle_t d) { (void)d; arc_waived = 1; return 0; }
static ctl_result_t c_get1(ctl_device_adapter_handle_t d, double *v) { (void)d; *v = arc_mhz; return arc_old ? 0 : 0x40000003; }
static ctl_result_t c_set1(ctl_device_adapter_handle_t d, double v) { (void)d; if (!arc_old || !arc_waived) return 0x44000008; arc_mhz = (int)v; return 0; }
static ctl_result_t c_get2(ctl_device_adapter_handle_t d, double *v) { (void)d; *v = arc_mhz; return arc_old ? 0x40000003 : 0; }
static ctl_result_t c_set2(ctl_device_adapter_handle_t d, double v) { (void)d; if (arc_old || !arc_waived) return 0x44000008; arc_mhz = (int)v; return 0; }

static HMODULE t_load(const wchar_t *n, HANDLE f, DWORD fl) { (void)n; (void)f; (void)fl; return (HMODULE)1; }
static FARPROC t_sym(HMODULE m, const char *n)
{
    (void)m;
    static const struct { const char *n; void *f; } more[] = {
        { "ctlEnumFrequencyDomains", c_doms }, { "ctlFrequencyGetProperties", c_fprops }, { "ctlFrequencyGetRange", c_frange },
        { "ctlFrequencySetRange", c_fset }, { "ctlOverclockGetProperties", c_oc }, { "ctlOverclockWaiverSet", c_waive },
        { "ctlOverclockGpuFrequencyOffsetGet", c_get1 }, { "ctlOverclockGpuFrequencyOffsetSet", c_set1 },
        { "ctlOverclockGpuFrequencyOffsetGetV2", c_get2 }, { "ctlOverclockGpuFrequencyOffsetSetV2", c_set2 },
    };
    for (int i = 0; i < PH_ARRAY(more); i++) if (!strcmp(n, more[i].n)) return (FARPROC)more[i].f;
    return !strcmp(n, "ctlInit") ? (FARPROC)(void *)c_init : !strcmp(n, "ctlClose") ? (FARPROC)(void *)c_close :
           !strcmp(n, "ctlEnumerateDevices") ? (FARPROC)(void *)c_enum : !strcmp(n, "ctlGetDeviceProperties") ? (FARPROC)(void *)c_props :
           !strcmp(n, "ctlPowerTelemetryGet") ? (FARPROC)(void *)c_tele : NULL;
}

#elif PART == 2
#include "../src/gpu/amd.c"

static int a_create(void *m, int c, ADL_CONTEXT_HANDLE *h) { (void)m; (void)c; *h = (void *)1; return ADL_OK; }
static int a_ok(void) { return ADL_OK; }
static int a_num(ADL_CONTEXT_HANDLE h, int *n) { (void)h; *n = 1; return ADL_OK; }
static int a_info(ADL_CONTEXT_HANDLE h, AdapterInfo *i, int sz) { (void)h; (void)sz; i->iVendorID = 0x1002; return ADL_OK; }
static int a_caps(ADL_CONTEXT_HANDLE h, int i, int *s, int *e, int *v) { (void)h; (void)i; *s = *e = 1; *v = 8; return ADL_OK; }
static int a_initget(ADL_CONTEXT_HANDLE h, int i, ADLOD8InitSetting *s)
{
    (void)h; (void)i;
    s->overdrive8Capabilities = ADL_OD8_GFXCLK_LIMITS;
    s->od8SettingTable[OD8_GFXCLK_FMAX] = (ADLOD8SingleInitSetting){ OD8_GFXCLK_FMAX, 500, 2500, 2500 };
    s->od8SettingTable[OD8_GFXCLK_FMIN] = (ADLOD8SingleInitSetting){ OD8_GFXCLK_FMIN, 500, 2500, 500 };
    return ADL_OK;
}
static int a_log(ADL_CONTEXT_HANDLE h, int i, ADLPMLogDataOutput *o)
{
    (void)h; (void)i;
    o->sensors[ADL_PMLOG_BOARD_POWER] = (ADLSingleSensorData){ 1, test_busy_mw / 1000 };
    o->sensors[ADL_PMLOG_INFO_ACTIVITY_GFX] = (ADLSingleSensorData){ test_load >= 0, test_load };
    return ADL_OK;
}
static HMODULE t_load(const wchar_t *n, HANDLE f, DWORD fl) { (void)f; (void)fl; return wcsstr(n, L"atiadlxx") ? (HMODULE)1 : NULL; }
static FARPROC t_sym(HMODULE m, const char *n)
{
    (void)m;
    return strstr(n, "Control_Create") ? (FARPROC)(void *)a_create : strstr(n, "NumberOf") ? (FARPROC)(void *)a_num :
           strstr(n, "AdapterInfo") ? (FARPROC)(void *)a_info : strstr(n, "Overdrive_Caps") ? (FARPROC)(void *)a_caps :
           strstr(n, "Init_Setting") ? (FARPROC)(void *)a_initget : strstr(n, "PMLog") ? (FARPROC)(void *)a_log :
           strstr(n, "ASICFamily") ? NULL : (FARPROC)(void *)a_ok;
}

#else
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

ph_platform g_plat;
int test_busy_mw, test_load = -1, arc_old, arc_mhz, arc_max = 2400, arc_waived;
static ph_uv *arc;
static uint64_t now = 1000000;
uint64_t ph_ms(void) { return now; }

/* power.c on made-up batteries: two that count, the second one better than new, and one that does not say */
#include <winioctl.h>
#include <setupapi.h>
#include <poclass.h>
static BATTERY_INFORMATION bats[3];
static int nbats;
static HDEVINFO b_get(const GUID *g, PCWSTR e, HWND h, DWORD f) { (void)g; (void)e; (void)h; (void)f; return (HDEVINFO)1; }
static BOOL b_enum(HDEVINFO d, PSP_DEVINFO_DATA i, const GUID *g, DWORD n, PSP_DEVICE_INTERFACE_DATA o)
{
    (void)d; (void)i; (void)g;
    o->Reserved = n + 1;
    return (int)n < nbats;
}
static BOOL b_detail(HDEVINFO d, PSP_DEVICE_INTERFACE_DATA i, PSP_DEVICE_INTERFACE_DETAIL_DATA_W o, DWORD n, PDWORD need, PSP_DEVINFO_DATA x)
{
    (void)d; (void)x; (void)n;
    if (need) *need = 64;
    if (!o) return FALSE;
    o->DevicePath[0] = (wchar_t)(L'0' + i->Reserved);
    o->DevicePath[1] = 0;
    return TRUE;
}
static HANDLE b_open(const wchar_t *p) { return (HANDLE)(ULONG_PTR)(p[0] - L'0'); }
static BOOL b_ioctl(HANDLE h, DWORD code, void *in, DWORD ni, void *out, DWORD no, DWORD *got, void *ov)
{
    (void)in; (void)ni; (void)ov;
    if (code == IOCTL_BATTERY_QUERY_TAG) *(ULONG *)out = 1;
    else if (code == IOCTL_BATTERY_QUERY_INFORMATION) memcpy(out, &bats[(ULONG_PTR)h - 1], sizeof bats[0]);
    else return FALSE;
    *got = no;
    return TRUE;
}
#define SetupDiGetClassDevsW b_get
#define SetupDiEnumDeviceInterfaces b_enum
#define SetupDiGetDeviceInterfaceDetailW b_detail
#define SetupDiDestroyDeviceInfoList(d) ((void)(d))
#define CreateFileW(p, a, s, x, c, f, t) b_open(p)
#define CloseHandle(h) ((void)(h))
#define DeviceIoControl b_ioctl
#include "../src/power.c"
#undef CreateFileW
#undef CloseHandle

static int check_wear(void)
{
    ph_wear w;
    int none = ph_battery_wear(&w);
    bats[0] = (BATTERY_INFORMATION){ .Capabilities = BATTERY_SYSTEM_BATTERY, .DesignedCapacity = 40000, .FullChargedCapacity = 34400, .CycleCount = 312 };
    bats[1] = (BATTERY_INFORMATION){ .Capabilities = BATTERY_SYSTEM_BATTERY, .DesignedCapacity = 20000, .FullChargedCapacity = 21000 };
    bats[2] = (BATTERY_INFORMATION){ .Capabilities = BATTERY_SYSTEM_BATTERY, .DesignedCapacity = BATTERY_UNKNOWN_CAPACITY, .FullChargedCapacity = 9000 };
    nbats = 3;
    scan();
    int bad = none != -1 || ph_battery_wear(&w) || w.design_mwh != 60000 || w.full_mwh != 54400 || w.cycles != 312;
    nbats = 0;
    scan();
    if (!ph_battery_wear(&w)) bad = 1;
    printf("  battery wear: %s\n", bad ? "FAILED" : "ok");
    return bad;
}
void ph_log(const char *f, ...) { (void)f; }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...) { (void)b; (void)n; (void)f; return 0; }
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
void fmt_mhz(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; (void)b; (void)n; }
void fmt_pct(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; (void)b; (void)n; }
void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; (void)b; (void)n; }
void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; (void)b; (void)n; }
void ph_register_ctl(ph_ctl *c) { (void)c; }
void ph_register_ctls(ph_ctl *c, int n) { (void)c; (void)n; }
void ph_register_gpu_clk(ph_clk *d) { (void)d; }
ph_ctl *ph_ctl_find(const char *k) { (void)k; return NULL; }
int ph_ctl_apply(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
int gpu_class_keys(const wchar_t *v, wchar_t k[][128], int m) { (void)v; (void)k; (void)m; return 1; }
int reg_get_dword(HKEY r, const wchar_t *p, const wchar_t *n, DWORD *v) { (void)r; (void)p; (void)n; (void)v; return -1; }
int reg_set_dword(HKEY r, const wchar_t *p, const wchar_t *n, DWORD v) { (void)r; (void)p; (void)n; (void)v; return -1; }
int reg_del_value(HKEY r, const wchar_t *p, const wchar_t *n) { (void)r; (void)p; (void)n; return -1; }
int reg_set_bin(HKEY r, const wchar_t *p, const wchar_t *n, const void *d, DWORD k) { (void)r; (void)p; (void)n; (void)d; (void)k; return -1; }
int wp_read(const GUID *s, const GUID *g, int dc, DWORD *v) { (void)s; (void)g; (void)dc; (void)v; return -1; }
int wp_write_owned(const GUID *s, const GUID *g, DWORD a, DWORD d, ph_ctl *o) { (void)s; (void)g; (void)a; (void)d; (void)o; return -1; }
int wp_write_both(const GUID *s, const GUID *g, DWORD v) { (void)s; (void)g; (void)v; return -1; }
void wp_commit(void) {}
void wp_release(ph_ctl *c) { (void)c; }
const GUID GUID_SUB_IGFX_;
int jr_get(int boot, const wchar_t *name, void *d, DWORD n) { (void)boot; (void)name; (void)d; (void)n; return 0; }
void jr_put(int boot, const wchar_t *name, const void *d, DWORD n) { (void)boot; (void)name; (void)d; (void)n; }
void jr_flush(void) {}
int rv_set(const ph_rv *r, DWORD v) { (void)r; (void)v; return -1; }
int rv_back(const ph_rv *r, DWORD *was) { (void)r; (void)was; return 0; }
int ph_restoring(void) { return 0; }
void ph_igpu_restart(int done) { (void)done; }
void ph_set_igpu_reader(int (*fn)(int *mhz, int *pct)) { (void)fn; }
void uv_register(ph_uv *u) { u->now = u->orig; if (!strcmp(u->key, "arc.uv")) arc = u; }
void uv_check(void) {}
void radeon_display_init(void) {}
void intel_display_init(HMODULE l, const ph_igcl *g, int n) { (void)l; (void)g; (void)n; }
void intel_display_shutdown(void) {}
void radeon_display_shutdown(void) {}
int uv_put(ph_uv *u, int v) { int r = u->put(u, v); if (!r) u->now = v; return r; }
void ph_lock(CRITICAL_SECTION *c) { EnterCriticalSection(c); }
int ph_exe_dir(wchar_t *o, int n) { (void)o; (void)n; return -1; }

extern ph_backend bk_amdgpu, bk_intelgpu;

static int package(int *mw) { *mw = 9000; return 0; }

static int check(const char *name, ph_backend *b)
{
    int bad = 0;
    ph_power p;
    test_busy_mw = 5000;
    if (b->probe()) b->init();
    static const int draw[] = { 40000, 25000, 0 };      /* 0: asleep, while the game runs on the integrated graphics */
    for (int k = 0; k < 3; k++) {
        int w = test_busy_mw = draw[k];
        /* the energy counter needs two readings at the new draw */
        for (int i = 0; i < 3; i++) { now += 250; ph_power_read(&p); }
        printf("  %s: the card draws %d.0 W: GPU %d, CPU + GPU %d mW\n", name, w / 1000, p.gpu_mw, p.parts_mw);
        if (abs(p.gpu_mw - w) > 500 || abs(p.parts_mw - 9000 - w) > 500) bad = 1;
    }
    if (b == &bk_amdgpu) {              /* 0 W at work is no reading */
        test_load = 90;
        now += 250;
        ph_power_read(&p);
        if (p.gpu_mw != -1 || p.parts_mw != -1) bad = 1;
        test_load = -1;
    }
    b->shutdown();
    now += 250;
    ph_power_read(&p);
    if (p.gpu_mw != -1) bad = 1;        /* its library is gone */
    printf("  %s\n", bad ? "FAILED" : "ok");
    return bad;
}

/* the Arc undervolt: the first calls where the card takes them, else the second ones; the highest
   clock held lower by as much meanwhile; and a reset of the driver is seen */
static int arc_uv(int old)
{
    int bad = 0;
    arc_old = old; arc_mhz = arc_waived = 0; arc_max = 2400; arc = NULL;
    if (bk_intelgpu.probe()) bk_intelgpu.init();
    if (!arc || arc_waived) { printf("  Arc undervolt, %s calls: no row\n", old ? "first" : "second"); return 1; }
    bad |= uv_put(arc, 60) || arc_mhz != 60 || !arc_waived || arc->gone(arc) || arc_max != 2340;     /* the top is held lower by the same */
    arc_mhz = 0; bad |= arc->gone(arc) != 2;           /* reset or another program: not told apart */
    bad |= uv_put(arc, 90) || arc_mhz != 90 || arc_max != 2310 || uv_put(arc, 30) || arc_max != 2370;
    bk_intelgpu.shutdown();
    bad |= arc_mhz != 0 || arc_max != 2400;
    printf("  Arc undervolt, %s calls: %s\n", old ? "first" : "second", bad ? "FAILED" : "ok");
    return bad;
}

int main(void)
{
    int bad = check_wear();
    if (arc_uv(1) | arc_uv(0)) return 1;
    ph_set_power_reader(PWR_PKG, package);
    bad += check("Radeon", &bk_amdgpu) + check("Arc", &bk_intelgpu);
    printf(bad ? "GPU power: FAILED\n" : "GPU power: ok\n");
    return bad;
}
#endif
