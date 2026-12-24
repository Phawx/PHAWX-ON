#include "phawx.h"
#include <powrprof.h>
#include <string.h>

/* AutoTDP ("Phawx ON"): hold the frame rate PresentMon reports at the target with
   as little power as the machine will do it on.

   What it moves:
   - the CPU and GPU clock caps, straight to what a frame needs (steer): the time that the
     CPU and the GPU worked on it says how much slower each could be. The GPU makes the frame
     rate, as long as it has clock to give; the CPU stays a little ahead of it, below the
     clocks where its voltage climbs, and goes there only when it is the limit. Where there is
     no GPU clock to move, the TDP takes its place (ph_tdp_clk);
   - how many cores Windows may keep unparked, per core type (CPMAXCORES), P-cores first;
   - EPP, how eagerly the CPU clocks up inside the cap;
   - the uncore clock (Intel), which costs power that few games need.
   The last three are tried once the clocks have come to rest, and judged by what the machine
   then draws: the battery's discharge rate (the whole machine) while it runs on battery, the
   CPU package or APU and a discrete GPU otherwise. A trial is kept only if that is clearly
   less at the same frame rate, which the clocks go on holding meanwhile.

   A target out of reach is replaced by what the machine does reach (cap_target). The
   part that limits it stays at full speed then and only the other one is slowed: under
   a package power limit that leaves it more power, and the level follows the frame
   rate up. A game that limits itself is simply held where it is.

   Where the search stands (struct mark) is kept over a stutter, a check at full speed
   and a minute in another program, to go straight back to it. Where a game settled is also
   kept in the settings file (struct memo), so that its next launch does not start from the top.

   Without a game the caps come off and core parking and a tuned EPP go back to the
   user's or Windows' own settings; everything does when AutoTDP stops, and after a
   crash. */

ph_auto_cfg g_auto = {
    .tolerance_pct = 3, .raise_aggr = 3, .lower_aggr = 2, .settle_ms = 2000, .manage_cores = 1, .epp_mode = EPP_TUNE,
    .manage_unc = 1
};

static const GUID G_EPP0 = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63 } };
static const GUID G_EPP1 = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x64 } };
static const GUID G_CPMIN0 = { 0x0cc5b647, 0xc1df, 0x4637, { 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83 } };
static const GUID G_CPMIN1 = { 0x0cc5b647, 0xc1df, 0x4637, { 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x84 } };
static const GUID G_CPMAX0 = { 0xea062031, 0x0e34, 0x4ff1, { 0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x28 } };
static const GUID G_CPMAX1 = { 0xea062031, 0x0e34, 0x4ff1, { 0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x29 } };

typedef struct { const GUID *g; DWORD ac, dc; int ok; } saved_pw;

static saved_pw sv_epp[2] = { { &G_EPP0 }, { &G_EPP1 } };
static saved_pw sv_park[4] = { { &G_CPMIN0 }, { &G_CPMAX0 }, { &G_CPMIN1 }, { &G_CPMAX1 } };

/* the plan the saved values belong to; the user or a vendor tool may switch it */
static GUID sv_plan;

static int plan_now(GUID *g)
{
    GUID *p = NULL;
    if (PowerGetActiveScheme(NULL, &p) != ERROR_SUCCESS || !p) return -1;
    *g = *p;
    LocalFree(p);
    return 0;
}

static void pw_save(saved_pw *s)
{
    s->ok = wp_read(&GUID_SUB_PROCESSOR_, s->g, 0, &s->ac) == 0 &&
            wp_read(&GUID_SUB_PROCESSOR_, s->g, 1, &s->dc) == 0;
}

/* back, and the row's again: winpower puts Windows' own value back when that is at Default */
static void pw_restore(saved_pw *s, ph_ctl *row)
{
    if (s->ok) wp_write_owned(&GUID_SUB_PROCESSOR_, s->g, s->ac, s->dc, row);
    s->ok = 0;
}

#define IMIN(a, b) ((a) < (b) ? (a) : (b))
#define IMAX(a, b) ((a) > (b) ? (a) : (b))

/* ---------- controller state ---------- */

/* where something stands and what is known about it: a clock domain and a Windows
   setting both begin with this, so that a mark can keep it */
#define POS struct { \
    int      cur;                       /* what it is to be */ \
    int      bad;                       /* a value that cost frames */ \
    int      won;                       /* 1 + a value that was proven to save power in this game, 0 = none */ \
    int      miss, fails;               /* trials in a row that saved nothing; that failed for any reason */ \
    uint64_t bad_t, next_t;             /* no trial before next_t */ \
}
typedef POS pos;

typedef struct {
    POS;
    ph_clk  *d;
    int      floor, ceil, step, fine;
    int      soft;                      /* above it the voltage climbs steeply: only for a part that is the limit there */
    int      base, low;                 /* the floor as set, and the lowest the hardware takes */
    int      under;                     /* below the floor, as frames nobody asked for were left even there */
    int      by_top;                    /* the ceiling is the user's max clock: 1 = on the Quick page, 2 = on the part's own */
    int      mw;                        /* it is the TDP, in mW */
    int      applied;                   /* -1 = not known, or it could not be set */
    int      failed;                    /* calls in a row that the driver refused */
    uint64_t fail_t;
    int      touched;                   /* there may be a cap on it */
    uint64_t moved;                     /* the search last moved it */
} dom;

static HANDLE thr, stop_ev;
static volatile LONG running, poke;
static CRITICAL_SECTION cs, op;
static INIT_ONCE cs_once = INIT_ONCE_STATIC_INIT;
static ph_auto_state st;
static dom dc, dg;
static uint64_t roam_t;             /* the clocks last went far: on their way to where another scene needs them */
static uint64_t last_change;        /* when AutoTDP last changed a cap or a setting */

#define BAD_HOLD_MS   600000        /* a value that cost frames is not tried again for this long */
#define FAIL_HOLD_MS  30000         /* after a trial that failed (doubling) */
#define CAP_PROBE_MS  30000         /* out of reach, and it cannot be told why: more clock again for PROBE_MS, to see */
#define CAP_PROBE_MAX 300000
#define PROBE_MS      2000
#define AWAY_MS       60000         /* a game back this soon goes on where its search was */
#define RETRY_MS      1000          /* a clock that could not be set, or not be freed */
#define COMMIT_MS     400           /* winpower has made a new power setting active by then */
#define LOAD_MS       30000         /* a loading screen that draws slowly may last this long */
#define LONE_MS       10000         /* a stutter this long after the last one is taken for one */
#define LOOK_MS       650           /* the frames of the last half second are all from the new clock */
#define UP_MS         450           /* what more clock did is seen by then */
#define TDP_UP_MS     700           /* the chip's firmware works with averages */
#define TDP_DOWN_MS   1500
#define CHECK_MS      1000          /* for Windows to park cores after a new limit */
#define LATE_MIN      7             /* late frames a minute that V-Sync may have in a steady scene: fewer cost a good deal more power */
#define CHAIN_MS      180000
#define LIGHT_FROM    1.25f         /* a light game: so many times the target's frames with the GPU at its lowest clock */
#define LIGHT_ROOM    1.15f         /* found in simulations: with less, it falls short more often */
#define TM_CAPS       15            /* the main window's timers: for caps_timer */
#define TM_FOLLOW     19            /* and for follow_timer */
#define EPP_HOME      50            /* 0 is "as fast as it can" on every chip; the clock limit says how fast it need be */
#define EPP_STEP      15
#define EPP_MAX       80

static BOOL CALLBACK cs_init(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&cs);
    InitializeCriticalSection(&op);
    return TRUE;
}

static void LK(void) { InitOnceExecuteOnce(&cs_once, cs_init, NULL, NULL); EnterCriticalSection(&cs); }
static void UL(void) { LeaveCriticalSection(&cs); }

/* ---------- controls ---------- */

enum {
    K_ON, K_TARGET, K_FPS, K_STATUS, K_HINT, K_EASIER, K_POWER, K_NOGPU, K_NOGPU2, K_KEEP, K_CPUMAX, K_GPUMAX, K_GPUDOM,
    K_WASCPU, K_WASGPU, K_HDR, K_TOL, K_RAISE, K_LOWER, K_SETTLE, K_CPUFLOOR, K_CPUCEIL, K_GPUFLOOR, K_GPUCEIL, K_UNCFLOOR, K_UNCCEIL, K_CORES, K_EPP, K_UNC,
    K_COUNT
};

static ph_ctl ctls[K_COUNT];

#define V(k) (ctls[k].val)

/* Target: 0 to 2 are as saved by every version, the numbers came later */
enum { TG_RATE, TG_HALF, TG_CUSTOM, TG_NUM };
static const int tg_num[] = { 30, 40, 60 };

static int def_fps = 60;            /* the target of somebody who never picked one */
static int target_own(void) { return ctls[K_TARGET].active || ctls[K_TARGET].dc; }

static int target_fixed(void)       /* 0 = it comes from the refresh rate, which the user picked */
{
    int m = V(K_TARGET);
    if (!target_own()) return def_fps;
    return m == TG_CUSTOM ? V(K_FPS) : m >= TG_NUM && m < TG_NUM + PH_ARRAY(tg_num) ? tg_num[m - TG_NUM] : 0;
}

/* Until the user picks one, the target is the highest whole part of the refresh rate up to 60 FPS: each
   frame then stays as long as the others, and more of them cost watts that few games are worth. A screen
   that follows it goes to another multiple, which gives the same number again. */
static void target_def(int hz)
{
    ph_ctl *t = &ctls[K_TARGET], *f = &ctls[K_FPS];
    int n = (hz + 59) / 60;
    def_fps = PH_CLAMP(n > 0 ? hz / n : 60, f->min, f->max);
    t->def = n <= 1 ? TG_RATE : n == 2 ? TG_HALF : TG_CUSTOM;
    for (int i = 0; n > 1 && i < PH_ARRAY(tg_num); i++) if (tg_num[i] == def_fps) t->def = TG_NUM + i;
    /* the slider shows it where the list has no name for it; a number that an earlier Custom left does not count then */
    int here = !target_own() && t->def == TG_CUSTOM;
    f->def = here ? def_fps : 60;
    if (here) f->active = 0;
    if (!f->active && !f->dc) f->val = f->def;
    if (!target_own()) t->val = t->def;
}

static int less(int a, int b) { return a > 0 && (b <= 0 || a < b) ? a : b; }    /* 0 = none */

static int hz_now = 60;             /* the refresh rate */

static void sync_cfg(void)
{
    int mode = V(K_TARGET);
    g_auto.target_fps = target_fixed();
    g_auto.half_refresh = mode == TG_HALF;
    g_auto.tolerance_pct = V(K_TOL);
    g_auto.raise_aggr = PH_CLAMP(V(K_RAISE), 1, 5);
    g_auto.lower_aggr = PH_CLAMP(V(K_LOWER), 1, 5);
    g_auto.settle_ms = V(K_SETTLE);
    g_auto.cpu_floor_mhz = V(K_CPUFLOOR);
    g_auto.cpu_ceil_mhz = V(K_CPUCEIL);
    g_auto.gpu_floor_mhz = V(K_GPUFLOOR);
    g_auto.gpu_ceil_mhz = V(K_GPUCEIL);
    g_auto.manage_cores = V(K_CORES);
    g_auto.manage_unc = V(K_UNC);
    g_auto.epp_mode = PH_CLAMP(V(K_EPP), EPP_LEAVE, EPP_TUNE);
    uint16_t f = ctls[K_FPS].flags;
    uint16_t nf = mode == TG_CUSTOM ? (uint16_t)(f & ~CF_HIDDEN) : (uint16_t)(f | CF_HIDDEN);
    if (nf != f) ctls[K_FPS].flags = nf;
}

/* ---------- clock domains ---------- */

static int dom_usable(ph_clk *d)
{
    return d && d->set_max && d->max_mhz > d->min_mhz && d->max_mhz > 0;
}

static ph_clk *deaf;                /* a GPU clock whose driver takes the limit, while the GPU goes on as before */
static ph_clk *heard;               /* one that was seen to follow its limit */

/* what slows the GPU: its clock, or without one the power limit */
static ph_clk *gpu_side(void)
{
    ph_clk *g = ph_gpu_clk();
    if (dom_usable(g) && g != deaf) return g;
    g = ph_tdp_clk();
    return dom_usable(g) ? g : NULL;
}

static float cap_target;            /* what is held while the target is out of reach, 0 = the target */
static int turbo_top;                /* the user's own turbo limit in MHz, 0 = none */

static int kept(int i);
static int row_on(const ph_ctl *c) { return c && c->active && !(c->flags & CF_HIDDEN); }

/* The lowest of the user's own max clocks for a part, 0 = none: the one on the Quick page, and the one of
   the driver or of Windows, which the hardware goes by just the same. *quick: it is the first. */
static int user_top(const dom *x, int *quick)
{
    static const struct { uint16_t vendor; uint8_t igpu; const char *key; } gpu[] = {
        { 0x10DE, 0, "nvidia.maxclk" }, { 0x1002, 0, "amdgpu.maxclk" }, { 0x1002, 1, "gpu.igpumax" }, { 0x8086, 0, "arc.maxclk" }, { 0x8086, 1, "intelgpu.maxclk" }
    };
    static struct { const ph_clk *d; const ph_ctl *c; } own[2];
    int g = x == &dg, a = ctls[g ? K_GPUMAX : K_CPUMAX].active ? V(g ? K_GPUMAX : K_CPUMAX) : 0;
    if (g && testclk_sweet(a) && !kept(1)) a = 0;   /* the sweet spot is for play without AutoTDP */
    if (own[g].d != x->d) {
        const char *key = g ? NULL : g_plat.hybrid ? "cpu.freqcap_p" : "cpu.freqcap";
        for (int i = 0; g && i < PH_ARRAY(gpu); i++) if (x->d->vendor == gpu[i].vendor && x->d->igpu == gpu[i].igpu) key = gpu[i].key;
        own[g].d = x->d;
        own[g].c = key ? ph_ctl_find(key) : NULL;
    }
    int b = less(a, row_on(own[g].c) ? own[g].c->val : 0);
    *quick = b == a;
    return b;
}

static void dom_limits(dom *x, int floor_cfg, int ceil_cfg)
{
    if (ceil_cfg > 0 && !testclk_ceil_ok(x == &dg, ceil_cfg)) ceil_cfg = 0;
    if (x == &dc) ceil_cfg = less(turbo_top, ceil_cfg);
    int quick, top = less(user_top(x, &quick), ceil_cfg);
    x->by_top = top == ceil_cfg ? 0 : quick ? 1 : 2;
    ceil_cfg = top;
    ph_clk *d = x->d;
    int lo = d->min_mhz > 0 ? d->min_mhz : 100, hi = d->max_mhz, was = x->ceil;
    x->step = d->step_mhz > 0 ? d->step_mhz : 50;
    x->fine = d->fine_mhz > 0 && d->fine_mhz < x->step ? d->fine_mhz : x->step;
    x->mw = d == ph_tdp_clk();
    if (x->mw) floor_cfg = ceil_cfg = 0;        /* those are for a clock */
    x->ceil = ceil_cfg > 0 ? PH_CLAMP(ceil_cfg, lo, hi) : hi;
    int af = x->mw ? lo : lo + (hi - lo) / 4;
    x->low = lo;
    x->soft = PH_CLAMP(x == &dc ? hi * 13 / 20 : x->mw ? hi : hi * 7 / 10, lo, x->ceil);
    x->base = PH_CLAMP(floor_cfg > 0 ? floor_cfg : af, lo, x->ceil);
    /* more is allowed than before, as on the charger: that may be why it was short */
    if (x->cur <= 0 || (was && x->ceil > was && x->cur >= was)) x->cur = x->ceil;
    if (was && x->ceil > was) cap_target = 0.0f;
    if (x->cur >= x->base) x->under = 0;
    x->floor = x->under ? lo : x->base;
    x->cur = PH_CLAMP(x->cur, x->floor, x->ceil);
}

static int dom_q(dom *x, int v)
{
    int s = x->fine > 0 ? x->fine : 50;
    v = (v + s / 2) / s * s;
    return PH_CLAMP(v, x->floor, x->ceil);
}

static void dom_failed(dom *x)
{
    x->applied = -1;
    x->failed++;
    x->fail_t = ph_ms();
}

static void dom_apply(dom *x, int force)
{
    if (!x->d) return;
    if (!force && x->cur == x->applied) return;
    int moved = x->cur != x->applied;
    if (x->failed && ph_ms() - x->fail_t < RETRY_MS) return;
    if (x->d->set_max(x->d, x->cur) == 0) {
        x->applied = x->cur;
        x->touched = 1;
        x->failed = 0;
        if (moved) last_change = ph_ms();
    } else {
        if (!x->failed) ph_log("autotdp: cannot set %ls to %d %s", x->d->name ? x->d->name : L"the clock", x->cur, x->mw ? "mW" : "MHz");
        dom_failed(x);
    }
}

/* the cap off; -1 = the driver refused, and the next call tries again */
static int dom_release(dom *x)
{
    if (x->d && x->touched) {
        if (x->failed && ph_ms() - x->fail_t < RETRY_MS) return -1;
        if ((!x->d->reset || x->d->reset(x->d)) && (x->mw || x->d->set_max(x->d, x->d->max_mhz))) {
            dom_failed(x);
            return -1;
        }
        x->failed = 0;
    }
    x->touched = 0;
    x->applied = -1;
    return 0;
}

/* While AutoTDP holds a game, the firmware's bursts above the user's TDP do not count, also where a
   clock slows the GPU: they cost the most for a frame that need not come sooner. */
