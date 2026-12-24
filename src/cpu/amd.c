#include "phawx.h"
#include "smu.h"

#define MSR_HWCR      0xC0010015
#define HWCR_CPBDIS   (1ull << 25)
#define MSR_PSTATE0   0xC0010064
#define MSR_CPPC_CAP1 0xC00102B0
#define MSR_CPPC_EN   0xC00102B1
#define MSR_CPPC_REQ  0xC00102B3
#define MSR_PWR_UNIT  0xC0010299    /* 12:8 what one step of the energy counters is, as with Intel's */
#define MSR_PKG_ENERGY 0xC001029B
#define MSR_CSTATE    0xC0010296    /* CSTATE_CONFIG: CCR0..2_CC6EN, as ZenStates sets and clears them */
#define CC6_BITS      ((1ull << 22) | (1ull << 14) | (1ull << 6))

#define HWF (CF_OPTIONAL | CF_REAPPLY)
#define GFX_LO 200

static int fam = AF_UNKNOWN;
#define LAG_MS 3000                            /* the power table shows a new limit by then */
static int32_t orig[S_COUNT], now[S_COUNT];    /* from before the first write, -1 = cannot be read; last sent, 0 = none */
static int32_t other[S_COUNT];                 /* what the last check found in place of ours, 0 = ours */
static int32_t was[S_COUNT];                   /* the last answer never came: the chip may still hold this one of ours. 0 = it did */
static uint32_t wrote;                         /* the chip may not hold the original of these */
static uint32_t on_dc;                         /* these were sent on battery */
static uint64_t sent_ms;
#define KEEP_MS 60000                          /* a limit set again that holds this long is settled */
#define REST_MS 600000                         /* somebody insists on another one: this long before the next try */
#define BLIND_MS 30000                         /* no table to read (Van Gogh): sent again this often */
/* the power limits [0] and the temperature limit [1]: times a changed one was set again; the user knows; ours was seen to
   hold for a moment, so that it is somebody who changes it and not the chip that does not take it; when */
static struct { int redo, told, seen; uint64_t ms; } fight[2];
static uint32_t left, chips;                   /* limits given up for now, since another value stays there; of these: it is the chip's own end */
static int32_t held_mw;                        /* AutoTDP holds all limits here, 0 = it does not */
static int owed;                               /* it let go, but the chip refused: some are still where it held them */
static int miss;                               /* refused in a row, and when to try the next time */
static uint64_t miss_ms;
static int32_t pwr_mw = -1, temp_c = -1;
static int gfx_hi = 1600;

static int cpb_orig = -1, cpb_wrote;
static uint64_t cc6_orig;
static int cc6_wrote;

typedef struct { uint8_t lo, hi, omin, omax, saved; } cppc_core;
static cppc_core *cores;
static int ncores;
static int nom_perf, nom_mhz;
static ph_clk tdp_clk;
static CRITICAL_SECTION ccs;
static int ccs_ready;

enum {
    C_TDP, C_BOOST, C_HDR, C_PWR, C_TEMP, C_TCTL, C_PLUS, C_DCMAX, C_SLOW, C_APUSLOW, C_STAPMT, C_SLOWT,
    C_SMUMODE, C_CLKHDR, C_CPB, C_CC6, C_FCLK, C_GHDR, C_GMIN, C_GMAX, C_GFIX, C_GCLK, C_GCUR, C_N
};
static ph_ctl ctls[C_N];

/* what a run that is ended leaves behind, for the next one */
typedef struct { uint64_t cc6; uint32_t wrote; int32_t cpb, orig[S_COUNT], now[S_COUNT]; } saved;

/* 1.6 and 1.7 had fewer settings, and one of them in another place */
static int left_read(saved *j)
{
    static const uint8_t v17[] = { S_STAPM_LIMIT, S_FAST_LIMIT, S_SLOW_LIMIT, S_APU_SLOW_LIMIT, S_STAPM_TIME, S_SLOW_TIME, S_TCTL_TEMP,
                                   S_MAX_GFXCLK, S_MIN_GFXCLK, S_POWER_SAVING, S_MAX_PERF, S_GFX_CLK, S_CO_ALL, S_CO_GFX, S_VRMGFX_CUR };
    const int head = (int)offsetof(saved, orig);
    saved o;
    int len = jr_get(JR_BOOT, L"Smu", &o, sizeof o), n = (len - head) / 8;
    if (len == sizeof o) { *j = o; return 1; }
    if (len != head + 8 * n || (n != 11 && n != 15)) return 0;
    *j = (saved){ .cc6 = o.cc6, .cpb = o.cpb };
    for (int s = 0; s < S_COUNT; s++) j->orig[s] = -1;
    for (int i = 0; i < n; i++) {
        const int32_t *v = o.orig + i;              /* the old arrays, one after the other */
        j->wrote |= (o.wrote >> i & 1) << v17[i];
        j->orig[v17[i]] = v[0];
        j->now[v17[i]] = v[n];
    }
    return 1;
}

static void journal(void)
{
    saved j = { cc6_wrote ? cc6_orig : ~0ull, wrote, cpb_wrote ? cpb_orig : -1, { 0 }, { 0 } };
    memcpy(j.orig, orig, sizeof orig);
    memcpy(j.now, now, sizeof now);
    jr_put(JR_BOOT, L"Smu", &j, wrote || cpb_wrote || cc6_wrote ? sizeof j : 0);
}

/* AutoTDP moves the clocks all the time: that they were written is enough */
static int blind_clk(int s) { return s == S_MAX_GFXCLK || s == S_MIN_GFXCLK || s == S_GFX_CLK; }

static CRITICAL_SECTION wcs;                    /* wrote, now and the journal: AutoTDP's worker and the main thread */
static int wcs_ready;
static void wlk(void) { if (wcs_ready) ph_lock(&wcs); }
static void wulk(void) { if (wcs_ready) LeaveCriticalSection(&wcs); }

static int smu_apply(int s, int32_t v)
{
    wlk();
    uint32_t w = wrote, bit = 1u << s;
    int32_t o = now[s];
    wrote |= bit;
    if (!blind_clk(s)) {
        if (v != o) other[s] = 0;
        now[s] = v;
        sent_ms = ph_ms();
        on_dc = (on_dc & ~bit) | (g_plat.on_ac ? 0 : bit);
    }
    int32_t old = was[s] ? was[s] : o > 0 ? o : orig[s];
    if (wrote != w || now[s] != o) journal();
    int r = smu_set(s, (uint32_t)v);
    if (r && r != -2) {                         /* -2: the chip may have taken it, so it stays noted */
        if (!(w & bit)) wrote &= ~bit;
        now[s] = o;
        journal();
    } else was[s] = r ? old : 0;
    wulk();
    return r;
}

static void smu_done(int s)
{
    wlk();
    if (wrote & (1u << s)) { wrote &= ~(1u << s); journal(); }
    wulk();
}

static int fail(ph_ctl *c, int r)
{
    if (r == 1) c->flags |= CF_HIDDEN;
    return r ? -1 : 0;
}

static int pm_mw(int field, int32_t *out)
{
    float f;
    if (smu_pm_get(field, &f) || f < 0.5f || f > 400.0f) return -1;
    *out = (int32_t)(f * 1000.0f + 0.5f);
    return 0;
}

static const int8_t pm_of[S_COUNT] = {
    [S_STAPM_LIMIT] = PM_STAPM_LIM, [S_FAST_LIMIT] = PM_FAST_LIM, [S_SLOW_LIMIT] = PM_SLOW_LIM,
    [S_APU_SLOW_LIMIT] = PM_APU_SLOW_LIM, [S_TCTL_TEMP] = PM_TCTL_LIM
};

static int pm_limit(int s, int32_t *out)
{
    float f;
    if (s != S_TCTL_TEMP) return pm_mw(pm_of[s], out);
    if (smu_pm_get(PM_TCTL_LIM, &f) || f < 40.0f || f > 125.0f) return -1;
    *out = (int32_t)(f + 0.5f);
    return 0;
}

static int32_t rows_want(int s);

/* What was sent last while it counts, since the table lags behind it; the watch compares the two.
   What AutoTDP holds is not the row's: "TDP up" and a save start from the user's or the firmware's own. */
static int get_limit(ph_ctl *c, int32_t *out)
{
    if ((held_mw || owed) && c->arg != S_TCTL_TEMP && rows_want(c->arg) > 0) {
        *out = rows_want(c->arg);
        return 0;
    }
    if (now[c->arg] <= 0 || (!(wrote & (1u << c->arg)) && ph_ms() - sent_ms >= LAG_MS)) {
        smu_pm_refresh();
        return pm_limit(c->arg, out);
    }
    *out = now[c->arg];
    return 0;
}

static int same(int s, int32_t a, int32_t b)
{
    int32_t d = a - b, tol = s == S_TCTL_TEMP ? 1 : 1000;
    return d >= -tol && d <= tol;
}

/* Firmware changes the limits with the power source, so the original is not simply the value
   from the start: a limit that is not ours now is read again before it is written, and one that
   had been changed under us goes back to that value, once ours is seen to hold again. */
static void learn(void)
{
    int32_t v;
    int ch = 0;
    if (ph_ms() - sent_ms < LAG_MS || smu_pm_refresh()) return;
    for (int s = 0; s < S_COUNT; s++) {
        if (orig[s] <= 0) continue;
        if (!(wrote & (1u << s))) pm_limit(s, &orig[s]);
        else if (other[s] && !pm_limit(s, &v) && same(s, v, now[s])) {
            orig[s] = other[s];
            other[s] = 0;
            ch = 1;
        }
    }
    if (ch) journal();
}

