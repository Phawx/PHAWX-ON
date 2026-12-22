/* Intel extras for Phawx ON: the controls that PawnIO's signed modules do not allow.
 *
 * - The second place Intel chips keep the power limits, in the memory controller's
 *   registers (MCHBAR + 59A0h). The lower of the two wins, so firmware that sets a low one
 *   there holds the chip under Phawx ON's TDP. This raises it as far as the TDP needs, and
 *   follows the TDP while it is on. It needs inpoutx64.dll (InpOut).
 * - Which side gets the power when there is not enough for both, the CPU cores or the GPU
 *   (MSR 63Ah and 642h), race to halt and the energy efficient turbo (MSR 1FCh bits 19 and
 *   20). They need WinRing0x64.dll and WinRing0x64.sys.
 *
 * Neither comes with Phawx ON: both drivers let any program that runs as administrator
 * reach the whole hardware. The user puts what they want next to this DLL. Nothing here
 * changes a Windows protection. If Windows refuses a driver, that part stays off.
 *
 * Only the entry points below are used, resolved at run time; nothing of InpOut or WinRing0
 * is included. The registers are from Intel's SDM volume 4 and from Linux
 * (drivers/thermal/intel/int340x_thermal/processor_thermal_rapl.c).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "phawx_plugin.h"

static const phx_host *H;
static phx_plugin *SELF;

/* ---------- InpOut: the memory controller's registers ---------- */

static struct {
    HMODULE lib;
    BOOL (__stdcall *open)(void);
    ULONG (__stdcall *in32)(ULONG);
    void (__stdcall *out32)(ULONG, ULONG);
    PBYTE (__stdcall *map)(PBYTE, DWORD, HANDLE *);
    BOOL (__stdcall *unmap)(HANDLE, PBYTE);
    HANDLE sec;
    PBYTE page;                                     /* MCHBAR + 5000h, one page */
} io;

#define UNITS (*(volatile uint32_t *)(io.page + 0x938))     /* as MSR 606h */
#define LIMIT (*(volatile uint64_t *)(io.page + 0x9A0))     /* as MSR 610h */
#define PL(v)    ((uint32_t)(v) & 0x7FFF)
#define PL2(v)   ((uint32_t)((v) >> 32) & 0x7FFF)
#define LOCKED(v) (((v) >> 63 & 1) || ((v) >> 31 & 1))

static HANDLE pci_mx;

static int pci_read(unsigned reg, uint32_t *v)      /* bus 0, device 0, function 0 */
{
    if (pci_mx) { DWORD w = WaitForSingleObject(pci_mx, 500); if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) return -1; }
    ULONG was = io.in32(0xCF8);
    io.out32(0xCF8, 0x80000000u | reg);
    *v = io.in32(0xCFC);
    io.out32(0xCF8, was);
    if (pci_mx) ReleaseMutex(pci_mx);
    return 0;
}

/* why it does not work, or NULL */
static const wchar_t *io_open(const wchar_t *path)
{
    uint32_t id, lo, hi;
    uint64_t base, msr;
    io.lib = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!io.lib) return L"inpoutx64.dll could not be loaded";
#define SYM(f, s) (io.f = (__typeof__(io.f))(void *)GetProcAddress(io.lib, s))
    SYM(open, "IsInpOutDriverOpen");
    SYM(in32, "DlPortReadPortUlong");
    SYM(out32, "DlPortWritePortUlong");
    SYM(map, "MapPhysToLin");
    SYM(unmap, "UnmapPhysicalMemory");