static void tdp_hold(int game)
{
    static int held;
    static uint64_t fail_t;
    ph_clk *d = ph_tdp_clk();
    if (!d || dg.mw) { held = 0; return; }              /* the TDP is what AutoTDP moves, or nothing does */
    int want = game && !d->rated ? d->max_mhz : 0;      /* a guess is not written, but what was held before it goes */
    if (want == held || ph_ms() - fail_t < RETRY_MS) return;
    if (want ? d->set_max(d, want) : d->reset ? d->reset(d) : 0) fail_t = ph_ms();
    else held = want;
}

/* A clock limit that the chip ignores: nothing AutoTDP does with it would mean anything. Only a busy GPU
   above what was set counts; below it the power limit may be why. */
static void follow_check(uint64_t now, int busy)
{
    static uint64_t t;
    static int bad;
    ph_clk *d = dg.d;
    int mhz;
    if (!d || dg.mw || !d->cur || dg.applied <= 0 || now - last_change < 1500 || now - t < 250) return;
    t = now;
    if (dg.applied > d->max_mhz * 8 / 10 || busy < 80 || d->cur(d, &mhz)) return;
    if (mhz * 100 <= dg.applied * 115) { bad = 0; heard = d; return; }
    heard = NULL;
    if (++bad < 12) return;
    bad = 0;
    if (d->refused) { d->refused(d); return; }
    ph_log("autotdp: %ls runs at %d MHz with a limit of %d, not used", d->name ? d->name : L"the GPU", mhz, dg.applied);
    deaf = d;
}

/* Outside a game: only a maximum the user set stays. A clock that is fixed and not capped goes back to the
   one between games (cpu/amd.c): the ceiling that Test clocks found would be more than that, or the first one.
   It runs at a maximum of the user's all the time then, so that one counts only where it is the lower one. */
static void dom_idle(dom *x, int force)
{
    int cap = x->d && x->ceil < x->d->max_mhz;
    if (x->d && x->d->fixed) {
        int q, top = user_top(x, &q);
        cap = top > 0 && top < x->d->max_mhz;
        if (cap) x->cur = IMAX(x->d->rest ? IMIN(top, x->d->rest(x->d)) : top, x->low);
    }
    if (cap) dom_apply(x, force);
    else dom_release(x);
}

/* To v, unless that is so little that it is only the scene's own ups and downs. `under`: also below
   the floor. A floor is where less clock no longer saves energy for the same work, but frames that
   nobody asked for are work that need not be done. */
static int move(dom *x, int v, float least, int under)
{
    if (!x->d || x->failed) return 0;
    if (under && v < x->floor) { x->under = 1; x->floor = x->low; }
    int n = dom_q(x, v), d = n > x->cur ? n - x->cur : x->cur - n;
    if (!d || ((float)d < least * (float)x->cur && n != x->ceil && n != x->floor)) return 0;
    if (d * 100 > x->cur * 8 || (x->mw && d > 1000)) roam_t = ph_ms();
    x->cur = n;
    x->moved = ph_ms();
    return 1;
}

/* ---------- CPU utilisation (max per logical CPU) ---------- */

typedef LONG (NTAPI *pfn_nqsi)(ULONG, PVOID, ULONG, PULONG);
typedef struct { LARGE_INTEGER idle, kernel, user, dpc, intr; ULONG cnt; } sppi;

#define MAXLP 64
static pfn_nqsi nqsi;
static sppi cpu_buf[MAXLP];
static uint64_t prev_busy[MAXLP], prev_tot[MAXLP];
static int cpu_primed;

static int cpu_util(int *maxp, int *avgp)
{
    if (!nqsi) {
        HMODULE m = GetModuleHandleW(L"ntdll.dll");
        if (m) nqsi = (pfn_nqsi)(void *)GetProcAddress(m, "NtQuerySystemInformation");
        if (!nqsi) return -1;
    }
    ULONG len = 0;
    if (nqsi(8, cpu_buf, sizeof cpu_buf, &len) < 0) return -1;
    int n = (int)(len / sizeof(sppi)), mx = 0, sum = 0, cnt = 0;
    if (n > MAXLP) n = MAXLP;
    for (int i = 0; i < n; i++) {
        uint64_t tot = (uint64_t)cpu_buf[i].kernel.QuadPart + (uint64_t)cpu_buf[i].user.QuadPart;
        uint64_t busy = tot - (uint64_t)cpu_buf[i].idle.QuadPart;
        uint64_t dt = tot - prev_tot[i], db = busy - prev_busy[i];
        prev_tot[i] = tot;
        prev_busy[i] = busy;
        if (!cpu_primed || !dt || tot < busy) continue;
        int p = db >= dt ? 100 : (int)(db * 100 / dt);
        if (p > mx) mx = p;
        sum += p;
        cnt++;
    }
    int ok = cpu_primed && cnt;
    cpu_primed = 1;
    if (!ok) return -1;
    *maxp = mx;
    *avgp = sum / cnt;
    return 0;
}

/* ---------- unparked cores, as Windows reports them ---------- */

typedef BOOL (WINAPI *pfn_cpusets)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
static pfn_cpusets cpusets;
static int cpusets_tried;
static SYSTEM_CPU_SET_INFORMATION cs_buf[256];
static int act[2] = { -1, -1 };     /* unparked cores per class, latest */
static int8_t act_ring[8][2];       /* the last two seconds */
static int act_n, act_i;
static uint64_t act_t;              /* when act was read */
static int park_up;                 /* Windows rounds CPMAXCORES up to whole cores */

/* physical cores with a logical CPU that is not parked, per class (1 = P on hybrid) */
static int unparked(int out[2])
{
    if (!cpusets && !cpusets_tried) {
        cpusets_tried = 1;
        HMODULE m = GetModuleHandleW(L"kernel32.dll");
        if (m) cpusets = (pfn_cpusets)(void *)GetProcAddress(m, "GetSystemCpuSetInformation");
    }
    ULONG len = 0;
    if (!cpusets || !cpusets(cs_buf, sizeof cs_buf, &len, NULL, 0) || len > sizeof cs_buf) return -1;
    uint8_t seen[4][256];
    memset(seen, 0, sizeof seen);
    int any = 0;
    out[0] = out[1] = 0;
    for (ULONG off = 0; off + 8 <= len;) {
        const SYSTEM_CPU_SET_INFORMATION *e = (const SYSTEM_CPU_SET_INFORMATION *)(const void *)((const BYTE *)cs_buf + off);
        if (e->Size < 24 || off + e->Size > len) break;
        if (e->Type == CpuSetInformation) {
            uint8_t *s = &seen[e->CpuSet.Group & 3][e->CpuSet.CoreIndex];
            any = 1;
            if (!(e->CpuSet.AllFlags & SYSTEM_CPU_SET_INFORMATION_PARKED) && !*s) {
                *s = 1;
                out[g_plat.hybrid && e->CpuSet.EfficiencyClass == g_plat.max_class]++;
            }
        }
        off += e->Size;
    }
    return any ? 0 : -1;
}

static void act_sample(void)
{
    int u[2];
    if (unparked(u)) {
        act[0] = act[1] = -1;
        act_n = 0;
        return;
    }
    act[0] = u[0];
    act[1] = u[1];
    act_t = ph_ms();
    act_ring[act_i][0] = (int8_t)IMIN(u[0], 127);
    act_ring[act_i][1] = (int8_t)IMIN(u[1], 127);
    act_i = (act_i + 1) % 8;
    if (act_n < 8) act_n++;
}

static int act_max(int c)
{
    if (act_n < 4) return -1;
    int m = 0;
    for (int i = 0; i < act_n; i++) m = IMAX(m, act_ring[i][c]);
    return m;
}

/* ---------- power ---------- */

#define PW_N 192                    /* 250 ms apart: 48 s */

typedef struct { uint64_t t; int sys, parts; float work; } pw_s;
typedef struct { int mean, sd, n; } pstat;

static int look_ms = 250;           /* between two readings of power, clocks and CPU time: each one wakes something */
static pw_s pw[PW_N];
static int pw_i, pw_n, sys_prev = -1, sys_upd;
static uint64_t pw_t, sys_t;
static float pw_ref;                /* the scene that powers are compared for: the GPU's work in a frame, 0 = as it was */

static void pw_sample(uint64_t now, float work)
{
    if (pw_t && now - pw_t < (unsigned)look_ms) return;
    pw_t = now;
    ph_power p;
    int sys = -1, parts = -1;
    if (ph_power_read(&p) == 0) {
        sys = p.sys_mw;
        parts = p.parts_mw;
    }
    /* how often the battery's reading changes sets how long a trial waits for it */
    if (sys < 0) sys_t = 0;
    else if (sys != sys_prev) {
        if (sys_t && sys_prev >= 0 && now - sys_t < 60000) {
            int dt = (int)(now - sys_t);
            sys_upd = sys_upd ? (sys_upd * 3 + dt) / 4 : dt;
        }
        sys_t = now;
    }
    sys_prev = sys;
    pw[pw_i] = (pw_s){ now, sys, parts, work };
    pw_i = (pw_i + 1) % PW_N;
    if (pw_n < PW_N) pw_n++;
}