/* the power limits, in the order they are sent: the short ones first; and what else is watched */
static const uint8_t tdp_set[] = { S_FAST_LIMIT, S_SLOW_LIMIT, S_APU_SLOW_LIMIT, S_STAPM_LIMIT };
static const uint8_t watched[] = { S_FAST_LIMIT, S_SLOW_LIMIT, S_APU_SLOW_LIMIT, S_STAPM_LIMIT, S_TCTL_TEMP };

static int is_tdp(int s) { return s == S_FAST_LIMIT || s == S_SLOW_LIMIT || s == S_APU_SLOW_LIMIT || s == S_STAPM_LIMIT; }

static const ph_ctl *own_row(int s)
{
    switch (s) {
    case S_FAST_LIMIT: return &ctls[C_BOOST];
    case S_SLOW_LIMIT: return &ctls[C_SLOW];
    case S_APU_SLOW_LIMIT: return &ctls[C_APUSLOW];
    case S_STAPM_LIMIT: return &ctls[C_TDP];
    case S_TCTL_TEMP: return &ctls[C_TCTL];
    case S_STAPM_TIME: return &ctls[C_STAPMT];
    case S_SLOW_TIME: return &ctls[C_SLOWT];
    default: return &ctls[C_GCUR];
    }
}

/* the row for the most there may be on battery, in every game */
static int capped(void) { return !g_plat.on_ac && ctls[C_DCMAX].active; }
static int32_t dc_cap(int32_t mw) { return capped() && mw > ctls[C_DCMAX].val ? ctls[C_DCMAX].val : mw; }

/* the TDP as the user or the firmware has it, whatever AutoTDP holds; 0 = not known */
static int32_t tdp_set_to(void) { return ctls[C_TDP].active ? ctls[C_TDP].val : orig[S_STAPM_LIMIT] > 0 ? orig[S_STAPM_LIMIT] : 0; }
/* Van Gogh and Mendocino do not tell their limits. A Steam Deck has 15 W: that counts for AutoTDP until the user
   sets a TDP. What other makers set there is not known, and could not be put back. */
static int32_t rated;
static int32_t tdp_now(void) { int32_t t = tdp_set_to(); return dc_cap(t ? t : rated); }

/* A setting as the rows want it: its own row, else, for a power limit, the TDP, else the original.
   A TDP is a cap: the chip goes past it for a moment only where the boost (or slow) row says so,
   and never boosts to less than it. */
static int32_t rows_want(int s)
{
    const ph_ctl *own = own_row(s), *plus = &ctls[C_PLUS];
    int32_t tdp = is_tdp(s) && ctls[C_TDP].active ? ctls[C_TDP].val : 0, v = own->active ? own->val : tdp ? tdp : orig[s];
    if (!is_tdp(s)) return v;
    if (s == S_FAST_LIMIT && plus->active && tdp_set_to()) v = PH_CLAMP(tdp_set_to() + plus->val, 0, ctls[C_BOOST].max);
    else if (s == S_FAST_LIMIT && tdp) {
        if (!own->active && ctls[C_SLOW].active && ctls[C_SLOW].val > v) v = ctls[C_SLOW].val;
        if (v < tdp) v = tdp;
    }
    return dc_cap(v);
}

/* what AutoTDP holds goes for all power limits, up to the user's TDP; one that is lower stays as it is */
static int32_t want(int s)
{
    int32_t v = rows_want(s), top = tdp_now(), h = top && held_mw > top ? top : held_mw;
    return !held_mw || !is_tdp(s) || (v > 0 && v < h) ? v : h;
}

/* a row asks for this limit: then it is watched, also where it equals the original */
static int asked(int s)
{
    if (own_row(s)->active) return 1;
    if (!is_tdp(s)) return 0;
    /* one that alone cannot be read could never go back */
    if (s == S_APU_SLOW_LIMIT && orig[s] <= 0 && orig[S_STAPM_LIMIT] > 0) return 0;
    return held_mw || ctls[C_TDP].active || (rows_want(s) > 0 && (capped() || (s == S_FAST_LIMIT && ctls[C_PLUS].active && tdp_set_to())));
}

/* The chip does not hold what is wanted, because it refused that, or the answer never came. While
   somebody else insists on another value, that is not it. */
static int behind(int s)
{
    int32_t v = want(s);
    return smu_has(s) && v > 0 && (asked(s) || (wrote >> s & 1)) && (now[s] != v || was[s]) && !(left >> s & 1);
}

static void look(void);
static int cap_perf;
static uint64_t free_ms;                       /* a driver restart may have ended the fixed iGPU clock: being looked at since */

/* the TDP that AutoTDP may lower, and whether anything has to be watched */
static void limits_changed(void)
{
    int on = cap_perf > 0, late = 0;
    for (int i = 0; i < PH_ARRAY(watched); i++) {
        int s = watched[i];
        on |= asked(s) || ((wrote >> s & 1) && orig[s] > 0);
        /* one the chip never took holds nothing of ours */
        late |= is_tdp(s) && (wrote >> s & 1) && behind(s);
    }
    owed &= late;
    tdp_clk.max_mhz = PH_CLAMP(tdp_now(), 0, ctls[C_TDP].max);
    tdp_clk.rated = rated && !ctls[C_TDP].active;
    /* every second while somebody has to be kept off, or while the iGPU's clock is looked at */
    int quick = 0;
    for (int k = 0; k < 2; k++) quick |= fight[k].redo && fight[k].seen && ph_ms() - fight[k].ms < KEEP_MS;
    quick = free_ms || (quick && ph_watch_insist());
    ph_watch(look, quick ? 2 : on);
}

/* whatever stood in the way before is tried again */
static void again(int k)
{
    uint32_t mask = 1u << S_TCTL_TEMP;
    fight[k].redo = fight[k].seen = 0;
    if (!k) mask = ~mask;
    left &= ~mask;
    chips &= ~mask;
}

static int send(int s)
{
    int32_t v = want(s);
    if (v <= 0) return -1;
    if (s == S_APU_SLOW_LIMIT && !asked(s) && !(wrote & (1u << s))) return 0;
    if (!smu_has(s) || (!asked(s) && !(wrote & (1u << s)) && v == orig[s])) return 0;
    /* Let go after the charger came or went: what stands there in place of ours is what the
       firmware wants for this power source, and the original is from the other one. */
    int32_t cur;
    if (!asked(s) && (wrote & (1u << s)) && !was[s] && (on_dc >> s & 1) == (uint32_t)(g_plat.on_ac != 0) && !smu_pm_refresh() && !pm_limit(s, &cur) &&
        !same(s, cur, now[s])) {
        orig[s] = now[s] = cur;
        other[s] = 0;
        smu_done(s);
        return 0;
    }
    int r = smu_apply(s, v);
    if (!r && !asked(s) && v == orig[s]) smu_done(s);
    return r;
}

static int set_limit(ph_ctl *c, int32_t mw)
{
    int32_t ov = c->val;
    uint8_t oa = c->active;
    wlk();
    again(0);
    fight[0].told = 0;
    learn();
    c->val = mw;
    c->active = 1;
    if (c->arg == S_STAPM_LIMIT || c->arg == S_SLOW_LIMIT)
        for (int i = 0; i < PH_ARRAY(tdp_set); i++) if (tdp_set[i] != c->arg) send(tdp_set[i]);
    int r = send(c->arg);
    if (r) {
        c->val = ov;
        c->active = oa;
    }
    limits_changed();
    wulk();
    return fail(c, r);
}

/* These two only say how the limits are made up. Where the chip does not tell its TDP they wait for the user's. */
static int set_how(ph_ctl *c, int32_t v)
{
    if (tdp_set_to()) return set_limit(c, v);
    c->val = v;
    c->active = 1;
    return 0;
}

static int set_smu(ph_ctl *c, int32_t v)
{
    int32_t ov = c->val;
    uint8_t oa = c->active;
    wlk();
    if (c->arg == S_TCTL_TEMP) { again(1); fight[1].told = 0; }
    learn();
    c->val = v;
    c->active = 1;
    int r = smu_apply(c->arg, v);
    if (r) {
        c->val = ov;
        c->active = oa;
    }
    limits_changed();
    wulk();
    return fail(c, r);
}

/* c is at Default already: back to the original, or to what the other rows still ask for */
static void release_smu(ph_ctl *c)
{
    int tdp = c->arg == S_STAPM_LIMIT || c->arg == S_SLOW_LIMIT;    /* the slow row lifts the fast limit too */
    wlk();
    learn();
    for (int i = 0; i < (tdp ? PH_ARRAY(tdp_set) : 1); i++) {
        int s = tdp ? tdp_set[i] : c->arg;
        if ((wrote & (1u << s)) && send(s)) c->flags |= CF_KEPT;
    }
    limits_changed();
    wulk();
}

static int sub_kept(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, L"A change stays until Windows restarts", n);
    return TONE_DIM;
}

static int sub_tdp(const ph_ctl *c, wchar_t *b, int n)
{
    int32_t t = tdp_set_to();
    if (capped() && t > dc_cap(t)) ph_swprintf(b, n, L"On battery %d W at most, see the CPU page", (int)(dc_cap(t) / 1000));
    else if (orig[S_STAPM_LIMIT] <= 0) return sub_kept(c, b, n);
    else lstrcpynW(b, L"What the chip may draw over time", n);
    return TONE_DIM;
}