#undef SYM
    if (!io.open || !io.in32 || !io.out32 || !io.map || !io.unmap) return L"this inpoutx64.dll is too old";
    if (!io.open()) return L"Windows did not start the InpOut driver";
    if (pci_read(0, &id) || (id & 0xFFFF) != 0x8086 || pci_read(0x48, &lo) || pci_read(0x4C, &hi)) return L"no Intel memory controller";
    if (!(lo & 1)) return L"the firmware hides the second power limit";
    base = ((uint64_t)(hi & 0x3FF) << 32 | lo) & ~(uint64_t)0x7FFF;
    if (base < 0x10000000) return L"no Intel memory controller";
    io.page = io.map((PBYTE)(uintptr_t)(base + 0x5000), 0x1000, &io.sec);
    if (!io.page) return L"the second power limit could not be reached";
    /* the right place: the same units and a limit that is one */
    if (H->msr_read(SELF, 0x606, -1, &msr) || UNITS != (uint32_t)msr || !PL(LIMIT) || LIMIT == ~0ull) return L"no second power limit on this chip";
    if (LOCKED(LIMIT)) return L"the firmware locks the second power limit";
    return NULL;
}

static void io_close(void)
{
    if (io.page) io.unmap(io.sec, io.page);
    io.page = NULL;
    /* the DLL stays loaded: unloading it closes its driver, and nothing is won by it */
}

/* ---------- WinRing0: MSRs ---------- */

static struct {
    HMODULE lib;
    BOOL (WINAPI *init)(void);
    void (WINAPI *deinit)(void);
    DWORD (WINAPI *status)(void);
    BOOL (WINAPI *rd)(DWORD, PDWORD, PDWORD, DWORD_PTR);
    BOOL (WINAPI *wr)(DWORD, DWORD, DWORD, DWORD_PTR);
    int on;
} wr0;

static const wchar_t *wr_open(const wchar_t *path)
{
    wr0.lib = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wr0.lib) return L"WinRing0x64.dll could not be loaded";
#define SYM(f, s) (wr0.f = (__typeof__(wr0.f))(void *)GetProcAddress(wr0.lib, s))
    SYM(init, "InitializeOls");
    SYM(deinit, "DeinitializeOls");
    SYM(status, "GetDllStatus");
    SYM(rd, "RdmsrTx");
    SYM(wr, "WrmsrTx");
#undef SYM
    if (!wr0.init || !wr0.deinit || !wr0.status || !wr0.rd || !wr0.wr) return L"this WinRing0x64.dll is too old";
    if (!wr0.init() || wr0.status()) return L"Windows did not start the WinRing0 driver";
    wr0.on = 1;
    return NULL;
}

static int msr_rd(uint32_t msr, int cpu, uint64_t *v)
{
    DWORD lo = 0, hi = 0;
    if (!wr0.on || !wr0.rd(msr, &lo, &hi, (DWORD_PTR)1 << cpu)) return -1;
    *v = (uint64_t)hi << 32 | lo;
    return 0;
}

static int msr_wr(uint32_t msr, int cpu, uint64_t v) { return wr0.on && wr0.wr(msr, (DWORD)v, (DWORD)(v >> 32), (DWORD_PTR)1 << cpu) ? 0 : -1; }

/* ---------- what was there before ----------
   The chip keeps all of this until Windows restarts. So what is changed is noted in
   [plugin:intelextra] with the time Windows started: a run that follows one that was ended
   takes the original from there. */

enum { V_LIMIT, V_CPU, V_GPU, V_RTH, V_EE, V_N };
static const char *const keep_key[V_N] = { "limit", "pp0", "pp1", "halt", "turbo" };
static uint64_t orig[V_N];
static uint8_t have[V_N], changed[V_N];
static int cpus;

