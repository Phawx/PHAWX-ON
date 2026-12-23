#include "phawx.h"

/* Intel clock limits and undervolting, through registers that not every chip leaves open.
   Each one is tried at start by writing back what it holds, and checked again by reading
   after every write: where the firmware locks it, its rows are not there.

   PawnIO's IntelMSR module lets the three clock registers be written from 0.2.12 on. */

#define MSR_OC_MAILBOX   0x150
#define MSR_TURBO        0x1AD      /* highest ratio by number of busy cores, a byte each; P-cores on a hybrid */
#define MSR_TURBO_E      0x650      /* the same for the E-cores */
#define MSR_UNCORE       0x620      /* 6:0 highest ratio, 14:8 lowest */

enum { R_TURBO, R_TURBO_E, R_UNCORE, R_N };
static const uint32_t msr_of[R_N] = { MSR_TURBO, MSR_TURBO_E, MSR_UNCORE };

typedef struct { uint64_t orig, now; } reg;
static reg regs[R_N];
static int have[R_N], wrote;                    /* wrote: a bit for each register that is not as it was */

static void journal(void) { jr_put(JR_BOOT, L"IntelClocks", regs, wrote ? sizeof regs : 0); }

static int top_ratio(uint64_t v)
{
    int m = 0;
    for (int i = 0; i < 8; i++) { int b = (int)(v >> (8 * i)) & 0xFF; if (b > m) m = b; }
    return m;
}

static CRITICAL_SECTION rcs;                    /* wrote, regs and the journal: AutoTDP's worker and the main thread */

static int put_locked(int i, uint64_t v)
{
    uint64_t back;
    int was = wrote;
    uint64_t old = regs[i].now;
    if (!(was & (1 << i)) && v == regs[i].orig) return 0;
    if ((was & (1 << i)) && v == regs[i].now && !drv_rdmsr(msr_of[i], &back) && back == v) return 0;
    wrote |= 1 << i;
    regs[i].now = v;
    if (wrote != was || i != R_UNCORE) journal();    /* AutoTDP moves the uncore: that it was written is enough */
    if (drv_wrmsr(msr_of[i], v) || drv_rdmsr(msr_of[i], &back) || back != v) {
        drv_wrmsr(msr_of[i], old);
        regs[i].now = old;
        if (!(was & (1 << i))) wrote &= ~(1 << i);
        journal();
        return -1;
    }
    if (v == regs[i].orig) {
        wrote &= ~(1 << i);
        journal();
    }
    return 0;
}

static int put(int i, uint64_t v)
{
    ph_lock(&rcs);
    int r = put_locked(i, v);
    LeaveCriticalSection(&rcs);
    return r;
}

/* ---------- turbo limits ----------
   One for each kind of core, and for whoever wants it one for each number of busy (P-)cores:
   byte i of 1ADh holds while i + 1 of them work. The lowest of them counts, and none goes above
   what the firmware allows. */

enum { C_HDR, C_TP, C_TE, C_UMAX, C_UMIN, C_BHDR, C_B1, C_N = C_B1 + 8 };
static ph_ctl ctls[C_N];

static int turbo_put(int i)
{
    uint64_t v = regs[i].orig;
    for (int k = 0; k < 8; k++) {
        const ph_ctl *all = &ctls[C_TP + i], *own = &ctls[C_B1 + k];
        int b = (int)(v >> (8 * k)) & 0xFF;
        if (all->active && all->val / 100 < b) b = all->val / 100;
        if (i == R_TURBO && own->active && !(own->flags & CF_HIDDEN) && own->val / 100 < b) b = own->val / 100;
        v = (v & ~(0xFFull << (8 * k))) | (uint64_t)b << (8 * k);
    }
    return put(i, v);
}

static int turbo_row(ph_ctl *c, int on, int32_t v)
{
    int32_t ov = c->val;
    uint8_t oa = c->active;
    c->active = (uint8_t)on;
    c->val = v;
    int r = turbo_put(c->arg & 0xFF);
    if (r) { c->active = oa; c->val = ov; }
    return r;
}