static int sub_tctl(const ph_ctl *c, wchar_t *b, int n)
{
    if (c->active && c->val < 60) lstrcpynW(b, L"Below 60 \x00B0" L"C games run much slower", n);
    else if (orig[S_TCTL_TEMP] <= 0) return sub_kept(c, b, n);
    else lstrcpynW(b, L"Slows down before it gets hotter than this", n);
    return TONE_DIM;
}

static int sub_plus(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, tdp_set_to() ? L"Moves with the TDP, the presets and the keys" : L"Counts once a TDP is set", n);
    return TONE_DIM;
}

static int sub_dcmax(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, tdp_set_to() ? L"For every game, whatever its profile says" : L"Counts once a TDP is set", n);
    return TONE_DIM;
}

static int sub_boost(const ph_ctl *c, wchar_t *b, int n)
{
    int32_t t = tdp_set_to();
    if (ctls[C_PLUS].active && t) { ph_swprintf(b, n, L"The TDP and %d W more, see the CPU page", (int)(ctls[C_PLUS].val / 1000)); return TONE_DIM; }
    if (c->active && ctls[C_TDP].active && c->val < t) { ph_swprintf(b, n, L"Below the TDP: %d W is used", (int)(rows_want(S_FAST_LIMIT) / 1000)); return TONE_DIM; }
    if (orig[S_FAST_LIMIT] <= 0 && !ctls[C_TDP].active) return sub_kept(c, b, n);
    lstrcpynW(b, c->active ? L"For short bursts above the TDP" : ctls[C_TDP].active ? L"Same as the TDP. Set higher for short bursts" :
              L"Follows the TDP once that is set", n);
    return TONE_DIM;
}

/* What the chip refused goes out again, less and less often: it may be busy, or another program
   has the bus. 1 = something was sent. */
static int catch_up(uint64_t t)
{
    int any = 0;
    if (miss && t - miss_ms < (miss < 4 ? 5000ull << miss : 60000ull)) return 0;
    for (int i = 0; i < PH_ARRAY(watched); i++) {
        if (!behind(watched[i])) continue;
        any = 1;
        if (!send(watched[i])) continue;
        miss += miss < 4;
        miss_ms = t;
        return 1;
    }
    miss = 0;
    if (!any) return 0;
    ph_log("amd: limits that the chip had refused are set");
    for (int i = 0; i < C_N; i++) if (ctls[i].release == release_smu && orig[ctls[i].arg] > 0) ctls[i].flags &= (uint16_t)~CF_KEPT;
    return 1;
}

static void give_up(int s, int32_t v, int chip)
{
    now[s] = v;
    other[s] = 0;
    left |= 1u << s;
    if (chip) chips |= 1u << s;
    journal();
}

/* Firmware and vendor tools send limits too, often a moment after plugging in, or whenever
   they like. What is still there after two more tries counts as what the chip holds: it may
   just not take more, or somebody else insists. Then it rests, so that there is no contest,
   and tries again later. Only where the user wants that contest (ph_watch_insist) and ours is
   the lower value it goes on. */
static void check_limits(void)
{
    int32_t v;
    uint64_t t = ph_ms();
    if (t - sent_ms < LAG_MS) return;
    int keep = ph_watch_insist();
    for (int k = 0; k < 2; k++) if (left && t - fight[k].ms >= REST_MS) again(k);
    if (catch_up(t) || !wrote) return;
    if (!smu_pm_ok()) {
        if (t - sent_ms >= BLIND_MS)
            for (int i = 0; i < PH_ARRAY(watched); i++) if (asked(watched[i])) send(watched[i]);
        return;
    }
    /* the table is only as new as the last time it was asked for */
    if (smu_pm_refresh()) return;
    /* given up before the game began, or on the charger: ours again where it is the lower one */
    for (int i = 0; keep && i < PH_ARRAY(watched); i++) {
        int s = watched[i];
        if (!(left & ~chips & 1u << s) || want(s) <= 0 || pm_limit(s, &v) || same(s, v, want(s)) || v < want(s)) continue;
        left &= ~(1u << s);
        send(s);
    }
    if (fight[0].redo || fight[1].redo) learn();
    for (int k = 0; k < 2; k++) {
        int off = 0, on = 0;
        for (int i = 0; i < PH_ARRAY(watched); i++) {
            int s = watched[i];
            if (is_tdp(s) == k || (left >> s & 1) || !(wrote & (1u << s)) || orig[s] <= 0 || pm_limit(s, &v) || same(s, v, now[s])) continue;
            off = 1;
            int more = keep && v > now[s];                  /* only a higher one is worth the contest */
            if (fight[k].redo >= 2 && !more) { give_up(s, v, 0); continue; }
            ph_log("amd: limit %d was changed to %d, setting %d again", s, (int)v, (int)now[s]);
            other[s] = v;
            smu_apply(s, now[s]);
            if (more && !fight[k].seen) {
                /* The chip takes it at once. Where it is not there even now, that is how far down the chip goes */
                Sleep(20);
                if (!smu_pm_now() && !pm_limit(s, &v) && same(s, v, now[s])) fight[k].seen = 1;
                else if (fight[k].redo >= 2) { give_up(s, v, 1); continue; }
            }
            on = 1;
        }
        if (!off) { if (t - fight[k].ms >= KEEP_MS) fight[k].redo = fight[k].seen = 0; continue; }
        fight[k].ms = t;
        if (on) { fight[k].redo += fight[k].redo < 2; continue; }
        fight[k].redo = fight[k].seen = 0;
        if (!fight[k].told) {
            fight[k].told = 1;
            ui_toast(k ? L"The temperature limit does not stay at the set value" : keep ? L"TDP does not stay at the set value" : L"TDP does not stay. See Keep my limits, CPU page");
        }
    }
}

/* ---------- the TDP as a clock domain, in mW (AutoTDP's worker) ---------- */

static int hold_all(int32_t mw)
{
    int r = 0;
    wlk();
    learn();
    owed = !mw;
    held_mw = mw;
    for (int i = 0; rated && mw && i < PH_ARRAY(tdp_set); i++)      /* from now on this is what they go back to */
        if (smu_has(tdp_set[i]) && orig[tdp_set[i]] <= 0) orig[tdp_set[i]] = rated;
    for (int i = 0; i < PH_ARRAY(tdp_set); i++) {
        int s = tdp_set[i];
        /* nothing to go back to where the limits cannot be read */
        if (((wrote & (1u << s)) || asked(s)) && want(s) > 0 && send(s) && (mw ? s == S_STAPM_LIMIT : wrote >> s & 1)) r = -1;
    }
    if (r && !mw) again(0);                     /* then the watch goes on trying */
    limits_changed();
    wulk();
    return r;
}

/* the user's own rows allow more than the TDP for a while */
static int boosts(void) { return ctls[C_BOOST].active || ctls[C_SLOW].active || ctls[C_APUSLOW].active || ctls[C_PLUS].active; }

static int tclk_reset(ph_clk *d) { return held_mw || owed ? hold_all(0) : 0; }
static int tclk_max(ph_clk *d, int mw)
{
    if (d->max_mhz <= d->min_mhz) return -1;
    /* all of the TDP: the firmware's bursts above it do not count, the user's do */
    if (mw >= d->max_mhz && boosts()) return tclk_reset(d);
    return hold_all(PH_CLAMP(mw, d->min_mhz, d->max_mhz));
}

static ph_clk tdp_clk = {
    .name = L"TDP", .step_mhz = 500, .fine_mhz = 250, .set_max = tclk_max, .reset = tclk_reset, .vendor = 0x1002, .igpu = 1
};

static int gclk_max(ph_clk *d, int mhz)  { return smu_apply(S_MAX_GFXCLK, PH_CLAMP(mhz, GFX_LO, gfx_hi)) ? -1 : 0; }
static int gclk_min(ph_clk *d, int mhz)  { return smu_apply(S_MIN_GFXCLK, PH_CLAMP(mhz, GFX_LO, gfx_hi)) ? -1 : 0; }
static int gclk_reset(ph_clk *d)
{
    ph_ctl *m = &ctls[C_GMAX];
    return gclk_max(d, m->active ? m->val : gfx_hi);
}

static ph_clk gpu_clk = {
    .name = L"iGPU (SMU)", .min_mhz = GFX_LO, .max_mhz = 1600, .step_mhz = 50, .fine_mhz = 25,
    .set_max = gclk_max, .set_min = gclk_min, .reset = gclk_reset, .prio = 20,
    .vendor = 0x1002, .igpu = 1
};

static int set_gmax(ph_ctl *c, int32_t v) { return gclk_max(&gpu_clk, v); }
static int set_gmin(ph_ctl *c, int32_t v) { return gclk_min(&gpu_clk, v); }

/* the chip does not tell the clocks it had: Default is its full range */
static void release_gfx(ph_ctl *c)
{
    int s = c == &ctls[C_GMAX] ? S_MAX_GFXCLK : S_MIN_GFXCLK;
    if (!(wrote & (1u << s))) return;
    if (smu_apply(s, s == S_MAX_GFXCLK ? gfx_hi : GFX_LO)) c->flags |= CF_KEPT;
    else smu_done(s);
}

/* ---------- the iGPU at one clock (Renoir and later) ----------
   These chips take no limit, only a clock that the iGPU then runs at whenever it works. No
   message is known that ends it: only sleep or a restart does. So it is off until the user, or
   Test clocks after seeing that the chip follows, turns it on.

   Then it needs a clock for the time between games too, for the desktop and for games without
   AutoTDP. On the charger that is the highest one, where the chip's own power limit still slows it
   down. On battery each frame that is drawn there would cost the highest voltage for nothing, so it
   is 70 % of that: about what 25 W carry under full load (780M: 1900 MHz), so a game loses only what
   it had above that, and a video or the desktop, which need a few percent of it, lose nothing. The
   decoder and the screen have clocks of their own. */