static int isqrt64(int64_t v)
{
    if (v <= 0) return 0;
    uint64_t x = (uint64_t)v, r = 0, b = (uint64_t)1 << 62;
    while (b > x) b >>= 2;
    while (b) {
        if (x >= r + b) { x -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return (int)r;
}

/* mean and spread of the battery's reading (sys) or of the parts over [a, b] */
static int pw_stat(int sys, uint64_t a, uint64_t b, pstat *o)
{
    int64_t sum = 0, sq = 0;
    int n = 0, all = 0, chg = 0, prev = -1;
    for (int j = 0; j < pw_n; j++) {
        const pw_s *s = &pw[(pw_i - pw_n + j + PW_N) % PW_N];
        if (s->t < a || s->t > b) continue;
        all++;
        int v = sys ? s->sys : s->parts;
        if (v < 0) continue;
        if (v != prev) chg++;
        prev = v;
        if (pw_ref > 0.0f && s->work > 0.0f) v = (int)((float)v * PH_CLAMP(1.0f + 1.2f * (pw_ref / s->work - 1.0f), 0.7f, 1.4f));
        sum += v;
        sq += (int64_t)v * v;
        n++;
    }
    if (n < 4 || n * 4 < all * 3) return -1;
    /* the battery's own updates count, not the samples; samples 250 ms apart
       are not independent either */
    o->n = sys ? chg : (n + 1) / 2;
    o->mean = (int)(sum / n);
    o->sd = isqrt64(sq / n - (int64_t)o->mean * o->mean);
    return 0;
}

/* -1 clearly less, 1 clearly more, 0 within the noise */
static int pw_cmp(const pstat *b, const pstat *t)
{
    int thr = IMAX(150, b->mean * 15 / 1000);
    int se = isqrt64((int64_t)b->sd * b->sd / b->n + (int64_t)t->sd * t->sd / t->n);
    thr = IMAX(thr, 2 * se);
    int d = t->mean - b->mean;
    return d < -thr ? -1 : d > thr ? 1 : 0;
}

/* which readings came in over the last two seconds */
static void pw_avail(uint64_t now, int *sys, int *parts)
{
    *sys = *parts = 0;
    for (int j = 0; j < pw_n && j < 8; j++) {
        const pw_s *s = &pw[(pw_i - 1 - j + PW_N) % PW_N];
        if (now - s->t > 2000) break;
        if (s->sys >= 0) *sys = 1;
        if (s->parts >= 0) *parts = 1;
    }
}

static int pw_now(uint64_t now, int *src)
{
    pstat s;
    uint64_t a = now - IMIN(now, (uint64_t)IMAX(2000, 5 * look_ms));
    if (pw_stat(1, a, now, &s) == 0) { *src = PSRC_SYSTEM; return s.mean; }
    if (pw_stat(0, a, now, &s) == 0) { *src = PSRC_PARTS; return s.mean; }
    *src = PSRC_NONE;
    return -1;
}

/* What the GPU side really runs at, the most in the last second and since its limit was moved, in its
   own unit: 0 = not known. A card held back by its power, or a game that limits itself, stays far
   below a high limit, and steps up there change nothing. */
#define USED_N 4
static int used_v[USED_N], used_n;

static void used_sample(uint64_t now)
{
    int v = 0;
    if (!dg.d || dg.d->fixed || now - dg.moved < 500) { used_n = 0; return; }
    if (dg.mw) v = pw_n ? pw[(pw_i - 1 + PW_N) % PW_N].parts : 0;
    else if (!dg.d->cur || dg.d->cur(dg.d, &v)) v = 0;
    if (v <= 0) { used_n = 0; return; }
    used_v[used_n++ % USED_N] = v;
}

static int used_max(void)
{
    int m = 0;
    for (int i = 0; i < USED_N && used_n >= USED_N; i++) m = IMAX(m, used_v[i]);
    return m;
}

/* The chip draws all that its TDP allows: that is what slows both parts, whichever has the longer frames.
   -1 = it does not tell what it draws. */
static int at_tdp(void)
{
    int w = pw_n ? pw[(pw_i - 1 + PW_N) % PW_N].parts : -1;
    return !dg.mw ? 0 : w < 0 ? -1 : (float)w > (float)dg.applied * 0.95f;
}

/* how long a trial lets things settle, then measures. The parts read fast; the
   battery's rate is often an average the firmware updates every few seconds. */
static void trial_times(int sys, int parts, int structural, int *settle, int *meas)
{
    int s = 2000, m = structural ? 3000 : 2500;
    if (sys) {
        int u = PH_CLAMP(sys_upd > 0 ? sys_upd : 2000, 1000, 10000);
        int ss = PH_CLAMP(u * 3 / 2 + 500, 1500, 10000), sm = PH_CLAMP(u * 3, 3000, 15000);
        if (!parts) { s = ss; m = sm; }
        else if (structural) { s = IMAX(s, IMIN(ss, 4000)); m = IMAX(m, IMIN(sm, 8000)); }
    }
    *settle = s;
    *meas = m;
}

/* ---------- Windows settings the search moves ---------- */

enum { KN_CORE0, KN_CORE1, KN_EPP, KN_UNC, KN_N };  /* unparked cores of class 0 (E, or all) and 1 (P); EPP; uncore MHz */

typedef struct {
    POS;
    int      on;                        /* the search may move it */
    int      n;                         /* cores in the class */
    int      home, limit, step;         /* it starts at home and goes back there without a game */
    int      own;                       /* home while the user's row is at Default */
    int      applied;                   /* what was written, -1 = the user's or Windows' own setting */
    int      saved, broken;
} knob;

static knob kn[KN_N];
static ph_ctl *user[KN_N][3];           /* the user's rows for the same settings */
static ph_ctl *tp_row;                  /* the turbo limit */
static uint64_t kn_t;                   /* a power setting was written */

static int kn_dir(const knob *k) { return k->limit < k->home ? -1 : 1; }

static int kn_bad(const knob *k, int v, uint64_t now)
{
    if (!k->bad_t || now - k->bad_t >= BAD_HOLD_MS) return 0;
    return kn_dir(k) < 0 ? v <= k->bad : v >= k->bad;
}

/* a trial that failed: every one costs a few frames or some power, so less and less often */
static void kn_fail(knob *k, uint64_t now)
{
    k->next_t = now + ((uint64_t)FAIL_HOLD_MS << IMIN(k->fails, 4));
    k->fails++;
}

static void kn_mark_bad(knob *k, int v, uint64_t now)
{
    k->bad = v;
    k->bad_t = now;
    k->miss = 0;
    kn_fail(k, now);
}

/* where the next trial goes: a step further, bigger after trials that saved nothing
   (a single core can be too little to measure, or round to no change), and not as
   far as a value that cost frames */
static int kn_target(const knob *k, uint64_t now)
{
    if (k == &kn[KN_EPP] && k->cur < k->home) return k->cur;       /* epp_brake has it */
    int d = kn_dir(k), v = k->cur + d * k->step * (1 << PH_CLAMP(k->miss, 0, 2));
    if (d < 0 ? v < k->limit : v > k->limit) v = k->limit;
    /* a hybrid CPU's P-cores all at once: while one of them runs, so does what they share */
    if (k == &kn[KN_CORE1] && k->cur == k->home) v = k->limit;
    while (d < 0 ? v < k->cur : v > k->cur) {
        if (!kn_bad(k, v, now)) return v;
        v -= d * k->step;
    }
    return k->cur;
}

/* nothing is held back; an EPP of 0 is not */
static int kn_home(void)
{
    for (int i = 0; i < KN_N; i++)
        if ((kn[i].cur - kn[i].home) * kn_dir(&kn[i]) > 0) return 0;
    return 1;
}

static void kn_setup(void)
{
    int n[2] = { g_plat.ncores0, g_plat.ncores1 };
    memset(kn, 0, sizeof kn);
    static const char *const keys[KN_N][3] = {
        { "cpu.cores_e", "cpu.parkmin" }, { "cpu.cores_p", "cpu.parkmin_p" }, { "power.epp", "cpu.epp_e", "cpu.epp_p" },
        { "cpu.uncmax" }
    };
    for (int i = 0; i < KN_N; i++)
        for (int j = 0; j < 3; j++) user[i][j] = ph_ctl_find(keys[i][j]);
    if (!g_plat.hybrid) user[KN_CORE0][0] = ph_ctl_find("cpu.cores");
    tp_row = ph_ctl_find("cpu.turbo_p");
    kn_t = 0;
    for (int i = KN_CORE0; i <= KN_CORE1; i++) {
        /* never more cores than the user's row allows (kn_sync), or the plan without one */
        DWORD ac, dcv;
        int home = n[i];
        const GUID *g = i ? &G_CPMAX1 : &G_CPMAX0;
        if (n[i] && !row_on(user[i][0]) && wp_read(&GUID_SUB_PROCESSOR_, g, 0, &ac) == 0 &&
            wp_read(&GUID_SUB_PROCESSOR_, g, 1, &dcv) == 0) {
            DWORD pct = ac < dcv ? ac : dcv;
            if (pct < 100) home = PH_CLAMP((int)((pct * (DWORD)n[i] + 99) / 100), 1, n[i]);
        }
        kn[i].n = n[i];
        kn[i].own = kn[i].home = kn[i].cur = home;
        kn[i].step = 1;
        kn[i].applied = -1;
    }
    /* Half of the cores, and at least two: with fewer of one kind the rest need more clock. A hybrid CPU's E-cores do the same work for less where they are fast enough:
       its P-cores may all sleep, as Intel's own firmware has it at a low TDP */
    if (g_plat.hybrid) {
        kn[KN_CORE1].limit = IMIN(n[1], n[0] >= 4 ? 0 : 1);
        kn[KN_CORE0].limit = IMIN(n[0], 1);
    } else {
        kn[KN_CORE0].limit = IMAX((n[0] + 1) / 2, IMIN(n[0], 2));
    }
    kn[KN_EPP].home = kn[KN_EPP].cur = EPP_HOME;
    kn[KN_EPP].limit = EPP_MAX;
    kn[KN_EPP].step = EPP_STEP;
    kn[KN_EPP].applied = -1;
    ph_clk *u = ph_unc_clk();
    if (dom_usable(u)) {
        kn[KN_UNC].n = 1;
        kn[KN_UNC].own = kn[KN_UNC].home = kn[KN_UNC].cur = u->max_mhz;
        kn[KN_UNC].limit = u->min_mhz;
    }
    kn[KN_UNC].applied = -1;
}

static void kn_home_to(int i, int home);

static void kn_sync(void)
{
    for (int i = KN_CORE0; i <= KN_CORE1; i++) {
        /* the user's limit as it is now: a profile or the battery's value may have changed it */
        int home = kn[i].n && row_on(user[i][0]) ? PH_CLAMP(user[i][0]->val, 1, kn[i].n) : kn[i].own;
        if (home != kn[i].home) kn_home_to(i, home);
        kn[i].on = g_auto.manage_cores && kn[i].home > kn[i].limit && !kn[i].broken;
    }
    kn[KN_EPP].on = g_auto.epp_mode == EPP_TUNE && g_plat.epp && !kn[KN_EPP].broken;
    knob *u = &kn[KN_UNC];
    if (u->n) {
        /* the floor Test clocks found, else a third of the way up from the lowest */
        ph_clk *d = ph_unc_clk();
        int lo = d ? d->min_mhz : u->own, fl = V(K_UNCFLOOR) > 0 ? V(K_UNCFLOOR) : lo + (u->own - lo) / 3;
        int home = row_on(user[KN_UNC][0]) ? PH_CLAMP(user[KN_UNC][0]->val, lo, u->own) : u->own;
        if (V(K_UNCCEIL) > 0) home = PH_CLAMP(V(K_UNCCEIL), lo, home);
        u->limit = PH_CLAMP(fl / 100 * 100, lo, home);
        u->step = IMAX(200, (home - u->limit) / 3 / 100 * 100);     /* big enough to show in the power reading */
        if (home != u->home) kn_home_to(KN_UNC, home);
        u->on = g_auto.manage_unc && u->home > u->limit && !u->broken;
    }
}

/* a new game or target: start again from all cores */
static int brake;                   /* epp_brake: 1 = is EPP 0 faster, 2 = and home slower again, 3 = is 0 still needed */
static uint64_t brake_t, brake_next;    /* since; not again before */
static int fails, holds;            /* tries for nothing in a row, and times that 0 was needed after all: each makes the next wait longer */
static int group;                   /* tried so far: 0 nothing, 1 all at once, 2 all but the P-cores */

static void kn_reset(void)
{
    group = brake = fails = holds = 0;
    for (int i = 0; i < KN_N; i++) {
        memset(&kn[i], 0, sizeof(pos));
        kn[i].cur = kn[i].home;
    }
    brake_next = 0;
}

static saved_pw *kn_saved(int i) { return i == KN_EPP ? sv_epp : &sv_park[i * 2]; }

/* whose value j of knob i is: the more special row's (its own EPP, the minimum of cores)
   where the user set that */
static ph_ctl *kn_row(int i, int j)
{
    ph_ctl *c = user[i][i == KN_EPP ? 1 + j : !j];
    return row_on(c) ? c : user[i][0];
}

static void kn_put_back(int i)
{
    if (i == KN_UNC) {
        ph_clk *u = ph_unc_clk();
        if (kn[i].saved && u && u->reset(u)) return;        /* refused: the next call tries again */
        kn[i].saved = 0;
        kn[i].applied = -1;
        return;
    }
    saved_pw *sv = kn_saved(i);
    for (int j = 0; j < 2; j++) pw_restore(&sv[j], kn_row(i, j));
    kn[i].saved = 0;
    kn[i].applied = -1;
}

/* another plan is active: the old one gets its own values back, and the new one is
   saved and written like at the start */
static void plan_check(void)
{
    GUID g;
    int any = 0;
    for (int i = 0; i < KN_UNC; i++) any |= kn[i].saved;
    if (!any || plan_now(&g) || IsEqualGUID(&g, &sv_plan)) return;
    for (int i = 0; i < KN_UNC; i++) {
        saved_pw *sv = kn_saved(i);
        for (int j = 0; j < 2; j++) {
            if (!sv[j].ok) continue;
            PowerWriteACValueIndex(NULL, &sv_plan, &GUID_SUB_PROCESSOR_, sv[j].g, sv[j].ac);
            PowerWriteDCValueIndex(NULL, &sv_plan, &GUID_SUB_PROCESSOR_, sv[j].g, sv[j].dc);
            sv[j].ok = 0;
        }
        kn[i].saved = 0;
        kn[i].applied = -1;
    }
}

/* the user's own values for what knob i holds, which may have changed meanwhile */
static void kn_user(int i)
{
    for (int j = 0; j < 3; j++) if (row_on(user[i][j])) user[i][j]->set(user[i][j], user[i][j]->val);
}

/* want: a CPMAXCORES % or an EPP; -1 = the user's or Windows' own setting back */
static void kn_write(int i, int want)
{
    knob *k = &kn[i];
    saved_pw *sv = kn_saved(i);
    if (k->broken) want = -1;
    if (want == k->applied) return;
    if (i == KN_UNC) {
        ph_clk *u = ph_unc_clk();
        if (want < 0) kn_put_back(i);
        else {
            k->saved = 1;
            if (!u || u->set_max(u, want)) {
                ph_log("autotdp: cannot change the uncore clock, leaving it alone");
                kn_put_back(i);
                k->broken = 1;
                k->on = 0;
                k->cur = k->home;
                return;
            }
            k->applied = want;
        }
        last_change = ph_ms();
        return;
    }
    plan_check();
    if (want < 0) {
        if (k->saved) kn_put_back(i);
        kn_user(i);
    } else {
        if (!k->saved) {
            if (plan_now(&sv_plan)) return;
            pw_save(&sv[0]);
            pw_save(&sv[1]);
            k->saved = 1;
        }
        int r = -1;
        if (i == KN_EPP) {
            for (int c = 0; c < 2; c++)      /* only what can be put back */
                if (sv[c].ok && wp_set_epp(c, want) == 0) r = 0;
        } else if (sv[0].ok && sv[1].ok) {
            r = wp_set_cores(i, 0, want);
        }
        if (r) {
            ph_log("autotdp: cannot change %s, leaving it to Windows", i == KN_EPP ? "EPP" : "core parking");
            kn_put_back(i);
            k->broken = 1;
            k->on = 0;
            k->cur = k->home;
            return;
        }
    }
    k->applied = want;
    last_change = kn_t = ph_ms();
}

/* the CPMAXCORES for `cur` cores. Rounded up it gives at least that many however
   Windows rounds; once Windows is seen rounding up, rounded down gives exactly that,
   except at the floor, which must hold even if that was misread. */
static int park_pct(const knob *k)
{
    return park_up && k->cur > k->limit ? k->cur * 100 / k->n : (k->cur * 100 + k->n - 1) / k->n;
}

static void kn_apply(int game, int force)
{
    wp_latency_hint(game);
    for (int i = KN_CORE0; i <= KN_CORE1; i++) {
        knob *k = &kn[i];
        if (!game || !k->on) k->cur = k->home;
        kn_write(i, k->n && k->cur < k->home ? park_pct(k) : -1);
    }
    knob *e = &kn[KN_EPP];
    if (!game || !e->on) e->cur = e->home;
    int m = g_auto.epp_mode;
    kn_write(KN_EPP, m == EPP_ZERO ? 0 : m == EPP_TUNE && game ? e->cur : -1);
    knob *u = &kn[KN_UNC];
    if (!game || !u->on) u->cur = u->home;
    if (u->n) {
        kn_write(KN_UNC, u->cur < u->own ? u->cur : -1);
        ph_clk *d = ph_unc_clk();
        if (force && u->applied > 0 && d) d->set_max(d, u->applied);    /* sleep resets it */
    }
}

static void kn_restore(void)
{
    wp_latency_hint(0);
    plan_check();
    for (int i = 0; i < KN_N; i++) kn_put_back(i);
}

/* ---------- trials ---------- */

/* a trial's kind is the setting's place in kn[] + 1; TK_ALL = several at once */
enum { TK_NONE, TK_CORE0, TK_CORE1, TK_EPP, TK_UNC, TK_ALL };
enum { TR_GAIN, TR_HOLD };      /* kept only if it saves power / without a power reading: if the frames held */
enum { PH_CHECK, PH_SETTLE, PH_MEASURE };

static struct {
    int      kind, mode, phase;
    int      from[KN_N], to[KN_N];
    uint64_t t0, t;                 /* it began; start of this phase */
    int      settle, meas;
    pstat    bs, bp;                /* before: the battery, the parts */
    int      bs_ok, bp_ok;
    float    low1, avg;             /* 1% low and frame rate before */
    int      snap_c, snap_g;        /* clocks before, back if it fails */
    int      act0;
    float    ref;                   /* pw_ref */
} tr;

static int rr;                      /* the setting to try next */
static uint64_t again_t;            /* what an earlier scene had proven was taken up again */

static const char *tr_name(int kind)
{
    static const char *const nm[] = { "", "cores", "P-cores", "EPP", "uncore clock", "all" };
    return kind == TK_CORE0 && g_plat.hybrid ? "E-cores" : nm[kind];
}

static float avg;                   /* the frame rate over about 2.5 s */
static int cap_by;                  /* what keeps it there */
enum { BY_UNKNOWN, BY_CPU, BY_GPU, BY_GAME };

static int tr_begin(int kind, int mode, const int *to, uint64_t now, float low1, int settle, int meas)
{
    uint64_t a = now > (uint64_t)meas ? now - (uint64_t)meas : 0;
    /* a slower uncore makes the same frame more work for the GPU: that is part of what it costs */
    pw_ref = tr.ref = pw_n && to[KN_UNC] == kn[KN_UNC].cur ? pw[(pw_i - 1 + PW_N) % PW_N].work : 0.0f;
    tr.bs_ok = pw_stat(1, a, now, &tr.bs) == 0;
    tr.bp_ok = pw_stat(0, a, now, &tr.bp) == 0;
    pw_ref = 0.0f;
    if (mode != TR_HOLD && !tr.bs_ok && !tr.bp_ok) return 0;
    tr.kind = kind;
    tr.mode = mode;
    for (int i = 0; i < KN_N; i++) {
        tr.from[i] = kn[i].cur;
        kn[i].cur = tr.to[i] = to[i];
    }
    tr.t0 = tr.t = now;
    tr.settle = settle;
    tr.meas = mode == TR_HOLD ? IMAX(meas, 4000) : meas;
    tr.low1 = low1;
    tr.avg = avg;
    tr.snap_c = dc.cur;
    tr.snap_g = dg.cur;
    tr.act0 = kind == TK_CORE0 || kind == TK_CORE1 ? act_max(kind - TK_CORE0) : -1;
    tr.phase = tr.act0 >= 0 ? PH_CHECK : PH_SETTLE;
    /* with the clocks as low as they were, less of anything else would cost frames until they follow */
    if (kind != TK_EPP) {
        /* an E-core does about two thirds of a P-core's work at the same clock */
        int to_e = g_plat.hybrid && !to[KN_CORE1] && tr.from[KN_CORE1];
        move(&dc, dc.cur + dc.cur * (to_e ? 40 : 15) / 100, 0.0f, 0);
        if (!dg.mw && to[KN_UNC] != tr.from[KN_UNC]) move(&dg, dg.cur + dg.cur * 6 / 100, 0.0f, 0);
    }
    return 1;
}

static int unc_gpu;                 /* the GPU's clock when the uncore's was last proven, 0 = not known */

/* why: 0 = the power, 1 = the frames */
static void tr_end(int keep, int why, uint64_t now)
{
    if (keep && tr.from[KN_UNC] != tr.to[KN_UNC]) unc_gpu = dg.d && !dg.mw ? dg.cur : 0;
    for (int i = 0; i < KN_N; i++) {
        knob *k = &kn[i];
        if (tr.from[i] == tr.to[i]) continue;
        if (keep) { k->won = k->cur + 1; k->miss = k->fails = 0; if (tr.kind != TK_ALL) k->next_t = 0; continue; }
        k->cur = tr.from[i];
        if (tr.kind == TK_ALL) continue;
        if (why) kn_mark_bad(k, tr.to[i], now);
        else { k->miss++; kn_fail(k, now); }
    }
    if (!keep) {        /* the clocks were enough before */
        if (dc.d) dc.cur = dom_q(&dc, tr.snap_c);
        if (dg.d) dg.cur = dom_q(&dg, tr.snap_g);
    }
    int i = tr.kind == TK_ALL ? 0 : tr.kind - 1;
    ph_log("autotdp: %s %d -> %d %s", tr_name(tr.kind), tr.from[i], tr.to[i], keep ? "kept" : why ? "cost frames" : "saved nothing");
    tr.kind = TK_NONE;
}

/* a new game or target, or no game: put back what is being tried */
static void tr_cancel(void)
{
    for (int i = 0; tr.kind && i < KN_N; i++) kn[i].cur = tr.from[i];
    if (brake) kn[KN_EPP].cur = kn[KN_EPP].home;
    tr.kind = brake = 0;
}

static void kn_home_to(int i, int home)
{
    knob *k = &kn[i];
    if (tr.kind && tr.from[i] != tr.to[i]) tr_cancel();
    k->cur = k->cur == k->home ? home : IMIN(k->cur, home);
    k->home = home;
    if (k->applied < 0 && i != KN_UNC) kn_user(i);
}

/* where a search stands */
typedef struct {
    pos      p[2 + KN_N];           /* in the order of TK_CPU ... */
    float    cap;                   /* cap_target and cap_by */
    int      by, target;
    int      fails, holds;          /* of EPP 0, and when it may be tried again: only of a game that is left */
    uint64_t brake_next;
    wchar_t  exe[64];
    uint64_t t;
} mark;

static void *const placed[2 + KN_N] = { &dc, &dg, &kn[0], &kn[1], &kn[2], &kn[3] };
static mark away[2];                /* the last two games; kept over a stop, since a profile may turn AutoTDP on for its game only */
static mark jump;                   /* before a check with more clock, to go back to */

/* with whatever is being tried taken back */
static void mark_save(mark *m)
{
    for (int i = 0; i < PH_ARRAY(placed); i++) memcpy(&m->p[i], placed[i], sizeof(pos));
    if (tr.kind) {
        m->p[0].cur = tr.snap_c;
        m->p[1].cur = tr.snap_g;
        for (int i = 0; i < KN_N; i++) m->p[2 + i].cur = tr.from[i];
    }
    if (brake) m->p[2 + KN_EPP].cur = kn[KN_EPP].home;
    m->cap = cap_target;
    m->by = cap_by;
}

static void mark_load(const mark *m)
{
    tr.kind = TK_NONE;
    for (int i = 0; i < PH_ARRAY(placed); i++) memcpy(placed[i], &m->p[i], sizeof(pos));
    dc.cur = dom_q(&dc, dc.cur);
    dg.cur = dom_q(&dg, dg.cur);
    for (int i = 0; i < KN_N; i++)
        if (!kn[i].on || (kn_dir(&kn[i]) < 0 && kn[i].cur > kn[i].home)) kn[i].cur = kn[i].home;
    cap_target = m->cap;
    cap_by = m->by;
}

/* Where a game settled, for its next launch: kept in the settings file, the last games first. The
   worker fills it in; the main thread reads and writes the file. */
typedef struct { wchar_t exe[64]; int target, mw, v[2 + KN_N]; } memo;
#define MEMO_N 32
static memo memos[MEMO_N];
static int memo_new;                /* not in the file yet */
#define MEMO_SEC "autotdp.found"    /* autotdp.games was from the search before 1.9 */

static void memo_put(const wchar_t *exe, int target)
{
    memo m = { .target = target, .mw = dg.d ? dg.mw : -1 };
    lstrcpynW(m.exe, exe, PH_ARRAY(m.exe));
    for (int i = 0; i < 2 + KN_N; i++) m.v[i] = *(int *)placed[i];
    m.v[2 + KN_EPP] = IMAX(m.v[2 + KN_EPP], EPP_HOME);      /* 0 is for as long as it is needed */
    LK();
    int at = 0;
    while (at < MEMO_N - 1 && memos[at].exe[0] && lstrcmpiW(memos[at].exe, exe)) at++;
    int same = !at && !lstrcmpiW(memos[0].exe, exe) && memos[0].target == target && memos[0].mw == m.mw;
    for (int i = 0; same && i < 2 + KN_N; i++) same = m.v[i] - memos[0].v[i] <= m.v[i] / 16 && memos[0].v[i] - m.v[i] <= m.v[i] / 16;
    if (!same) {
        memmove(&memos[1], &memos[0], (size_t)at * sizeof memos[0]);
        memos[0] = m;
        memo_new = 1;
    }
    UL();
    if (!same) cfg_mark_dirty();
}

/* a little above it: the first scene is seldom the same */
static void memo_get(const wchar_t *exe, int target)
{
    LK();
    for (int i = 0; i < MEMO_N && memos[i].exe[0]; i++) {
        const memo *m = &memos[i];
        if (lstrcmpiW(m->exe, exe) || m->target != target) continue;
        if (dc.d && m->v[0] > 0) dc.cur = dom_q(&dc, m->v[0] + m->v[0] / 16);
        if (dg.d && m->v[1] > 0 && m->mw == dg.mw) dg.cur = dom_q(&dg, m->v[1] + m->v[1] / 16);
        for (int k = 0; k < KN_N; k++) {
            int lo = IMIN(kn[k].home, kn[k].limit), hi = IMAX(kn[k].home, kn[k].limit);
            if (kn[k].on && (dg.d ? m->mw == dg.mw : m->mw < 0)) {
                kn[k].cur = PH_CLAMP(m->v[2 + k], lo, hi);
                kn[k].won = kn[k].cur != kn[k].home ? kn[k].cur + 1 : 0;
            }
        }
        ph_log("autotdp: starting where this game was last time");
        break;
    }
    UL();
}

static void memo_load(void)
{
    char old[8];
    if (cfg_get_str("autotdp.games", "0", old, sizeof old)) cfg_clear("autotdp.games");
    for (int i = 0; i < MEMO_N; i++) {
        char key[8], t[256];
        ph_snprintf(key, sizeof key, "%d", i);
        if (!cfg_get_str(MEMO_SEC, key, t, sizeof t)) break;
        memo m = { .target = 0 };
        int *f[2 + 2 + KN_N] = { &m.target, &m.mw }, n = 0;
        for (int k = 0; k < 2 + KN_N; k++) f[2 + k] = &m.v[k];
        const char *c = t;
        for (; n < PH_ARRAY(f) && *c; n++) {
            int neg = *c == '-', v = 0;
            for (c += neg; *c >= '0' && *c <= '9'; c++) v = v < 1000000 ? v * 10 + *c - '0' : v;
            *f[n] = neg ? -v : v;
            if (*c++ != ' ') break;
        }
        if (n < PH_ARRAY(f) || !*c || !MultiByteToWideChar(CP_UTF8, 0, c, -1, m.exe, PH_ARRAY(m.exe))) break;
        memos[i] = m;
    }
}

void autotdp_save(void)
{
    memo m;
    LK();
    int go = memo_new;
    memo_new = 0;
    UL();
    for (int i = 0; go && i < MEMO_N; i++) {
        LK();
        m = memos[i];
        UL();
        if (!m.exe[0]) break;
        char key[8], t[400], e[256];
        int n = 0;
        if (!WideCharToMultiByte(CP_UTF8, 0, m.exe, -1, e, sizeof e, NULL, NULL)) e[0] = 0;
        for (int k = -2; k < 2 + KN_N; k++) {
            ph_snprintf(t + n, (int)sizeof t - n, "%d ", k == -2 ? m.target : k == -1 ? m.mw : m.v[k]);
            n += lstrlenA(t + n);
        }
        ph_snprintf(t + n, (int)sizeof t - n, "%s", e);
        ph_snprintf(key, sizeof key, "%d", i);
        cfg_set_str(MEMO_SEC, key, t);
    }
}

void autotdp_forget(void)
{
    LK();
    memset(memos, 0, sizeof memos);
    memset(away, 0, sizeof away);
    memo_new = 0;
    UL();
    cfg_clear(MEMO_SEC);
}

/* nothing held back: without a game */
static void full_speed(void)
{
    tr.kind = TK_NONE;
    if (dc.d) dc.cur = dc.ceil;
    if (dg.d) dg.cur = dg.ceil;
    for (int i = 0; i < KN_N; i++) kn[i].cur = kn[i].home;
}

static void tr_step(uint64_t now, float low1)
{
    knob *k = &kn[tr.kind == TK_ALL ? 0 : tr.kind - 1];
    for (int i = 0; i < KN_N; i++) if (tr.from[i] != tr.to[i] && !kn[i].on) { tr_cancel(); return; }
    if (tr.phase == PH_CHECK) {
        /* what Windows made of the new limit, read after it had time to act */
        int fresh = act_t >= tr.t + CHECK_MS / 2;
        if (now - tr.t < CHECK_MS || (!fresh && now - tr.t < 3 * CHECK_MS)) return;
        int a = fresh ? act[tr.kind - TK_CORE0] : -1;
        if (a >= 0 && !park_up && a == k->cur + 1 && k->cur * 100 % k->n) {
            park_up = 1;
            wp_park_rounds_up();
            ph_log("autotdp: Windows rounds core parking up");
            tr.t = now;
            return;
        }
        if (a >= 0 && a >= tr.act0) {
            /* as many cores as before: this limit does not bind (yet), go one further */
            int v = k->cur + kn_dir(k) * k->step;
            if (v >= k->limit && !kn_bad(k, v, now) &&
                (tr.kind != TK_CORE0 || v + kn[KN_CORE1].cur >= 2) && (tr.kind != TK_CORE1 || v + kn[KN_CORE0].cur >= 2)) {
                k->cur = tr.to[k - kn] = v;
                tr.t = now;
                return;
            }
            tr_end(0, 0, now);
            return;
        }
        tr.phase = PH_SETTLE;
        tr.t = now;
        return;
    }
    if (tr.phase == PH_SETTLE) {
        if (now - tr.t >= (uint64_t)tr.settle) {
            tr.phase = PH_MEASURE;
            tr.t = now;
        }
        return;
    }
    if (now - tr.t < (uint64_t)tr.meas) return;
    int keep = 1;
    if (tr.mode != TR_HOLD) {
        pstat ts, tp;
        pw_ref = tr.ref;
        int cs_ = tr.bs_ok && pw_stat(1, tr.t, now, &ts) == 0 ? pw_cmp(&tr.bs, &ts) : 2;
        int cp = tr.bp_ok && pw_stat(0, tr.t, now, &tp) == 0 ? pw_cmp(&tr.bp, &tp) : 2;
        pw_ref = 0.0f;
        /* the battery is the whole machine but slow and coarse; the parts are exact
           but only part of it. Either one clearly down, and the other not clearly up. */
        keep = cs_ == -1 || (cp == -1 && cs_ != 1);
    }
    /* fewer cores or a lazier CPU may keep the average but not the 1% lows; and short of
       the target every frame counts */
    int held = !(tr.low1 > 0.0f && low1 > 0.0f && low1 < tr.low1 * 0.88f && tr.low1 - low1 > 3.0f) &&
               (cap_target <= 0.0f || cap_by == BY_GAME || avg > tr.avg * 0.97f);
    if (tr.kind == TK_ALL && keep && held) {
        group = 2;
        for (int i = 0; i < KN_N; i++) kn[i].next_t = now + 60000;
    }
    tr_end(keep && held, !held, now);
}

/* What fewer cores, a higher EPP and a slower uncore save is tried all at once first, then one at a time.
   The clocks go on following the frame rate meanwhile, so that the power before and after is for the
   same frames. */
static int lean(int *to, int with_p)
{
    int n = 0;
    for (int i = 0; i < KN_N; i++) {
        const knob *k = &kn[i];
        to[i] = k->cur;
        if (!k->on || (i == KN_EPP && k->cur < k->home) || (i == KN_CORE0 && !g_plat.hybrid && dc.d && dc.cur > dc.base + dc.step)) continue;
        int v = k->limit;
        if (i == KN_CORE0) v = g_plat.hybrid ? k->n / 2 : k->n * 3 / 4;
        else if (i == KN_CORE1) v = !with_p ? k->cur : dc.d && dc.cur > dc.base + 2 * dc.step ? 1 : v;
        else if (i == KN_UNC) v += k->step / 200 * 100;
        if (kn_dir(k) < 0) { v = IMAX(v, k->limit); if (v >= k->cur) continue; }
        else if (v <= k->cur) continue;
        to[i] = v;
        n++;
    }
    return n;
}

static void search(uint64_t now, const ph_fps *f, float cs_, float gs, int cmax, int cavg)
{
    int sys, parts, settle, meas;
    pw_avail(now, &sys, &parts);
    int power = sys || parts;
    trial_times(sys, parts, 1, &settle, &meas);
    int to[KN_N];
    if (power && group < 2) {
        int n = lean(to, !group);
        group = group || !g_plat.hybrid ? 2 : 1;
        if (n > 1 && tr_begin(TK_ALL, TR_GAIN, to, now, f->low1, settle, meas)) return;
        group = 2;
    }
    for (int j = 0; j < KN_N; j++) {
        int i = (rr + j) % KN_N;
        knob *k = &kn[i];
        if (!k->on || now < k->next_t) continue;
        /* without a power reading, fewer cores only where the GPU is clearly the limit
           and the CPU mostly idles */
        if (!power && (i > KN_CORE1 || gs < 0.9f || gs < cs_ || cmax < 0 || cmax >= 60)) continue;
        /* Cores of one kind that share the work of fewer need more clock: that only pays while the
           voltage does not go up with it. */
        if (i == KN_CORE0 && !g_plat.hybrid && dc.d && dc.cur > dc.base + dc.step) continue;
        if (i <= KN_CORE1 && cavg >= 0 && kn[KN_CORE0].cur + kn[KN_CORE1].cur > 0 && cavg > 85) continue;
        for (int x = 0; x < KN_N; x++) to[x] = kn[x].cur;
        to[i] = kn_target(k, now);
        if (to[i] == k->cur || to[KN_CORE0] + to[KN_CORE1] < 2) continue;
        if (!tr_begin(1 + i, power ? TR_GAIN : TR_HOLD, to, now, f->low1, settle, meas)) return;
        rr = i + 1;
        return;
    }
}

/* The CPU is the limit at the clock above which its voltage climbs: all cores and an eager EPP again,
   before that; the uncore where the clocks have no more to give. What was proven comes back with a
   lighter scene (kn_again), unless it was given up right after that. */
static void kn_back1(int i, uint64_t now)
{
    knob *k = &kn[i];
    if (i == KN_EPP ? k->cur <= k->home : k->cur == k->home) return;
    if (now - again_t < 10000 || !k->won) { kn_mark_bad(k, k->cur, now); k->won = 0; }
    k->cur = k->home;
}

/* Short of the target with the CPU's limit at its top, and neither the GPU nor the TDP is why: it may be
   the EPP, which lets the CPU take its time between two bursts of work whatever its limit is. Proven by
   more frames at 0 and fewer back at home, with no limit moved meanwhile: a scene would not do both.
   0 costs power, so it is left again after a while, for good if the frames hold. */
static void epp_brake(uint64_t now, float fps, int due)
{
    static float was[2];
    static int at;
    static uint64_t top_t;
    knob *e = &kn[KN_EPP];
    int zero = e->cur < e->home && !brake, top = due;
    /* so for two seconds, also where the frames are only just short */
    if (!due) top_t = now;
    due = now - top_t >= 2000;
    if (brake && brake < 3) {
        if (now - brake_t < 1500) return;
        brake_t = now;
        if (brake == 1 && fps > was[0] * 1.03f) {
            was[1] = fps;
            e->cur = e->home;
            brake = 2;
            return;
        }
        int yes = brake == 2 && fps < (was[0] + was[1]) / 2;
        brake = 0;
        e->cur = yes ? 0 : e->home;
        fails = yes ? 0 : IMIN(fails + 1, 4);
        brake_next = now + (1250 << 2 * fails);     /* 5 s, 20, 80, 320: the first may have met another scene */
        if (yes) {
            cap_target = 0.0f;
            holds = 0;
            at = dc.ceil;
            ph_log("autotdp: EPP %d held the CPU back, 0 for now", e->home);
        }
    } else if (zero && dc.cur < dc.ceil && now - brake_t > (dc.cur < at * 3 / 4 ? 10000 : (uint64_t)60000 << holds)) {
        /* soon where the CPU has a good deal less to do than at the last try: a higher limit does it as well then */
        at = dc.cur;
        e->cur = e->home;
        brake = 3;
        brake_t = now;
    } else if (brake == 3 && (top || now - brake_t > 10000)) {
        brake = 0;
        brake_t = now;
        if (top) { e->cur = 0; holds = IMIN(holds + 1, 4); }
    } else if (due && !brake && !zero && e->on && now >= brake_next && !tr.kind) {
        was[0] = fps;
        brake_t = now;
        brake = 1;
        e->cur = 0;
    }
}

static int kn_again(uint64_t now)
{
    int n = 0;
    if (!dc.d || dc.cur > dc.soft * 7 / 8) return 0;
    for (int i = 0; i < KN_N; i++) {
        knob *k = &kn[i];
        if (!k->on || !k->won || k->cur != k->home || k->won - 1 == k->home) continue;
        k->cur = k->won - 1;
        n++;
    }
    if (n) { again_t = now; move(&dc, dc.cur + dc.cur / 5, 0.0f, 0); }
    return n;
}

/* The GPU works a good deal more than when a slow uncore was proven: memory may count for more now, so
   that it is looked for from the top again. */
static int unc_anew(uint64_t now)
{
    knob *k = &kn[KN_UNC];
    if (!unc_gpu || !k->on || k->cur == k->home || dg.cur <= unc_gpu * 6 / 5) return 0;
    unc_gpu = k->won = k->bad_t = 0;
    k->cur = k->home;
    k->next_t = now;
    return 1;
}

static int kn_due(uint64_t now)
{
    for (int i = 0; i < KN_N; i++) if (kn[i].on && now >= kn[i].next_t && kn_target(&kn[i], now) != kn[i].cur) return 1;
    return 0;
}

/* ---------- the clocks follow the frame rate ---------- */

/* What a part needs to be `fac` times as fast. The work was done at the clock it really ran at, which
   may be below its limit. A TDP is not in proportion: the chip draws the lowest one whatever it does.
   On the way up at least the last 3 W count as work, or there would be no way up from the lowest. */
static int need(const dom *x, float fac)
{
    int at = x->cur, u = x == &dg ? used_max() : 0, base = !x->mw ? 0 : fac > 1.0f ? IMIN(x->low, at - 3000) : x->low;
    if (u > base && u < at && fac < 1.0f) at = u;
    if (x->mw && fac > 1.0f) fac = 1.0f + (fac - 1.0f) * 1.5f;
    return base + (int)((float)(at - base) * fac + 0.5f);
}

static uint64_t lid_t;              /* the TDP was too low: not lower before then */
static float squeeze = 0.95f;       /* so much of a limiter's frame may the slower frames take: found out by going there */
static uint64_t sq_t;               /* when that was last looked at */
static uint64_t chain_t;            /* a game that does the CPU's and the GPU's part of a frame one after the other */

/* Where the clocks should be, by the time that the CPU and the GPU spent on a frame. Both could be the
   one that keeps the frame rate at the target. It is the GPU while its clock is above its floor: there
   each step saves the most. The CPU then takes a little less than a frame's time, and no more than its
   own floor. Where a screen or a limiter holds the frames, both go by their slower frames. */
static int steer(uint64_t now, const ph_fps *f, float eff, float rate, float cs_, float gs, int below)
{
    float T = 1000.0f / eff, goal = eff + 0.3f, fill = 0.90f;       /* a hair above, or half of all seconds would be a frame short */
    float cms = cs_ * 1000.0f / f->fps, gms = gs * 1000.0f / f->fps;     /* what a frame costs each */
    uint64_t last = last_change;
    static uint64_t up_t, late_t, miss_t;
    static int light;
    int known = cs_ >= 0.0f && gs >= 0.0f, tdp = at_tdp(), gpu = 0, chain = 0;
    float up = PH_CLAMP(goal / IMAX(rate, 1.0f), 0.5f, 2.0f), cf, gf;
    if (!below) late_t = 0;
    if (cap_target > 0.0f) fill = IMIN(fill, 0.85f);
    if (below > 1 && known) {           /* only the newest frames are of the new scene */
        if (f->cpu_now > 0.0f && cs_ > 0.0f) cms = cs_ * f->cpu_now / IMAX(f->cpu_busy_ms * f->fps / 1000.0f, 0.01f);
        if (f->gpu_now > 0.0f) gms = f->gpu_now;
    }
    if (!known) cf = gf = up;
    else {
        int held = cs_ < 0.92f && gs < 0.92f;
        /* the GPU has clock to give: a step of it saves more than one of the CPU */
        gpu = dg.d && (dg.mw ? gs > 0.8f : dg.cur > dg.base && (float)need(&dg, gms / T) > (float)dg.base * 0.97f);
        /* where the CPU's clock is dear, the GPU leaves it all of the time that there is */
        gf = gms / (T * (dc.d && dc.cur > dc.soft && cs_ > gs ? 0.85f : 0.98f));
        cf = cms / (T * (gpu ? fill : 1.0f));
        if (held && now - chain_t < CHAIN_MS) { held = 0; chain = 1; gpu = dg.d != NULL; }
        if (held) {
            float cr = f->cpu_p95 > 0.0f && f->cpu_busy_ms > 0.0f ? PH_CLAMP(f->cpu_p95 / f->cpu_busy_ms, 1.0f, 1.25f) : 1.1f;
            float gr = f->gpu_p95 > 0.0f && f->gpu_busy_ms > 0.0f ? PH_CLAMP(f->gpu_p95 / f->gpu_busy_ms, 1.0f, 1.25f) : 1.1f;
            /* A screen shows a frame that is only a little late a whole refresh later, so there the slower
               ones must be in time too. How many more of them may be late is found out: each late one
               leaves more room, which then goes again, so that it comes to LATE_MIN a minute. */
            if (f->ft_top <= T * 1.25f) miss_t = 0;
            else if (now - miss_t >= 500) { squeeze -= 0.03f; miss_t = now; }
            squeeze += 0.03f * LATE_MIN / 60000.0f * (float)IMIN(now - sq_t, 1000);
            squeeze = PH_CLAMP(squeeze, 0.90f, 1.07f);
            cf = IMAX(cf, cms * cr / (T * squeeze));
            gf = IMAX(gf, gms * gr / (T * squeeze));
            /* The TDP slows both, so a CPU that needs more may need more of that too, beside a higher limit. One that has
               what it needs is no reason to keep it: a GPU draws whatever is left, also for frames that then wait. */
            if (tdp && cf > 1.0f) gf = IMAX(gf, cf);
            /* Late for longer than after one frame that missed its refresh, though each has time to spare: the game
               waits for one before it starts the other, so that it takes both times together. Or it limits itself:
               then neither fills its time. */
            if (below && cf <= 1.0f && gf <= 1.0f && cs_ + gs > 0.95f) {
                if (!late_t) late_t = now;
                if (now - late_t >= 700) { chain_t = now; cf = gf = up; }
            }
        } else if (chain) {
            cf = gf = below || up < 0.98f ? up : 1.0f;
        } else {
            if (gs >= cs_ || tdp > 0 || (tdp && below)) gf = up;
            if (cs_ > gs && tdp <= 0 && (!gpu || below)) cf = below ? IMAX(cf, up) : up;
            /* the CPU has no more clock to give: then it is the TDP, whatever the reading says */
            if (below && dg.mw && cs_ > gs && dc.d && dc.cur >= dc.ceil) gf = IMAX(gf, up);
        }
        if (below && gs >= cs_ && gpu_side() && dg.cur >= dg.ceil) cf = IMAX(cf, cms / (T * 0.85f));
    }
    sq_t = now;
    if (below) {
        if (dg.mw && cs_ > gs) lid_t = now + 60000;
        if (now - last < (uint64_t)(below > 1 ? 250 : (dg.mw ? TDP_UP_MS : UP_MS) + 150 * IMAX(3 - g_auto.raise_aggr, 0))) return 1;
        float more = 1.0f + 0.05f * (float)(IMAX(g_auto.raise_aggr - 3, 0) + (below > 1));
        if (cf > 1.0f) cf *= more;
        if (gf > 1.0f) gf *= more;
        int m = cf > 1.0f && move(&dc, need(&dc, cf), 0.0f, 0);
        if (gf > 1.0f && move(&dg, need(&dg, gf), 0.0f, 0)) m = 1;
        if (m) up_t = now;
        return m || cf > 1.0f || gf > 1.0f;
    }
    if (now - last < LOOK_MS) return 1;
    int down = now - up_t >= (uint64_t)g_auto.settle_ms / 2;
    float g = IMIN(0.3f + 0.2f * (float)g_auto.lower_aggr, 1.0f);
    int over = f->fps > eff * 1.05f;
    for (int i = 0; i < 2; i++) {
        dom *x = i ? &dg : &dc;
        float fac = i ? gf : cf;
        if (!x->d) continue;
        /* the frames answer late, and what follows each of their ups and downs costs more than it saves */
        if (!i && now - x->moved < 1500) continue;
        if (!i && gpu && x->cur < x->base) { move(x, x->base, 0.0f, 0); continue; }
        if (x->mw && cs_ > gs && tdp <= 0 && gs < 0.8f) {
            /* a lid a little above what it draws: the GPU slows by itself while it waits */
            int u = used_max();
            u += u * 3 / 100;
            if (u > 0 && u < x->cur) move(x, u, 0.05f, 0);
            /* and lower while that costs no frames: it takes the clock that neither part needs */
            else if (now > lid_t && now - last > TDP_DOWN_MS && cap_target <= 0.0f) move(x, x->cur * 24 / 25, 0.0f, 0);
            continue;
        }
        /* A light game: the GPU is what holds it back, at its lowest clock, and there are still far too many frames.
           Then the CPU goes below its floor, to where the frame rate hangs on it, and keeps some time in hand there.
           Not before the GPU was seen to follow: one that does not is only found out while it is busy. */
        if (!i) {
            if (gpu || !dg.d || dg.mw || dg.cur > dg.low || x->cur > x->base) light = 0;
            else if (cs_ <= gs && f->fps > eff * LIGHT_FROM && (!dg.d->cur || heard == dg.d)) light = 1;
            if (light && fac < 1.0f && (fac *= LIGHT_ROOM) >= 1.0f) continue;
        }
        if (fac < 1.0f) {
            /* a TDP well below what the chip draws even so holds nothing back any more, but starves the next scene */
            if (!down || (x->mw && (now - last < TDP_DOWN_MS || used_max() > x->cur * 6 / 5))) continue;
            /* out of reach, the part that is the limit gives all it has: more frames, and the first to tell when it eases */
            if (cap_target > 0.0f && cap_by == (i ? BY_GPU : BY_CPU)) continue;
            /* below its floor only as the one that makes too many frames, with the other one at its own */
            /* the TDP in smaller steps, since it takes from both what only one can spare */
            move(x, need(x, 1.0f - (1.0f - fac) * (x->mw && !over ? g * 0.6f : g)), 0.02f, over && (i ? gs >= cs_ && (!dc.d || dc.cur <= dc.base) : !gpu && (!dg.d || light || (cs_ > gs && (dg.mw || dg.cur <= dg.base)))));
        } else move(x, need(x, 1.0f + (fac - 1.0f) * (0.4f + 0.1f * (float)g_auto.raise_aggr)), 0.02f, 0);
    }
    return 1;
}

/* ---------- session log: one row a second while a game runs, only when it is on ---------- */

static ph_ctl *log_tdp;             /* found on the main thread at start */
static uint64_t log_t;
static int logging;

static void log_tick(uint64_t now, const ph_fps *f)
{
    if (now - log_t < 1000) return;
    log_t = now;
    logging = 1;
    /* st is this thread's own: publish has just filled it */
    ph_slog_row r = {
        .exe = f->exe, .fps = f->fps, .low1 = f->low1, .target = st.target, .cpu_mhz = st.cpu_mhz,
        .gpu_mhz = st.gpu_mhz, .cores_on = st.cores_on, .cores_max = st.cores_max > 0 ? st.cores_max : -1,
        .epp = st.epp, .power_mw = st.power_mw, .power_src = st.power_src,
        .tdp_mw = st.tdp_mw ? st.tdp_mw : log_tdp && log_tdp->active ? log_tdp->val : -1, .trying = tr_name(tr.kind), .bottleneck = st.bottleneck
    };
    slog_row(now, &r);
}

/* ---------- worker ---------- */

static void show(int k, int on);
static void nogpu_rows(int on);

/* the ceiling of a part, from the user or Test clocks, is below what the chip can do */
static int ceil_low(const dom *x) { return x->d && !x->mw && x->ceil < x->d->max_mhz; }

/* the next target under what the game reaches: a number of the list, or a whole part of the refresh rate */
static int easier(int fps)
{
    int best = 0;
    for (int i = 0; i < PH_ARRAY(tg_num); i++) if (tg_num[i] <= fps) best = tg_num[i];
    for (int n = 1; n < 9; n++) if (hz_now / n <= fps && hz_now / n >= 24) best = IMAX(best, hz_now / n);
    return best;
}

static void publish(uint64_t now, int target, int asked, float fps, int cmax, float gs, int bn)
{
    int src, cores_max = g_auto.manage_cores ? kn[KN_CORE0].n + kn[KN_CORE1].n : 0;
    int mw = pw_now(now, &src);
    LK();
    st.cpu_mhz = dc.d && dc.applied > 0 ? dc.applied : 0;
    st.gpu_mhz = dg.d && !dg.mw && dg.applied > 0 ? dg.applied : 0;
    st.tdp_mw = dg.d && dg.mw && dg.applied > 0 ? dg.applied : 0;
    st.clk_fail = (dc.failed > 0) | (dg.failed > 0) << 1;
    int was = st.limit;
    st.target = target;
    st.asked = asked;
    st.limit = cap_target <= 0.0f || cap_by == BY_UNKNOWN ? 0 : cap_by |
               ((cap_by == BY_CPU && ceil_low(&dc)) || (cap_by == BY_GPU && ceil_low(&dg)) ? 4 : 0);
    st.ceil_mhz = !(st.limit & 4) ? 0 : cap_by == BY_GPU ? dg.ceil : dc.ceil;
    int top = cap_by == BY_GPU ? dg.by_top : dc.by_top;
    st.turbo = top ? 1 + top : cap_by == BY_CPU && dc.ceil == turbo_top;
    st.easier = st.limit & 4 || (st.limit && st.limit != BY_GAME) ? easier(IMIN(target + (target + 20) / 33, asked - 1)) : 0;    /* held is 2 % under what is reached */
    int hint = st.limit & 4, tell = was != st.limit || (st.easier != 0) == !!(ctls[K_EASIER].flags & CF_HIDDEN);
    st.fps = fps;
    st.cpu_util = cmax;
    st.gpu_util = gs >= 0.0f ? (int)(gs * 100.0f + 0.5f) : -1;
    st.bottleneck = bn;
    st.power_mw = mw;
    st.power_src = src;
    st.cores_max = kn[KN_CORE0].on || kn[KN_CORE1].on ? cores_max : 0;
    st.cores = kn[KN_CORE0].cur + kn[KN_CORE1].cur;
    st.cores_on = act[0] >= 0 ? act[0] + act[1] : -1;
    for (int i = 0; i < 2; i++) st.cores_c[i] = kn[i].on ? kn[i].cur : -1;
    st.epp = kn[KN_EPP].applied;
    st.unc_mhz = kn[KN_UNC].on ? kn[KN_UNC].applied > 0 ? kn[KN_UNC].applied : 0 : -1;
    st.trial = tr.kind;
    UL();
    if (tell) {
        show(K_HINT, hint);
        show(K_EASIER, st.easier);
        if (g_main) PostMessageW(g_main, WM_PH_REFRESH, 0, 0);
    }
}

static uint64_t probe_t;            /* with more clock since, to see whether that gives more than `before` */
static float before;
static double top_sum;              /* the frame rate then, or at the top */
static int top_n;

static void probe_begin(float fps, uint64_t now)
{
    before = fps;
    mark_save(&jump);
    tr_cancel();
    for (int i = 0; i < KN_N; i++) kn[i].cur = kn[i].home;
    move(&dc, dc.cur + IMAX(dc.cur * 3 / 20, dc.step), 0.0f, 0);
    move(&dg, dg.cur + IMAX(dg.cur * 3 / 20, dg.step), 0.0f, 0);
    probe_t = now;
    top_sum = 0.0;
    top_n = 0;
}

/* another target in the same game: from where the search stands. For a lower one, what cost
   frames before may be tried again. */
static void retarget(int lower)
{
    tr_cancel();
    cap_target = 0.0f;
    if (!lower) return;
    for (int i = 0; i < KN_N; i++) kn[i].bad_t = kn[i].next_t = 0;
}

static void leave(const wchar_t *exe, int target, int at_full, int brief, uint64_t now)
{
    mark *m = !lstrcmpiW(away[0].exe, exe) || (lstrcmpiW(away[1].exe, exe) && away[0].t <= away[1].t) ? &away[0] : &away[1];
    if (at_full) *m = jump;
    else mark_save(m);
    lstrcpynW(m->exe, exe, PH_ARRAY(m->exe));
    m->target = target;
    m->t = now;
    m->fails = fails;
    m->holds = holds;
    m->brake_next = brake_next;
    /* gone at once: it may have drawn so slowly with these clocks that it no longer looked like a game */
    if (brief && dc.d) m->p[0].cur = IMAX(m->p[0].cur, dc.soft);
    if (brief && dg.d) m->p[1].cur = IMAX(m->p[1].cur, dg.soft);
    cap_target = 0.0f;
}

/* back within a minute (a pause, alt-tab): where the search was; else where it was last time, or below
   the clocks that cost the most: if they are needed, the first frames tell */
static void enter(const wchar_t *exe, int target, uint64_t now)
{
    memset(&dc, 0, sizeof(pos));
    memset(&dg, 0, sizeof(pos));
    full_speed();
    dc.cur = dc.soft;
    dg.cur = dg.soft;
    kn_reset();
    squeeze = 0.95f;
    chain_t = lid_t = 0;
    heard = NULL;           /* sleep or a new driver may have changed that */
    unc_gpu = 0;
    cap_target = 0.0f;
    for (int i = 0; i < 2; i++)
        if (away[i].t && now - away[i].t < AWAY_MS && away[i].target == target && !lstrcmpiW(away[i].exe, exe)) {
            mark_load(&away[i]);
            /* what gave nothing before the pause gives nothing after it */
            fails = away[i].fails;
            holds = away[i].holds;
            brake_next = away[i].brake_next;
            return;
        }
    memo_get(exe, target);
}

/* without a game it sleeps until fps.c sees one draw */
static int stopping(int idle)
{
    HANDLE h[2] = { stop_ev, fps_event() };
    if (!idle || !h[1]) return WaitForSingleObject(stop_ev, idle ? 250 : look_ms > 250 ? 100 : 50) != WAIT_TIMEOUT;
    DWORD r = WaitForMultipleObjects(2, h, FALSE, 1000);
    return r != WAIT_TIMEOUT && r != WAIT_OBJECT_0 + 1;
}

static DWORD WINAPI worker(LPVOID p)
{
    (void)p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    ph_fps f;
    uint64_t now = ph_ms(), last_tick = now, last_frame_t = 0;
    uint64_t stable_since = now, last_util = 0, last_refresh_q = 0, last_fps_start = now, last_reapply = now;
    uint64_t below_t = now, top_since = 0, cap_t = 0, game_t = 0, moved_t = 0;
    uint64_t load_t = 0, load_end = 0;  /* a loading screen since */
    int idle_game = 0;                  /* short of the target, but not for want of clock: the game limits itself */
    int load_c = 0, load_g = 0;         /* the clocks before it */
    float load_f = 0.0f;                /* the frame rate that it began with */
    uint32_t last_frames = 0;
    float ff = 0.0f, gs = -1.0f, cs_ = -1.0f, last_cap = 0.0f;
    uint64_t lone_t = 0, lone_end = 0;  /* a stutter began, and was last seen */
    uint64_t memo_t = 0;                /* what holds the target now was last noted down */
    int refresh = 60, cmax = -1, cavg = -1, gutil = -1, below_n = 0, idle = 1, last_target = 0;
    int bn = 0, probe_ms = CAP_PROBE_MS;
    int lp_ring[4] = { 100, 100, 100, 100 }, lp_i = 0, top_lp = -1;     /* the busiest logical CPU, four times a second */
    wchar_t exe[64] = L"";

    while (!stopping(idle)) {
        now = ph_ms();
        int force = InterlockedExchange(&poke, 0) || now - last_tick > 1500 || now - last_reapply > 15000;
        if (force) last_reapply = now;
        last_tick = now;
        sync_cfg();
        kn_sync();
        turbo_top = row_on(tp_row) ? tp_row->val : 0;
        if (logging && !g_slog) { slog_close(); logging = 0; }

        ph_clk *g = gpu_side();
        if (g != dg.d && (dom_release(&dg) == 0 || dg.failed > 10)) {
            tr_cancel();
            memset(&dg, 0, sizeof dg);
            dg.applied = -1;
            dg.d = g;
            away[0].t = away[1].t = load_t = probe_t = 0;
            force = 1;
        }
        if (dc.d) dom_limits(&dc, g_auto.cpu_floor_mhz, g_auto.cpu_ceil_mhz);
        if (dg.d) dom_limits(&dg, g_auto.gpu_floor_mhz, g_auto.gpu_ceil_mhz);

        if (!last_refresh_q || now - last_refresh_q > 2000) {
            int r = display_refresh();
            refresh = r >= 20 && r <= 1000 ? r : 60;
            target_def(hz_now = refresh);
            int had = ctls[K_NOGPU].flags ^ ctls[K_NOGPU2].flags << 16;
            nogpu_rows(1);
            if (g_main && had != (ctls[K_NOGPU].flags ^ ctls[K_NOGPU2].flags << 16)) PostMessageW(g_main, WM_PH_REFRESH, 0, 0);
            last_refresh_q = now;
            plan_check();
        }
        int target = g_auto.target_fps > 0 ? g_auto.target_fps : g_auto.half_refresh ? refresh / 2 : refresh;
        if (target < 10) target = 10;
        int ok = fps_sample(&f);
        if (!ok && now - last_fps_start > 10000) { fps_start(); last_fps_start = now; }
        if (ok && f.frames != last_frames) { last_frames = f.frames; last_frame_t = now; }
        int game = ok && f.game && f.fps > 1.0f && last_frame_t && now - last_frame_t < 1500;

        if (!idle && (!game || lstrcmpiW(exe, f.exe))) {
            leave(exe, last_target, probe_t != 0, now - game_t < 10000, now);
            idle = 1;
        }
        if (!game) {
            full_speed();
            dom_idle(&dc, force);
            dom_idle(&dg, force);
            tdp_hold(0);
            kn_apply(0, force);
            publish(now, target, target, 0.0f, -1, -1.0f, 0);
            continue;
        }
        if (idle || target != last_target) {
            /* a profile's target comes a moment after its game */
            if (idle || now - game_t < 5000) {
                lstrcpynW(exe, f.exe, PH_ARRAY(exe));
                enter(exe, target, now);
                game_t = now;
            } else {
                if (probe_t) mark_load(&jump);
                retarget(target < last_target);
            }
            idle = 0;
            last_target = target;
            stable_since = cap_t = memo_t = now;
            load_t = probe_t = top_since = moved_t = 0;
            probe_ms = CAP_PROBE_MS;
            below_n = 0;
            ff = avg = last_cap = 0.0f;
        }
        float fast = f.fps_fast > 0.0f ? f.fps_fast : f.fps;
        /* the first two seconds may still be from before the clocks were set */
        int first = now - game_t < 2000;
        ff = ff > 0.0f && !first ? ff * 0.5f + fast * 0.5f : fast;
        avg = avg > 0.0f && !first ? avg + (f.fps - avg) * 0.02f : f.fps;     /* over about 2.5 s */

        if (now - last_util >= (unsigned)look_ms) {
            last_util = now;
            if (cpu_util(&cmax, &cavg)) {
                cmax = cavg = -1;
                ph_clk *c = ph_cpu_clk();
                int u;
                if (c && c->util && c->util(c, &u) == 0) cmax = cavg = u;
            }
            lp_ring[lp_i++ & 3] = cmax;
            top_lp = -1;
            for (int i = 0; i < 4; i++) top_lp = IMAX(top_lp, lp_ring[i]);
            gutil = -1;
            if (dg.d && dg.d->util) {
                int u;
                if (dg.d->util(dg.d, &u) == 0) gutil = u;
            }
            used_sample(now);
            if (g_auto.manage_cores) act_sample();
        }
        /* busy parts of a frame, over the last half second like f.fps. The busiest logical
           CPU alone says little (some program's thread may never sleep), but where none is
           busy in a whole second (threads wander), the frame's CPU time was mostly waiting, as
           in a frame limiter. */
        follow_check(now, gutil);
        float ft = 1000.0f / f.fps;
        gs = f.gpu_busy_ms > 0.0f ? f.gpu_busy_ms / ft : gutil >= 0 ? (float)gutil / 100.0f : -1.0f;
        cs_ = f.cpu_busy_ms > 0.0f ? f.cpu_busy_ms / ft : cmax >= 0 ? (float)cmax / 100.0f : -1.0f;
        if (cmax >= 0 && top_lp < 60 && cs_ > (float)top_lp / 100.0f) cs_ = (float)top_lp / 100.0f;
        if (gs > 1.0f) gs = 1.0f;
        if (cs_ > 1.0f) cs_ = 1.0f;
        bn = gs >= 0.88f && gs >= cs_ ? 2 : cs_ >= 0.88f ? 1 : 0;
        /* only with a game: every reading wakes the SMU, the GPU or the EC */
        pw_sample(now, dg.d && !dg.mw ? (float)dg.cur * gs * ft : 0.0f);
        int gpu_top = !dg.d || dg.cur >= dg.ceil, cpu_top = !dc.d || dc.cur >= dc.ceil;
        int all_top = gpu_top && cpu_top && kn_home();

        if (probe_t) {
            /* a check with more clock: stay there if it gives more, else straight back */
            if (now - probe_t >= 700) { top_sum += f.fps; top_n++; }
            if (now - probe_t < PROBE_MS) goto apply;
            float lvl = top_n ? (float)(top_sum / top_n) : 0.0f;
            probe_t = 0;
            top_since = 0;
            cap_t = stable_since = now;
            if (lvl > before * 1.03f) {
                cap_target = lvl < (float)target * 0.97f ? lvl * 0.98f : 0.0f;
                cap_t = now - (uint64_t)CAP_PROBE_MS + 2000;     /* and there may be more still */
                probe_ms = CAP_PROBE_MS;
            } else {
                mark_load(&jump);
                probe_ms = IMIN(probe_ms * 2, CAP_PROBE_MAX);
            }
            goto apply;
        }

        if (cap_target > 0.0f) {
            /* the part that was slowed keeps the other one waiting, and has no more to give */
            if (cap_by == BY_GPU && gs < 0.88f && cs_ >= 0.88f && cpu_top) cap_by = BY_CPU;
            else if (cap_by == BY_CPU && cs_ < 0.88f && gs >= 0.88f && gpu_top) cap_by = BY_GPU;
            /* The part that was the limit has time to spare now, on the charger or in an easier scene. The other
               one may look like the limit then, but that is AutoTDP's own doing. */
            if (cap_by == BY_GAME || cap_by == BY_UNKNOWN || (cap_by == BY_GPU ? gs : cs_) >= 0.85f) moved_t = 0;
            else if (!moved_t) moved_t = now;
            if (moved_t ? now - moved_t > 1500 : cap_by == BY_GAME ? f.fps > cap_target * 1.03f :
                cap_by == BY_UNKNOWN && ff > cap_target * 1.10f) {
                moved_t = 0;
                cap_target = last_cap = 0.0f;       /* for the target again */
                probe_ms = CAP_PROBE_MS;
            } else if ((cap_by == BY_GPU || cap_by == BY_CPU) && avg * 0.98f > cap_target * 1.01f) {
                /* more than before with the limiting part at full speed: keep that */
                cap_target = avg * 0.98f;
                if (cap_target >= (float)target * 0.98f) cap_target = 0.0f;
            } else if (cap_by == BY_UNKNOWN && !all_top && now - cap_t > (uint64_t)probe_ms && tr.kind == TK_NONE) {
                cap_t = now;
                probe_begin(avg, now);
                goto apply;
            }
        }
        float eff = cap_target > 0.0f ? cap_target : (float)target;
        float thr_lo = eff * (1.0f - (float)g_auto.tolerance_pct / 100.0f);

        /* Over half a second, or what the frames' own unevenness does to a shorter one would decide
           where the clocks settle. A drop too big for that shows in the shorter one first. */
        float now_fps = f.ft_now > 0.0f ? 1000.0f / f.ft_now : ff;
        int sudden = now_fps < eff * (1.0f - 0.09f) && ff < eff * 0.96f && f.fps_fast > 0.0f;
        float low = sudden ? IMIN(now_fps, f.fps) : f.fps;
        /* One frame far slower than the rest is a stutter, which no clock would have saved. A second
           one soon after it may be frames that just miss the screen's refresh: that is a shortfall. */
        if (f.fps < thr_lo && f.fps_even >= thr_lo) {
            if (now - lone_end > LONE_MS) lone_t = now;
            lone_end = now;
            if (now - lone_t < 700) low = f.fps_even;
        }
        int below = low < thr_lo && now - game_t >= 2000;
        if (!below) { below_n = idle_game = 0; below_t = now; }
        else below_n++;

        /* A few frames a second and a GPU with little to do: a loading screen. It is not over sooner
           with a GPU that waits faster, and the CPU's highest clocks cost the most for the same work. */
        int crawl = ff < IMAX(eff * 0.25f, 10.0f) && gs >= 0.0f && gs < 0.8f && now - game_t >= 2000;
        if (crawl && !load_t) {
            load_t = now;
            load_f = ff;
            tr_cancel();
            if (dc.d) dc.cur = dc.soft;
            if (dg.d) dg.cur = load_g;
        } else if (!load_t && !below) {
            load_c = dc.cur;
            load_g = dg.cur;
        } else if (load_t && ff > eff * 0.6f) {
            if (dc.d) dc.cur = dom_q(&dc, load_c);
            load_t = 0;
            load_end = stable_since = now;
        }
        if (load_t && now - load_t < LOAD_MS) {
            /* at the TDP's limit it may be that which starves it, after a menu that needed little: then more helps at once */
            if (dg.mw && at_tdp() && now - last_change >= TDP_UP_MS) {
                if (now - load_t < 4000) move(&dg, need(&dg, 2.0f), 0.0f, 0);
                else if (ff < load_f * 1.3f) dg.cur = load_g;
            }
            top_since = 0;
            goto apply;
        }

        /* nothing left that would raise the frame rate: the part that limits it is at full
           speed and the other one is not at its own limit */
        int stuck = idle_game || all_top || (bn == 2 && gpu_top && cs_ < 0.88f && kn[KN_UNC].cur == kn[KN_UNC].home) ||
                    (bn == 1 && cpu_top && (!dg.mw || gpu_top) && kn_home() && gs >= 0.0f && gs < 0.88f);  /* the TDP slows the CPU too */
        if (below && stuck && tr.kind == TK_NONE) {
            if (!top_since) { top_since = now; top_sum = 0.0; top_n = 0; }
            top_sum += ff;
            top_n++;
        } else top_since = 0;
        if (top_since && now - top_since > 4000 && f.fps > 5.0f && !brake) {
            float lvl = (float)(top_sum / top_n);
            top_since = 0;
            cap_t = stable_since = now;
            below = below_n = 0;
            /* hold what it reaches, a little under so that the scene's own ups and downs
               do not count as falling short, with the least power */
            cap_by = bn == 2 ? BY_GPU : f.cpu_busy_ms <= 0.0f || gs < 0.0f ? BY_UNKNOWN : bn == 1 ? BY_CPU : BY_GAME;
            cap_target = cap_by == BY_GAME ? lvl : lvl * 0.98f;
            if (cap_target > (float)target) cap_target = (float)target;
            if (last_cap > 0.0f && cap_target < last_cap * 1.05f && cap_target > last_cap * 0.95f)
                probe_ms = IMIN(probe_ms * 2, CAP_PROBE_MAX);
            else probe_ms = CAP_PROBE_MS;
            last_cap = cap_target;
            static const char *const by[] = { "unknown", "the CPU", "the GPU", "the game" };
            ph_log("autotdp: %d fps out of reach, holding %d (limit: %s)", target, (int)(cap_target + 0.5f), by[cap_by]);
            goto apply;
        }

        if (brake == 1 || brake == 2) stable_since = now;       /* the limits stay where they are */
        else if (below) {
            /* Another scene: what is being tried says nothing any more. */
            if (tr.kind != TK_NONE && ((stuck && !idle_game) || tr.mode == TR_HOLD || (sudden && now - tr.t0 < 2000))) tr_end(0, 1, now);
            else if (tr.kind != TK_NONE && sudden) tr_cancel();
            if (sudden || now - below_t >= 2000) stable_since = now;
            /* short for a second: fewer cores and a lazier CPU have to go before its clock gets dear */
            if (tr.kind == TK_NONE && !stuck && now - below_t >= 1000) {
                if (bn != 2 && dc.d && dc.cur >= dc.soft) for (int i = 0; i <= KN_EPP; i++) kn_back1(i, now);
                if (bn == 2 ? gpu_top : cpu_top) kn_back1(KN_UNC, now);
            }
            if (below_n >= 2 && (!stuck || idle_game)) idle_game = !steer(now, &f, eff, low, cs_, gs, 1 + sudden);
        } else if (now - game_t >= 1200 && now - load_end >= LOOK_MS) steer(now, &f, eff, f.fps, cs_, gs, 0);

        epp_brake(now, f.fps, bn != 2 && dc.d && dc.cur >= dc.ceil && at_tdp() <= 0 && f.fps < (float)target * 0.99f);
        int quiet = !brake && now - IMAX(stable_since, roam_t) >= 4000;
        /* near the target, or at the lowest there is */
        if (quiet && cap_target <= 0.0f && tr.kind == TK_NONE && now - game_t > 60000 && now - memo_t > 60000 && avg < eff * 1.06f) {
            memo_t = now;
            memo_put(exe, target);
        }
        if (tr.kind != TK_NONE) tr_step(now, f.low1);
        else if (quiet && !below && !kn_again(now) && !unc_anew(now)) search(now, &f, cs_, gs, cmax, cavg);
        /* nothing to do but to follow the scene */
        look_ms = quiet && !below && tr.kind == TK_NONE && now - roam_t > 10000 && !kn_due(now) ? 1000 : 250;

    apply:
        /* Windows may set the CPU's cap anew (CPPC) when a power setting becomes active */
        dom_apply(&dc, force || (kn_t && now - kn_t >= COMMIT_MS));
        if (kn_t && now - kn_t >= COMMIT_MS) kn_t = 0;
        dom_apply(&dg, force);
        tdp_hold(1);
        kn_apply(1, force);
        publish(now, (int)((cap_target > 0.0f ? cap_target : (float)target) + 0.5f), target, f.fps, cmax, gs, bn);
        if (g_slog) log_tick(now, &f);
    }
    if (!idle) leave(exe, last_target, probe_t != 0, now - game_t < 10000, now);
    return 0;
}

/* ---------- start / stop ---------- */

/* auto.on follows every start and stop (tray, the AutoTDP button, a profile) and
   is saved like any control, into the game profile while one is active. Not while
   exiting (g_main is gone): it comes back on at the next start. */
static void show(int k, int on)
{
    if (on) ctls[k].flags &= (uint16_t)~CF_HIDDEN;
    else ctls[k].flags |= CF_HIDDEN;
}

/* without a GPU clock: what is used in its place, and what would do better */
static void nogpu_rows(int on)
{
    ph_clk *off = ph_gpu_clk_at(0), *g = gpu_side(), *t = ph_tdp_clk();
    int no = on && (!g || g == t);
    show(K_NOGPU, no);
    show(K_NOGPU2, no && (!g || g->rated || (off && off->off)));
}

static void limits_follow(void);

/* on the main thread, once what changes with a profile or a held slider has come to rest */
static void CALLBACK follow_timer(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    (void)m; (void)t;
    KillTimer(h, id);
    if (!g_main) return;
    target_def(hz_now);
    limits_follow();
    display_follow(running ? target_fixed() : 0);
}

static void follow_soon(void) { if (g_main) SetTimer(g_main, TM_FOLLOW, 600, follow_timer); }

static void notify(int on)
{
    show(K_POWER, on);
    show(K_KEEP, on);
    if (!on) { show(K_HINT, 0); show(K_EASIER, 0); }
    nogpu_rows(on);
    follow_soon();
    if (g_main && IsWindow(g_main)) {
        ctls[K_ON].val = on;
        ctls[K_ON].active = 1;
        ctls[K_ON].dirty = 1;
        cfg_mark_dirty();
        PostMessageW(g_main, WM_PH_REFRESH, 0, 0);
    }
}

/* AutoTDP is off and there may be a cap that a driver would not take off (caps_off):
   again, less and less often, until it is gone */
static void CALLBACK caps_timer(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    (void)m; (void)t;
    KillTimer(h, id);
    if (!g_main || running || !(dc.touched | dg.touched)) return;   /* closed, or the worker does it */
    EnterCriticalSection(&op);
    int left = dom_release(&dc) | dom_release(&dg);
    LeaveCriticalSection(&op);
    if (left) {
        SetTimer(h, id, (UINT)IMIN(2000 * IMAX(dc.failed, dg.failed), 60000), caps_timer);
        return;
    }
    ph_log("autotdp: the clock limits are gone now");
    for (int k = K_CPUMAX; k <= K_GPUMAX; k++)      /* the user's own went with it */
        if (ctls[k].active && ctls[k].val > 0) ph_ctl_apply(&ctls[k], ctls[k].val);
}

/* A driver may refuse just now: a few tries, more when the app closes, as there is no later
   then but the backends' own shutdown. */
static void caps_off(void)
{
    for (int i = 0;; i++) {
        dc.failed = dg.failed = 0;
        if (!(dom_release(&dc) | dom_release(&dg))) return;
        if (i == (g_main ? 2 : 10)) break;
        Sleep(100);
    }
    ph_log("autotdp: the driver keeps a clock limit");
    if (g_main) SetTimer(g_main, TM_CAPS, 2000, caps_timer);
}

static void dom_start(dom *x, ph_clk *d)
{
    int left = x->touched && x->d == d;
    memset(x, 0, sizeof *x);
    x->d = dom_usable(d) ? d : NULL;
    x->applied = -1;
    x->touched = left;
}

static int start_locked(void)
{
    if (running) return 0;
    sync_cfg();
    dom_start(&dc, ph_cpu_clk());
    dom_start(&dg, gpu_side());
    if (!dc.d && !dg.d) {
        ph_log("autotdp: no clock domains");
        return -1;
    }
    if (dc.d) dom_limits(&dc, g_auto.cpu_floor_mhz, g_auto.cpu_ceil_mhz);
    if (dg.d) dom_limits(&dg, g_auto.gpu_floor_mhz, g_auto.gpu_ceil_mhz);
    if (!stop_ev) stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!stop_ev) return -1;
    ResetEvent(stop_ev);

    deaf = NULL;
    kn_setup();
    memset(&tr, 0, sizeof tr);
    cap_target = 0.0f;
    probe_t = 0;
    rr = KN_UNC;
    last_change = ph_ms();
    pw_n = pw_i = 0;
    pw_t = sys_t = 0;
    sys_prev = -1;
    sys_upd = 0;
    act[0] = act[1] = -1;
    act_n = act_i = 0;
    act_t = 0;
    park_up = 0;
    cpu_primed = 0;
    log_tdp = ph_tdp_ctl();
    log_t = 0;
    logging = 0;
    LK();
    memset(&st, 0, sizeof st);
    st.running = 1;
    st.cpu_util = st.gpu_util = st.power_mw = st.cores_on = st.epp = st.cores_c[0] = st.cores_c[1] = st.unc_mhz = -1;
    UL();
    fps_start();
    InterlockedExchange(&running, 1);
    thr = CreateThread(NULL, 64 * 1024, worker, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!thr) {
        InterlockedExchange(&running, 0);
        LK();
        st.running = 0;
        UL();
        return -1;
    }
    ph_log("autotdp: started (cpu %ls, gpu %ls, cores %d+%d, epp mode %d)", dc.d ? dc.d->name : L"-",
           dg.d ? dg.d->name : L"-", kn[KN_CORE1].n, kn[KN_CORE0].n, g_auto.epp_mode);
    notify(1);
    return 0;
}

int autotdp_start(void)
{
    if (testclk_running()) return -1;       /* the clocks are its */
    /* without a frame rate it would only hold the clocks at full and lock their rows; a
       service that does not answer yet may still come */
    if (!running && !fps_status()) { ui_toast(L"AutoTDP needs PresentMon: see Plugins"); return -1; }
    InitOnceExecuteOnce(&cs_once, cs_init, NULL, NULL);
    EnterCriticalSection(&op);
    int r = start_locked();
    LeaveCriticalSection(&op);
    return r;
}

/* A fixed clock has no way back but sleep: it stays high, on battery less so, and a game with a frame
   limit then takes more power than it did before AutoTDP. */
static void fixed_left(void)
{
    static int said;
    if (!dg.d || !dg.d->fixed || !dg.d->reset || said || !g_main) return;
    said = 1;
    ph_log("autotdp: the iGPU stays at a fixed clock until sleep or a restart");
    ui_toast(L"iGPU at a fixed clock until sleep or restart");
}

void autotdp_stop(void)
{
    InitOnceExecuteOnce(&cs_once, cs_init, NULL, NULL);
    EnterCriticalSection(&op);
    if (!running) { caps_off(); LeaveCriticalSection(&op); return; }
    if (thr) {
        SetEvent(stop_ev);
        WaitForSingleObject(thr, INFINITE);
        CloseHandle(thr);
        thr = NULL;
    }
    int moved_g = dg.touched;
    tdp_hold(0);
    caps_off();
    kn_restore();
    if (logging) { slog_close(); logging = 0; }   /* the worker has stopped: its file is ours */
    InterlockedExchange(&running, 0);
    LK();
    memset(&st, 0, sizeof st);
    UL();
    wp_commit();
    LeaveCriticalSection(&op);
    for (int i = 0, n = ph_ctl_count(); i < n && !running; i++) {
        ph_ctl *k = ph_ctl_at(i);
        if (k && k->key && k->active && (k->flags & CF_AUTOTDP) && !(k->flags & CF_HIDDEN) && k->set)
            ph_ctl_apply(k, k->val);
    }
    wp_commit();
    if (!running && !ui_visible()) fps_stop();
    ph_log("autotdp: stopped");
    if (moved_g) fixed_left();
    notify(0);
}

/* Crash path. autotdp_stop would wait forever if the worker is the thread that
   crashed (it sits in the crash filter), and it re-applies user values through
   callbacks that may be what crashed. The worker only has to stop: the backends
   take off its caps with everything else they changed. */
void autotdp_crash_release(DWORD crashed_tid)
{
    if (!running) return;
    if (stop_ev) SetEvent(stop_ev);
    if (thr && GetThreadId(thr) != crashed_tid) WaitForSingleObject(thr, 500);
    InterlockedExchange(&running, 0);
}

int autotdp_running(void) { return running != 0; }

void autotdp_resume(void) { InterlockedExchange(&poke, 1); }

void autotdp_state(ph_auto_state *s)
{
    LK();
    *s = st;
    s->running = running != 0;
    UL();
}

/* ---------- what the UI shows of it ---------- */

static int key_is(const ph_ctl *c, const char *k) { return c->key && !strcmp(c->key, k); }

static int epp_row(const ph_ctl *c) { return key_is(c, "power.epp") || key_is(c, "cpu.epp_p") || key_is(c, "cpu.epp_e"); }

/* the core parking rows, by kind of core (1 = P), -1 for any other */
static int core_row(const ph_ctl *c)
{
    if (key_is(c, "cpu.cores_p") || key_is(c, "cpu.parkmin_p")) return 1;
    if (key_is(c, "cpu.cores_e") || key_is(c, "cpu.cores") || key_is(c, "cpu.parkmin")) return 0;
    return -1;
}

/* AutoTDP holds this setting now: the UI locks it and profiles leave it alone. Its
   clocks always; EPP unless it is left to Windows; the cores of a kind only while
   AutoTDP looks for the fewest of them. */
int autotdp_owns(const ph_ctl *c)
{
    if (!running || !c || !(c->flags & CF_AUTOTDP)) return 0;
    if (epp_row(c)) return g_auto.epp_mode != EPP_LEAVE;
    if (key_is(c, "cpu.uncmax")) {
        LK();
        int u = st.unc_mhz >= 0;
        UL();
        return u;
    }
    int k = core_row(c);
    if (k < 0) return 1;
    LK();
    int on = st.cores_c[k] >= 0;
    UL();
    return on;
}

int autotdp_live(const ph_ctl *c, int32_t *out)
{
    if (!autotdp_owns(c)) return 0;
    ph_auto_state s;
    autotdp_state(&s);
    int v = -1, kind = TK_NONE, k = core_row(c);
    if (key_is(c, "auto.cpumax")) { v = s.cpu_mhz > 0 ? s.cpu_mhz : -1; }
    else if (key_is(c, "auto.gpumax")) { v = s.gpu_mhz > 0 ? s.gpu_mhz : -1; }
    else if (epp_row(c)) { v = s.epp; kind = TK_EPP; }
    else if (key_is(c, "cpu.uncmax")) { v = s.unc_mhz > 0 ? s.unc_mhz : -1; kind = TK_UNC; }
    else if (k >= 0 && strncmp(c->key, "cpu.cores", 9) == 0) { v = s.cores_c[k]; kind = k ? TK_CORE1 : TK_CORE0; }
    if (v < 0) return 0;
    *out = v;
    return s.fps > 0.0f && kind && (s.trial == kind || s.trial == TK_ALL) ? 2 : 1;
}

/* ---------- control callbacks ---------- */

static int gpu_sel;

static int set_on(ph_ctl *c, int32_t v)
{
    (void)c;
    if (v) return autotdp_start();
    autotdp_stop();
    return 0;
}

static int get_on(ph_ctl *c, int32_t *out) { (void)c; *out = autotdp_running(); return 0; }

static int set_store(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }

static int set_target(ph_ctl *c, int32_t v)
{
    (void)c;
    show(K_FPS, v == TG_CUSTOM);
    follow_soon();
    return 0;
}

static int set_fps(ph_ctl *c, int32_t v)
{
    /* moved while it showed the target of somebody who never picked one: now they did */
    if (!target_own() && v != c->val) cfg_dc_edit(&ctls[K_TARGET], cfg_dc_in(), TG_CUSTOM);
    follow_soon();
    return 0;
}

static int ease_to;                 /* what the button says */

/* out of reach: the next lower target, by one press */
static int set_easier(ph_ctl *c, int32_t v)
{
    int i = 0;
    (void)c; (void)v;
    if (!ease_to) return 0;
    while (i < PH_ARRAY(tg_num) && tg_num[i] != ease_to) i++;
    if (i == PH_ARRAY(tg_num)) cfg_dc_edit(&ctls[K_FPS], cfg_dc_in(), ease_to);
    int r = cfg_dc_edit(&ctls[K_TARGET], cfg_dc_in(), i < PH_ARRAY(tg_num) ? TG_NUM + i : TG_CUSTOM);
    cfg_mark_dirty();
    ui_refresh();
    return r;
}

/* The CPU (0) or GPU (1) max clock is what the row below set, and nobody has changed it since. What was
   there before is kept beside that number, for the way back. */
static int kept(int i)
{
    const ph_ctl *k = &ctls[i ? K_GPUMAX : K_CPUMAX], *w = &ctls[i ? K_WASGPU : K_WASCPU];
    return k->active && w->active && k->val == w->val >> 16;
}

/* What AutoTDP found becomes the most that it may use, in this profile: it still goes lower in a
   lighter scene. The same row takes that back, and only that. */
static int set_keep(ph_ctl *c, int32_t v)
{
    ph_auto_state s;
    int off = kept(0) || kept(1), in = cfg_dc_in();
    (void)c; (void)v;
    autotdp_state(&s);
    int at[2] = { s.cpu_mhz, s.gpu_mhz };
    if (!off && (s.fps <= 0.0f || (at[0] <= 0 && at[1] <= 0))) { ui_toast(L"Only while AutoTDP holds a game"); return -1; }
    for (int i = 0; i < 2; i++) {
        ph_ctl *k = &ctls[i ? K_GPUMAX : K_CPUMAX], *w = &ctls[i ? K_WASGPU : K_WASCPU];
        int was = k->active ? k->val : 0;
        if (k->flags & CF_HIDDEN) continue;
        if (off && kept(i)) {
            was = w->val & 0xFFFF;
            if (was) cfg_dc_edit(k, in, was);
            else cfg_dc_clear(k, in && k->dc);
            cfg_dc_clear(w, in && w->dc);
        } else if (!off && at[i] > 0) {
            /* a sweet spot of Test clocks is no limit for AutoTDP, so it is none for what AutoTDP found */
            cfg_dc_edit(k, in, less((at[i] + k->step - 1) / k->step * k->step, i && testclk_sweet(was) ? 0 : was));
            cfg_dc_edit(w, in, k->val << 16 | was);
        }
    }
    cfg_mark_dirty();
    ui_refresh();
    return 0;
}

static int cap_clk(ph_clk *d, int32_t v)
{
    if (!d) return -1;
    if (v <= 0) return d->reset ? d->reset(d) : 0;
    v = PH_CLAMP(v, d->min_mhz, d->max_mhz);
    return d->set_max(d, v);
}

static int set_cpumax(ph_ctl *c, int32_t v)
{
    (void)c;
    if (running) return 0;
    return cap_clk(ph_cpu_clk(), v);
}

static int set_gpumax(ph_ctl *c, int32_t v)
{
    (void)c;
    if (running) return 0;
    return cap_clk(ph_gpu_clk(), v);
}

static void gpu_ranges(ph_clk *d)
{
    ph_ctl *m = &ctls[K_GPUMAX];
    if (!d) return;
    m->max = d->max_mhz;
    m->step = d->step_mhz > 0 ? d->step_mhz : 50;
    if (m->val > m->max) m->val = m->max;
}

/* auto.gpudomain is an index into a list sorted by priority, which a plugin with
   a higher one shifts; the name is saved too and wins when it is still there */
#define GPUDOM_NAME "auto.gpudomain_name"

static int set_gpudom(ph_ctl *c, int32_t v)
{
    (void)c;
    if (v < 0 || v >= ph_gpu_clk_count()) return -1;
    if (v == gpu_sel) return 0;
    ph_clk *old = ph_gpu_clk();
    ph_ctl *m = &ctls[K_GPUMAX];
    if (!running && m->active && m->val > 0 && old && old->reset) old->reset(old);
    ph_select_gpu_clk(v);
    gpu_sel = v;
    ph_clk *nw = ph_gpu_clk();
    gpu_ranges(nw);
    if (!running && m->active && m->val > 0) cap_clk(nw, m->val);
    /* by name too, so another domain added later does not shift the choice; a name
       that cannot be stored must not leave an older one behind */
    char name[256];
    int ok = nw && nw->name && WideCharToMultiByte(CP_UTF8, 0, nw->name, -1, name, sizeof name, NULL, NULL);
    cfg_set_str("global", GPUDOM_NAME, ok ? name : NULL);
    limits_follow();
    nogpu_rows(running);
    return 0;
}

/* The floor and ceiling of the GPU clock belong to one GPU: each has its own pair, kept under its
   name while another one is in use. */
static wchar_t lim_of[64];          /* whose they are now */

static void limits_follow(void) { if (!testclk_running()) autotdp_limits_of_gpu(); }

void autotdp_limits_of_gpu(void)
{
    ph_clk *g = ph_gpu_clk();
    char key[300], nm[256], v[32];
    if (!dom_usable(g) || !g->name || !g->name[0]) return;
    wchar_t to[PH_ARRAY(lim_of)];
    lstrcpynW(to, g->name, PH_ARRAY(to));
    if (!lim_of[0] && (!cfg_get_str("global", "auto.gpulim", nm, sizeof nm) || !nm[0] ||
                       !MultiByteToWideChar(CP_UTF8, 0, nm, -1, lim_of, PH_ARRAY(lim_of))))
        lstrcpynW(lim_of, to, PH_ARRAY(lim_of));        /* from a version with one pair for all */
    ph_ctl *r[2] = { &ctls[K_GPUFLOOR], &ctls[K_GPUCEIL] };
    if (!WideCharToMultiByte(CP_UTF8, 0, to, -1, nm, sizeof nm, NULL, NULL)) return;
    if (lstrcmpW(lim_of, to)) {
        char old[256];
        if (WideCharToMultiByte(CP_UTF8, 0, lim_of, -1, old, sizeof old, NULL, NULL)) {
            ph_snprintf(key, sizeof key, "auto.gpulim@%s", old);
            ph_snprintf(v, sizeof v, "%d %d", r[0]->active ? r[0]->val : 0, r[1]->active ? r[1]->val : 0);
            cfg_set_str("global", key, v);
        }
        int lim[2] = { 0, 0 }, i = 0;
        ph_snprintf(key, sizeof key, "auto.gpulim@%s", nm);
        if (cfg_get_str("global", key, v, sizeof v))
            for (const char *c = v; *c; c++) {
                if (*c == ' ') { if (++i > 1) break; }
                else if (*c >= '0' && *c <= '9' && lim[i] < 100000) lim[i] = lim[i] * 10 + *c - '0';
            }
        for (i = 0; i < 2; i++) {
            r[i]->val = PH_CLAMP(lim[i], 0, r[i]->max);
            r[i]->active = lim[i] > 0;
            r[i]->dirty = 1;
        }
        lstrcpynW(lim_of, to, PH_ARRAY(lim_of));
        ph_log("autotdp: the limits of %ls", to);
        cfg_mark_dirty();
        ui_refresh();
    }
    char was[256];
    if (!cfg_get_str("global", "auto.gpulim", was, sizeof was) || strcmp(was, nm)) cfg_set_str("global", "auto.gpulim", nm);
}

int autotdp_cfg_loaded(void)
{
    /* what the chip can do is the same in every game */
    static const int rail[] = { K_CPUFLOOR, K_CPUCEIL, K_GPUFLOOR, K_GPUCEIL, K_UNCFLOOR, K_UNCCEIL };
    int gone = 0;
    for (int i = 0; i < PH_ARRAY(rail); i++) gone += cfg_drop_sets(ctls[rail[i]].key);
    if (gone) ph_log("autotdp: %d floors and ceilings kept per game or for battery are gone, the plain ones hold everywhere", gone);
    memo_load();
    target_def(hz_now);
    show(K_FPS, V(K_TARGET) == TG_CUSTOM);
    follow_soon();
    ph_ctl *c = &ctls[K_GPUDOM];
    char name[256];
    wchar_t w[128];
    if (!c->active || !cfg_get_str("global", GPUDOM_NAME, name, sizeof name) || !name[0] ||
        !MultiByteToWideChar(CP_UTF8, 0, name, -1, w, PH_ARRAY(w)))
        return gone;
    /* the saved index still names it (two domains can share a name) */
    ph_clk *at = ph_gpu_clk_at(c->val);
    if (at && at->name && !lstrcmpW(at->name, w)) return gone;
    for (int i = 0; i < ph_gpu_clk_count(); i++) {
        ph_clk *d = ph_gpu_clk_at(i);
        if (d->name && !lstrcmpW(d->name, w)) { c->val = i; break; }
    }
    return gone;
}

static void fmt_fps(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"%d FPS", v);
}

