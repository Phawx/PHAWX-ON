#include "phawx.h"

#define MSR_RAPL_UNIT     0x606
#define MSR_PKG_LIMIT     0x610
#define MSR_PKG_ENERGY    0x611
#define MSR_PKG_INFO      0x614
#define MSR_TEMP_TARGET   0x1A2
#define MSR_PKG_THERM     0x1B1
#define MSR_THERM_STATUS  0x19C
#define MSR_PLATFORM_INFO 0xCE
#define MSR_LIMIT_REASONS 0x64F
#define MCH_RAPL_UNIT     0x5938        /* offsets in MCHBAR, as in Linux' processor_thermal_rapl.c */
#define MCH_PKG_LIMIT     0x59A0

#define PL_LOCK           (1ull << 63)
#define PL_PWR_MASK       0x7FFFull
#define PL_EN             (1ull << 15)
#define PL_CLAMP          (1ull << 16)
#define PL_TW_SHIFT       17
#define PL_TW_MASK        (0x7Full << PL_TW_SHIFT)
#define PL2_SHIFT         32

static int pwr_unit, energy_unit, time_unit;
static struct { uint64_t orig, now, prev; } pl;    /* before the first write; ours; what a write that broke off left */
static int wrote;
#define KEEP_MS 60000                              /* the register set again that holds this long is settled */
#define REST_MS 600000                             /* somebody insists on other values: this long before the next try */
static int redo, told, higher;                     /* times it was set again; the user knows; what stood there was more than ours */
static uint64_t redo_ms;
static int32_t held_mw;                            /* AutoTDP holds both limits here, 0 = it does not */
static int owed;                                   /* a write was refused: the register is not yet what is wanted */
static CRITICAL_SECTION cs;                        /* all of the above: AutoTDP's worker and the main thread */
static int cs_ready;
static int tjmax = 100;
static int pkg_mw = -1, pkg_temp = -1;
static uint32_t last_energy;
static double last_ms;
static int have_energy;

static const int32_t tw_ms[] = {
    2, 10, 50, 100, 250, 500, 1000, 2000, 4000, 8000,
    16000, 28000, 32000, 56000, 64000, 96000, 128000
};
static const wchar_t *const tw_names[] = {
    L"2 ms", L"10 ms", L"50 ms", L"100 ms", L"250 ms", L"500 ms", L"1 s", L"2 s", L"4 s", L"8 s",
    L"16 s", L"28 s", L"32 s", L"56 s", L"64 s", L"96 s", L"128 s", NULL
};

/* ---------- the second limit ----------
   The same two limits stand in the chip's memory-mapped registers as well, for the firmware and
   Intel's own Dynamic Tuning, and the lower of the two places counts. PawnIO's module only reads
   them. Dynamic Tuning moves them all the time, so they are read anew at every look. */
static uint64_t mch;                               /* where those registers are, 0 = not to be read */
static int mch_unit;
static int32_t fw_mw[2];                           /* PL1 and PL2 there, 0 = none in force */

static void read_second(void)
{
    uint32_t v;
    for (int i = 0; i < 2; i++) {
        int32_t mw = 0;
        if (mch && !drv_mem_rd32(mch + MCH_PKG_LIMIT + 4u * (uint32_t)i, &v) && v != ~0u && (v & PL_EN)) mw = (int32_t)(((v & PL_PWR_MASK) * 1000ull) >> mch_unit);
        fw_mw[i] = mw >= 1000 ? mw : 0;
    }
}

static void find_second(void)
{
    uint32_t lo, hi, u;
    mch = 0;
    if (drv_pci_rd(0, 0x48, &lo) || drv_pci_rd(0, 0x4C, &hi) || !(lo & 1)) return;
    uint64_t at = (uint64_t)hi << 32 | (lo & ~1u);
    /* the module maps less of it on some chips, and what is not there reads as ones or zeros */
    if (drv_mem_rd32(at + MCH_RAPL_UNIT, &u) || !u || u == ~0u) return;
    mch = at;
    mch_unit = (int)(u & 0xF);
}

static int32_t raw_to_mw(uint64_t raw)
{
    return (int32_t)(((raw & PL_PWR_MASK) * 1000ull) >> pwr_unit);
}

static uint64_t mw_to_raw(int32_t mw)
{
    uint64_t r = (((uint64_t)(mw > 0 ? mw : 0) << pwr_unit) + 500) / 1000;
    if (r < 1) r = 1;
    return r > PL_PWR_MASK ? PL_PWR_MASK : r;
}

