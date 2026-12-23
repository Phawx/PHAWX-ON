#include "phawx.h"

typedef struct nvmlDevice_st *nvmlDevice_t;
typedef int nvmlReturn_t;
enum { NVML_SUCCESS = 0, NVML_ERROR_NOT_SUPPORTED = 3, NVML_ERROR_INSUFFICIENT_SIZE = 7, NVML_ERROR_GPU_IS_LOST = 15, NVML_ERROR_RESET_REQUIRED = 16 };
/* why the clocks are where they are */
enum { NR_SW_POWER = 0x4, NR_HW_SLOWDOWN = 0x8, NR_SW_HEAT = 0x20, NR_HW_HEAT = 0x40, NR_HW_POWER = 0x80 };
enum { NVML_CLOCK_GRAPHICS = 0 };
enum { NVML_TEMPERATURE_GPU = 0 };
typedef struct { unsigned int gpu, memory; } nvmlUtilization_t;
typedef struct { unsigned int version; int sensorType; int temperature; } nvmlTemperature_v1_t;
#define nvmlTemperature_v1 ((unsigned int)(sizeof(nvmlTemperature_v1_t) | (1u << 24)))
typedef struct { unsigned int version; int type, pstate, offset, min, max; } nvmlClockOffset_v1_t;
#define nvmlClockOffset_v1 ((unsigned int)(sizeof(nvmlClockOffset_v1_t) | (1u << 24)))
#define NVML_NAME_LEN 96

typedef nvmlReturn_t (*PFN_init)(void);
typedef nvmlReturn_t (*PFN_shutdown)(void);
typedef nvmlReturn_t (*PFN_count)(unsigned int *);
typedef nvmlReturn_t (*PFN_handle)(unsigned int, nvmlDevice_t *);
typedef nvmlReturn_t (*PFN_name)(nvmlDevice_t, char *, unsigned int);
typedef nvmlReturn_t (*PFN_clock)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*PFN_memclks)(nvmlDevice_t, unsigned int *, unsigned int *);
typedef nvmlReturn_t (*PFN_gfxclks)(nvmlDevice_t, unsigned int, unsigned int *, unsigned int *);
typedef nvmlReturn_t (*PFN_setlock)(nvmlDevice_t, unsigned int, unsigned int);
typedef nvmlReturn_t (*PFN_dev)(nvmlDevice_t);
typedef nvmlReturn_t (*PFN_util)(nvmlDevice_t, nvmlUtilization_t *);
typedef nvmlReturn_t (*PFN_u32)(nvmlDevice_t, unsigned int *);
typedef nvmlReturn_t (*PFN_u32x2)(nvmlDevice_t, unsigned int *, unsigned int *);
typedef nvmlReturn_t (*PFN_setu32)(nvmlDevice_t, unsigned int);
typedef nvmlReturn_t (*PFN_temp)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*PFN_tempv)(nvmlDevice_t, nvmlTemperature_v1_t *);
typedef nvmlReturn_t (*PFN_offs)(nvmlDevice_t, nvmlClockOffset_v1_t *);
typedef nvmlReturn_t (*PFN_i32)(nvmlDevice_t, int *);
typedef nvmlReturn_t (*PFN_i32x2)(nvmlDevice_t, int *, int *);
typedef nvmlReturn_t (*PFN_seti32)(nvmlDevice_t, int);
typedef nvmlReturn_t (*PFN_u64)(nvmlDevice_t, unsigned long long *);

static struct {
    PFN_init init;
    PFN_shutdown shutdown;
    PFN_count count;
    PFN_handle handle;
    PFN_name name;
    PFN_clock clock, maxclock;
    PFN_memclks memclks;
    PFN_gfxclks gfxclks;
    PFN_setlock setlock;
    PFN_dev resetlock;
    PFN_util util;
    PFN_u32 power, plimit;
    PFN_u32x2 pconstraints;
    PFN_setu32 setplimit;
    PFN_temp temp;
    PFN_tempv tempv;
    PFN_offs getoffs, setoffs;          /* the V/F curve's offset; before driver 555 the three below */
    PFN_i32 getvf;
    PFN_i32x2 vfrange;
    PFN_seti32 setvf;
    PFN_setlock setmem;                 /* the memory's clock, Ampere and later */
    PFN_dev resetmem;
    PFN_u64 reasons;
} nv;