static void fmt_ms(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"%d.%d s", v / 1000, (v % 1000) / 100);
}

static void fmt_lvl(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    static const wchar_t *const nm[] = { L"Gentle", L"Low", L"Medium", L"High", L"Max" };
    (void)c;
    lstrcpynW(b, nm[PH_CLAMP(v, 1, 5) - 1], n);
}

static void fmt_status(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    ph_auto_state s;
    autotdp_state(&s);
    int pm = fps_status();
    const wchar_t *pmmsg = pm == 0 ? L"PresentMon not installed (no FPS)" : pm == 1 ? L"PresentMon service not reachable" : NULL;
    if (!s.running) {
        if (!dom_usable(ph_cpu_clk()) && !gpu_side()) lstrcpynW(b, L"Off - no CPU/GPU clock control found", n);
        else if (pmmsg) ph_swprintf(b, n, L"Off - %s", pmmsg);
        else lstrcpynW(b, L"Off", n);
        return;
    }
    if (s.fps <= 0.0f) {
        ph_fps f;
        int window = !pmmsg && fps_sample(&f) && !f.game && f.fps > 0.5f;
        lstrcpynW(b, pmmsg ? pmmsg : window ? L"In a window: save a profile to tune it" : L"Waiting for game", n);
        return;
    }
    /* limits, not what the parts run at: they clock lower whenever they can */
    wchar_t t[40];
    int fps = (int)(s.fps + 0.5f), by = s.limit & 3;
    if (by && !s.clk_fail) {
        if (s.limit & 4) ph_swprintf(b, n, L"%d FPS, the %s holds it back", fps, s.turbo == 1 ? L"turbo limit" : s.turbo ? by == BY_CPU ? L"CPU max clock" : L"GPU max clock" : by == BY_CPU ? L"CPU ceiling" : L"GPU ceiling");
        else if (by == BY_GAME) ph_swprintf(b, n, L"%d FPS, the game's own limit", fps);
        else ph_swprintf(b, n, L"%d FPS, %d is out of reach", fps, s.asked);
        return;
    }
    if (s.clk_fail) ph_swprintf(t, PH_ARRAY(t), L"%s cannot be set", s.clk_fail & 1 ? L"CPU clock" : gpu_side() == ph_tdp_clk() ? L"TDP" : L"GPU clock");
    else if (s.tdp_mw && s.cpu_mhz) ph_swprintf(t, PH_ARRAY(t), L"max CPU %d, TDP %d W", s.cpu_mhz, (s.tdp_mw + 500) / 1000);
    else if (s.tdp_mw) ph_swprintf(t, PH_ARRAY(t), L"TDP %d W", (s.tdp_mw + 500) / 1000);
    else if (!s.gpu_mhz) ph_swprintf(t, PH_ARRAY(t), L"max CPU %d, no GPU control", s.cpu_mhz);
    else if (!s.cpu_mhz) ph_swprintf(t, PH_ARRAY(t), L"max GPU %d", s.gpu_mhz);
    else ph_swprintf(t, PH_ARRAY(t), L"max CPU %d, GPU %d", s.cpu_mhz, s.gpu_mhz);
    ph_swprintf(b, n, L"%d/%d FPS \x00B7 %s", fps, s.target, t);
}