static int set_turbo(ph_ctl *c, int32_t v) { return turbo_row(c, 1, v); }
static void release_turbo(ph_ctl *c) { if (turbo_row(c, 0, c->def)) c->flags |= CF_KEPT; }

static int get_turbo(ph_ctl *c, int32_t *o)
{
    uint64_t v;
    if (drv_rdmsr(msr_of[c->arg & 0xFF], &v)) return -1;
    *o = (c->arg >> 8 ? (int)(v >> (8 * ((c->arg >> 8) - 1))) & 0xFF : top_ratio(v)) * 100;
    return 0;
}

/* ---------- uncore ---------- */

static int auto_max;                            /* AutoTDP's limit in MHz, 0 = none */
static CRITICAL_SECTION cs;

static int unc_put(void)
{
    uint64_t v = regs[R_UNCORE].orig;
    int mx = (int)(v & 0x7F), mn = (int)(v >> 8) & 0x7F;
    if (ctls[C_UMAX].active) mx = PH_CLAMP(ctls[C_UMAX].val / 100, 1, mx);
    if (ctls[C_UMIN].active) mn = ctls[C_UMIN].val / 100;
    if (auto_max && auto_max / 100 < mx) mx = auto_max / 100;
    if (mn > mx) mn = mx;
    return put(R_UNCORE, (v & ~0x7F7Full) | (uint64_t)mx | (uint64_t)mn << 8);
}

static int unc_row(ph_ctl *c, int on, int32_t v)
{
    int32_t ov = c->val;
    uint8_t oa = c->active;
    ph_lock(&cs);
    c->active = (uint8_t)on;
    c->val = v;
    int r = unc_put();
    if (r) { c->active = oa; c->val = ov; }
    LeaveCriticalSection(&cs);
    return r;
}

static int set_unc(ph_ctl *c, int32_t v) { return unc_row(c, 1, v); }
static void release_unc(ph_ctl *c) { if (unc_row(c, 0, c->def)) c->flags |= CF_KEPT; }

static int get_unc(ph_ctl *c, int32_t *o)
{
    uint64_t v;
    if (drv_rdmsr(MSR_UNCORE, &v)) return -1;
    *o = (int32_t)(v >> (c->arg ? 8 : 0) & 0x7F) * 100;
    return 0;
}

static int unc_max(ph_clk *d, int mhz)
{
    int o = auto_max;
    ph_lock(&cs);
    auto_max = PH_CLAMP(mhz, d->min_mhz, d->max_mhz);
    int r = unc_put();
    if (r) auto_max = o;
    LeaveCriticalSection(&cs);
    return r;
}

static int unc_reset(ph_clk *d)
{
    (void)d;
    ph_lock(&cs);
    auto_max = 0;
    int r = unc_put();
    LeaveCriticalSection(&cs);
    return r;
}

static ph_clk unc_clk = { .name = L"Uncore", .step_mhz = 100, .set_max = unc_max, .reset = unc_reset };

/* ---------- voltage offsets: the overclocking mailbox ----------
   Bit 63 starts a command, 42:40 pick the plane, 39:32 the command (0x10 read, 0x11 write),
   31:21 hold the offset in 1/1.024 mV, signed. The bits below (a fixed voltage, a ratio) are the
   firmware's and stay as they are. A chip with undervolt protection answers with
   the old offset. */

enum { PL_CORE = 1 << 0, PL_GT = 1 << 1, PL_CACHE = 1 << 2, PL_SA = 1 << 3, PL_IO = 1 << 4, PL_E = 1 << 5, PL_ALL = 6 };

typedef struct { int32_t orig[PL_ALL]; uint32_t mask; } volts;
static uint32_t rest[PL_ALL];                   /* bits 20:0 as read */
static volts vj;                                /* raw 11-bit offsets from before the first write */