static int gfix_top, gfix_at, gfix_rests;       /* the last one sent; it is the one between games */
static ph_clk gfix_clk;

static int gfix_rest(void) { return g_plat.on_ac ? gfix_top : gfix_top * 7 / 10 / 50 * 50; }

static int gfix_send(int mhz, int rests)
{
    wlk();
    free_ms = 0;
    int r = smu_apply(S_GFX_CLK, PH_CLAMP(mhz, gfix_clk.min_mhz, gfix_clk.max_mhz));
    if (!r) { gfix_at = mhz; gfix_rests = rests; }
    wulk();
    return r ? -1 : 0;
}
static int gfix_max(ph_clk *d, int mhz) { return gfix_send(mhz, 0); }

static int gfix_own(void) { return ctls[C_GCLK].active && !gfix_clk.off && !(ctls[C_GCLK].flags & CF_HIDDEN); }
static int gfix_idle(ph_clk *d) { return gfix_own() ? ctls[C_GCLK].val : gfix_rest(); }

static int gfix_reset(ph_clk *d)
{
    if (!(wrote & (1u << S_GFX_CLK))) return 0;
    return gfix_send(gfix_idle(d), !gfix_own());
}

/* the charger came or went between games */
static void check_rest(void)
{
    wlk();
    if ((wrote >> S_GFX_CLK & 1) && gfix_rests && !free_ms && gfix_at != gfix_rest()) gfix_reset(&gfix_clk);
    wulk();
}

static int gfix_cur(ph_clk *d, int *mhz)
{
    int pct;
    return ph_igpu_read(mhz, &pct) || *mhz < 0 ? -1 : 0;
}

static int gfix_util(ph_clk *d, int *pct)
{
    int mhz;
    return ph_igpu_read(&mhz, pct) || *pct < 0 ? -1 : 0;
}

/* Restarting the graphics driver is said to end the fixed clock on some chips (Ryzen 6000), and
   nothing documents on which. So it is looked at: the iGPU is held low, and only if that is seen to
   count before the restart, and a load runs clearly faster after it, is it free. Else it goes back
   to where it was, as without this. */
#define FREE_MHZ 800
#define FREE_AT  5000                           /* the driver's library is open again by then */
#define FREE_END 12000

static int gfix_loaded(int ms)                  /* the most it reaches under a load, -1 = cannot be told */
{
    int mhz, best = -1;
    if (ld_begin(LD_GPU, 0x1002, 1)) return -1;
    for (int i = 0; i < ms; i += 250) {
        Sleep(250);
        if (i >= 500 && !gfix_cur(&gfix_clk, &mhz) && mhz > best) best = mhz;
    }
    ld_end();
    return best;
}

void ph_igpu_restart(int done)
{
    int m;
    if (!(wrote & (1u << S_GFX_CLK)) || autotdp_running() || testclk_running() || ctls[C_GCLK].active || gfix_top < 2 * FREE_MHZ) return;
    if (!done && (gfix_max(&gfix_clk, FREE_MHZ) || (m = gfix_loaded(1500)) < 0 || m > FREE_MHZ * 11 / 10)) gfix_reset(&gfix_clk);
    else if (!done) free_ms = ph_ms();
    else if (free_ms) { free_ms = ph_ms(); limits_changed(); }
}

static void check_free(void)
{
    int m;
    if (!free_ms || ph_ms() - free_ms < FREE_AT) return;
    if (testclk_running()) m = 0;
    else if ((m = gfix_loaded(1500)) < 0 && ph_ms() - free_ms < FREE_END) return;
    if (!free_ms) return;                       /* AutoTDP or the row has set a clock meanwhile */
    free_ms = 0;
    ph_log("amd: %d MHz under load after the driver restart", m);
    if (m > FREE_MHZ * 5 / 4) {
        smu_done(S_GFX_CLK);
        ui_toast(L"The iGPU sets its own clock again");
    } else {
        wchar_t t[64];
        gfix_reset(&gfix_clk);
        ph_swprintf(t, PH_ARRAY(t), L"The iGPU stays at %d MHz until sleep", gfix_at);
        ui_toast(t);
    }
    ui_refresh();
}

static void gfix_refused(ph_clk *d)
{
    d->off = 1;
    ph_log("amd: the iGPU does not follow its clock");
    ui_toast(L"The iGPU does not follow the clock. Turned off");
    ctls[C_GFIX].active = 0;
    ctls[C_GFIX].val = 0;
    ctls[C_GCLK].flags |= CF_HIDDEN;
    cfg_mark_dirty();
}

static ph_clk gfix_clk = {
    .name = L"iGPU (fixed clock)", .min_mhz = 400, .step_mhz = 50, .fine_mhz = 10, .set_max = gfix_max, .reset = gfix_reset, .rest = gfix_idle,
    .cur = gfix_cur, .util = gfix_util, .prio = 15, .off = 1, .fixed = 1,
    .vendor = 0x1002, .igpu = 1, .refused = gfix_refused
};

static int set_gfix(ph_ctl *c, int32_t on)
{
    gfix_clk.off = !on;                         /* first: from then on a reset means the highest clock */
    if (!on && !autotdp_running()) gfix_reset(&gfix_clk);
    if (on) ctls[C_GCLK].flags &= (uint16_t)~CF_HIDDEN;
    else ctls[C_GCLK].flags |= CF_HIDDEN;
    autotdp_clks_changed();
    return 0;
}

static int sub_gfix(const ph_ctl *c, wchar_t *b, int n)
{
    const ph_ctl *r = ph_ctl_find("radeon.restart");
    if (!(wrote >> S_GFX_CLK & 1)) lstrcpynW(b, L"For AutoTDP. Test clocks can check it", n);
    else if (!gfix_rests || !r || (r->flags & CF_HIDDEN)) lstrcpynW(b, L"At a fixed clock until sleep or a restart", n);
    else ph_swprintf(b, n, L"At %d MHz. Restart GPU driver may end it", gfix_at);
    return TONE_DIM;
}

/* what the line above names has to be there to press */
static void restart_row(void)
{
    static int ours;
    int on = wrote >> S_GFX_CLK & 1;
    if (on == ours) return;
    ph_ctl *r = ph_ctl_find("radeon.restart");
    if (!r) return;
    if (on) r->flags &= (uint16_t)~CF_ADVANCED;
    else r->flags |= CF_ADVANCED;
    ours = on;
}

static int set_gclk(ph_ctl *c, int32_t v) { return gfix_max(&gfix_clk, v); }

static void release_gclk(ph_ctl *c)
{
    if (wrote & (1u << S_GFX_CLK)) gfix_send(gfix_rest(), 1);
}

static int sub_gclk(const ph_ctl *c, wchar_t *b, int n)
{
    if (c->active) lstrcpynW(b, L"Without AutoTDP, until the PC sleeps", n);
    else ph_swprintf(b, n, L"Default: %d MHz on battery, %d plugged in", gfix_top * 7 / 10 / 50 * 50, gfix_top);
    return TONE_DIM;
}

/* ---------- less voltage: Curve Optimizer ----------
   Counts of roughly 3 to 5 mV each. The chip does not tell what the BIOS set; 0 is the
   curve AMD ships. */

static int co_put(ph_uv *u, int v)
{
    int r = smu_apply(u->arg, (int32_t)smu_co(v));
    if (r == -2 && v && !smu_apply(u->arg, (int32_t)smu_co(u->now))) { if (!u->now) smu_done(u->arg); return -1; }
    if (!r && !v) smu_done(u->arg);
    return r;
}

/* One core's own count. While a core has one, the others are set core by core: the message for all
   would give that core theirs, and if its own then did not get through, the chip would run at a
   count that nobody chose. */
#define NCO 16
static ph_uv co_core[NCO];
static int nco;

/* Strix Point counts its 12 cores through; the others have 8 to a block */
static int co_send(int core, int v)
{
    int per = fam == AF_STRIX ? 12 : 8;
    return smu_set(S_CO_PER, smu_co_one(core / per, core % per, v));
}

/* every core as the rows have it, with `all` for those without a count of their own */
static int co_cores(int all)
{
    int r = 0;
    for (int i = 0; i < nco; i++) if (co_send(i, co_core[i].now ? co_core[i].now : all)) r = -1;
    return r;
}

static int co_all(ph_uv *u, int v)
{
    int any = 0;
    for (int i = 0; i < nco; i++) any |= co_core[i].now;
    if (!any) return co_put(u, v);
    wlk();
    if (!(wrote & (1u << S_CO_ALL))) { wrote |= 1u << S_CO_ALL; journal(); }
    wulk();
    for (int i = 0; i < nco; i++) {
        if (co_core[i].now || !co_send(i, v)) continue;
        /* refused: all of them as they were, by the other message if this one fails again */
        if (co_cores(u->now) && !smu_set(S_CO_ALL, smu_co(u->now))) co_cores(u->now);
        ph_log("amd: core %d refused its voltage, the old ones again", i);
        return -1;
    }
    return 0;
}

static ph_uv uvs[] = {
    { .key = "cpu.co", .label = L"CPU undervolt (Curve Optimizer)", .deepest = -40, .step = 1, .stage = 5, .put = co_all, .arg = S_CO_ALL, .sub = L"Default is AMD's curve, not the BIOS's own",
      .page = PG_CPU, .order = 121 },
    { .key = "gpu.co", .label = L"iGPU undervolt (Curve Optimizer)", .deepest = -40, .step = 1, .stage = 5, .put = co_put, .arg = S_CO_GFX, .sub = L"Default is AMD's curve, not the BIOS's own",
      .page = PG_GPU, .order = 305, .load = UL_GPU, .vendor = 0x1002, .igpu = 1 },
};