static HMODULE lib;
static int inited;
static nvmlDevice_t dev;
static wchar_t dev_name[64];
static int hw_min = 210, hw_max;
static int user_min, user_max, clk_min, clk_max;
static int lock_min, lock_max, locked;
static unsigned int orig_plimit, now_plimit;
static int plimit_written;
static int vf_on;                       /* the curve is offset: no clock above the card's own highest */
static int vf_orig, vf_now;             /* in MHz, as it was and as it was last set */
static int mem_on;                      /* the memory's clock is limited */
static CRITICAL_SECTION cs;

static int s_mhz = -1, s_load = -1, s_mw = -1, s_temp = -1;
static uint64_t s_ms;
static int a_load = -1;
static uint64_t a_ms;

static void lk(void) { ph_lock(&cs); }
static void ulk(void) { LeaveCriticalSection(&cs); }

/* NVML has no way to ask for a clock lock, so a run that is ended leaves word of its own */
typedef struct { uint32_t locked, plimit, now; int32_t vf_set, vf, mem; } saved;

static void journal(void)
{
    saved j = { (uint32_t)locked, plimit_written ? orig_plimit : 0, now_plimit, vf_on, vf_orig, mem_on };
    jr_put(JR_BOOT, L"Nvidia", &j, locked || plimit_written || vf_on || mem_on ? sizeof j : 0);
}

static int vf_up(void) { return vf_on && vf_now > vf_orig ? vf_now - vf_orig : 0; }

static int apply_lock(void)
{
    int mx = 0, mn;
    if (user_max > 0) mx = user_max;
    if (clk_max > 0 && (!mx || clk_max < mx)) mx = clk_max;
    mn = clk_min > 0 ? clk_min : user_min;
    if (!mx && !mn && !vf_on) {
        if (!locked) return 0;
        if (nv.resetlock(dev) != NVML_SUCCESS) return -1;
        locked = 0;
        lock_min = lock_max = 0;
        journal();
        return 0;
    }
    /* The highest clock the driver names is more than a card reaches by itself. With the curve moved it
       would get there, at full voltage: an overclock. So the top comes down by as much as the curve
       went up, and every clock that is left takes less voltage than it did. */
    if (!mx || mx > hw_max - vf_up()) mx = hw_max - vf_up();
    if (!mn) mn = hw_min;
    mx = PH_CLAMP(mx, hw_min, hw_max);
    mn = PH_CLAMP(mn, hw_min, mx);
    if (locked && mn == lock_min && mx == lock_max) return 0;
    int was = locked;
    locked = 1;
    if (!was) journal();
    if (nv.setlock(dev, (unsigned)mn, (unsigned)mx) != NVML_SUCCESS) {
        locked = was;
        if (!was) journal();
        return -1;
    }
    lock_min = mn;
    lock_max = mx;
    return 0;
}

static void sample(void)
{
    uint64_t now = ph_ms();
    if (s_ms && now - s_ms < 500) return;
    s_ms = now;
    unsigned int v;
    nvmlUtilization_t u;
    s_mhz = nv.clock(dev, NVML_CLOCK_GRAPHICS, &v) == NVML_SUCCESS ? (int)v : -1;
    s_load = nv.util(dev, &u) == NVML_SUCCESS ? (int)u.gpu : -1;
    s_mw = nv.power && nv.power(dev, &v) == NVML_SUCCESS ? (int)v : -1;
    s_temp = -1;
    if (nv.tempv) {
        nvmlTemperature_v1_t t = { nvmlTemperature_v1, NVML_TEMPERATURE_GPU, 0 };
        if (nv.tempv(dev, &t) == NVML_SUCCESS) s_temp = t.temperature;
    }
    if (s_temp < 0 && nv.temp && nv.temp(dev, NVML_TEMPERATURE_GPU, &v) == NVML_SUCCESS) s_temp = (int)v;
}