static int mbox(int plane, int wr, int32_t raw, int32_t *out)
{
    uint64_t v = 1ull << 63 | (uint64_t)plane << 40 | (uint64_t)(wr ? 0x11 : 0x10) << 32 | (wr ? (uint64_t)((uint32_t)raw & 0x7FF) << 21 | rest[plane] : 0);
    if (drv_wrmsr(MSR_OC_MAILBOX, v)) return -1;
    for (int i = 0;; i++) {
        if (drv_rdmsr(MSR_OC_MAILBOX, &v)) return -1;
        if (!(v >> 63)) break;
        if (i == 50) return -1;
        Sleep(1);
    }
    if (wr) return 0;
    if ((v >> 32) & 0xFF) return -1;            /* this plane does not answer */
    rest[plane] = (uint32_t)v & 0x1FFFFF;
    int32_t r = (int32_t)(v >> 21) & 0x7FF;
    *out = r & 0x400 ? r - 0x800 : r;
    return 0;
}

static int plane_put(int plane, int32_t raw)
{
    int32_t b;
    if (mbox(plane, 0, 0, &b)) return -1;       /* what is below the offset now */
    return mbox(plane, 1, raw, NULL) || mbox(plane, 0, 0, &b) || b != raw ? -1 : 0;
}

static int32_t to_raw(int mv) { return (mv * 1024 + (mv < 0 ? -500 : 500)) / 1000; }
static int to_mv(int32_t raw) { return (raw * 1000 + (raw < 0 ? -512 : 512)) / 1024; }

static void vjournal(void) { jr_put(JR_BOOT, L"IntelVolts", &vj, vj.mask ? sizeof vj : 0); }

enum { U_CPU, U_CACHE, U_E, U_GT, U_SA, U_IO, U_N };
static ph_uv uvs[U_N];

/* The cache goes with the cores unless it has an offset of its own. */
static int32_t raw_for(int p, const ph_uv *u, int v)
{
    const ph_uv *own = &uvs[U_CACHE];
    if (p == 2) {
        int cache = u == own ? v : own->now;
        int cores = u == &uvs[U_CPU] ? v : uvs[U_CPU].now;
        if (cache) return to_raw(cache);
        return cores == uvs[U_CPU].orig ? vj.orig[p] : to_raw(cores);
    }
    return v == u->orig ? vj.orig[p] : to_raw(v);
}

static int uv_apply(ph_uv *u, int v)
{
    uint32_t m = vj.mask;
    int r = 0;
    vj.mask |= (uint32_t)u->arg;
    if (vj.mask != m) vjournal();
    for (int p = 0; p < PL_ALL && !r; p++)
        if (u->arg & (1 << p)) r = plane_put(p, raw_for(p, u, v));
    if (r && v != u->orig) {                    /* not half of it */
        int bad = 0;
        for (int p = 0; p < PL_ALL; p++) if (u->arg & (1 << p)) bad |= plane_put(p, raw_for(p, u, u->now));
        if (!bad) { vj.mask = m; vjournal(); }
        return -1;
    }
    if (!r && v == u->orig) {
        for (int p = 0; p < PL_ALL; p++) if ((u->arg & (1 << p)) && raw_for(p, u, v) == vj.orig[p]) vj.mask &= ~(1u << p);
        vjournal();
    }
    return r;
}

/* Which plane is what: 0 cores, 1 iGPU, 2 cache, 3 system agent by most public sources; 4 is the
   analog I/O for them and the system agent for one written for newer chips, which also has the
   E-cores at 5. So 4 and 5 are rows of their own, there only where the mailbox takes them. */