static double tw_decode_ms(uint32_t f)
{
    uint32_t y = f & 0x1F, z = (f >> 5) & 3;
    return (double)(1ull << y) * (1.0 + z / 4.0) * 1000.0 / (double)(1u << time_unit);
}

static uint32_t tw_encode(int32_t ms)
{
    double want = (double)ms, best = 1e300;
    uint32_t bf = 0;
    for (uint32_t y = 0; y < 32; y++)
        for (uint32_t z = 0; z < 4; z++) {
            double t = tw_decode_ms(y | (z << 5));
            double d = t > want ? t / want : want / t;
            if (d < best) { best = d; bf = y | (z << 5); }
        }
    return bf;
}

static int tw_index(double ms)
{
    int bi = 0;
    double best = 1e300;
    for (int i = 0; i < PH_ARRAY(tw_ms); i++) {
        double d = ms > tw_ms[i] ? ms / tw_ms[i] : tw_ms[i] / ms;
        if (d < best) { best = d; bi = i; }
    }
    return bi;
}

static void lk(void) { if (cs_ready) ph_lock(&cs); }
static void ulk(void) { if (cs_ready) LeaveCriticalSection(&cs); }

static int read_limit(uint64_t *v)
{
    if (drv_rdmsr(MSR_PKG_LIMIT, v)) return -1;
    return (*v & PL_LOCK) ? -1 : 0;
}

static uint64_t rows_want(int32_t held);

/* What AutoTDP holds is not the row's: "TDP up" and a save start from the user's or the
   firmware's own. The same while the chip has not let go of it yet. */
static int get_pl(ph_ctl *c, int32_t *out)
{
    uint64_t v;
    int r = 0;
    lk();
    if (held_mw || owed) v = rows_want(0);
    else r = drv_rdmsr(MSR_PKG_LIMIT, &v);
    ulk();
    if (r) return -1;
    *out = raw_to_mw(v >> (c->arg ? PL2_SHIFT : 0));
    return 0;
}

static int get_tw(ph_ctl *c, int32_t *out)
{
    uint64_t v;
    if (drv_rdmsr(MSR_PKG_LIMIT, &v)) return -1;
    uint64_t f = (v >> (c->arg ? PL2_SHIFT : 0)) >> PL_TW_SHIFT;
    *out = tw_index(tw_decode_ms((uint32_t)(f & 0x7F)));
    return 0;
}

enum { C_PL1, C_PL2, C_HDR, C_PWR, C_TEMP, C_WHY, C_LOCK, C_TCC, C_PLUS, C_DCMAX, C_TW1, C_TW2, C_N };
static ph_ctl ctls[C_N];

/* the register without what Phawx ON wrote: a field that no longer holds it was changed by
   firmware (another power source, resume) or another tool, and that value is the original now */
static uint64_t without(uint64_t v)
{
    static const uint64_t field[] = { PL_PWR_MASK | PL_EN | PL_CLAMP, PL_TW_MASK };
    for (int i = 0; i < 4; i++) {
        uint64_t m = field[i & 1] << (i > 1 ? PL2_SHIFT : 0);
        if (!((v ^ pl.now) & m) || !((v ^ pl.prev) & m)) v = (v & ~m) | (pl.orig & m);
    }
    return v & ~PL_LOCK;
}

/* the row for the most there may be on battery, in every game */
static int capped(void) { return !g_plat.on_ac && ctls[C_DCMAX].active; }
static int32_t dc_cap(int32_t mw) { return capped() && mw > ctls[C_DCMAX].val ? ctls[C_DCMAX].val : mw; }

/* the TDP as the user or the firmware has it, whatever AutoTDP holds */
static int32_t tdp_set_to(void) { return ctls[C_PL1].active ? ctls[C_PL1].val : raw_to_mw(pl.orig); }
static int32_t tdp_now(void) { return dc_cap(tdp_set_to()); }

/* The register as the rows want it: the original, with every field that a row is set to.
   Built whole each time, so resetting one row leaves the others and nothing of an earlier
   set of values stays. A TDP is a cap: PL2 is the same unless its own row allows more, for
   short bursts. What AutoTDP holds goes for both, up to the user's TDP; one that is lower stays as it is. */