/* for AutoTDP: an NVIDIA GPU is always discrete, so its power adds to the package's */
static int read_power(int *mw)
{
    unsigned int v;
    if (!nv.power || nv.power(dev, &v) != NVML_SUCCESS) return -1;
    *mw = (int)v;
    return 0;
}

static int get_mhz(ph_ctl *c, int32_t *o) { sample(); *o = s_mhz; return s_mhz < 0 ? -1 : 0; }
static int get_load(ph_ctl *c, int32_t *o) { sample(); *o = s_load; return s_load < 0 ? -1 : 0; }
static int get_mw(ph_ctl *c, int32_t *o) { sample(); *o = s_mw; return s_mw < 0 ? -1 : 0; }
static int get_temp(ph_ctl *c, int32_t *o) { sample(); *o = s_temp; return s_temp < 0 ? -1 : 0; }

static void fmt_temp(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (v < 0) lstrcpynW(b, L"--", n);
    else ph_swprintf(b, n, L"%d \x00B0" L"C", v);
}

static void fmt_name(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    lstrcpynW(b, dev_name, n);
}

static int set_clk(ph_ctl *c, int32_t v)
{
    lk();
    int om = user_min, ox = user_max;
    if (c->arg) user_max = v; else user_min = v;
    int r = apply_lock();
    if (r) { user_min = om; user_max = ox; }
    ulk();
    return r;
}

static int get_plimit(ph_ctl *c, int32_t *o)
{
    unsigned int v;
    if (nv.plimit(dev, &v) != NVML_SUCCESS) return -1;
    *o = (int32_t)v;
    return 0;
}

static int set_plimit(ph_ctl *c, int32_t v)
{
    int was = plimit_written;
    unsigned int now = now_plimit;
    if (!was && nv.plimit(dev, &orig_plimit) != NVML_SUCCESS) return -1;
    plimit_written = 1;
    now_plimit = (unsigned)v;
    journal();
    if (nv.setplimit(dev, (unsigned)v) == NVML_SUCCESS) return 0;
    plimit_written = was;
    now_plimit = now;
    journal();
    return -1;
}

static void plimit_back(void)
{
    if (!plimit_written || nv.setplimit(dev, orig_plimit) != NVML_SUCCESS) return;
    plimit_written = 0;
    journal();
}

static void nv_tick(void);
static void release(ph_ctl *c) { nv_tick(); }     /* at once, so the row reads the old value again */

/* ---------- less voltage ----------
   NVIDIA lets nobody set the voltage, but its curve can be moved: every voltage gives a higher
   clock, so the same clock needs less. That is an undervolt only while the clock is held (see
   apply_lock), and saves the most under a max GPU clock or AutoTDP. */

static int vf_get(int *v, int *lo, int *hi)
{
    nvmlClockOffset_v1_t o = { nvmlClockOffset_v1, NVML_CLOCK_GRAPHICS, 0, 0, 0, 0 };
    if (nv.getoffs && nv.setoffs && nv.getoffs(dev, &o) == NVML_SUCCESS) {
        *v = o.offset;
        *lo = o.min;
        *hi = o.max;
        return 0;
    }
    nv.setoffs = NULL;
    return nv.setvf && nv.getvf && nv.vfrange && nv.getvf(dev, v) == NVML_SUCCESS && nv.vfrange(dev, lo, hi) == NVML_SUCCESS ? 0 : -1;
}

static int vf_set(int v)
{
    nvmlClockOffset_v1_t o = { nvmlClockOffset_v1, NVML_CLOCK_GRAPHICS, 0, v, 0, 0 };
    return (nv.setoffs ? nv.setoffs(dev, &o) : nv.setvf(dev, v)) == NVML_SUCCESS ? 0 : -1;
}