static int co_one(ph_uv *u, int v)
{
    int was = u->now, all = uvs[0].now, r;
    wlk();
    if (!(wrote & (1u << S_CO_ALL))) { wrote |= 1u << S_CO_ALL; journal(); }
    wulk();
    r = co_send(u->arg, v ? v : all);
    if (r && r != 1) co_send(u->arg, was ? was : all);
    int any = all;
    for (int i = 0; i < NCO; i++) any |= &co_core[i] == u ? (r ? was : v) : co_core[i].now;
    if (!any && !smu_set(S_CO_ALL, 0)) smu_done(S_CO_ALL);
    return r;
}

/* Which number a core has is only sure where the chip has all of its cores. With two kinds of
   cores the public tools count them through as well, but nothing says that Windows does it in the
   same order: there a test loads every core, so that it is the right one in any case. */
static void co_cores_init(void)
{
    static wchar_t nm[NCO][20];
    static char key[NCO][12];
    int two = fam == AF_DRAGON || fam == AF_FIRE, mixed = fam == AF_STRIX || fam == AF_KRACKAN;
    int n = fam == AF_VANGOGH ? 4 : fam == AF_STRIX ? 12 : fam == AF_STRIXHALO || (two && g_plat.ncores > 8) ? 16 : 8;
    if (!smu_has(S_CO_PER) || g_plat.ncores != n || (g_plat.hybrid && !mixed)) return;
    nco = n;
    for (int i = 0; i < n; i++) {
        ph_swprintf(nm[i], PH_ARRAY(nm[0]), L"Core %d undervolt", i + 1);
        ph_snprintf(key[i], sizeof key[0], "cpu.co%d", i + 1);
        co_core[i] = (ph_uv){ .key = key[i], .label = nm[i], .deepest = -40, .step = 1, .stage = 5, .put = co_one, .arg = i, .page = PG_CPU,
                              .order = 122, .flags = CF_ADVANCED, .zero = L"As the others",
                              .sub = mixed ? L"As the chip counts, perhaps not as Windows" : L"In place of the value for all cores",
                              .core = (uint8_t)(mixed ? 0 : i + 1), .unsure = (uint8_t)mixed };
        uv_register(&co_core[i]);
    }
}
static ph_ctl uv_hdr = { .label = L"CPU voltage", .type = CT_HEADER, .page = PG_CPU, .order = 120 };

static int get_cpb(ph_ctl *c, int32_t *out)
{
    uint64_t v;
    if (drv_rdmsr(MSR_HWCR, &v)) return -1;
    *out = !(v & HWCR_CPBDIS);
    return 0;
}

static int set_cpb(ph_ctl *c, int32_t on)
{
    int was = cpb_wrote;
    cpb_wrote = 1;
    if (!was) journal();
    return drv_rmw_all(MSR_HWCR, HWCR_CPBDIS, on ? 0 : HWCR_CPBDIS) ? -1 : 0;
}

static void cpb_restore(void)
{
    if (!cpb_wrote || drv_rmw_all(MSR_HWCR, HWCR_CPBDIS, cpb_orig ? 0 : HWCR_CPBDIS)) return;
    cpb_wrote = 0;
    journal();
}

static void release_cpb(ph_ctl *c)
{
    cpb_restore();
    if (cpb_wrote) c->flags |= CF_KEPT;
}

/* core C6 on every core; restored from core 0's original bits */
static int get_cc6(ph_ctl *c, int32_t *out)
{
    uint64_t v;
    if (drv_rdmsr(MSR_CSTATE, &v)) return -1;
    *out = (v & CC6_BITS) == CC6_BITS;
    return 0;
}

static int set_cc6(ph_ctl *c, int32_t on)
{
    int was = cc6_wrote;
    cc6_wrote = 1;
    if (!was) journal();
    return drv_rmw_all(MSR_CSTATE, CC6_BITS, on ? CC6_BITS : 0) ? -1 : 0;
}

static void cc6_restore(void)
{
    if (!cc6_wrote || drv_rmw_all(MSR_CSTATE, CC6_BITS, cc6_orig)) return;
    cc6_wrote = 0;
    journal();
}

static void release_cc6(ph_ctl *c)
{
    cc6_restore();
    if (cc6_wrote) c->flags |= CF_KEPT;
}

static int sub_cc6(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, L"Off: less latency, more idle power", n);
    return TONE_DIM;
}

/* ---------- the memory's clock (Raven, Picasso, Dali) ----------
   In MHz, half the modules' MT/s; the fabric runs with it. AMD's own Linux driver (smu10) takes the
   limit off by setting it to the highest, and so does this. It can not be read. */

static int fclk_top(void)
{
    int m = ld_ram_speed() / 2;
    return m > 1200 && m <= 2000 ? m : 1200;
}

static void release_fclk(ph_ctl *c)
{
    if (!(wrote & (1u << S_MAX_FCLK))) return;
    if (smu_apply(S_MAX_FCLK, c->max)) c->flags |= CF_KEPT;
    else smu_done(S_MAX_FCLK);
}

/* the firmware's power-saving or max-performance profile (SMU) */
static const wchar_t *const smumode_ch[] = { L"Power saving", L"Max performance", NULL };

static int get_smumode(ph_ctl *c, int32_t *out)
{
    *out = c->active ? c->val : platform_on_ac() ? 1 : 0;
    return 0;
}

static int set_smumode(ph_ctl *c, int32_t v)
{
    return fail(c, smu_apply(v ? S_MAX_PERF : S_POWER_SAVING, 0));
}

/* nothing reads the profile back: Default goes to the one ALIB picks for the power source */
static void smumode_restore(void)
{
    uint32_t m = (1u << S_MAX_PERF) | (1u << S_POWER_SAVING);
    if (!(wrote & m)) return;
    smu_set(platform_on_ac() ? S_MAX_PERF : S_POWER_SAVING, 0);
    wrote &= ~m;
    journal();
}

static void release_smumode(ph_ctl *c) { smumode_restore(); }

static int perf_of(int mhz) { return (mhz * nom_perf + nom_mhz / 2) / nom_mhz; }
static int mhz_of(int perf) { return perf * nom_mhz / nom_perf; }

static int caps_saved;      /* the original limits are in cores[], and in the journal */

static void caps_save(void)
{
    uint8_t (*j)[2] = ph_alloc(2 * (size_t)ncores);
    for (int i = 0; i < ncores; i++) {
        cppc_core *k = &cores[i];
        uint64_t v;
        if (!k->hi || drv_rdmsr_cpu(MSR_CPPC_REQ, i, &v)) continue;
        k->omax = (uint8_t)v;
        k->omin = (uint8_t)(v >> 8);
        k->saved = 1;
        if (j) { j[i][0] = k->omax; j[i][1] = k->omin; }
    }
    if (j) jr_put(JR_BOOT, L"Cppc", j, 2 * (DWORD)ncores);
    ph_free(j);
    caps_saved = 1;
}

static int cppc_apply(int perf)
{
    int ok = 0, left = 0;
    ph_lock(&ccs);
    if (perf >= 0 && !caps_saved) caps_save();
    for (int i = 0; i < ncores; i++) {
        cppc_core *k = &cores[i];
        uint64_t v;
        int mx, mn;
        if (!k->hi || drv_rdmsr_cpu(MSR_CPPC_REQ, i, &v)) continue;
        if (perf < 0) {
            if (!k->saved) { ok++; continue; }
            mx = k->omax;
            mn = k->omin;
        } else {
            if (!k->saved) continue;
            mx = PH_CLAMP(perf, k->lo, k->hi);
            mn = (int)((v >> 8) & 0xFF);
            if (mn > mx) mn = mx;
        }
        uint64_t nv = (v & ~0xFFFFull) | (uint64_t)mx | ((uint64_t)mn << 8);
        if (nv == v || drv_wrmsr_cpu(MSR_CPPC_REQ, i, nv) == 0) {
            ok++;
            if (perf < 0) k->saved = 0;
        }
    }
    for (int i = 0; i < ncores; i++) left += cores[i].saved;
    if (!left && caps_saved) {
        caps_saved = 0;
        jr_put(JR_BOOT, L"Cppc", NULL, 0);
    }
    LeaveCriticalSection(&ccs);
    return ok ? 0 : -1;
}

static int cap(int perf)
{
    cap_perf = perf;
    int r = cppc_apply(perf);
    limits_changed();
    return r;
}

static int cclk_max(ph_clk *d, int mhz) { return cap(perf_of(mhz)); }
static int cclk_reset(ph_clk *d)        { return cap(-1); }

/* Windows writes the whole register when a power setting becomes active, and after sleep */
static void check_cap(void)
{
    int i = 0, p = cap_perf;
    uint64_t v;
    while (i < ncores && !cores[i].hi) i++;
    if (p <= 0 || i >= ncores || drv_rdmsr_cpu(MSR_CPPC_REQ, i, &v) || (int)(v & 0xFF) == PH_CLAMP(p, cores[i].lo, cores[i].hi)) return;
    ph_log("amd: the CPU clock limit was changed, setting it again");
    cppc_apply(p);
}

/* Windows has power profiles of its own, one for Game Mode, which can hold another EPP than the plan
   (Microsoft: processor power management options). Which one counts is in the same register, bits 31:24.
   The lowest of the cores is the one that costs power; idle ones may have the profile for that. */