static uint64_t rows_want(int32_t held)
{
    const uint64_t field = PL_PWR_MASK | PL_EN | PL_CLAMP;
    uint64_t v = pl.orig;
    for (int i = 0; i < 2; i++) {
        const ph_ctl *p = &ctls[C_PL1 + i], *t = &ctls[C_TW1 + i];
        int sh = i * PL2_SHIFT;
        int32_t mw = p->active ? p->val : 0, tdp = ctls[C_PL1].active ? ctls[C_PL1].val : 0;
        if (i && mw < tdp) mw = tdp;
        if (i && ctls[C_PLUS].active) mw = PH_CLAMP(tdp_set_to() + ctls[C_PLUS].val, 0, ctls[C_PL2].max);
        if (capped() && (mw ? mw > ctls[C_DCMAX].val : !(v >> sh & PL_EN) || raw_to_mw(v >> sh) > ctls[C_DCMAX].val)) mw = ctls[C_DCMAX].val;
        int32_t is = mw ? mw : v >> sh & PL_EN ? raw_to_mw(v >> sh) : 0;
        if (held) mw = held < tdp_now() ? held : tdp_now();
        if (held && is > 0 && is < mw) mw = is;
        uint64_t raw = mw > 0 ? mw_to_raw(mw) : 0;
        if (raw) v = (v & ~(field << sh)) | ((raw | PL_EN | PL_CLAMP) << sh);
        if (t->active) v = (v & ~(PL_TW_MASK << sh)) | ((uint64_t)tw_encode(tw_ms[t->val]) << (PL_TW_SHIFT + sh));
    }
    return v & ~PL_LOCK;
}

static void journal(void) { jr_put(JR_BOOT, L"Tdp", &pl, wrote ? sizeof pl : 0); }

static int put_reg(void)
{
    uint64_t v, w;
    int on = held_mw || ctls[C_PL1].active || ctls[C_PL2].active || ctls[C_TW1].active || ctls[C_TW2].active || ctls[C_PLUS].active || capped();
    if (read_limit(&v)) return -1;
    pl.orig = wrote ? without(v) : v;
    w = rows_want(held_mw);
    if (v != w) {
        int was = wrote;
        wrote = 1;
        pl.prev = v;
        pl.now = w;
        journal();
        if (drv_wrmsr(MSR_PKG_LIMIT, w)) { pl.now = v; wrote = was; journal(); return -1; }
        /* what the chip made of it */
        if (!drv_rdmsr(MSR_PKG_LIMIT, &v)) pl.now = v;
        pl.prev = pl.now;
        journal();
    } else if (!wrote) pl.now = pl.prev = v;
    if (wrote != on && w == pl.orig) { wrote = on; journal(); }
    return 0;
}

/* While a row is set the register is watched, also where the row asks for what was there.
   With nothing of ours in it, a refused write leaves nothing to make up for. */
static int put_limit(void)
{
    int r = put_reg(), was = owed;
    owed = r && wrote;
    if (was && !owed) {
        ph_log("intel: the power limit that was refused is set");
        for (int i = 0; i < C_N; i++) ctls[i].flags &= (uint16_t)~CF_KEPT;
    }
    return r;
}

static ph_clk tdp_clk;
static void look(void);

/* ---------- the temperature at which it slows down ----------
   IA32_TEMPERATURE_TARGET: 23:16 the chip's own limit, 29:24 how many degrees below it the slowing
   starts, 31 a lock (Linux intel_tcc.c; newer chips have a seventh bit, which stays as it is). */
#define TCC_SHIFT 24
#define TCC_MASK  (0x3Full << TCC_SHIFT)
#define TCC_LOCK  (1ull << 31)
static struct { uint64_t orig, now; int wrote, redo, higher; uint64_t ms; } tcc;       /* only the six bits */

static int tcc_put(int wrote_after, uint64_t bits)
{
    uint64_t v, w, back;
    if (drv_rdmsr(MSR_TEMP_TARGET, &v) || (v & TCC_LOCK)) return -1;
    if (!tcc.wrote) tcc.orig = v & TCC_MASK;
    else if ((v & TCC_MASK) != tcc.now) tcc.orig = v & TCC_MASK;               /* the firmware's new one */
    if (!wrote_after) bits = tcc.orig;
    tcc.now = bits;
    tcc.wrote = 1;
    uint64_t j[2] = { tcc.orig, bits };
    jr_put(JR_BOOT, L"IntelTcc", j, sizeof j);
    w = (v & ~TCC_MASK) | bits;
    int r = (w != v && drv_wrmsr(MSR_TEMP_TARGET, w)) || drv_rdmsr(MSR_TEMP_TARGET, &back) || (back & TCC_MASK) != bits;
    if (r) tcc.now = v & TCC_MASK;              /* what is in it still */
    if (r ? tcc.now == tcc.orig : !wrote_after) {
        tcc.wrote = 0;
        jr_put(JR_BOOT, L"IntelTcc", NULL, 0);
    }
    return r ? -1 : 0;
}

/* insisted on, and changed a moment ago: looked at every second */
static int fighting(void) { return ((redo && higher && ph_ms() - redo_ms < KEEP_MS) || (tcc.redo && tcc.higher && ph_ms() - tcc.ms < KEEP_MS)) && ph_watch_insist(); }