static int boot_time(void)                          /* seconds; the clock may be set while Windows runs, a restart takes longer */
{
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    uint64_t s = ((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000000ull - 13000000000ull;
    return (int)(s - GetTickCount64() / 1000);
}

static void note(int i, int on)
{
    char b[24];
    if (changed[i] == on) return;
    changed[i] = (uint8_t)on;
    snprintf(b, sizeof b, "%llx", (unsigned long long)orig[i]);
    H->cfg_set_str(SELF, keep_key[i], on ? b : NULL);
    if (on) H->cfg_set_int(SELF, "boot", boot_time());
}

static void original(int i, uint64_t now)
{
    char b[32];
    orig[i] = now;
    have[i] = 1;
    int d = boot_time() - H->cfg_get_int(SELF, "boot", 0);
    if (!H->cfg_get_str(SELF, keep_key[i], b, sizeof b)) return;
    if (d >= -15 && d <= 15) orig[i] = strtoull(b, NULL, 16);
    else H->cfg_set_str(SELF, keep_key[i], NULL);
}

/* ---------- the second power limit ---------- */

static CRITICAL_SECTION cs;
static HANDLE th, stop;
static volatile LONG lifting;
static uint64_t ours;                               /* the last value written, 0 = none */

static int tdp_set(void)
{
    int32_t v;
    int a = 0, b = 0;
    if (H->ctl_get(SELF, "cpu.tdp", &v, &a)) a = 0;
    if (H->ctl_get(SELF, "cpu.tdpboost", &v, &b)) b = 0;
    return a || b;
}

/* never lower than the firmware's, never lower than the TDP the user has set */
static int lift(void)
{
    uint64_t m, now, to;
    int r = 0, on = tdp_set();
    if (H->msr_read(SELF, 0x610, -1, &m) || !PL(m) || !PL2(m)) return -1;
    EnterCriticalSection(&cs);
    now = LIMIT;
    /* the firmware has written another one since, on battery for example: that is what goes back */
    if (now != ours && now != orig[V_LIMIT] && !LOCKED(now) && PL(now)) orig[V_LIMIT] = now;
    to = orig[V_LIMIT];
    if (!on) m = 0;
    if (PL(to) < PL(m)) to = (to & ~0x7FFFull) | PL(m);
    if (PL2(to) < PL2(m)) to = (to & ~(0x7FFFull << 32)) | (uint64_t)PL2(m) << 32;
    if (lifting && now != to) {
        if (LOCKED(now)) r = -1;
        else { ours = to; LIMIT = to; if (LIMIT != to) r = -1; }
    }
    LeaveCriticalSection(&cs);
    return r;
}

/* AutoTDP moves the TDP while a game runs, and some firmware writes its own limit again */
static DWORD WINAPI follow(void *arg)
{
    (void)arg;
    while (WaitForSingleObject(stop, 500) == WAIT_TIMEOUT) if (lifting) lift();
    return 0;
}

static int limit_back(void)
{
    EnterCriticalSection(&cs);
    InterlockedExchange(&lifting, 0);
    int r = 0;
    /* what is there now is the firmware's own if it is not what was written here */
    if (changed[V_LIMIT] && ours && LIMIT != ours) { ours = 0; LeaveCriticalSection(&cs); return 0; }
    if (changed[V_LIMIT]) { ours = 0; LIMIT = orig[V_LIMIT]; r = LIMIT == orig[V_LIMIT] ? 0 : -1; }
    LeaveCriticalSection(&cs);
    return r;
}

static int PHX_CALL set_limit(phx_control *c, int32_t v)
{
    (void)c;
    if (!v) { if (limit_back()) return -1; note(V_LIMIT, 0); return 0; }
    note(V_LIMIT, 1);
    InterlockedExchange(&lifting, 1);
    if (lift()) { limit_back(); note(V_LIMIT, 0); return -1; }
    return 0;
}

static int PHX_CALL get_shown(phx_control *c, int32_t *v)
{
    (void)c;
    uint64_t l = LIMIT;
    *v = (int32_t)(PL(l) << 16 | PL2(l));
    return 0;
}

static void PHX_CALL fmt_shown(const phx_control *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    unsigned u = UNITS & 15;
    _snwprintf(b, (size_t)n, L"%u and %u W", ((unsigned)v >> 16) >> u, ((unsigned)v & 0xFFFF) >> u);
    b[n - 1] = 0;
}

/* ---------- MSRs ---------- */

typedef struct { uint32_t msr; uint8_t shift, bits, all; } field;
static const field F[V_N] = {
    [V_CPU] = { 0x63A, 0, 5, 0 }, [V_GPU] = { 0x642, 0, 5, 0 },         /* 0..31, the higher one goes first */
    /* 1 = off, on every core. Bit 19 is energy efficiency: Intel's own intel_pstate in Linux switches it by that name.
       Bit 20 is then race to halt. Manuals from about 2017 to 2019 had the two texts the other way round. */
    [V_RTH] = { 0x1FC, 20, 1, 1 }, [V_EE] = { 0x1FC, 19, 1, 1 },
};

static int fld_rd(int i, int cpu, uint64_t *v)
{
    if (msr_rd(F[i].msr, cpu, v)) return -1;
    *v = *v >> F[i].shift & ((1u << F[i].bits) - 1);
    return 0;
}

static int fld_wr(int i, uint64_t v)
{
    uint64_t m, mask = (uint64_t)((1u << F[i].bits) - 1) << F[i].shift;
    for (int c = 0; c < (F[i].all ? cpus : 1); c++) {
        if (msr_rd(F[i].msr, c, &m) || msr_wr(F[i].msr, c, (m & ~mask) | v << F[i].shift)) return -1;
        if (fld_rd(i, c, &m) || m != v) return -1;
    }
    return 0;
}

static int which(const phx_control *c) { return (int)(intptr_t)c->user; }
static int is_bit(int i) { return F[i].bits == 1; }

static int PHX_CALL get_fld(phx_control *c, int32_t *out)
{
    uint64_t v;
    if (fld_rd(which(c), 0, &v)) return -1;
    *out = is_bit(which(c)) ? !v : (int32_t)v;
    return 0;
}

static int PHX_CALL set_fld(phx_control *c, int32_t v)
{
    int i = which(c);
    uint64_t to = is_bit(i) ? !v : (uint64_t)v;
    note(i, to != orig[i]);
    if (!fld_wr(i, to)) return 0;
    if (!fld_wr(i, orig[i])) note(i, 0);
    return -1;
}

/* ---------- rows ---------- */

enum { C_HDR, C_LIMIT, C_SHOWN, C_CPU, C_GPU, C_RTH, C_EE, C_N };
#define ROW .size = sizeof(phx_control), .page = PHX_PAGE_CPU
static phx_control ctl[C_N] = {
    [C_HDR] = { ROW, .type = PHX_HEADER, .label = L"Intel extras" },
    [C_LIMIT] = { ROW, .type = PHX_TOGGLE, .key = "limit2", .label = L"Lift the second power limit", .order = 1,
                  .flags = PHX_F_DANGER | PHX_F_PROFILE, .set = set_limit,
                  .desc = L"The firmware keeps a second power limit, and the lower one wins. On some devices it is what keeps the case "
                          L"and the battery cool. This raises it as far as the TDP needs, until it is turned off or Phawx ON exits." },
    [C_SHOWN] = { ROW, .type = PHX_INFO, .label = L"Second power limit", .order = 2, .get = get_shown, .fmt = fmt_shown },
    [C_CPU] = { ROW, .type = PHX_SLIDER, .key = "cpufirst", .label = L"CPU power priority", .order = 3, .max = 31, .step = 1,
                .flags = PHX_F_PROFILE, .get = get_fld, .set = set_fld, .user = (void *)V_CPU },
    [C_GPU] = { ROW, .type = PHX_SLIDER, .key = "gpufirst", .label = L"GPU power priority", .order = 4, .max = 31, .step = 1,
                .flags = PHX_F_PROFILE, .get = get_fld, .set = set_fld, .user = (void *)V_GPU },
    [C_RTH] = { ROW, .type = PHX_TOGGLE, .key = "halt", .label = L"Race to halt", .order = 5,
                .flags = PHX_F_PROFILE, .get = get_fld, .set = set_fld, .user = (void *)V_RTH },
    [C_EE] = { ROW, .type = PHX_TOGGLE, .key = "eeturbo", .label = L"Energy efficient turbo", .order = 6,
               .flags = PHX_F_PROFILE, .get = get_fld, .set = set_fld, .user = (void *)V_EE },
};

/* ---------- start and end ---------- */

static void PHX_CALL down(void)
{
    if (stop) SetEvent(stop);
    if (th) WaitForSingleObject(th, 1000);
    if (have[V_LIMIT] && !limit_back()) note(V_LIMIT, 0);
    for (int i = V_CPU; i < V_N; i++) if (changed[i] && !fld_wr(i, orig[i])) note(i, 0);
    io_close();
    if (wr0.on) wr0.deinit();
    wr0.on = 0;
}

static phx_info info = { .size = sizeof info, .name = L"Intel extras", .version = L"1.0", .shutdown = down };

static int there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

PHX_EXPORT int PHX_CALL phx_plugin_init(const phx_host *host, phx_plugin *self, const phx_info **out)
{
    wchar_t a[MAX_PATH], b[MAX_PATH], msg[128];
    const wchar_t *no1 = NULL, *no2 = NULL;
    uint64_t v;
    int got = 0;
    H = host;
    SELF = self;
    *out = &info;
    if (host->platform->vendor != 1 || host->platform->family != 6) return PHX_UNSUPPORTED;
    _snwprintf(a, MAX_PATH, L"%s\\inpoutx64.dll", host->plugin_dir(self));
    _snwprintf(b, MAX_PATH, L"%s\\WinRing0x64.dll", host->plugin_dir(self));
    a[MAX_PATH - 1] = b[MAX_PATH - 1] = 0;
    if (!there(a) && !there(b)) {
        host->set_status(self, L"inpoutx64.dll and WinRing0x64.dll are missing from plugins\\intelextra");
        return PHX_ERROR;
    }
    cpus = host->platform->logical_cpus;
    if (cpus < 1) cpus = 1;
    if (cpus > 64) cpus = 64;
    for (int i = 0; i < C_N; i++) ctl[i].flags |= PHX_F_HIDDEN;

    if (there(a)) {
        pci_mx = CreateMutexW(NULL, FALSE, L"Global\\Access_PCI");
        if (!pci_mx) pci_mx = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"Global\\Access_PCI");
        if (!host->hw_ready(self)) no1 = L"the second power limit needs PawnIO as well";
        else no1 = io_open(a);
        if (!no1) {
            InitializeCriticalSection(&cs);
            original(V_LIMIT, LIMIT);
            if (LIMIT != orig[V_LIMIT]) { changed[V_LIMIT] = 1; if (!limit_back()) note(V_LIMIT, 0); }     /* an ended run's */
            stop = CreateEventW(NULL, TRUE, FALSE, NULL);
            if (stop) th = CreateThread(NULL, 0, follow, NULL, 0, NULL);
            if (!th) { no1 = L"it could not start its thread"; have[V_LIMIT] = 0; }
        }
        if (no1) io_close();
        else { ctl[C_LIMIT].flags &= ~PHX_F_HIDDEN; ctl[C_SHOWN].flags &= ~PHX_F_HIDDEN; got = 1; }
    }
    if (there(b) && !(no2 = wr_open(b))) {
        for (int i = V_CPU, c = C_CPU; i < V_N; i++, c++) {
            if (fld_rd(i, 0, &v)) continue;
            original(i, v);
            if (v != orig[i]) { changed[i] = 1; if (!fld_wr(i, orig[i])) note(i, 0); }
            ctl[c].def = is_bit(i) ? !orig[i] : (int32_t)orig[i];
            ctl[c].flags &= ~PHX_F_HIDDEN;
            got = 1;
        }
    }
    if (no1) phx_logf(host, self, "inpout: %ls", no1);
    if (no2) phx_logf(host, self, "winring0: %ls", no2);
    if (!got) {
        host->set_status(self, no1 ? no1 : no2 ? no2 : L"this chip has none of these");
        down();
        return PHX_ERROR;
    }
    ctl[C_HDR].flags &= ~PHX_F_HIDDEN;
    for (int i = 0; i < C_N; i++) if (host->add_control(self, &ctl[i])) { down(); return PHX_ERROR; }
    if (no1 || no2) {
        _snwprintf(msg, 128, L"part of it: %s", no1 ? no1 : no2);
        msg[127] = 0;
        host->set_status(self, msg);
    } else if (io.page) host->set_status(self, L"InpOut driver stays installed after exit");
    return PHX_OK;
}