static int vf_read(int *v)
{
    nvmlClockOffset_v1_t o = { nvmlClockOffset_v1, NVML_CLOCK_GRAPHICS, 0, 0, 0, 0 };
    nvmlReturn_t r = nv.setoffs ? nv.getoffs(dev, &o) : nv.getvf(dev, v);
    if (nv.setoffs) *v = o.offset;
    return r;
}

/* the clock is held first when the curve goes up, and let go last when it comes down */
static int uv_apply(ph_uv *u, int v)
{
    int r = 0, on = v != u->orig, was, old;
    if (!inited) return -1;
    lk();
    was = vf_on;
    old = vf_now;
    if (on) {
        vf_on = 1;
        if (!was) journal();
        if (v > old || !was) { vf_now = v; r = apply_lock(); }
    }
    if (!r) r = vf_set(v);
    vf_now = r ? old : v;
    if (r ? on && !was : !on) {
        vf_on = 0;
        apply_lock();
        journal();
    } else if (on) apply_lock();
    ulk();
    return r;
}

/* A reset of the driver takes the offset with it, and so does another tuning program that has a
   setting of its own. NVML does not tell which, but for a card that is gone. */
static int uv_gone(ph_uv *u)
{
    int v = 0;
    if (!inited) return -1;
    nvmlReturn_t r = vf_read(&v);
    if (r == NVML_ERROR_GPU_IS_LOST || r == NVML_ERROR_RESET_REQUIRED) return 1;
    return r != NVML_SUCCESS ? -1 : v == u->orig ? 2 : 0;
}

static ph_uv uv = { .key = "nvidia.uv", .label = L"GPU undervolt", .unit = L"MHz", .step = 15, .stage = 30, .put = uv_apply, .gone = uv_gone,
                    .page = PG_GPU, .order = 209, .load = UL_GPU, .vendor = 0x10DE,
                    .desc = L"Every clock then takes less voltage, and the highest clock is held lower by the same amount. It saves the "
                            L"most with a max GPU clock or AutoTDP. Too much freezes or restarts the PC, now or hours later, and work that "
                            L"is not saved is lost. After that Phawx ON leaves undervolts off until you turn them on again." };

static void uv_find(void)
{
    int lo = 0, hi = 0;
    if (!nv.setlock || !nv.resetlock || !hw_max || vf_get(&vf_orig, &lo, &hi) || hi < 15 || vf_set(vf_orig)) return;
    uv.orig = vf_now = vf_orig;
    uv.deepest = (hi < 210 ? hi : 210) / 15 * 15;
    if (vf_orig < 0 || vf_orig >= uv.deepest) return;   /* the user's own tuning in another program */
    uv_register(&uv);
}

/* ---------- the memory's clock ----------
   Only to the values the card lists. The lowest one stays allowed, so that it still idles.
   Whether a card takes it is known once it is tried: the row goes if it does not. */

#define MAX_MEM 8
static unsigned int mem_mhz[MAX_MEM], mem_lo;
static wchar_t mem_txt[MAX_MEM][16];
static const wchar_t *mem_ch[MAX_MEM + 1];
static int n_mem;

static int set_mem(ph_ctl *c, int32_t v)
{
    if (!inited || v < 0 || v >= n_mem) return -1;
    lk();
    int was = mem_on;
    mem_on = 1;
    if (!was) journal();
    nvmlReturn_t r = nv.setmem(dev, mem_lo, mem_mhz[v]);
    if (r != NVML_SUCCESS) {
        mem_on = was;
        if (!was) journal();
        if (r == NVML_ERROR_NOT_SUPPORTED) c->flags |= CF_HIDDEN;
    }
    ulk();
    return r != NVML_SUCCESS;
}

static void mem_back(void)
{
    if (!mem_on || nv.resetmem(dev) != NVML_SUCCESS) return;
    mem_on = 0;
    journal();
}