/* under the status, while a ceiling is why the target is out of reach */
static void fmt_hint(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    ph_auto_state s;
    autotdp_state(&s);
    if (n) b[0] = 0;
    if (!(s.limit & 4)) return;
    const wchar_t *part = (s.limit & 3) == BY_CPU ? L"CPU" : L"GPU";
    if (s.turbo > 1) ph_swprintf(b, n, L"%s max clock is at %d MHz (%s page).", part, s.ceil_mhz, s.turbo == 2 ? L"Quick" : part);
    else ph_swprintf(b, n, s.turbo ? L"The turbo limit is at %d MHz (CPU page)." : (s.limit & 3) == BY_CPU ? L"AutoTDP CPU ceiling is at %d MHz (CPU page)." :
                     L"AutoTDP GPU ceiling is at %d MHz (CPU page).", s.ceil_mhz);
}

static void fmt_easier(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    ph_auto_state s;
    autotdp_state(&s);
    if (s.easier) ease_to = s.easier;
    ph_swprintf(b, n, L"Use %d FPS", ease_to);
}

static void fmt_keep(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    if (kept(0) || kept(1)) lstrcpynW(b, L"Let them go up again", n);
    else if (n) b[0] = 0;
}

/* without a GPU clock a game above the target keeps the GPU at full speed, which nothing here can change */
static void fmt_nogpu(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)v;
    ph_ctl *frtc = ph_ctl_find("radeon.frtc"), *r;
    ph_clk *off = ph_gpu_clk_at(0);
    ph_clk *tdp = gpu_side();
    if (tdp && c == &ctls[K_NOGPU]) {
        lstrcpynW(b, L"No GPU clock control: AutoTDP lowers the TDP.", n);
        return;
    }
    if (tdp && tdp->rated) {
        ph_swprintf(b, n, L"TDP counted as %d W. Set your own to change it.", tdp->max_mhz / 1000);
        return;
    }
    /* a chip that does not tell its TDP, and nobody set one */
    if (!tdp && c == &ctls[K_NOGPU2] && (r = ph_ctl_find("cpu.tdp")) && !(r->flags & CF_HIDDEN) && !r->active) {
        lstrcpynW(b, L"Set a TDP: then AutoTDP lowers that too.", n);
        return;
    }
    if (off && off->off) {
        lstrcpynW(b, c == &ctls[K_NOGPU] ? L"No GPU clock control yet: only the CPU is slowed." :
                     L"Run Test clocks, or turn on iGPU clock control (GPU).", n);
        return;
    }
    lstrcpynW(b, c == &ctls[K_NOGPU] ? L"No GPU clock control here: only the CPU is slowed." :
              frtc && !(frtc->flags & CF_HIDDEN) ? L"Limit FPS in the game or by Radeon's Frame rate target." :
              L"To save GPU power, limit FPS in the game.", n);
}