static void check_epp(void)
{
    static int skip;
    int lowest = 256;
    uint64_t v;
    if (!autotdp_running() || !cores) { skip = 0; return; }
    if (++skip % 12 != 2) return;               /* about once a minute, and not in the first seconds */
    for (int i = 0; i < ncores; i++) if (cores[i].hi && !drv_rdmsr_cpu(MSR_CPPC_REQ, i, &v) && (int)(v >> 24 & 0xFF) < lowest) lowest = (int)(v >> 24 & 0xFF);
    if (lowest < 256) wp_epp_seen((lowest * 100 + 127) / 255);
}

static void look(void)
{
    check_cap();
    check_epp();
    check_free();
    check_rest();
    wlk();
    check_limits();
    limits_changed();
    wulk();
}

static ph_clk cpu_clk = {
    .name = L"CPU (CPPC)", .step_mhz = 100, .fine_mhz = 50, .set_max = cclk_max, .reset = cclk_reset, .prio = 30
};

static int nominal_mhz(void)
{
    uint64_t p;
    int mhz = 0;
    if (drv_rdmsr(MSR_PSTATE0, &p) == 0 && (p >> 63)) {
        if (g_plat.family >= 0x1A) mhz = (int)(p & 0xFFF) * 5;
        else {
            int fid = (int)(p & 0xFF), did = (int)((p >> 8) & 0x3F);
            if (did) mhz = fid * 200 / did;
        }
    }
    if (mhz < 400 || mhz > 6000) {
        DWORD d = 0;
        mhz = reg_get_dword(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                            L"~MHz", &d) == 0 ? (int)d : 0;
    }
    return (mhz >= 400 && mhz <= 6000) ? mhz : 0;
}