/* the row's own limit holds again after the test */
static int mclk_max(ph_clk *d, int mhz)
{
    int r;
    if (!inited) return -1;
    lk();
    if (!mem_on) { mem_on = 1; journal(); }
    r = nv.setmem(dev, mem_lo, (unsigned)mhz) != NVML_SUCCESS;
    ulk();
    return r;
}
static int mclk_reset(ph_clk *d) { lk(); mem_back(); ulk(); return mem_on; }
static ph_clk mem_clk = { .name = L"NVIDIA memory", .step_mhz = 1, .set_max = mclk_max, .reset = mclk_reset, .list = mem_mhz, .vendor = 0x10DE };

static void release_mem(ph_ctl *c)
{
    lk();
    mem_back();
    ulk();
    if (mem_on) c->flags |= CF_KEPT;
}

#define NVF (CF_OPTIONAL | CF_PROFILE)

static ph_ctl ctls[] = {
    { .key = NULL, .label = L"NVIDIA GPU", .type = CT_HEADER, .page = PG_GPU, .order = 200 },
    { .key = NULL, .label = L"Adapter", .type = CT_INFO, .page = PG_GPU, .fmt = fmt_name, .order = 201 },
    { .key = NULL, .label = L"GPU clock", .type = CT_INFO, .page = PG_GPU,
      .get = get_mhz, .fmt = fmt_mhz, .order = 202 },
    { .key = NULL, .label = L"GPU load", .type = CT_INFO, .page = PG_GPU,
      .get = get_load, .fmt = fmt_pct, .order = 203 },
    { .key = NULL, .label = L"GPU power", .type = CT_INFO, .page = PG_GPU,
      .get = get_mw, .fmt = fmt_watts_mw, .order = 204 },
    { .key = NULL, .label = L"GPU temperature", .type = CT_INFO, .page = PG_GPU,
      .get = get_temp, .fmt = fmt_temp, .order = 205 },
    { .key = "nvidia.maxclk", .label = L"GPU max clock (driver)", .type = CT_SLIDER, .page = PG_GPU,
      .flags = NVF | CF_AUTOTDP, .step = 15, .unit = L"MHz", .set = set_clk, .release = release, .fmt = fmt_mhz,
      .arg = 1, .order = 206 },
    { .key = "nvidia.minclk", .label = L"GPU min clock", .type = CT_SLIDER, .page = PG_GPU,
      .flags = NVF | CF_AUTOTDP | CF_ADVANCED, .step = 15, .unit = L"MHz", .set = set_clk, .release = release,
      .fmt = fmt_mhz, .arg = 0, .order = 207 },
    { .key = "nvidia.power", .label = L"GPU power limit", .type = CT_SLIDER, .page = PG_GPU,
      .flags = NVF, .step = 1000, .unit = L"W", .get = get_plimit, .set = set_plimit, .release = release,
      .fmt = fmt_watts_mw, .order = 208 },
    { .key = "nvidia.memclk", .label = L"GPU memory max clock", .type = CT_CHOICE, .page = PG_GPU, .flags = NVF, .choices = mem_ch,
      .set = set_mem, .release = release_mem, .order = 208 },
};

enum { C_HDR, C_NAME, C_MHZ, C_LOAD, C_PWR, C_TEMP, C_MAX, C_MIN, C_PLIM, C_MEM };

static int clk_set_max(ph_clk *d, int mhz)
{
    lk();
    int o = clk_max;
    clk_max = mhz;
    int r = apply_lock();
    if (r) clk_max = o;
    ulk();
    return r;
}

static int clk_set_min(ph_clk *d, int mhz)
{
    lk();
    int o = clk_min;
    clk_min = mhz;
    int r = apply_lock();
    if (r) clk_min = o;
    ulk();
    return r;
}

static int clk_reset(ph_clk *d)
{
    lk();
    clk_max = clk_min = 0;
    int r = apply_lock();
    ulk();
    return r;
}

static int clk_cur(ph_clk *d, int *mhz)
{
    unsigned int v;
    if (nv.clock(dev, NVML_CLOCK_GRAPHICS, &v) != NVML_SUCCESS) return -1;
    *mhz = (int)v;
    return 0;
}