/* The TDP that AutoTDP may lower, and whether the registers have to be watched. Where the second
   limit is the lower one, more than that does nothing. */
static void limits_changed(void)
{
    int32_t t = tdp_now();
    int on = wrote || tcc.wrote;
    read_second();
    if (fw_mw[0] && fw_mw[0] < t) t = fw_mw[0];
    tdp_clk.max_mhz = PH_CLAMP(t, 0, ctls[C_PL1].max);
    ph_watch(look, on && fighting() ? 2 : on);
}

static int set_tcc(ph_ctl *c, int32_t v)
{
    lk();
    tcc.redo = 0;
    int r = tcc_put(1, (uint64_t)PH_CLAMP(tjmax - v, 0, 0x3F) << TCC_SHIFT);
    limits_changed();
    ulk();
    return r;
}

static void release_tcc(ph_ctl *c)
{
    lk();
    if (tcc.wrote && tcc_put(0, 0)) c->flags |= CF_KEPT;
    limits_changed();
    ulk();
}

static int get_tcc(ph_ctl *c, int32_t *out)
{
    uint64_t v;
    if (drv_rdmsr(MSR_TEMP_TARGET, &v)) return -1;
    *out = tjmax - (int)((v & TCC_MASK) >> TCC_SHIFT);
    return 0;
}

static int set_row(ph_ctl *c, int32_t v)
{
    int32_t ov = c->val;
    uint8_t oa = c->active;
    lk();
    redo = told = 0;
    c->val = v;
    c->active = 1;
    int r = put_limit();
    if (r) {
        c->val = ov;
        c->active = oa;
    }
    limits_changed();
    ulk();
    return r;
}

static void release_row(ph_ctl *c)
{
    lk();
    if (wrote && put_limit()) c->flags |= CF_KEPT;
    limits_changed();
    ulk();
}

/* the second limit is the lower one, and nothing here can raise it but the plugin */
static int sub_held(int i, int32_t want, wchar_t *b, int n)
{
    if (!fw_mw[i] || fw_mw[i] >= want - 500) return 0;
    ph_swprintf(b, n, L"The firmware holds it at %d W, see Plugins", (int)((fw_mw[i] + 500) / 1000));
    return 1;
}

static int sub_tdp(const ph_ctl *c, wchar_t *b, int n)
{
    int32_t t = tdp_set_to(), now = tdp_now();
    if (sub_held(0, now, b, n)) return TONE_BAD;
    if (now < t) ph_swprintf(b, n, L"On battery %d W at most, see the CPU page", (int)(now / 1000));
    else lstrcpynW(b, L"What the chip may draw over time", n);
    return TONE_DIM;
}

static int sub_tcc(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, c->active && c->val < 60 ? L"Below 60 \x00B0" L"C games run much slower" : L"Slows down before it gets hotter than this", n);
    return TONE_DIM;
}

static int sub_plus(const ph_ctl *c, wchar_t *b, int n) { lstrcpynW(b, L"Moves with the TDP, the presets and the keys", n); return TONE_DIM; }
static int sub_dcmax(const ph_ctl *c, wchar_t *b, int n) { lstrcpynW(b, L"For every game, whatever its profile says", n); return TONE_DIM; }

static int sub_boost(const ph_ctl *c, wchar_t *b, int n)
{
    int32_t t = tdp_set_to(), now = raw_to_mw(rows_want(0) >> PL2_SHIFT);
    if ((c->active || ctls[C_PLUS].active) && sub_held(1, now, b, n)) return TONE_BAD;
    if (ctls[C_PLUS].active) { ph_swprintf(b, n, L"The TDP and %d W more, see the CPU page", (int)(ctls[C_PLUS].val / 1000)); return TONE_DIM; }
    if (c->active && ctls[C_PL1].active && c->val < t) { ph_swprintf(b, n, L"Below the TDP: %d W is used", (int)((now + 500) / 1000)); return TONE_DIM; }
    lstrcpynW(b, c->active ? L"For short bursts above the TDP" :
              ctls[C_PL1].active ? L"Same as the TDP. Set higher for short bursts" : L"Follows the TDP once that is set", n);
    return TONE_DIM;
}

/* somebody's limits are above ours, and none is below: setting ours again raises nothing */
static int above(uint64_t v)
{
    int up = 0;
    for (int sh = 0; sh <= PL2_SHIFT; sh += PL2_SHIFT) {
        int32_t a = v >> sh & PL_EN ? raw_to_mw(v >> sh) : INT32_MAX, b = pl.now >> sh & PL_EN ? raw_to_mw(pl.now >> sh) : INT32_MAX;
        if (a < b) return 0;
        up |= a > b;
    }
    return up;
}