static void cppc_init(void)
{
    uint64_t cap, en, req;
    if (!g_plat.cppc || drv_rdmsr_cpu(MSR_CPPC_CAP1, 0, &cap) || drv_rdmsr_cpu(MSR_CPPC_EN, 0, &en) ||
        !(en & 1) || drv_rdmsr_cpu(MSR_CPPC_REQ, 0, &req) || drv_wrmsr_cpu(MSR_CPPC_REQ, 0, req))
        return;
    nom_perf = (int)((cap >> 16) & 0xFF);
    nom_mhz = nominal_mhz();
    if (!nom_perf || !nom_mhz) return;
    ncores = g_plat.nlogical > 0 ? g_plat.nlogical : (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (ncores <= 0 || !(cores = ph_alloc(sizeof(cppc_core) * (size_t)ncores))) return;
    int hi = 0, lnl = 255;
    for (int i = 0; i < ncores; i++) {
        uint64_t c;
        if (drv_rdmsr_cpu(MSR_CPPC_CAP1, i, &c)) continue;
        cores[i].lo = (uint8_t)c;
        cores[i].hi = (uint8_t)(c >> 24);
        if (cores[i].hi > hi) hi = cores[i].hi;
        int n = (int)((c >> 8) & 0xFF);
        if (n && n < lnl) lnl = n;
    }
    if (!hi || lnl > hi) { ph_free(cores); cores = NULL; ncores = 0; return; }
    if (!ccs_ready) { InitializeCriticalSection(&ccs); ccs_ready = 1; }
    uint8_t (*j)[2] = ph_alloc(2 * (size_t)ncores);
    if (j && jr_get(JR_BOOT, L"Cppc", j, 2 * (DWORD)ncores) == 2 * ncores) {
        for (int i = 0; i < ncores; i++) {
            if (!j[i][0] || j[i][0] > cores[i].hi || j[i][1] > j[i][0]) continue;
            cores[i].omax = j[i][0];
            cores[i].omin = j[i][1];
            cores[i].saved = 1;
        }
        caps_saved = 1;
        cppc_apply(-1);
        ph_log("amd: restored the CPU clock limit left by an unclean exit");
    }
    ph_free(j);
    cpu_clk.min_mhz = mhz_of(lnl) / 100 * 100;
    cpu_clk.max_mhz = mhz_of(hi);
    if (cpu_clk.max_mhz > 6000) cpu_clk.max_mhz = 6000;
    cpu_clk.max_mhz = (cpu_clk.max_mhz + 99) / 100 * 100;
    if (cpu_clk.min_mhz < 400) cpu_clk.min_mhz = 400;
    if (cpu_clk.min_mhz >= cpu_clk.max_mhz) return;
    ph_register_cpu_clk(&cpu_clk);
    ph_log("amd: cppc nominal %d perf = %d MHz, range %d-%d MHz", nom_perf, nom_mhz,
           cpu_clk.min_mhz, cpu_clk.max_mhz);
}

/* ---------- power without a table (Van Gogh, Mendocino, Dragon Range, Fire Range) ----------
   The energy counter of the package, as Linux reads it on every Zen. AMD does not say whether it
   has the iGPU in it on the Steam Deck's chip: enough to compare one core count or EPP with
   another, which is what AutoTDP does with it. */
static int e_unit;                              /* a joule is 2^this steps, 0 = there is no counter */
typedef struct { uint32_t e; double t; int have; } estate;

/* since the previous call with this state; -1 = the first one, or too long ago */
static int energy_mw(estate *s, int *mw)
{
    uint64_t v;
    if (!e_unit || drv_rdmsr(MSR_PKG_ENERGY, &v)) return -1;
    double now = ph_qpc_ms(), dt = now - s->t, w = (double)((uint32_t)v - s->e) / (double)(1u << e_unit) / (dt / 1000.0);
    if (s->have && dt < 50.0) return -1;
    int ok = s->have && dt < 5000.0 && w > 0.0 && w < 400.0;
    s->e = (uint32_t)v;
    s->t = now;
    s->have = 1;
    if (ok) *mw = (int)(w * 1000.0);
    return ok ? 0 : -1;
}

static void energy_init(void)
{
    uint64_t u, a, b;
    e_unit = 0;
    if (smu_pm_ok() || g_plat.family < 0x17 || drv_rdmsr(MSR_PWR_UNIT, &u) || drv_rdmsr(MSR_PKG_ENERGY, &a)) return;
    Sleep(20);                                  /* one that stands still is none */
    if (drv_rdmsr(MSR_PKG_ENERGY, &b) || (uint32_t)a == (uint32_t)b) return;
    e_unit = (int)(u >> 8 & 0x1F);
}

/* also for fan curves, which read it while the overlay is closed */
static int read_temp(int *c)
{
    float f;
    if (smu_pm_ok() && !smu_pm_refresh() && !smu_pm_get(PM_TCTL_VAL, &f) && f > 0.0f && f < 125.0f) {
        *c = (int)(f + 0.5f);
        return 0;
    }
    return smu_tctl(c);     /* no PM table (Van Gogh, Mendocino...) */
}

static void sample(void)
{
    float f;
    int t;
    temp_c = read_temp(&t) == 0 ? t : -1;
    static estate menu;
    if (!smu_pm_ok()) { if (!energy_mw(&menu, &t)) pwr_mw = t; return; }
    smu_pm_refresh();
    pwr_mw = smu_pm_get(PM_FAST_VAL, &f) == 0 && f >= 0.0f && f < 400.0f ? (int32_t)(f * 1000.0f) : -1;
}

static void fmt_power(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (pwr_mw < 0) lstrcpynW(b, L"--", n);
    else ph_swprintf(b, n, L"%d.%d W", pwr_mw / 1000, (pwr_mw % 1000) / 100);
}

static void fmt_temp(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (temp_c < 0) lstrcpynW(b, L"--", n);
    else ph_swprintf(b, n, L"%d \x00B0" L"C", temp_c);
}

static void fmt_c(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    ph_swprintf(b, n, L"%d \x00B0" L"C", v);
}

static void fmt_a(const ph_ctl *c, int32_t v, wchar_t *b, int n) { ph_swprintf(b, n, L"%d A", v / 1000); }

static void fmt_s(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    ph_swprintf(b, n, L"%d s", v);
}

/* for AutoTDP: APU power (CPU and iGPU together) from the PM table */
static int read_power(int *mw)
{
    float f;
    static estate own;
    if (!smu_pm_ok()) return energy_mw(&own, mw);
    if (smu_pm_refresh() || smu_pm_get(PM_FAST_VAL, &f) || f < 0.0f || f >= 400.0f) return -1;
    *mw = (int)(f * 1000.0f);
    return 0;
}

/* Hardware info's per-core rows: the PM table's arrays where the table is known,
   in the SMU's core order (cores it reports as 0 °C are absent and left out),
   else APERF/MPERF clocks without temperatures */
static uint32_t pm_cores;   /* the table's cores that are there, found on the first read */

static int core_read(int *mhz, int *celsius, int max)
{
    float g[PH_MAX_CORES], t[PH_MAX_CORES];
    int n = smu_pm_cores(g, t, PH_MAX_CORES);
    if (n > 0) {
        if (!pm_cores)
            for (int i = 0; i < n; i++) if (t[i] > 1.0f && t[i] < 125.0f) pm_cores |= 1u << i;
        int k = 0;
        for (int i = 0; i < n && k < max; i++) {
            if (!(pm_cores & (1u << i))) continue;
            celsius[k] = t[i] > 1.0f && t[i] < 125.0f ? (int)(t[i] + 0.5f) : 0;
            mhz[k] = g[i] > 0.05f && g[i] < 7.0f ? (int)(g[i] * 1000.0f + 0.5f) : 0;
            k++;
        }
        if (k) return k;
    }
    return ph_core_aperf(mhz, max);
}

static int get_power(ph_ctl *c, int32_t *out) { *out = pwr_mw; return pwr_mw < 0 ? -1 : 0; }
static int get_temp(ph_ctl *c, int32_t *out)  { *out = temp_c; return temp_c < 0 ? -1 : 0; }

static ph_ctl ctls[C_N] = {
    [C_TDP] = { .key = "cpu.tdp", .label = L"TDP (sustained)", .type = CT_SLIDER, .page = PG_QUICK,
      .flags = HWF | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_limit, .set = set_limit,
      .release = release_smu, .sub = sub_tdp, .fmt = fmt_watts_mw, .arg = S_STAPM_LIMIT, .order = 20 },
    [C_BOOST] = { .key = "cpu.tdpboost", .label = L"Boost TDP (fast)", .type = CT_SLIDER, .page = PG_QUICK,
      .flags = HWF | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_limit, .set = set_limit,
      .release = release_smu, .sub = sub_boost, .fmt = fmt_watts_mw, .arg = S_FAST_LIMIT, .order = 21 },
    [C_HDR] = { .label = L"Power limits", .type = CT_HEADER, .page = PG_CPU, .order = 100 },
    [C_PWR] = { .label = L"APU power", .type = CT_INFO, .page = PG_CPU,
      .get = get_power, .fmt = fmt_power, .order = 101 },
    [C_TEMP] = { .label = L"Temperature", .type = CT_INFO, .page = PG_CPU,
      .get = get_temp, .fmt = fmt_temp, .order = 102 },
    [C_TCTL] = { .key = "cpu.tctl", .label = L"Temperature limit", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_PROFILE, .min = 45, .max = 105, .step = 1, .def = 95, .ask = 95, .unit = L"\x00B0" L"C",
      .get = get_limit, .set = set_smu, .release = release_smu, .sub = sub_tctl, .fmt = fmt_c, .arg = S_TCTL_TEMP, .order = 103 },
    [C_PLUS] = { .key = "cpu.boostplus", .label = L"Boost above the TDP", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_PROFILE, .max = 25000, .step = 1000, .unit = L"W", .set = set_how, .release = release_smu, .sub = sub_plus,
      .fmt = fmt_watts_mw, .arg = S_STAPM_LIMIT, .order = 104 },
    [C_DCMAX] = { .key = "cpu.dcmax", .label = L"Highest TDP on battery", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF, .step = 1000, .unit = L"W", .set = set_how, .release = release_smu, .sub = sub_dcmax,
      .fmt = fmt_watts_mw, .arg = S_STAPM_LIMIT, .order = 104 },
    [C_SLOW] = { .key = "cpu.slow", .label = L"Slow limit", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_limit,
      .set = set_limit, .release = release_smu, .fmt = fmt_watts_mw, .arg = S_SLOW_LIMIT, .order = 104 },
    [C_APUSLOW] = { .key = "cpu.apuslow", .label = L"APU slow limit", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED | CF_PROFILE, .step = 1000, .unit = L"W", .get = get_limit,
      .set = set_limit, .release = release_smu, .fmt = fmt_watts_mw, .arg = S_APU_SLOW_LIMIT, .order = 105 },
    [C_STAPMT] = { .key = "cpu.stapmtime", .label = L"STAPM time", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED, .min = 10, .max = 500, .step = 10, .def = 200, .unit = L"s",
      .set = set_smu, .release = release_smu, .sub = sub_kept, .fmt = fmt_s, .arg = S_STAPM_TIME, .order = 106 },
    [C_SLOWT] = { .key = "cpu.slowtime", .label = L"Slow time", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED, .min = 1, .max = 60, .step = 1, .def = 5, .unit = L"s",
      .set = set_smu, .release = release_smu, .sub = sub_kept, .fmt = fmt_s, .arg = S_SLOW_TIME, .order = 107 },
    [C_SMUMODE] = { .key = "cpu.smumode", .label = L"Firmware power profile", .type = CT_CHOICE, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED | CF_PROFILE, .choices = smumode_ch, .max = 1, .def = 1, .get = get_smumode, .set = set_smumode,
      .release = release_smumode, .order = 108 },
    [C_CLKHDR] = { .label = L"CPU clocks", .type = CT_HEADER, .page = PG_CPU, .order = 110 },
    [C_CPB] = { .key = "cpu.cpb", .label = L"Core Performance Boost", .type = CT_TOGGLE, .page = PG_CPU,
      .flags = HWF | CF_PROFILE, .def = 1, .get = get_cpb, .set = set_cpb, .release = release_cpb, .fmt = fmt_onoff, .order = 111 },
    [C_CC6] = { .key = "cpu.cc6", .label = L"Deep core sleep (CC6)", .type = CT_TOGGLE, .page = PG_CPU,
      .flags = HWF | CF_ADVANCED, .max = 1, .def = 1, .get = get_cc6, .set = set_cc6, .fmt = fmt_onoff,
      .sub = sub_cc6, .release = release_cc6, .order = 112 },
    [C_FCLK] = { .key = "cpu.fclk", .label = L"Memory max clock", .type = CT_SLIDER, .page = PG_CPU,
      .flags = HWF | CF_PROFILE | CF_ADVANCED, .min = 400, .max = 1200, .step = 50, .def = 1200, .unit = L"MHz",
      .set = set_smu, .release = release_fclk, .fmt = fmt_mhz, .arg = S_MAX_FCLK, .order = 113 },
    [C_GHDR] = { .label = L"Integrated GPU (SMU)", .type = CT_HEADER, .page = PG_GPU, .order = 300 },
    [C_GMIN] = { .key = "gpu.igpumin", .label = L"GPU min clock", .type = CT_SLIDER, .page = PG_GPU,
      .flags = HWF | CF_PROFILE, .min = GFX_LO, .step = 50, .def = GFX_LO, .unit = L"MHz",
      .set = set_gmin, .release = release_gfx, .fmt = fmt_mhz, .order = 301 },
    [C_GMAX] = { .key = "gpu.igpumax", .label = L"GPU max clock (chip)", .type = CT_SLIDER, .page = PG_GPU,
      .flags = HWF | CF_PROFILE | CF_AUTOTDP, .min = GFX_LO, .step = 50, .unit = L"MHz",
      .set = set_gmax, .release = release_gfx, .fmt = fmt_mhz, .order = 302 },
    [C_GFIX] = { .key = "gpu.igpufix", .label = L"iGPU clock control", .type = CT_TOGGLE, .page = PG_GPU,
      .flags = CF_CONFIRM, .set = set_gfix, .sub = sub_gfix, .fmt = fmt_onoff, .order = 303,
      .desc = L"This chip has no GPU clock limit, only a fixed clock: once used, the iGPU runs at a fixed clock until the PC "
              L"sleeps or restarts. AutoTDP can then slow the iGPU in a game, which saves the most power in most games. Between "
              L"games it stays at 70 % of its top clock on battery, plenty for video and the desktop, and at the top on the "
              L"charger. On some chips a restart of the graphics driver (GPU page) ends it. AMD does not document it." },
    [C_GCLK] = { .key = "gpu.igpuclk", .label = L"GPU fixed clock", .type = CT_SLIDER, .page = PG_GPU,
      .flags = HWF | CF_PROFILE | CF_AUTOTDP | CF_HIDDEN, .min = 400, .step = 50, .unit = L"MHz",
      .set = set_gclk, .release = release_gclk, .sub = sub_gclk, .fmt = fmt_mhz, .order = 304 },
    [C_GCUR] = { .key = "gpu.igpucur", .label = L"iGPU current limit", .type = CT_SLIDER, .page = PG_GPU,
      .flags = HWF | CF_PROFILE | CF_ADVANCED, .min = 3000, .max = 40000, .step = 1000, .def = 40000, .unit = L"A",
      .set = set_smu, .release = release_smu, .sub = sub_kept, .fmt = fmt_a, .arg = S_VRMGFX_CUR, .order = 306 },
};

static void hide(int i) { ctls[i].flags |= CF_HIDDEN; }

/* The limit read at start. After a run that was ended it is that run's: its original goes
   back in, unless the chip has been given another value since. */
static int limit_init(int s, const saved *j, int32_t *out)
{
    int32_t v;
    int left = (j->wrote >> s) & 1;
    if (!smu_has(s)) return -1;
    if (pm_limit(s, &v)) {
        if (left) { wrote |= 1u << s; now[s] = j->now[s]; }
        return -1;
    }
    if (left && j->orig[s] > 0 && same(s, v, j->now[s]) && !smu_set(s, (uint32_t)j->orig[s])) {
        now[s] = v = j->orig[s];
        sent_ms = ph_ms();
        ph_log("amd: restored limit %d left by an unclean exit", s);
    }
    orig[s] = *out = v;
    return 0;
}

static void limits_init(const saved *j)
{
    int32_t lo = 3000, hi = 65000, v;
    uint32_t f = fam >= 0 ? 1u << fam : 0;
    if (f & ((1u << AF_VANGOGH) | (1u << AF_MENDOCINO))) hi = 30000;
    else if (fam == AF_STRIXHALO) hi = 140000;
    else if (f & ((1u << AF_DRAGON) | (1u << AF_FIRE))) hi = 180000;

    static const struct { int c, s; int32_t def; } lim[] = {
        { C_TDP, S_STAPM_LIMIT, 15000 }, { C_BOOST, S_FAST_LIMIT, 25000 },
        { C_SLOW, S_SLOW_LIMIT, 20000 }, { C_APUSLOW, S_APU_SLOW_LIMIT, 20000 },
    };
    for (int i = 0; i < PH_ARRAY(lim); i++) {
        ph_ctl *c = &ctls[lim[i].c];
        int32_t d = lim[i].def;
        if (limit_init(lim[i].s, j, &v) == 0) { d = v; if (v > hi) hi = (v + 999) / 1000 * 1000; }
        else if (!c->sub) c->sub = sub_kept;
        c->min = lo;
        c->max = hi;
        c->def = PH_CLAMP((d + 500) / 1000 * 1000, lo, hi);
        if (!i) { ctls[C_DCMAX].min = lo; ctls[C_DCMAX].max = ctls[C_DCMAX].def = hi; }
        /* without a reading: half the range, about where each family is rated */
        c->ask = orig[lim[i].s] >= 0 ? ph_ask_above(d, 0) : hi / 2;
        if (!smu_has(lim[i].s)) hide(lim[i].c);
    }
    if (limit_init(S_TCTL_TEMP, j, &v) == 0) ctls[C_TCTL].ask = ctls[C_TCTL].def = PH_CLAMP(v, ctls[C_TCTL].min, ctls[C_TCTL].max);
    if (!smu_has(S_STAPM_LIMIT)) hide(C_DCMAX);
    if (!smu_has(S_STAPM_LIMIT) || !smu_has(S_FAST_LIMIT)) hide(C_PLUS);
    if (!smu_has(S_TCTL_TEMP)) hide(C_TCTL);
    if (!smu_has(S_STAPM_TIME)) hide(C_STAPMT);
    if (!smu_has(S_SLOW_TIME)) hide(C_SLOWT);
    if (!smu_has(S_MAX_PERF) || !smu_has(S_POWER_SAVING)) hide(C_SMUMODE);
    else ctls[C_SMUMODE].def = platform_on_ac() ? 1 : 0;
    int t;
    if (!smu_pm_ok() && !e_unit) hide(C_PWR);
    if (e_unit) ctls[C_PWR].label = L"Processor power";
    if (read_temp(&t)) hide(C_TEMP);
    if (!smu_has(S_STAPM_LIMIT) && !smu_has(S_TCTL_TEMP) && !smu_pm_ok() && (ctls[C_TEMP].flags & CF_HIDDEN)) hide(C_HDR);

    gfx_hi = fam == AF_LUCIENNE ? 2000 : 1600;
    gpu_clk.max_mhz = gfx_hi;
    ctls[C_GMIN].max = ctls[C_GMAX].max = ctls[C_GMAX].def = gfx_hi;
    if (smu_has(S_MAX_GFXCLK)) ph_register_gpu_clk(&gpu_clk);
    else hide(C_GMAX);
    /* the chips that take a limit do not need the other way */
    gfix_top = smu_gfx_top();
    if (!smu_has(S_MAX_GFXCLK) && smu_has(S_GFX_CLK) && gfix_top) {
        gfix_clk.max_mhz = ctls[C_GCLK].max = ctls[C_GCLK].def = gfix_top;
        ph_register_gpu_clk(&gfix_clk);
    } else { hide(C_GFIX); hide(C_GCLK); }
    if (!smu_has(S_VRMGFX_CUR)) hide(C_GCUR);
    if (smu_has(S_MAX_FCLK)) ctls[C_FCLK].max = ctls[C_FCLK].def = fclk_top();
    else hide(C_FCLK);
    if (!smu_has(S_MIN_GFXCLK)) { hide(C_GMIN); gpu_clk.set_min = NULL; }
    tdp_clk.min_mhz = lo;
    rated = (fam == AF_VANGOGH || fam == AF_MENDOCINO) && !wcsncmp(g_plat.maker, L"Valve", 5) && orig[S_STAPM_LIMIT] <= 0 ? 15000 : 0;
    if (smu_has(S_STAPM_LIMIT)) ph_register_tdp_clk(&tdp_clk);
}

static void cpb_init(const saved *j)
{
    uint64_t v;
    if (drv_rdmsr_cpu(MSR_HWCR, 0, &v) || drv_wrmsr_cpu(MSR_HWCR, 0, v)) {
        hide(C_CPB);
        return;
    }
    cpb_orig = j->cpb >= 0 ? j->cpb : !(v & HWCR_CPBDIS);
    cpb_wrote = j->cpb >= 0;
    cpb_restore();
    ctls[C_CPB].def = cpb_orig;
}

static void cc6_init(const saved *j)
{
    uint64_t v;
    if (drv_rdmsr_cpu(MSR_CSTATE, 0, &v) || drv_wrmsr_cpu(MSR_CSTATE, 0, v)) {
        hide(C_CC6);
        return;
    }
    cc6_wrote = j->cc6 != ~0ull;
    cc6_orig = (cc6_wrote ? j->cc6 : v) & CC6_BITS;
    cc6_restore();
    ctls[C_CC6].def = cc6_orig == CC6_BITS;
}

/* Every SMU setting whose original is known; the others stay noted in the journal. A fixed iGPU clock has
   none: a start goes on with it, and at the exit it is the highest, since nobody raises it on the charger then. */
static void put_back(int start)
{
    for (int s = 0; s < S_COUNT; s++) {
        int co = s == S_CO_ALL || s == S_CO_GFX;
        int32_t v = s == S_MAX_GFXCLK ? gfx_hi : s == S_MIN_GFXCLK ? GFX_LO : s == S_GFX_CLK ? start ? gfix_rest() : smu_gfx_top() :
                    s == S_MAX_FCLK ? ctls[C_FCLK].max : co ? 0 : orig[s];
        if (!(wrote & (1u << s)) || (v <= 0 && !co) || smu_set(s, (uint32_t)v)) continue;
        if (now[s]) now[s] = v;
        if (s == S_GFX_CLK && start) { gfix_at = v; gfix_rests = 1; continue; }
        smu_done(s);
    }
    smumode_restore();
}

static int amd_probe(void) { return g_plat.vendor == VENDOR_AMD; }

static int amd_init(void)
{
    if (!wcs_ready) { InitializeCriticalSection(&wcs); wcs_ready = 1; }
    for (int i = 0; i < S_COUNT; i++) { orig[i] = -1; now[i] = other[i] = was[i] = 0; }
    again(0);
    again(1);
    fight[0].told = fight[1].told = 0;
    held_mw = owed = miss = 0;
    saved j;
    if (!left_read(&j)) j = (saved){ .cc6 = ~0ull, .cpb = -1 };
    wrote = 0;
    cpb_wrote = 0;
    cc6_wrote = 0;
    fam = smu_detect();
    if (!drv_ok()) return 0;
    if (fam != AF_UNKNOWN) smu_init();
    energy_init();
    limits_init(&j);
    cpb_init(&j);
    cc6_init(&j);
    cppc_init();
    /* what an ended run wrote that cannot be read */
    static const uint8_t blind[] = { S_STAPM_TIME, S_SLOW_TIME, S_MAX_GFXCLK, S_MIN_GFXCLK, S_POWER_SAVING, S_MAX_PERF,
                                     S_GFX_CLK, S_CO_ALL, S_CO_GFX, S_VRMGFX_CUR, S_MAX_FCLK };
    for (int i = 0; i < PH_ARRAY(blind); i++) wrote |= j.wrote & (1u << blind[i]);
    put_back(1);
    for (int i = 0; i < C_N; i++)
        if (ctls[i].release == release_smu && (wrote & (1u << ctls[i].arg))) ctls[i].flags |= CF_KEPT;
    journal();
    if ((ctls[C_CPB].flags & CF_HIDDEN) && (ctls[C_CC6].flags & CF_HIDDEN) && (ctls[C_FCLK].flags & CF_HIDDEN)) hide(C_CLKHDR);
    sample();
    int t;
    if (read_temp(&t) == 0) ph_set_cpu_temp_reader(read_temp);
    if (smu_pm_ok() || e_unit) ph_set_power_reader(PWR_PKG, read_power);
    limits_changed();
    pm_cores = 0;
    ph_set_core_reader(core_read);
    ph_register_ctls(ctls, C_N);
    if (!(ctls[C_TDP].flags & CF_HIDDEN)) ph_watch_row();
    for (int i = 0; i < PH_ARRAY(uvs); i++) if (smu_has(uvs[i].arg)) uv_register(&uvs[i]);
    co_cores_init();
    if (smu_has(S_CO_ALL)) ph_register_ctl(&uv_hdr);
    return 0;
}

static void amd_shutdown(void)
{
    ph_watch(look, 0);
    free_ms = 0;
    cap_perf = -1;
    held_mw = owed = 0;
    learn();
    for (int i = 0; i < NCO; i++) if (co_core[i].now) uv_put(&co_core[i], 0);
    for (int i = 0; i < PH_ARRAY(uvs); i++) if (uvs[i].now) uv_put(&uvs[i], 0);
    put_back(0);
    if (cores) cppc_apply(-1);
    cpb_restore();
    cc6_restore();
}

static void amd_resume(void)
{
    pwr_mw = temp_c = -1;
    again(0);
    again(1);
    fight[0].told = fight[1].told = 0;
    miss = 0;
    free_ms = 0;
    smu_done(S_GFX_CLK);        /* sleep has ended the fixed clock; what still asks for one sets it again */
}

static void amd_tick(void)
{
    sample();
    look();
    restart_row();
}

ph_backend bk_amd = {
    "amd",
    L"AMD CPU",
    BK_CPU,
    amd_probe,
    amd_init,
    amd_shutdown,
    amd_resume,
    amd_tick,
    0
};
