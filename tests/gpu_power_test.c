/* A discrete Radeon or Arc card counts in AutoTDP's power reading: the real src/gpu/amd.c
   (its ADL path), src/gpu/intel.c and src/power.c on made-up driver libraries. Built three
   times, since the backends share names: PART 1 = Intel, 2 = AMD, 0 = the checks.

   make sim     (runs it under wine off Windows) */

#include "phawx.h"

extern int test_busy_mw, test_load;     /* what the card draws; its load in %, -1 = not told */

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
static HMODULE t_load(const wchar_t *n, HANDLE f, DWORD fl) { (void)n; (void)f; (void)fl; return (HMODULE)1; }
static FARPROC t_sym(HMODULE m, const char *n)
{
    (void)m;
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
int test_busy_mw, test_load = -1;
static uint64_t now = 1000000;
uint64_t ph_ms(void) { return now; }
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
void ph_set_igpu_reader(int (*fn)(int *mhz, int *pct)) { (void)fn; }
void uv_register(ph_uv *u) { (void)u; }
void radeon_display_init(void) {}
void intel_display_init(HMODULE l, const ph_igcl *g, int n) { (void)l; (void)g; (void)n; }
void intel_display_shutdown(void) {}
void radeon_display_shutdown(void) {}
int uv_put(ph_uv *u, int v) { (void)u; (void)v; return -1; }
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

int main(void)
{
    ph_set_power_reader(PWR_PKG, package);
    int bad = check("Radeon", &bk_amdgpu) + check("Arc", &bk_intelgpu);
    printf(bad ? "GPU power: FAILED\n" : "GPU power: ok\n");
    return bad;
}
#endif