/* Firmware and vendor tools write this register too, often a moment after plugging in, or
   whenever they like. Set again three times, then it rests, so that there is no contest, unless
   the user wants one (ph_watch_insist) and ours is the lower value. */
static void check_limit(void)
{
    uint64_t v, t = ph_ms();
    if (owed) { put_limit(); return; }
    if (!wrote || read_limit(&v)) return;
    if (v == pl.now) { if (redo < 3 ? t - redo_ms >= KEEP_MS : t - redo_ms >= REST_MS) redo = 0; return; }
    int keep = above(v) && ph_watch_insist();
    if (redo >= 3 && !keep && t - redo_ms < REST_MS) return;
    if (redo >= 3) redo = 0;
    higher = keep;
    ph_log("intel: the power limit was changed to %08x%08x, setting it again", (unsigned)(v >> 32), (unsigned)v);
    put_limit();
    redo_ms = t;
    if (++redo == 3 && !told && !keep) {
        told = 1;
        ui_toast(L"TDP does not stay. See Keep my limits, CPU page");
    }
    if (keep && redo > 2) redo = 2;
}

/* the same for the temperature limit, without a word: it changes nothing one would see */
static void check_tcc(void)
{
    uint64_t v, t = ph_ms(), now = tcc.now;
    if (!tcc.wrote || drv_rdmsr(MSR_TEMP_TARGET, &v)) return;
    if ((v & TCC_MASK) == now) { if (tcc.redo < 3 ? t - tcc.ms >= KEEP_MS : t - tcc.ms >= REST_MS) tcc.redo = 0; return; }
    int keep = (v & TCC_MASK) < now && ph_watch_insist();       /* so many degrees below its own end: less is hotter */
    if (tcc.redo >= 3 && !keep && t - tcc.ms < REST_MS) return;
    if (tcc.redo >= 3) tcc.redo = 0;
    tcc.higher = keep;
    ph_log("intel: the temperature limit was changed, setting it again");
    tcc_put(1, now);
    tcc.ms = t;
    if (++tcc.redo > 2 && keep) tcc.redo = 2;
}

static void look(void)
{
    uint64_t v;
    lk();
    check_limit();
    check_tcc();
    /* the firmware's own, for tdp_now, which changes with the power source */
    if (!wrote && !read_limit(&v)) pl.orig = pl.now = pl.prev = v;
    limits_changed();
    ulk();
}

/* ---------- the TDP as a clock domain, in mW (AutoTDP's worker) ---------- */

static int hold_both(int32_t mw)
{
    lk();
    held_mw = mw;
    int r = put_limit();
    limits_changed();
    ulk();
    return r;
}

static int tclk_reset(ph_clk *d) { return held_mw || owed ? hold_both(0) : 0; }
static int tclk_max(ph_clk *d, int mw)
{
    if (d->max_mhz <= d->min_mhz) return -1;
    /* all of the TDP: the firmware's bursts above it do not count, the user's do */
    if (mw >= d->max_mhz && (ctls[C_PL2].active || ctls[C_PLUS].active)) return tclk_reset(d);
    return hold_both(PH_CLAMP(mw, d->min_mhz, d->max_mhz));
}

static ph_clk tdp_clk = {
    .name = L"TDP", .step_mhz = 500, .fine_mhz = 250, .set_max = tclk_max, .reset = tclk_reset, .vendor = 0x8086, .igpu = 1
};

static void sample(void)
{
    uint64_t v;
    if (!drv_rdmsr(MSR_PKG_THERM, &v) && (v & (1ull << 31)))
        pkg_temp = tjmax - (int)((v >> 16) & 0x7F);
    if (!drv_rdmsr(MSR_PKG_ENERGY, &v)) {
        uint32_t e = (uint32_t)v;
        double now = ph_qpc_ms();
        if (have_energy && now - last_ms > 3000.0) have_energy = 0;
        if (have_energy && now - last_ms > 50.0) {
            uint32_t d = e - last_energy;
            double w = (double)d / (double)(1ull << energy_unit) / ((now - last_ms) / 1000.0);
            pkg_mw = (int)(w * 1000.0);
        }
        if (!have_energy || now - last_ms > 50.0) {
            last_energy = e;
            last_ms = now;
            have_energy = 1;
        }
    }
}

static void fmt_power(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (pkg_mw < 0) lstrcpynW(b, L"--", n);
    else ph_swprintf(b, n, L"%d.%d W", pkg_mw / 1000, (pkg_mw % 1000) / 100);
}