static int clk_util(ph_clk *d, int *pct)
{
    uint64_t now = ph_ms();
    if (!a_ms || now - a_ms >= 100) {
        nvmlUtilization_t u;
        a_load = nv.util(dev, &u) == NVML_SUCCESS ? (int)u.gpu : -1;
        a_ms = now;
    }
    if (a_load < 0) return -1;
    *pct = a_load;
    return 0;
}

/* a load that the power limit or the cooler slows down says nothing about where the clock ends */
static int clk_held(ph_clk *d)
{
    unsigned long long r;
    if (!nv.reasons || nv.reasons(dev, &r) != NVML_SUCCESS) return -1;
    return (r & (NR_SW_POWER | NR_HW_POWER) ? HB_POWER : 0) |
           (r & (NR_SW_HEAT | NR_HW_HEAT) || (r & (NR_HW_SLOWDOWN | NR_HW_POWER)) == NR_HW_SLOWDOWN ? HB_HEAT : 0);
}

static ph_clk clk = {
    L"NVIDIA GPU", 0, 0, 15, 0, clk_set_max, clk_set_min, clk_reset, clk_cur, clk_util, NULL, 30, .vendor = 0x10DE, .held = clk_held
};

static HMODULE load_nvml(void)
{
    HMODULE h = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (h) return h;
    /* older drivers: Program Files from the known folder, since a user can set %ProgramW6432% */
    wchar_t p[MAX_PATH];
    if (ph_program_files(p, MAX_PATH - 40)) return NULL;
    lstrcatW(p, L"\\NVIDIA Corporation\\NVSMI\\nvml.dll");
    return LoadLibraryExW(p, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}

static void unload(void)
{
    if (ph_restoring()) return;     /* the thread that crashed may be inside it */
    ph_drop_power_reader(PWR_GPU, read_power);
    nv.power = NULL;
    if (inited && nv.shutdown) nv.shutdown();
    inited = 0;
    if (lib) FreeLibrary(lib);
    lib = NULL;
}

static int nv_probe(void)
{
    if (!lib) lib = load_nvml();
    return lib != NULL;
}

#define SYM(f, s) (nv.f = (__typeof__(nv.f))(void *)GetProcAddress(lib, s))

static void find_min_clock(void)
{
    unsigned int mem[64], nm = PH_ARRAY(mem);
    if (!nv.memclks || !nv.gfxclks || nv.memclks(dev, &nm, mem) != NVML_SUCCESS || !nm) return;
    unsigned int cap = 512;
    unsigned int *g = ph_alloc(cap * sizeof *g);
    if (!g) return;
    unsigned int lo = 0;
    for (unsigned int i = 0; i < nm && i < PH_ARRAY(mem); i++) {
        unsigned int ng = cap;
        if (nv.gfxclks(dev, mem[i], &ng, g) != NVML_SUCCESS) continue;
        for (unsigned int k = 0; k < ng && k < cap; k++)
            if (g[k] && (!lo || g[k] < lo)) lo = g[k];
    }
    ph_free(g);
    if (lo >= 100 && (int)lo < hw_max) hw_min = (int)lo;
}

/* from the highest down; more than the row can list: the lowest are left out */
static void find_mem(void)
{
    unsigned int mem[64], n = PH_ARRAY(mem);
    n_mem = 0;
    if (!nv.setmem || !nv.resetmem || !nv.memclks || nv.memclks(dev, &n, mem) != NVML_SUCCESS) return;
    if (n > PH_ARRAY(mem)) n = PH_ARRAY(mem);
    mem_lo = 0;
    for (unsigned int i = 0; i < n; i++) if (mem[i] && (!mem_lo || mem[i] < mem_lo)) mem_lo = mem[i];
    for (unsigned int last = ~0u; n_mem < MAX_MEM; ) {
        unsigned int top = 0;
        for (unsigned int i = 0; i < n; i++) if (mem[i] < last && mem[i] > top) top = mem[i];
        if (!top) break;
        mem_mhz[n_mem] = last = top;
        ph_swprintf(mem_txt[n_mem], PH_ARRAY(mem_txt[0]), L"%u MHz", top);
        mem_ch[n_mem] = mem_txt[n_mem];
        n_mem++;
    }
}

static int nv_init(void)
{
    if (!lib) return 0;
    InitializeCriticalSection(&cs);
    SYM(init, "nvmlInit_v2");
    SYM(shutdown, "nvmlShutdown");
    SYM(count, "nvmlDeviceGetCount_v2");
    SYM(handle, "nvmlDeviceGetHandleByIndex_v2");
    SYM(name, "nvmlDeviceGetName");
    SYM(clock, "nvmlDeviceGetClockInfo");
    SYM(maxclock, "nvmlDeviceGetMaxClockInfo");
    SYM(memclks, "nvmlDeviceGetSupportedMemoryClocks");
    SYM(gfxclks, "nvmlDeviceGetSupportedGraphicsClocks");
    SYM(setlock, "nvmlDeviceSetGpuLockedClocks");
    SYM(resetlock, "nvmlDeviceResetGpuLockedClocks");
    SYM(util, "nvmlDeviceGetUtilizationRates");
    SYM(power, "nvmlDeviceGetPowerUsage");
    SYM(plimit, "nvmlDeviceGetPowerManagementLimit");
    SYM(pconstraints, "nvmlDeviceGetPowerManagementLimitConstraints");
    SYM(setplimit, "nvmlDeviceSetPowerManagementLimit");
    SYM(temp, "nvmlDeviceGetTemperature");
    SYM(tempv, "nvmlDeviceGetTemperatureV");
    SYM(getoffs, "nvmlDeviceGetClockOffsets");
    SYM(setoffs, "nvmlDeviceSetClockOffsets");
    SYM(getvf, "nvmlDeviceGetGpcClkVfOffset");
    SYM(vfrange, "nvmlDeviceGetGpcClkMinMaxVfOffset");
    SYM(setvf, "nvmlDeviceSetGpcClkVfOffset");
    SYM(setmem, "nvmlDeviceSetMemoryLockedClocks");
    SYM(resetmem, "nvmlDeviceResetMemoryLockedClocks");
    SYM(reasons, "nvmlDeviceGetCurrentClocksEventReasons");
    if (!nv.reasons) SYM(reasons, "nvmlDeviceGetCurrentClocksThrottleReasons");
    if (!nv.init || !nv.count || !nv.handle || !nv.clock || !nv.util || nv.init() != NVML_SUCCESS) {
        unload();
        return 0;
    }
    inited = 1;
    unsigned int n = 0;
    if (nv.count(&n) != NVML_SUCCESS || !n || nv.handle(0, &dev) != NVML_SUCCESS) {
        unload();
        return 0;
    }

    char nm[NVML_NAME_LEN] = "NVIDIA GPU";
    if (nv.name) nv.name(dev, nm, sizeof nm);
    nm[sizeof nm - 1] = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, nm, -1, dev_name, PH_ARRAY(dev_name)))
        lstrcpynW(dev_name, L"NVIDIA GPU", PH_ARRAY(dev_name));

    unsigned int pmin = 0, pmax = 0, pcur = 0;
    /* left by a run that was ended; one of an older version has fewer fields */
    saved j = { 0 };
    if (jr_get(JR_BOOT, L"Nvidia", &j, sizeof j) >= (int)offsetof(saved, vf_set)) {
        int v, lo, hi;
        if (j.vf_set && !vf_get(&v, &lo, &hi)) vf_set(j.vf);
        if (j.locked && nv.resetlock) nv.resetlock(dev);
        if (j.mem && nv.resetmem) nv.resetmem(dev);
        if (j.plimit && nv.plimit && nv.setplimit && nv.plimit(dev, &pcur) == NVML_SUCCESS && pcur == j.now)
            nv.setplimit(dev, j.plimit);
        ph_log("nvidia: released what an unclean exit left");
    }
    journal();
    unsigned int mx = 0;
    if (nv.maxclock && nv.maxclock(dev, NVML_CLOCK_GRAPHICS, &mx) == NVML_SUCCESS && mx > 300)
        hw_max = (int)mx;
    if (hw_max) find_min_clock();

    if (hw_max && nv.setlock && nv.resetlock) {
        for (int i = C_MAX; i <= C_MIN; i++) {
            ctls[i].min = hw_min;
            ctls[i].max = hw_max;
        }
        ctls[C_MAX].def = hw_max;
        ctls[C_MIN].def = hw_min;
        clk.min_mhz = hw_min;
        clk.max_mhz = hw_max;
        ph_register_gpu_clk(&clk);
    } else {
        ctls[C_MAX].flags |= CF_HIDDEN;
        ctls[C_MIN].flags |= CF_HIDDEN;
    }

    if (nv.plimit && nv.pconstraints && nv.setplimit &&
        nv.pconstraints(dev, &pmin, &pmax) == NVML_SUCCESS && pmax > pmin + 1000 &&
        nv.plimit(dev, &pcur) == NVML_SUCCESS) {
        orig_plimit = pcur;
        ctls[C_PLIM].min = (int32_t)((pmin + 999) / 1000 * 1000);
        ctls[C_PLIM].max = (int32_t)(pmax / 1000 * 1000);
        if (ctls[C_PLIM].min >= ctls[C_PLIM].max) {
            ctls[C_PLIM].min = (int32_t)pmin;
            ctls[C_PLIM].max = (int32_t)pmax;
        }
        ctls[C_PLIM].def = PH_CLAMP((int32_t)pcur, ctls[C_PLIM].min, ctls[C_PLIM].max);
    } else {
        ctls[C_PLIM].flags |= CF_HIDDEN;
    }

    find_mem();
    if (n_mem < 2) ctls[C_MEM].flags |= CF_HIDDEN;
    else {
        mem_clk.min_mhz = (int)mem_mhz[n_mem - 1];
        mem_clk.max_mhz = (int)mem_mhz[0];
        mem_clk.nlist = n_mem;
        ph_register_mem_clk(&mem_clk);
    }

    unsigned int v;
    if (!nv.power || nv.power(dev, &v) != NVML_SUCCESS) ctls[C_PWR].flags |= CF_HIDDEN;
    else ph_set_power_reader(PWR_GPU, read_power);
    sample();
    if (s_temp < 0) ctls[C_TEMP].flags |= CF_HIDDEN;

    ph_register_ctls(ctls, PH_ARRAY(ctls));
    uv_find();
    return 0;
}