static ph_uv uvs[U_N] = {
    /* cores and cache share a supply on most chips, where the higher of the two offsets counts */
    [U_CPU] = { .key = "cpu.uv", .label = L"CPU undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv_apply,
      .arg = PL_CORE | PL_CACHE, .page = PG_CPU, .order = 121 },
    [U_CACHE] = { .key = "cpu.uv_cache", .label = L"Cache undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv_apply,
      .arg = PL_CACHE, .page = PG_CPU, .order = 122, .flags = CF_ADVANCED, .zero = L"As the cores", .sub = L"On most chips the smaller of the two counts" },
    [U_E] = { .key = "cpu.uv_e", .label = L"E-core undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv_apply,
      .arg = PL_E, .page = PG_CPU, .order = 123, .flags = CF_ADVANCED, .sub = L"Voltage plane 5" },
    [U_GT] = { .key = "gpu.uv", .label = L"iGPU undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = uv_apply, .arg = PL_GT,
      .page = PG_GPU, .order = 318, .load = UL_GPU, .vendor = 0x8086, .igpu = 1 },
    [U_SA] = { .key = "cpu.uv_sa", .label = L"System agent undervolt", .unit = L"mV", .deepest = -100, .step = 5, .stage = 25, .put = uv_apply,
      .arg = PL_SA, .page = PG_CPU, .order = 124, .flags = CF_ADVANCED, .load = UL_MEM, .sub = L"Voltage plane 3" },
    [U_IO] = { .key = "cpu.uv_io", .label = L"Voltage plane 4 undervolt", .unit = L"mV", .deepest = -100, .step = 5, .stage = 25, .put = uv_apply,
      .arg = PL_IO, .page = PG_CPU, .order = 125, .flags = CF_ADVANCED, .load = UL_MEM, .sub = L"Analog I/O, or the uncore on newer chips" },
};
static ph_ctl uv_hdr = { .label = L"CPU voltage", .type = CT_HEADER, .page = PG_CPU, .order = 120 };

/* An offset that can be read is still locked on most newer chips. One step of a thousandth of
   a volt there and back tells. */
static int plane_open(int p)
{
    int32_t v;
    if (mbox(p, 0, 0, &v)) return 0;
    vj.orig[p] = v;
    int ok = !plane_put(p, v - 1);
    return !plane_put(p, v) && ok;
}

/* Windows' virtualization-based security, like Hyper-V, runs Windows on top of a hypervisor, which decides about
   this register: ThrottleStop's author found it closed then. That looks the same as a lock in the firmware from
   here. Microsoft's hypervisor specification says how to see it: leaf 1, ECX bit 31; the name in leaf 40000000h; and
   the right to create partitions (40000003h, EBX bit 0), which only the Windows on the PC itself has. It is for the
   user to know, and never turned off here. */
static int on_hypervisor(void)
{
    uint32_t r[4];
    cpuidex(1, 0, r);
    if (!(r[2] >> 31)) return 0;
    cpuidex(0x40000000, 0, r);
    if (r[1] != 0x7263694D || r[2] != 0x666F736F || r[3] != 0x76482074 || r[0] < 0x40000003) return 0;     /* "Microsoft Hv" */
    cpuidex(0x40000003, 0, r);
    return r[1] & 1;
}

static int get_vbs(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_DIM; return 0; }
static void fmt_vbs(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)v;
    lstrcpynW(b, c->arg ? L"Phawx ON leaves that on. The BIOS may lock it too." : L"No undervolt: Windows' security (VBS) may block it.", n);
}
static ph_ctl vbs[2] = {
    { .label = L"Undervolt", .type = CT_STATUS, .page = PG_CPU, .order = 121, .flags = CF_NOSAVE, .get = get_vbs, .fmt = fmt_vbs },
    { .label = L"Undervolt", .type = CT_STATUS, .page = PG_CPU, .order = 121, .flags = CF_NOSAVE, .get = get_vbs, .fmt = fmt_vbs, .arg = 1 },
};