static void cat(wchar_t *b, int n, const wchar_t *s)
{
    int k = lstrlenW(b);
    if (k && k < n - 1) { lstrcpynW(b + k, L" \x00B7 ", n - k); k = lstrlenW(b); }
    if (k < n - 1) lstrcpynW(b + k, s, n - k);
}

/* what it draws, what it has set and what it tries: "9.8 W · trying 6/8 cores · EPP 20" (or
   "trying CPU" for its clock, else the part that is the limit). It must fit beside its label
   (texts_fit in tests/autotdp_sim.c). */
static void fmt_power(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    ph_auto_state s;
    wchar_t t[48];
    autotdp_state(&s);
    if (n < 1) return;
    b[0] = 0;
    if (!s.running || s.fps <= 0.0f) { lstrcpynW(b, L"--", n); return; }
    if (s.power_mw >= 0) {
        if (s.power_mw < 100000) ph_swprintf(t, PH_ARRAY(t), L"%d.%d W", s.power_mw / 1000, s.power_mw % 1000 / 100);
        else ph_swprintf(t, PH_ARRAY(t), L"%d W", s.power_mw / 1000);
        cat(b, n, t);
    }
    if (s.cores_max > 0) {
        ph_swprintf(t, PH_ARRAY(t), L"%s%d/%d cores", s.trial == TK_CORE0 || s.trial == TK_CORE1 ? L"trying " : L"",
                    s.cores_on >= 0 ? s.cores_on : s.cores, s.cores_max);
        cat(b, n, t);
    }
    if (s.epp >= 0) {
        ph_swprintf(t, PH_ARRAY(t), L"%sEPP %d", s.trial == TK_EPP ? L"trying " : L"", s.epp);
        cat(b, n, t);
    }
    if (s.trial == TK_UNC) cat(b, n, L"trying uncore");
    else if (!s.trial && s.bottleneck) cat(b, n, s.bottleneck == 2 ? L"GPU-bound" : L"CPU-bound");
    if (!b[0]) lstrcpynW(b, L"No power reading", n);
}