static void fmt_temp(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (pkg_temp < 0) lstrcpynW(b, L"--", n);
    else ph_swprintf(b, n, L"%d \x00B0" L"C", pkg_temp);
}

/* ---------- why it is slow ----------
   The low half of the register says what holds the cores below the clock Windows asked for, now
   (Intel's manual, from the 6th generation on; the names as in CoreFreq). On the newest chips the
   layout is not documented, so a value with a bit in it that means nothing is not used. */
static int slow_why = -1;

static void sample_why(void)
{
    uint64_t v;
    slow_why = drv_rdmsr(MSR_LIMIT_REASONS, &v) || (v & 0x820C) ? -1 : (int)(v & 0x7FFF);
}

static int get_why(ph_ctl *c, int32_t *out) { *out = slow_why; return slow_why < 0 ? -1 : 0; }

static void fmt_why(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    static const struct { uint16_t bits; const wchar_t *t; } r[] = {
        { 0x0023, L"Heat" }, { 0x0C00, L"The power limit" }, { 0x0040, L"Heat of the voltage supply" }, { 0x0180, L"The current limit" },
    };
    const wchar_t *t = slow_why < 0 ? L"--" : L"Nothing";
    for (int i = PH_ARRAY(r) - 1; slow_why > 0 && i >= 0; i--) if (slow_why & r[i].bits) t = r[i].t;
    lstrcpynW(b, t, n);
}

static void fmt_c(const ph_ctl *c, int32_t v, wchar_t *b, int n) { ph_swprintf(b, n, L"%d \x00B0" L"C", v); }

static void fmt_locked(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    lstrcpynW(b, L"Locked by firmware", n);
}

/* for fan curves: read now, the overlay's tick only samples while it is open */
static int read_temp(int *c)
{
    uint64_t v;
    if (drv_rdmsr(MSR_PKG_THERM, &v) || !(v & (1ull << 31))) return -1;
    *c = tjmax - (int)((v >> 16) & 0x7F);
    return 0;
}

/* for AutoTDP: package power since its previous call, with its own counter state */
static int read_power(int *mw)
{
    static uint32_t e0;
    static double t0;
    static int have;
    uint64_t v;
    if (drv_rdmsr(MSR_PKG_ENERGY, &v)) return -1;
    uint32_t e = (uint32_t)v;
    double now = ph_qpc_ms(), dt = now - t0;
    int ok = 0;
    if (have && dt >= 50.0 && dt < 5000.0) {
        double w = (double)(uint32_t)(e - e0) / (double)(1ull << energy_unit) / (dt / 1000.0);
        if (w >= 0.0 && w < 400.0) { *mw = (int)(w * 1000.0); ok = 1; }
    }
    if (!have || dt >= 50.0) { e0 = e; t0 = now; have = 1; }
    return ok ? 0 : -1;
}

/* Hardware info's per-core rows: APERF/MPERF clocks, IA32_THERM_STATUS below TjMax */
static int core_read(int *mhz, int *celsius, int max)
{
    int n = ph_core_aperf(mhz, max), nc = g_plat.ncores > 0 ? g_plat.ncores : g_plat.nlogical;
    if (nc > max) nc = max;
    for (int k = 0; k < nc; k++) {
        uint64_t v;
        int cpu = ph_core_cpu(k);
        if (n < 0) mhz[k] = -1;
        celsius[k] = -1;
        if (cpu >= 0 && !drv_rdmsr_cpu(MSR_THERM_STATUS, cpu, &v))
            celsius[k] = (v & (1ull << 31)) ? tjmax - (int)((v >> 16) & 0x7F) : 0;
    }
    return nc;
}

static int get_power(ph_ctl *c, int32_t *out) { *out = pkg_mw; return pkg_mw < 0 ? -1 : 0; }
static int get_temp(ph_ctl *c, int32_t *out) { *out = pkg_temp; return pkg_temp < 0 ? -1 : 0; }

#define HWF (CF_OPTIONAL | CF_REAPPLY)