static void volts_init(void)
{
    volts j;
    int n = 0, len = jr_get(JR_BOOT, L"IntelVolts", &j, sizeof j);
    if (len == sizeof j - sizeof j.orig[0]) { j.mask = (uint32_t)j.orig[PL_ALL - 1]; len = sizeof j; }      /* 1.7.0: five planes */
    if (len == sizeof j) {
        for (int p = 0; p < PL_ALL; p++) if (j.mask & (1u << p)) plane_put(p, j.orig[p]);
        ph_log("intel: voltages put back after an unclean exit");
    }
    vj.mask = 0;
    vjournal();
    for (int i = 0; i < U_N; i++) uvs[i].now = uvs[i].orig = 0;
    for (int i = 0; i < U_N; i++) {
        int ok = i != U_E || g_plat.hybrid;
        for (int p = 0; p < PL_ALL && ok; p++) if (uvs[i].arg & (1 << p)) ok = plane_open(p);
        if (!ok) continue;
        int p = 0;
        while (!(uvs[i].arg & (1 << p))) p++;
        uvs[i].orig = i == U_CACHE ? 0 : to_mv(vj.orig[p]);
        uv_register(&uvs[i]);
        if (uvs[i].page == PG_CPU) n++;
    }
    int hv = !n && on_hypervisor();
    if (n || hv) ph_register_ctl(&uv_hdr);
    if (hv) ph_register_ctls(vbs, 2);
    ph_log("intel: voltage offsets %s", n ? "open" : hv ? "closed: by Windows' hypervisor (virtualization-based security), or by the firmware" : "locked by the firmware or not there");
}

/* ---------- rows ---------- */

#define HWF (CF_OPTIONAL | CF_REAPPLY | CF_PROFILE)

static ph_ctl ctls[C_N] = {
    [C_HDR] = { .label = L"Clock limits", .type = CT_HEADER, .page = PG_CPU, .order = 112 },
    [C_TP] = { .key = "cpu.turbo_p", .label = L"Turbo limit", .type = CT_SLIDER, .page = PG_CPU, .flags = HWF, .step = 100,
      .unit = L"MHz", .get = get_turbo, .set = set_turbo, .release = release_turbo, .fmt = fmt_mhz, .arg = R_TURBO, .order = 113 },
    [C_TE] = { .key = "cpu.turbo_e", .label = L"E-core turbo limit", .type = CT_SLIDER, .page = PG_CPU, .flags = HWF, .step = 100,
      .unit = L"MHz", .get = get_turbo, .set = set_turbo, .release = release_turbo, .fmt = fmt_mhz, .arg = R_TURBO_E, .order = 114 },
    [C_UMAX] = { .key = "cpu.uncmax", .label = L"Uncore max clock", .type = CT_SLIDER, .page = PG_CPU, .flags = HWF | CF_AUTOTDP, .step = 100,
      .unit = L"MHz", .get = get_unc, .set = set_unc, .release = release_unc, .fmt = fmt_mhz, .arg = 0, .order = 115 },
    [C_UMIN] = { .key = "cpu.uncmin", .label = L"Uncore min clock", .type = CT_SLIDER, .page = PG_CPU, .flags = HWF | CF_ADVANCED,
      .step = 100, .unit = L"MHz", .get = get_unc, .set = set_unc, .release = release_unc, .fmt = fmt_mhz, .arg = 1, .order = 116 },
    [C_BHDR] = { .label = L"Turbo limit by busy cores", .type = CT_HEADER, .page = PG_CPU, .order = 117, .flags = CF_ADVANCED },
#define BUSY(n, l) [C_B1 + n - 1] = { .key = "cpu.turbo_" #n, .label = l, .type = CT_SLIDER, .page = PG_CPU, .flags = HWF | CF_ADVANCED, .step = 100, \
      .unit = L"MHz", .get = get_turbo, .set = set_turbo, .release = release_turbo, .fmt = fmt_mhz, .arg = R_TURBO | n << 8, .order = 117 }
    BUSY(1, L"1 core busy"), BUSY(2, L"2 cores busy"), BUSY(3, L"3 cores busy"), BUSY(4, L"4 cores busy"), BUSY(5, L"5 cores busy"),
    BUSY(6, L"6 cores busy"), BUSY(7, L"7 cores busy"), BUSY(8, L"8 cores busy"),
};

static int it_probe(void) { return g_plat.vendor == VENDOR_INTEL; }