static void nv_shutdown(void)
{
    if (!inited) { unload(); return; }
    if (uv.now != uv.orig || vf_on) uv_put(&uv, uv.orig);
    lk();
    user_min = user_max = clk_min = clk_max = 0;
    apply_lock();
    mem_back();
    plimit_back();
    ulk();
    unload();
}

static void nv_resume(void)
{
    if (!inited) return;
    s_ms = a_ms = 0;
    lk();
    if (locked) {
        lock_max = 0;       /* sleep may have dropped it: set it again */
        apply_lock();
    }
    ulk();
    if (plimit_written && ctls[C_PLIM].active) nv.setplimit(dev, (unsigned)ctls[C_PLIM].val);
}

static void nv_tick(void)
{
    if (!inited) return;
    uv_check();
    lk();
    int changed = 0;
    if (user_max && !ctls[C_MAX].active) { user_max = 0; changed = 1; }
    if (user_min && !ctls[C_MIN].active) { user_min = 0; changed = 1; }
    if (changed) apply_lock();
    ulk();
    if (!ctls[C_PLIM].active) plimit_back();
}

ph_backend bk_nvidia = {
    "nvidia",
    L"NVIDIA GPU",
    BK_GPU,
    nv_probe,
    nv_init,
    nv_shutdown,
    nv_resume,
    nv_tick,
    0
};