/* the numbers after the others, as the place in the list is what is saved */
static const wchar_t *const target_ch[] = { L"Refresh rate", L"Half refresh", L"Custom", L"30 FPS", L"40 FPS", L"60 FPS", NULL };
static const uint8_t target_sh[] = { TG_NUM, TG_NUM + 1, TG_NUM + 2, TG_HALF, TG_RATE, TG_CUSTOM };
static const wchar_t *const epp_ch[] = { L"Windows", L"0 (costs power)", L"Tune for power", NULL };
static const wchar_t *gpu_ch[9];

#define QK (CF_PROFILE)
#define TUNE (CF_ADVANCED | CF_PROFILE)
#define RAIL CF_ADVANCED                /* what the chip can do is the same in every game */

static ph_ctl ctls[K_COUNT] = {
    [K_ON] = { .key = "auto.on", .label = L"AutoTDP", .type = CT_TOGGLE, .page = PG_QUICK, .order = 1,
               .flags = CF_PROFILE, .set = set_on, .get = get_on, .fmt = fmt_onoff },
    [K_TARGET] = { .key = "auto.target", .label = L"Target", .type = CT_CHOICE, .page = PG_QUICK, .order = 2,
                   .flags = QK, .choices = target_ch, .shown = target_sh, .set = set_target },
    [K_FPS] = { .key = "auto.fps", .label = L"Target FPS", .type = CT_SLIDER, .page = PG_QUICK, .order = 3,
                .flags = QK | CF_HIDDEN, .min = 20, .max = 240, .step = 1, .def = 60, .unit = L"FPS",
                .fmt = fmt_fps, .set = set_fps },
    [K_STATUS] = { .key = NULL, .label = L"Status", .type = CT_INFO, .page = PG_QUICK, .order = 4,
                   .fmt = fmt_status },
    [K_HINT] = { .key = NULL, .label = L"", .type = CT_STATUS, .page = PG_QUICK, .order = 4,
                 .flags = CF_HIDDEN, .fmt = fmt_hint },
    [K_EASIER] = { .key = NULL, .label = L"Out of reach", .type = CT_ACTION, .page = PG_QUICK, .order = 4,
                   .flags = CF_HIDDEN, .fmt = fmt_easier, .set = set_easier },
    [K_POWER] = { .key = NULL, .label = L"Power use", .type = CT_INFO, .page = PG_QUICK, .order = 5,
                  .flags = CF_HIDDEN, .fmt = fmt_power },
    [K_NOGPU] = { .key = NULL, .label = L"", .type = CT_STATUS, .page = PG_QUICK, .order = 6,
                  .flags = CF_HIDDEN, .fmt = fmt_nogpu },
    [K_NOGPU2] = { .key = NULL, .label = L"", .type = CT_STATUS, .page = PG_QUICK, .order = 7,
                   .flags = CF_HIDDEN, .fmt = fmt_nogpu },
    [K_KEEP] = { .key = "auto.keep", .label = L"Keep these clocks", .type = CT_ACTION, .page = PG_QUICK, .order = 29,
                 .flags = CF_HIDDEN | CF_NOSAVE, .fmt = fmt_keep, .set = set_keep },
    [K_CPUMAX] = { .key = "auto.cpumax", .label = L"CPU max clock", .type = CT_SLIDER, .page = PG_QUICK, .order = 30,
                   .flags = CF_AUTOTDP | CF_PROFILE | CF_REAPPLY, .min = 0, .step = 100, .def = 0, .unit = L"MHz",
                   .fmt = fmt_mhz, .set = set_cpumax },
    [K_GPUMAX] = { .key = "auto.gpumax", .label = L"GPU max clock", .type = CT_SLIDER, .page = PG_QUICK, .order = 40,
                   .flags = CF_AUTOTDP | CF_PROFILE | CF_REAPPLY, .min = 0, .step = 50, .def = 0, .unit = L"MHz",
                   .fmt = fmt_mhz, .set = set_gpumax },
    /* never shown: what Keep these clocks set, and in the lower half what was there before */
    [K_WASCPU] = { .key = "auto.keptcpu", .label = L"", .type = CT_SLIDER, .page = PG_SETTINGS, .order = 30, .flags = CF_HIDDEN | CF_PROFILE,
                   .max = 0x7FFFFFFF, .set = set_store },
    [K_WASGPU] = { .key = "auto.keptgpu", .label = L"", .type = CT_SLIDER, .page = PG_SETTINGS, .order = 30, .flags = CF_HIDDEN | CF_PROFILE,
                   .max = 0x7FFFFFFF, .set = set_store },
    [K_GPUDOM] = { .key = "auto.gpudomain", .label = L"GPU to control", .type = CT_CHOICE, .page = PG_QUICK,
                   .order = 41, .choices = gpu_ch, .set = set_gpudom },

    [K_HDR] = { .key = NULL, .label = L"AutoTDP tuning", .type = CT_HEADER, .page = PG_CPU, .order = 400,
                .flags = CF_ADVANCED },
    [K_TOL] = { .key = "auto.tolerance", .label = L"FPS tolerance", .type = CT_SLIDER, .page = PG_CPU, .order = 401,
                .flags = TUNE, .min = 1, .max = 15, .step = 1, .def = 3, .unit = L"%", .fmt = fmt_pct, .set = set_store },
    [K_RAISE] = { .key = "auto.raise", .label = L"How fast clocks rise", .type = CT_SLIDER, .page = PG_CPU,
                  .order = 402, .flags = TUNE, .min = 1, .max = 5, .step = 1, .def = 3, .fmt = fmt_lvl, .set = set_store },
    [K_LOWER] = { .key = "auto.lower", .label = L"How fast clocks fall", .type = CT_SLIDER, .page = PG_CPU,
                  .order = 403, .flags = TUNE, .min = 1, .max = 5, .step = 1, .def = 2, .fmt = fmt_lvl, .set = set_store },
    [K_SETTLE] = { .key = "auto.settle", .label = L"Wait before going lower", .type = CT_SLIDER, .page = PG_CPU, .order = 404,
                   .flags = TUNE, .min = 500, .max = 10000, .step = 250, .def = 2000, .fmt = fmt_ms, .set = set_store },
    [K_CPUFLOOR] = { .key = "auto.cpufloor", .label = L"AutoTDP CPU floor", .type = CT_SLIDER, .page = PG_CPU,
                     .order = 405, .flags = RAIL, .min = 0, .step = 100, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_CPUCEIL] = { .key = "auto.cpuceil", .label = L"AutoTDP CPU ceiling", .type = CT_SLIDER, .page = PG_CPU,
                    .order = 406, .flags = RAIL, .min = 0, .step = 100, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_GPUFLOOR] = { .key = "auto.gpufloor", .label = L"AutoTDP GPU floor", .type = CT_SLIDER, .page = PG_CPU,
                     .order = 407, .flags = RAIL, .min = 0, .step = 50, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_GPUCEIL] = { .key = "auto.gpuceil", .label = L"AutoTDP GPU ceiling", .type = CT_SLIDER, .page = PG_CPU,
                    .order = 408, .flags = RAIL, .min = 0, .step = 50, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_UNCFLOOR] = { .key = "auto.uncfloor", .label = L"AutoTDP uncore floor", .type = CT_SLIDER, .page = PG_CPU,
                     .order = 411, .flags = RAIL, .min = 0, .step = 100, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_UNCCEIL] = { .key = "auto.uncceil", .label = L"AutoTDP uncore ceiling", .type = CT_SLIDER, .page = PG_CPU,
                    .order = 412, .flags = RAIL, .min = 0, .step = 100, .unit = L"MHz", .fmt = fmt_mhz, .set = set_store },
    [K_CORES] = { .key = "auto.cores", .label = L"Find the fewest cores", .type = CT_TOGGLE, .page = PG_CPU,
                  .order = 409, .flags = TUNE, .def = 1, .fmt = fmt_onoff, .set = set_store },
    [K_EPP] = { .key = "auto.epp0", .label = L"EPP while AutoTDP runs", .type = CT_CHOICE, .page = PG_CPU,
                .order = 410, .flags = CF_ADVANCED, .def = EPP_TUNE, .choices = epp_ch, .set = set_store },
    [K_UNC] = { .key = "auto.unc", .label = L"Find the lowest uncore clock", .type = CT_TOGGLE, .page = PG_CPU,
                .order = 413, .flags = TUNE, .def = 1, .fmt = fmt_onoff, .set = set_store },
};