static ph_ctl ctls[C_N] = {
    { .key = "cpu.tdp", .label = L"TDP (PL1)", .type = CT_SLIDER, .page = PG_QUICK,
      .flags = HWF | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_pl, .set = set_row, .release = release_row,
      .sub = sub_tdp, .fmt = fmt_watts_mw, .arg = 0, .order = 20 },
    { .key = "cpu.tdpboost", .label = L"Boost TDP (PL2)", .type = CT_SLIDER, .page = PG_QUICK,
      .flags = HWF | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_pl, .set = set_row, .release = release_row,
      .sub = sub_boost, .fmt = fmt_watts_mw, .arg = 1, .order = 21 },
    { .key = NULL, .label = L"Power limits", .type = CT_HEADER, .page = PG_CPU, .order = 100 },
    { .key = NULL, .label = L"Package power", .type = CT_INFO, .page = PG_CPU,
      .get = get_power, .fmt = fmt_power, .order = 101 },
    { .key = NULL, .label = L"Package temperature", .type = CT_INFO, .page = PG_CPU,
      .get = get_temp, .fmt = fmt_temp, .order = 102 },
    { .key = NULL, .label = L"Slowed down by", .type = CT_INFO, .page = PG_CPU,
      .get = get_why, .fmt = fmt_why, .order = 103 },
    { .key = NULL, .label = L"Limit status", .type = CT_INFO, .page = PG_CPU,
      .flags = CF_HIDDEN, .fmt = fmt_locked, .order = 103 },
    { .key = "cpu.tcc", .label = L"Temperature limit", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_PROFILE, .min = 45, .step = 1, .unit = L"\x00B0" L"C", .get = get_tcc, .set = set_tcc, .release = release_tcc,
      .sub = sub_tcc, .fmt = fmt_c, .order = 103 },
    { .key = "cpu.boostplus", .label = L"Boost above the TDP", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_PROFILE, .max = 25000, .step = 1000, .unit = L"W", .set = set_row, .release = release_row,
      .sub = sub_plus, .fmt = fmt_watts_mw, .order = 104 },
    { .key = "cpu.dcmax", .label = L"Highest TDP on battery", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF, .step = 1000, .unit = L"W", .set = set_row, .release = release_row,
      .sub = sub_dcmax, .fmt = fmt_watts_mw, .order = 104 },
    { .key = "cpu.pl1time", .label = L"PL1 time window", .type = CT_CHOICE, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED, .choices = tw_names, .get = get_tw, .set = set_row, .release = release_row,
      .arg = 0, .order = 104 },
    { .key = "cpu.pl2time", .label = L"PL2 time window", .type = CT_CHOICE, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED, .choices = tw_names, .get = get_tw, .set = set_row, .release = release_row,
      .arg = 1, .order = 105 },
};

static int intel_probe(void) { return g_plat.vendor == VENDOR_INTEL; }

/* only where the chip says that it can be set, and takes it */
static void tcc_init(void)
{
    uint64_t v, p, j[2];
    int m = (int)g_plat.model, old = g_plat.family != 6 || m < 0x4E || m == 0x4F || m == 0x55 || m == 0x56;     /* before Skylake, and servers */
    memset(&tcc, 0, sizeof tcc);
    ctls[C_TCC].flags |= CF_HIDDEN;
    if (drv_rdmsr(MSR_TEMP_TARGET, &v)) return;
    if (jr_get(JR_BOOT, L"IntelTcc", j, sizeof j) == sizeof j) {            /* left by a run that was ended */
        if ((v & TCC_MASK) == j[1] && !(v & TCC_LOCK) && !drv_wrmsr(MSR_TEMP_TARGET, (v & ~TCC_MASK) | j[0])) v = (v & ~TCC_MASK) | j[0];
        jr_put(JR_BOOT, L"IntelTcc", NULL, 0);
    }
    if (old || !(v >> 16 & 0xFF) || (v & TCC_LOCK) || drv_rdmsr(MSR_PLATFORM_INFO, &p) || !(p >> 30 & 1) || drv_wrmsr(MSR_TEMP_TARGET, v)) return;
    ctls[C_TCC].max = tjmax;
    ctls[C_TCC].min = PH_CLAMP(tjmax - 0x3F, 45, tjmax);
    ctls[C_TCC].ask = ctls[C_TCC].def = PH_CLAMP(tjmax - (int)((v & TCC_MASK) >> TCC_SHIFT), ctls[C_TCC].min, tjmax);
    ctls[C_TCC].flags &= (uint16_t)~CF_HIDDEN;
}