static int it_init(void)
{
    reg j[R_N];
    if (!drv_ok()) return 0;
    InitializeCriticalSection(&cs);
    InitializeCriticalSection(&rcs);
    int left = jr_get(JR_BOOT, L"IntelClocks", j, sizeof j) == sizeof j;
    for (int i = 0; i < R_N; i++) {
        uint64_t v;
        have[i] = 0;
        if ((i == R_TURBO_E && !g_plat.hybrid) || drv_rdmsr(msr_of[i], &v)) continue;
        /* left by a run that was ended, unless somebody has changed it since. AutoTDP's last
           uncore limit is not in the journal: it only ever goes below the original. */
        if (left && j[i].orig && j[i].orig != v && (v == j[i].now || (i == R_UNCORE && (v & 0x7F) <= (j[i].orig & 0x7F)))) {
            if (!drv_wrmsr(msr_of[i], j[i].orig)) v = j[i].orig;
            ph_log("intel: clock limit %x put back after an unclean exit", (unsigned)msr_of[i]);
        }
        regs[i].orig = regs[i].now = v;
        int top = i == R_UNCORE ? (int)(v & 0x7F) : top_ratio(v);
        if (top < 8 || top > 120 || drv_wrmsr(msr_of[i], v)) continue;
        have[i] = 1;
    }
    wrote = 0;
    journal();
    for (int i = R_TURBO; i <= R_TURBO_E; i++) {
        ph_ctl *c = &ctls[C_TP + i];
        c->max = c->def = top_ratio(regs[i].orig) * 100;
        c->min = PH_CLAMP(c->max / 4 / 100 * 100, 400, 1200);
        if (!have[i]) c->flags |= CF_HIDDEN;
    }
    if (g_plat.hybrid) ctls[C_TP].label = L"P-core turbo limit";
    /* only as many as there are cores, and none on the few chips that count them in other steps */
    int np = g_plat.hybrid ? g_plat.ncores1 : g_plat.ncores, busy = have[R_TURBO] && np > 1 && np <= 8 && (regs[R_TURBO].orig & 0xFF);
    if (!busy) ctls[C_BHDR].flags |= CF_HIDDEN;
    for (int k = 0; k < 8; k++) {
        ph_ctl *c = &ctls[C_B1 + k];
        c->max = c->def = (int)(regs[R_TURBO].orig >> (8 * k) & 0xFF) * 100;
        c->min = ctls[C_TP].min;
        if (!busy || k >= np || c->max <= c->min) c->flags |= CF_HIDDEN;
    }
    int hi = (int)(regs[R_UNCORE].orig & 0x7F) * 100, lo = (int)(regs[R_UNCORE].orig >> 8 & 0x7F) * 100;
    for (int i = C_UMAX; i <= C_UMIN; i++) {
        ctls[i].min = 400;
        ctls[i].max = hi;
        ctls[i].def = i == C_UMAX ? hi : PH_CLAMP(lo, 400, hi);
        if (!have[R_UNCORE] || hi <= 800) ctls[i].flags |= CF_HIDDEN;
    }
    if (have[R_UNCORE] && hi > 800) {
        unc_clk.min_mhz = PH_CLAMP(lo, 400, hi - 400);
        unc_clk.max_mhz = hi;
        ph_register_unc_clk(&unc_clk);
    }
    ph_register_ctls(ctls, C_N);
    volts_init();
    return 0;
}

static void it_shutdown(void)
{
    for (int i = U_N - 1; i >= 0; i--) if (uvs[i].now != uvs[i].orig || (vj.mask & (uint32_t)uvs[i].arg)) uv_put(&uvs[i], uvs[i].orig);
    for (int i = 0; i < R_N; i++) if (wrote & (1 << i)) put(i, regs[i].orig);
}

ph_backend bk_inteltune = { .id = "inteltune", .name = L"Intel clocks and voltage", .kind = BK_CPU, .probe = it_probe,
                            .init = it_init, .shutdown = it_shutdown };