/* the rows of the GPU clock follow the domain in use, which a chip may have only once the user allows it */
static void gpu_rows(void)
{
    ph_clk *g = ph_gpu_clk();
    int on = dom_usable(g);
    show(K_GPUMAX, on);
    show(K_GPUFLOOR, on);
    show(K_GPUCEIL, on);
    gpu_ranges(g);
}

void autotdp_clks_changed(void)
{
    if (!ctls[K_GPUMAX].max) return;        /* not registered yet */
    gpu_rows();
    if (running) nogpu_rows(1);
    follow_soon();
    ui_refresh();
}

void autotdp_register_ctls(void)
{
    InitOnceExecuteOnce(&cs_once, cs_init, NULL, NULL);
    ph_clk *c = ph_cpu_clk();
    int ng = ph_gpu_clk_count(), gmax = 0, gstep = 50;
    if (ng > PH_ARRAY(gpu_ch) - 1) ng = PH_ARRAY(gpu_ch) - 1;
    for (int i = 0; i < ng; i++) {
        ph_clk *g = ph_gpu_clk_at(i);
        gpu_ch[i] = g->name ? g->name : L"GPU";
        if (g->max_mhz > gmax) { gmax = g->max_mhz; gstep = g->step_mhz > 0 ? g->step_mhz : 50; }
    }
    gpu_ch[ng] = NULL;

    if (dom_usable(c)) {
        int st_ = c->step_mhz > 0 ? c->step_mhz : 100;
        ph_ctl *k[] = { &ctls[K_CPUMAX], &ctls[K_CPUFLOOR], &ctls[K_CPUCEIL] };
        for (int i = 0; i < 3; i++) { k[i]->max = c->max_mhz; k[i]->step = st_; }
    } else {
        ctls[K_CPUMAX].flags |= CF_HIDDEN;
        ctls[K_CPUFLOOR].flags |= CF_HIDDEN;
        ctls[K_CPUCEIL].flags |= CF_HIDDEN;
        ctls[K_CPUMAX].max = ctls[K_CPUFLOOR].max = ctls[K_CPUCEIL].max = 6000;
    }
    if (gmax > 0) {
        ph_ctl *k[] = { &ctls[K_GPUFLOOR], &ctls[K_GPUCEIL] };
        for (int i = 0; i < 2; i++) { k[i]->max = gmax; k[i]->step = gstep; }
        ctls[K_GPUMAX].max = gmax;
        gpu_rows();
    } else {
        ctls[K_GPUMAX].flags |= CF_HIDDEN;
        ctls[K_GPUFLOOR].flags |= CF_HIDDEN;
        ctls[K_GPUCEIL].flags |= CF_HIDDEN;
        ctls[K_GPUMAX].max = ctls[K_GPUFLOOR].max = ctls[K_GPUCEIL].max = 3000;
    }
    if (ng < 2) {
        ctls[K_GPUDOM].flags |= CF_HIDDEN;
        if (ng == 0) { gpu_ch[0] = L"None"; gpu_ch[1] = NULL; }
    }
    /* with two cores or fewer there is nothing to park */
    if (g_plat.ncores < 3) ctls[K_CORES].flags |= CF_HIDDEN;
    if (!g_plat.epp) ctls[K_EPP].flags |= CF_HIDDEN;
    ph_clk *u = ph_unc_clk();
    ctls[K_UNCFLOOR].max = ctls[K_UNCCEIL].max = dom_usable(u) ? u->max_mhz : 10000;
    if (!dom_usable(u)) {
        ctls[K_UNCFLOOR].flags |= CF_HIDDEN;
        ctls[K_UNCCEIL].flags |= CF_HIDDEN;
        ctls[K_UNC].flags |= CF_HIDDEN;
    }
    ctls[K_ON].flags &= (uint16_t)~CF_HIDDEN;
    ctls[K_TARGET].flags &= (uint16_t)~CF_HIDDEN;
    ctls[K_STATUS].flags &= (uint16_t)~CF_HIDDEN;
    target_def(hz_now = display_refresh());
    show(K_FPS, V(K_TARGET) == TG_CUSTOM);
    ph_register_ctls(ctls, K_COUNT);
}