static int intel_init(void)
{
    uint64_t u, lim, info = 0, tt, t;
    if (!drv_ok()) return 0;
    if (!drv_rdmsr(MSR_TEMP_TARGET, &tt)) {
        int tj = (int)((tt >> 16) & 0xFF);
        if (tj >= 60 && tj <= 130) tjmax = tj;
    }
    /* fan curves need the temperature even where the power limit cannot be read */
    int have_temp = !drv_rdmsr(MSR_PKG_THERM, &t);
    if (have_temp) ph_set_cpu_temp_reader(read_temp);
    ph_set_core_reader(core_read);
    if (drv_rdmsr(MSR_RAPL_UNIT, &u) || drv_rdmsr(MSR_PKG_LIMIT, &lim)) return 0;
    pwr_unit = (int)(u & 0xF);
    energy_unit = (int)((u >> 8) & 0x1F);
    time_unit = (int)((u >> 16) & 0xF);
    /* left by a run that was ended */
    if (jr_get(JR_BOOT, L"Tdp", &pl, sizeof pl) == sizeof pl && !(lim & PL_LOCK) && raw_to_mw(pl.orig) >= 1000 &&
        lim != without(lim) && !drv_wrmsr(MSR_PKG_LIMIT, without(lim)) && !drv_rdmsr(MSR_PKG_LIMIT, &lim))
        ph_log("intel: restored the power limit left by an unclean exit");
    if (!cs_ready) { InitializeCriticalSection(&cs); cs_ready = 1; }
    wrote = held_mw = owed = redo = told = 0;
    pl.orig = pl.now = pl.prev = lim;
    journal();
    drv_rdmsr(MSR_PKG_INFO, &info);

    int32_t pl1 = raw_to_mw(lim), pl2 = raw_to_mw(lim >> PL2_SHIFT);
    int32_t tdp = raw_to_mw(info), pmin = raw_to_mw(info >> 16), pmax = raw_to_mw(info >> 32);
    int32_t lo = pmin >= 1000 ? pmin : 3000;
    int32_t hi = pmax > tdp ? pmax : tdp * 5 / 2;
    if (hi < pl1) hi = pl1;
    if (hi < pl2) hi = pl2;
    if (hi < 30000) hi = 30000;
    if (hi > 250000) hi = 250000;
    lo = lo / 1000 * 1000;
    hi = (hi + 999) / 1000 * 1000;
    if (lo >= hi) lo = 1000;

    for (int i = C_PL1; i <= C_PL2; i++) {
        int32_t cur = i == C_PL1 ? pl1 : pl2;
        ctls[i].min = lo;
        ctls[i].max = hi;
        ctls[i].def = PH_CLAMP((cur + 500) / 1000 * 1000, lo, hi);
        ctls[i].ask = ph_ask_above(cur, i == C_PL1 ? tdp : 0);
    }
    ctls[C_DCMAX].min = lo;
    ctls[C_DCMAX].max = ctls[C_DCMAX].def = hi;
    ctls[C_TW1].def = tw_index(tw_decode_ms((uint32_t)((lim >> PL_TW_SHIFT) & 0x7F)));
    ctls[C_TW2].def = tw_index(tw_decode_ms((uint32_t)((lim >> (PL2_SHIFT + PL_TW_SHIFT)) & 0x7F)));

    if (lim & PL_LOCK) {
        ctls[C_PLUS].flags |= CF_HIDDEN;
        ctls[C_DCMAX].flags |= CF_HIDDEN;
        ctls[C_PL1].flags |= CF_HIDDEN;
        ctls[C_PL2].flags |= CF_HIDDEN;
        ctls[C_TW1].flags |= CF_HIDDEN;
        ctls[C_TW2].flags |= CF_HIDDEN;
        ctls[C_LOCK].flags &= (uint16_t)~CF_HIDDEN;
    }
    find_second();
    tcc_init();
    sample_why();
    if (slow_why < 0) ctls[C_WHY].flags |= CF_HIDDEN;
    if (!have_temp) ctls[C_TEMP].flags |= CF_HIDDEN;
    if (drv_rdmsr(MSR_PKG_ENERGY, &t)) ctls[C_PWR].flags |= CF_HIDDEN;
    else ph_set_power_reader(PWR_PKG, read_power);

    sample();
    ph_register_ctls(ctls, PH_ARRAY(ctls));
    tdp_clk.min_mhz = lo;
    if (!(lim & PL_LOCK)) {
        limits_changed();
        ph_register_tdp_clk(&tdp_clk);
        ph_watch_row();
    }
    return 0;
}

static void intel_shutdown(void)
{
    uint64_t v;
    ph_watch(look, 0);
    held_mw = owed = 0;
    if (tcc.wrote) tcc_put(0, 0);
    if (!wrote || read_limit(&v) || drv_wrmsr(MSR_PKG_LIMIT, without(v))) return;
    wrote = 0;
    journal();
}

static void intel_resume(void)
{
    have_energy = redo = told = tcc.redo = 0;
}

static void intel_tick(void)
{
    sample();
    sample_why();
    look();
}

ph_backend bk_intel = {
    "intel",
    L"Intel CPU",
    BK_CPU,
    intel_probe,
    intel_init,
    intel_shutdown,
    intel_resume,
    intel_tick,
    0
};
