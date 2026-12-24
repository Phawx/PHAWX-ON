/* AutoTDP against a simulated handheld.

   The machine has P-cores (and E-cores on a hybrid CPU), a GPU, clock caps, Windows
   core parking and EPP. The game has a main thread, worker threads and GPU work
   per frame, all wobbling a little like a real scene. Power comes from a battery
   that updates every few seconds and from a package reading, both noisy.
   autotdp.c and fps.c (sim_fps.c) are compiled in unchanged: every frame has its own
   start, length and busy times, and the frame rate AutoTDP sees comes from fps.c's own
   windows over them. Only the operating system and PresentMon around them are fake, on
   their own clock, so ten minutes of play take a moment.

   What it does not show: how a real chip shares a power limit or rates its clocks, heat,
   real thread timing, how generated frames are really timed.

   The first 13 scenarios check that the frame rate holds, that the power ends close to the
   best the machine could do (found by trying every setting), that the core floor
   holds, that it settles instead of churning, and that every setting is back to
   Windows' own once the game quits and once AutoTDP stops. The others are what games and
   desktops do to it: stutters, loading, a package power limit, no GPU clock control,
   another program in front, a busy thread, frame limiters, a plan switch and so on, each
   with its own bounds (struct scen).

   make sim     (runs it under wine off Windows)
   autotdp_sim.exe [-v] [scenario number] */

#include "phawx.h"
#include "sim.h"
#include <powrprof.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>

static uint64_t T = 1000000, T_end, T0;
uint64_t ph_ms(void) { return T; }

static DWORD sim_wait(HANDLE h, DWORD ms);
static DWORD sim_waits(DWORD n, const HANDLE *h, BOOL all, DWORD ms);
static FARPROC sim_gpa(HMODULE m, LPCSTR name);
static HANDLE sim_thread(LPSECURITY_ATTRIBUTES a, SIZE_T s, LPTHREAD_START_ROUTINE f, LPVOID p, DWORD fl, LPDWORD id);
static BOOL sim_close(HANDLE h);
static void sim_sleep(DWORD ms);
static UINT_PTR sim_timer(HWND h, UINT_PTR id, UINT ms, TIMERPROC f);
static BOOL sim_untimer(HWND h, UINT_PTR id);
static int fake_pm;                 /* 1 = PresentMon is not installed, 2 = its service does not answer, 3 = it works */
static int sim_status(void) { return fake_pm ? fake_pm - 1 : fps_status(); }

static DWORD sim_get_plan(HKEY r, GUID **g);
static DWORD sim_plan_ac(HKEY r, const GUID *p, const GUID *sub, const GUID *g, DWORD v);
static DWORD sim_plan_dc(HKEY r, const GUID *p, const GUID *sub, const GUID *g, DWORD v);

#define PowerGetActiveScheme sim_get_plan
#define PowerWriteACValueIndex sim_plan_ac
#define PowerWriteDCValueIndex sim_plan_dc
#define WaitForSingleObject sim_wait
#define WaitForMultipleObjects sim_waits
#define GetProcAddress sim_gpa
#define CreateThread sim_thread
#define CloseHandle sim_close
#define Sleep sim_sleep
#define SetTimer sim_timer
#define KillTimer sim_untimer
#define fps_status sim_status
#include "autotdp.c"               /* from -I: src, or an older version to compare with */
#undef WaitForSingleObject
#undef WaitForMultipleObjects
#undef GetProcAddress
#undef CreateThread
#undef CloseHandle
#undef Sleep
#undef SetTimer
#undef KillTimer
#undef fps_status

static HANDLE const fake_thr = (HANDLE)(intptr_t)0x5157;

/* ---------- the rest of Phawx ON, as little as autotdp.c needs ---------- */

ph_platform g_plat;
HWND g_main;
const GUID GUID_SUB_PROCESSOR_ = { 0x54533251, 0x82be, 0x4824, { 0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00 } };

static int verbose, seed;

void ph_log(const char *fmt, ...)
{
    if (!verbose) return;
    va_list ap;
    va_start(ap, fmt);
    printf("  %7.1f  ", (double)(T - T0) / 1000.0);
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
}

int ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnwprintf(b, n, fmt, ap);
    va_end(ap);
    if (n > 0) b[n - 1] = 0;
    return r;
}

void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; lstrcpynW(b, v ? L"On" : L"Off", n); }
void fmt_pct(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; ph_swprintf(b, n, L"%d%%", v); }
void fmt_mhz(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; ph_swprintf(b, n, L"%d MHz", v); }
void ph_register_ctls(ph_ctl *c, int n) { for (int i = 0; i < n; i++) c[i].val = c[i].def; }
int ui_visible(void) { return 0; }
void ui_refresh(void) {}
int testclk_running(void) { return 0; }
void ui_toast(const wchar_t *m) { (void)m; }
void cfg_set_int(const char *s, const char *k, int v) { (void)s; (void)k; (void)v; }
void cfg_mark_dirty(void) {}
int cfg_dc_in(void) { return 0; }
int cfg_dc_edit(ph_ctl *c, int set, int32_t v) { (void)set; c->val = v; c->active = 1; return c->set ? c->set(c, v) : 0; }
void cfg_dc_clear(ph_ctl *c, int set) { (void)set; c->val = c->def; c->active = 0; }
ph_ctl *ph_tdp_ctl(void) { return NULL; }

/* the session log: rows counted, the last one kept */
volatile LONG g_slog;
static int slog_rows, slog_closed;
static int S_late(void);
static int epp_low, epp_late, no_watts;
static ph_slog_row slog_last;
static wchar_t slog_exe[64];
void slog_row(uint64_t now, const ph_slog_row *r)
{
    (void)now;
    slog_rows++;
    slog_last = *r;
    no_watts += r->power_mw < 0;
    epp_low += r->epp >= 0 && r->epp < 50;
    epp_late += r->epp >= 0 && r->epp < 50 && S_late();
    lstrcpynW(slog_exe, r->exe ? r->exe : L"", 64);
}
void slog_close(void) { slog_closed++; }
int ph_snprintf(char *b, int n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnprintf(b, (size_t)n, fmt, ap);
    va_end(ap);
    if (n > 0) b[n - 1] = 0;
    return r;
}

/* the settings file */
static struct { char key[320], v[512]; } ini[64];
static int nini;
static int ini_at(const char *s, const char *k)
{
    char t[320];
    ph_snprintf(t, sizeof t, "%s/%s", s, k);
    int i = 0;
    while (i < nini && strcmp(ini[i].key, t)) i++;
    if (i == nini) strcpy(ini[i].key, t);
    return i;
}
int cfg_get_str(const char *s, const char *k, char *o, int n)
{
    int i = ini_at(s, k);
    if (i == nini) return 0;
    lstrcpynA(o, ini[i].v, n);
    return 1;
}
int cfg_set_str(const char *s, const char *k, const char *v)
{
    int i = ini_at(s, k);
    if (i == nini) { if (nini == PH_ARRAY(ini) - 1) return -1; nini++; }
    lstrcpynA(ini[i].v, v ? v : "", sizeof ini[i].v);
    return 0;
}
void cfg_clear(const char *s)
{
    size_t n = strlen(s);
    for (int i = 0; i < nini; i++) if (!strncmp(ini[i].key, s, n) && ini[i].key[n] == '/') ini[i--] = ini[--nini];
}
int cfg_drop_sets(const char *k) { (void)k; return 0; }
static int stale_ceil;              /* the ceiling is from a test under another TDP */
static int sweet_mhz;               /* the GPU max clock that Test clocks set for play without AutoTDP */
int testclk_ceil_ok(int gpu, int mhz) { (void)gpu; (void)mhz; return !stale_ceil; }
int testclk_sweet(int mhz) { return mhz == sweet_mhz; }
static int followed = -1;
void display_follow(int fps) { followed = fps; }
int display_refresh(void) { return 60; }
void wp_park_rounds_up(void) {}
void wp_latency_hint(int off) {}
static int has_profile;
int cfg_has_profile(const wchar_t *exe) { return has_profile && !lstrcmpiW(exe, L"game.exe"); }

static int cap_cpu, cap_gpu, no_gpu, clk_broken, gpu_broken, broken_tries;

static int cpu_set_max(ph_clk *d, int mhz)
{
    (void)d;
    if (clk_broken) { broken_tries++; return -1; }
    cap_cpu = mhz;
    return 0;
}
static int cpu_reset(ph_clk *d)
{
    if (clk_broken) return -1;
    cap_cpu = d->max_mhz;
    return 0;
}
static int gpu_set_max(ph_clk *d, int mhz)
{
    (void)d;
    if (gpu_broken) return -1;
    cap_gpu = mhz;
    return 0;
}
static int gpu_reset(ph_clk *d) { return gpu_set_max(d, d->max_mhz); }
static int rest_mhz;
static int gpu_rest(ph_clk *d) { (void)d; return rest_mhz; }

static ph_clk cpu_clk = { .name = L"CPU", .min_mhz = 400, .max_mhz = 4800, .step_mhz = 100, .fine_mhz = 50, .set_max = cpu_set_max,
                          .reset = cpu_reset };
static ph_clk gpu_clk = { .name = L"GPU", .min_mhz = 300, .max_mhz = 2000, .step_mhz = 50, .fine_mhz = 25, .set_max = gpu_set_max,
                          .reset = gpu_reset, .vendor = 0x8086, .igpu = 1 };

/* a chip that ignores its fixed GPU clock */
static int gpu_deaf, gpu_refused;
static int gpu_cur(ph_clk *d, int *mhz) { *mhz = gpu_deaf ? d->max_mhz : cap_gpu; return 0; }
static int gpu_util(ph_clk *d, int *pct);
static void gpu_gone(ph_clk *d) { gpu_refused++; d->off = 1; }

/* the uncore; the machine has one only in the scenarios that say so */
#define UNC_TOP 4000
static int has_unc, cap_unc = UNC_TOP;
static int unc_set_max(ph_clk *d, int mhz) { (void)d; cap_unc = mhz; return 0; }
static int unc_reset(ph_clk *d) { cap_unc = d->max_mhz; return 0; }
static ph_clk unc_clk = { .name = L"Uncore", .min_mhz = 800, .max_mhz = UNC_TOP, .step_mhz = 100, .set_max = unc_set_max, .reset = unc_reset };
ph_clk *ph_unc_clk(void) { return has_unc ? &unc_clk : NULL; }

ph_clk *ph_cpu_clk(void) { return &cpu_clk; }
/* the TDP; AutoTDP uses it where there is no GPU clock */
static int has_tdp, cap_tdp;
static int tdp_set_max(ph_clk *d, int mw) { (void)d; cap_tdp = mw; return 0; }
static int tdp_reset(ph_clk *d) { cap_tdp = d->max_mhz; return 0; }
static ph_clk tdp_clk = { .name = L"TDP", .min_mhz = 5000, .step_mhz = 500, .fine_mhz = 250, .set_max = tdp_set_max, .reset = tdp_reset };
ph_clk *ph_tdp_clk(void) { return has_tdp ? &tdp_clk : NULL; }

/* a second GPU, only for its name */
static ph_clk gpu2_clk = { .name = L"Card", .min_mhz = 300, .max_mhz = 3000, .step_mhz = 50, .set_max = gpu_set_max };
static int gpu2;
ph_clk *ph_gpu_clk(void) { return no_gpu || gpu_clk.off ? NULL : gpu2 ? &gpu2_clk : &gpu_clk; }
int ph_gpu_clk_count(void) { return no_gpu ? 0 : 2; }
ph_clk *ph_gpu_clk_at(int i) { return no_gpu ? NULL : i ? &gpu2_clk : &gpu_clk; }
void ph_select_gpu_clk(int i) { gpu2 = i; }

/* ---------- Windows power settings ---------- */

/* two plans, each with its own values, and winpower.c's way of putting back: the value
   from before its first write, once the row that owns the write is at Default */
typedef struct { GUID g; DWORD ac, dc, oac, odc; int mod; ph_ctl *owner; } wset;
static wset ws[2][16];
static int nws[2], ws_writes, plan;
static uint64_t commit_t;           /* winpower.c makes a change active a moment later */

static int is(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof *a); }

static wset *ws_find(int p, const GUID *g)
{
    for (int i = 0; i < nws[p]; i++)
        if (is(&ws[p][i].g, g)) return &ws[p][i];
    if (nws[p] >= 16) return NULL;
    /* Windows' own: balanced EPP, parking allowed, a few cores kept */
    DWORD v = is(g, &G_EPP0) || is(g, &G_EPP1) ? (p ? 60 : 33) : is(g, &G_CPMAX0) || is(g, &G_CPMAX1) ? 100 : p ? 10 : 5;
    ws[p][nws[p]] = (wset){ *g, v, v, v, v, 0, NULL };
    return &ws[p][nws[p]++];
}

int wp_read(const GUID *sub, const GUID *set, int dc, DWORD *v)
{
    (void)sub;
    wset *w = ws_find(plan, set);
    if (!w) return -1;
    *v = dc ? w->dc : w->ac;
    return 0;
}

int wp_write_owned(const GUID *sub, const GUID *set, DWORD ac, DWORD dc, ph_ctl *owner)
{
    (void)sub;
    wset *w = ws_find(plan, set);
    if (!w) return -1;
    if (w->ac != ac || w->dc != dc) {
        ws_writes++;
        if (!w->mod) { w->oac = w->ac; w->odc = w->dc; w->mod = 1; }
        if (!commit_t) commit_t = T + 100;
    }
    w->ac = ac;
    w->dc = dc;
    w->owner = owner;
    return 0;
}
int wp_write(const GUID *sub, const GUID *set, DWORD ac, DWORD dc) { return wp_write_owned(sub, set, ac, dc, NULL); }

void wp_commit(void)
{
    for (int p = 0; p < 2; p++)
        for (int i = 0; i < nws[p]; i++) {
            wset *w = &ws[p][i];
            if (!w->mod || !w->owner || w->owner->active) continue;
            w->ac = w->oac;
            w->dc = w->odc;
            w->mod = 0;
            w->owner = NULL;
        }
}

static const GUID plans[2] = { { 0x381b4222 }, { 0xa1841308 } };
static DWORD sim_get_plan(HKEY r, GUID **g)
{
    (void)r;
    *g = LocalAlloc(LMEM_FIXED, sizeof **g);
    **g = plans[plan];
    return 0;
}
static DWORD sim_plan_ac(HKEY r, const GUID *p, const GUID *sub, const GUID *g, DWORD v)
{
    (void)r; (void)sub;
    ws_find(is(p, &plans[1]), g)->ac = v;
    return 0;
}
static DWORD sim_plan_dc(HKEY r, const GUID *p, const GUID *sub, const GUID *g, DWORD v)
{
    (void)r; (void)sub;
    ws_find(is(p, &plans[1]), g)->dc = v;
    return 0;
}

int wp_set_epp(int cls, int pct)
{
    if (cls != 1) wp_write(NULL, &G_EPP0, (DWORD)pct, (DWORD)pct);
    if (cls != 0) wp_write(NULL, &G_EPP1, (DWORD)pct, (DWORD)pct);
    return 0;
}

int wp_set_cores(int cls, int mn, int mx)
{
    const GUID *gmn = cls == 1 ? &G_CPMIN1 : &G_CPMIN0, *gmx = cls == 1 ? &G_CPMAX1 : &G_CPMAX0;
    if (mx >= 0) wp_write(NULL, gmx, (DWORD)mx, (DWORD)mx);
    if (mn >= 0) {
        if (mx >= 0 && mn > mx) mn = mx;
        wp_write(NULL, gmn, (DWORD)mn, (DWORD)mn);
    }
    return 0;
}

static DWORD ws_get(const GUID *g)
{
    DWORD v = 0;
    wp_read(NULL, g, 0, &v);
    return v;
}

/* ---------- the machine ---------- */

typedef struct {
    const char *name;
    int   hybrid;               /* 4 P-cores (2 threads) + 8 E-cores; else 8 cores (2 threads) */
    float w_main, w_par, w_gpu; /* megacycles per frame */
    int   threads;              /* worker threads */
    int   limit;                /* the game's frame limiter, 0 = none */
    int   target;
    int   bat_upd;              /* ms between battery updates, 0 = on AC */
    int   parts;                /* a package power reading */
    int   round_up;             /* Windows rounds CPMAXCORES up to whole cores */
    int   change_s;             /* at this second the GPU work per frame... */
    float change_gpu;           /* ...changes by this factor */
    int   quit_s;               /* the game quits (0 = never) */
    int   dur_s;
    int   reachable;
    int   crash;                /* end with the crash handler's release instead of a stop */
    int   user_pmax;            /* the user's own "P-core max unparked" %, 0 = Windows' 100 */
    int   pause_s;              /* no frames for 5 s from this second (alt-tab), 0 = never */

    /* what games and desktops do to it, scenario 13 and up */
    int   hitch_ms, hitch_s;    /* one frame this much longer, about every so many seconds */
    int   load_s, load_len;     /* about every load_s seconds: 8 fps for load_len seconds, on the CPU */
    float tdp;                  /* the package power limit in W, 0 = none */
    int   tdp_even;             /* the firmware slows both parts alike; else the CPU takes its share first */
    int   no_gpu;               /* no GPU clock control */
    int   other_s, other_len, other_fps, other_kind;    /* another program in front, SIM_* */
    int   stops;                /* its profile stops AutoTDP meanwhile */
    int   spin;                 /* a thread that never sleeps, in some program */
    int   wait_in_cpu;          /* the limiter waits inside the frame's CPU time */
    int   limit2_s, limit2;     /* the frame limiter changes */
    int   plan_s;               /* Windows' power plan changes */
    int   user_s, user_p;       /* a profile with "P-cores: user_p" is loaded */
    int   user_epp;             /* the user has set EPP to this and "Min unparked cores" to 20 % */
    int   clobber;              /* Windows rewrites the CPU cap when a power setting changes (CPPC) */
    int   broken_s, broken_len; /* the CPU clock cannot be set */
    int   profile;              /* the game has a saved profile */
    int   windowed;             /* the game runs in a window: SIM_* */
    int   uneven;               /* every so many frames one takes twice the GPU work */
    float fg;                   /* generated frames: each is shown as two, the first for this part of its time */
    int   target2_s, target2;   /* the user changes the target */
    int   refuse;               /* both clocks refuse every change for so many s when the game quits, and again at the stop */

    /* its bounds over seconds from..to: power against the best setting for `like` fps (the target, or
       what a limiter allows), the average frame rate against AutoTDP off, the time short of 95 %
       of the target in all and in one go. 0 = not checked. */
    int   from, to, like;
    float over, off, sht, fmin, fmax;   /* fmin, fmax: frames a second, counted */
    int   gap_s;
    int   unc;                  /* the machine has an uncore clock */
    float unc_c, unc_g;         /* how much longer the CPU's and the GPU's part take at half of it */
    int   deaf;                 /* the chip ignores the GPU clock: 1 = a fixed one, 2 = a limit, and there is a TDP */
    int   tells;                /* a GPU that tells its clock and load */
    int   tdp_clk;              /* no GPU clock, and AutoTDP may lower the TDP, tdp W without it */
    int   gceil, stale;         /* a GPU ceiling of the user's or Test clocks'; it is no longer true */
    int   turbo;                /* the user's turbo limit */
    int   vsync;                /* frames wait for a screen of `limit` Hz: a late one is shown a refresh later */
    float miss;                 /* so many a minute at most, over from..to */
    int   keep_p;               /* Windows never parks the last P-core */
    float calm;                 /* the scene's ups and downs and the frames' spread are this part of the usual, 0 = 1 */
    int   every;                /* another scene every so many seconds: `scenes`, in turn */
    int   vfloor;               /* the CPU's voltage falls no further below this clock, 0 = 1400 */
    int   serial;               /* the game does the GPU's part of a frame only after the CPU's */
    int   tdp2_s, tdp2;         /* the TDP changes, in W */
    int   topc, topg;           /* the user's CPU and GPU max clock */
    int   winc, drvg;           /* and those of Windows and of the GPU's own page */
    int   epp_hold;             /* above EPP 30 the CPU runs at this much less than its limit, in %, whatever it has to do */
    int   epp_free;             /* EPP must not go under 50 (AutoTDP's home) for more than so many seconds; from epp_back on not at all */
    int   epp_back;
    int   change_all;           /* change_gpu is for the CPU's work too */
    int   no_game;              /* nothing in front is a game: nothing is tuned, and it hardly wakes */
} scen;

static const scen *S;
static int S_late(void) { return S->epp_back && T > T0 + (uint64_t)S->epp_back * 1000; }
static const float scenes[] = { 1.0f, 1.4f, 0.75f, 1.2f };
static int NP, NE;              /* cores per type */
static double tdp_w;             /* the power limit in force, in W */
static int epp_low, epp_late;   /* seconds with an EPP under 50; those after epp_back */
static int no_watts;            /* rows of the session log without a power reading */
static double cscale = 1.0, gscale = 1.0, wob_c, wob_g, fps_avg, e_acc, limit_now;
static int bat_val = -1, game_on;
static uint64_t bat_t, rng = 88172645463325252ull;
static uint64_t stat_t0;
static double stat_p, stat_n, stat_short, stat_all;
static int min_p = 99, min_e = 99, min_total = 99;
static int churn, last_np, last_ne, last_epp, max_p;
static int pause_restored = -1, pre_cores = -1, post_cores = -1, pre_trial;

/* what is in front and drawing: the frames themselves, for sim_fps.c */
sim_frame sim_frames[SIM_FRAMES];
uint32_t sim_nframes;
int sim_front;
sim_app sim_apps[SIM_APPS] = {
    { 1234, L"game.exe", SIM_FULL }, { 4321, L"browser.exe", SIM_WINDOW }, { 5678, L"other.exe", SIM_FULL }
};
static double next_f, next_hitch, next_load, load_end;
static int hitched, untold;

/* over from..to, and the first ten seconds after a change */
static int w_on;
static double w_frames, w_p, w_f, w_n, w_short, w_gap, w_run, ch_short, w_cap, w_cores, w_unc, w_miss;
static uint64_t refuse_end;
static uint64_t back_t;             /* the game came back or appeared, and AutoTDP saw it */
static int seen_ms = -1, was_game;

#define JITTER 0.05

static double urand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}

static double nrand(void) { return urand() + urand() + urand() + urand() - 2.0; }   /* sd ~0.58 */

static int allowed(int cls, int n)
{
    if (n <= 0) return 0;
    DWORD pct = ws_get(cls ? &G_CPMAX1 : &G_CPMAX0);
    int k = S->round_up ? (int)((pct * (DWORD)n + 99) / 100) : (int)(pct * (DWORD)n / 100);
    return PH_CLAMP(k, cls && NE && !S->keep_p ? 0 : 1, n);
}

static int unc_at = UNC_TOP;        /* what eval_at runs with */
static double tdp_at;               /* the power limit, 0 = none */
static double unc_slow(double part) { return 1.0 + part * ((double)UNC_TOP / unc_at - 1.0); }
static double unc_w(void)
{
    double v = 0.65 + unc_at * 0.00011;
    return S->unc ? 0.7 * unc_at / 1000.0 * v * v : 0.0;
}

static int epp_now(void) { return (int)ws_get(g_plat.hybrid ? &G_EPP1 : &G_EPP0); }

typedef struct { double ft, fps, low1, t_cpu, t_gpu, bm, bw, p_cpu, p_gpu, p_sys, f_run; } pv;

static double vcpu(double f)
{
    int lo = S->vfloor ? S->vfloor : 1400;
    return 0.70 + (fmax(f, lo) - 1400) * 0.00018;
}
static double vgpu(double f) { return 0.65 + (f > 800 ? (f - 800) * 0.0004 : 0); }

/* one core: switching, leakage while it runs, and what it costs unparked but idle */
static double core_w(int p, double fg, double v, double b)
{
    return p ? 0.97 * fg * v * v * b + 0.5 * b + 0.15 * (1 - b) : 0.30 * fg * v * v * b + 0.15 * b + 0.05 * (1 - b);
}

static void eval_at(int ccap, int gcap, int np, int ne, int epp, double wc, double wg, pv *o)
{
    const double sp = 1.0, se = NE ? 0.6 : 1.0;
    int main_p = np > 0;
    double s_main = main_p ? sp : se;
    /* workers: one thread on each of the fastest cores left */
    int fp = main_p ? np - 1 : 0, fe = main_p ? ne : ne - 1;
    int wp_ = IMIN(fp, S->threads), we = IMIN(fe, S->threads - wp_);
    double capw = wp_ * sp + we * se;
    if (S->deaf) gcap = 2000;
    double uc = unc_slow(S->unc_c), ug = unc_slow(S->unc_g);
    if (S->epp_hold && epp > 30) ccap = ccap * (100 - S->epp_hold) / 100;
    double wm = S->w_main * wc * uc * cscale, wpar = S->w_par * wc * uc * cscale, g = S->w_gpu * wg * gscale * ug;
    double ftmin = limit_now > 0 ? 1000.0 / limit_now : 0.0, f = ccap;
    for (int pass = 0; pass < 2; pass++) {
        double tm = wm * 1000.0 / (f * s_main), tp = capw > 0 ? wpar * 1000.0 / (f * capw) : 0.0;
        if (capw <= 0) tm += wpar * 1000.0 / (f * s_main);
        o->t_cpu = tm > tp ? tm : tp;
        o->t_gpu = g * 1000.0 / gcap;
        o->ft = fmax(S->serial ? o->t_cpu + o->t_gpu : fmax(o->t_cpu, o->t_gpu), ftmin);
        o->bm = tm / o->ft;
        o->bw = tp / o->ft;
        if (!pass) {
            /* with time to spare, a higher EPP lets the CPU run slower for longer */
            double k = 1.0 - epp / 100.0 * (1.0 - o->t_cpu / o->ft);
            f = ccap * (k < 0.5 ? 0.5 : k);
        }
    }
    o->f_run = f;
    o->fps = 1000.0 / o->ft;
    o->low1 = o->fps * (0.93 - 0.3 * fmax(0.0, o->bm - 0.85)) * (1.0 - 0.12 * epp / 100.0 * o->bm);
    double fg = f / 1000.0, v = vcpu(f), pc = 1.2 + 0.25 * fg;
    pc += core_w(main_p, fg, v, o->bm);
    for (int i = 0; i < fp; i++) pc += core_w(1, fg, v, i < wp_ ? o->bw : 0.0);
    for (int i = 0; i < fe; i++) pc += core_w(0, fg, v, i < we ? o->bw : 0.0);
    pc += 0.01 * ((NP - np) + (NE - ne));
    double gb = o->t_gpu / o->ft, vg = vgpu(gcap);
    o->p_gpu = 5.9 * gcap / 1000.0 * vg * vg * gb + 0.3 + 0.9 * gb;
    pc += unc_w();
    o->p_cpu = pc;
    o->p_sys = (pc + o->p_gpu) * 1.1 + 3.5;
}

/* the same under the package's power limit: the firmware slows the parts until they fit.
   How chips share it differs, so there are two ways: both alike, or the CPU keeps its
   clock and the GPU gets the rest, until there is none. */
static void eval(int ccap, int gcap, int np, int ne, int epp, double wc, double wg, pv *o)
{
    eval_at(ccap, gcap, np, ne, epp, wc, wg, o);
    if (tdp_at <= 0 || o->p_cpu + o->p_gpu <= tdp_at) return;
    double lo = 0, hi = 1;
    int c = ccap, g = 300;
    if (!S->tdp_even) {
        for (; c > 800; c -= 100) {
            eval_at(c, 300, np, ne, epp, wc, wg, o);
            if (o->p_cpu + o->p_gpu <= tdp_at) break;
        }
    }
    for (int i = 0; i < 9; i++) {
        double m = (lo + hi) / 2;
        if (S->tdp_even) {
            c = IMIN(ccap, 400 + (int)(4400 * m));
            g = IMIN(gcap, 300 + (int)(1700 * m));
        } else g = 300 + (int)((gcap - 300) * m);
        eval_at(c, g, np, ne, epp, wc, wg, o);
        if (o->p_cpu + o->p_gpu <= tdp_at) lo = m;
        else hi = m;
    }
}

static int cur_np(void) { return NE ? allowed(1, NP) : allowed(0, NP); }
static int cur_ne(void) { return NE ? allowed(0, NE) : 0; }

static pv now_pv;

/* the user's rows, as winpower.c has them */
static int row_cores_set(ph_ctl *c, int32_t v)
{
    int n = c->arg ? NP : NE ? NE : NP;
    DWORD pct = (DWORD)((v * 100 + n - 1) / n);
    return wp_write_owned(NULL, c->arg ? &G_CPMAX1 : &G_CPMAX0, pct, pct, c);
}
static int row_epp_set(ph_ctl *c, int32_t v)
{
    wp_write_owned(NULL, &G_EPP0, (DWORD)v, (DWORD)v, c);
    return wp_write_owned(NULL, &G_EPP1, (DWORD)v, (DWORD)v, c);
}
static int row_min_set(ph_ctl *c, int32_t v) { return wp_write_owned(NULL, &G_CPMIN0, (DWORD)v, (DWORD)v, c); }
static int row_turbo_set(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
static ph_ctl rows[] = {
    { .key = "cpu.cores_p", .flags = CF_AUTOTDP, .set = row_cores_set, .arg = 1 },
    { .key = "cpu.cores_e", .flags = CF_AUTOTDP, .set = row_cores_set },
    { .key = "cpu.cores", .flags = CF_AUTOTDP, .set = row_cores_set },
    { .key = "power.epp", .flags = CF_AUTOTDP, .set = row_epp_set },
    { .key = "cpu.parkmin", .flags = CF_AUTOTDP, .set = row_min_set },
    { .key = "cpu.turbo_p", .set = row_turbo_set },
    { .key = "cpu.freqcap", .flags = CF_AUTOTDP, .set = row_turbo_set },
    { .key = "cpu.freqcap_p", .flags = CF_AUTOTDP, .set = row_turbo_set },
    { .key = "intelgpu.maxclk", .flags = CF_AUTOTDP, .set = row_turbo_set },
};
int ph_ctl_count(void) { return PH_ARRAY(rows); }
ph_ctl *ph_ctl_at(int i) { return &rows[i]; }
ph_ctl *ph_ctl_find(const char *key)
{
    for (int i = 0; i < PH_ARRAY(rows); i++) if (key && !strcmp(rows[i].key, key)) return &rows[i];
    return NULL;
}
int ph_ctl_apply(ph_ctl *c, int32_t v) { c->val = v; c->active = 1; return c->set(c, v); }

/* the frames that start before now */
static void draw_frames(double now)
{
    static int slow;
    const pv *o = &now_pv;
    int other = sim_front != APP_GAME;
    if (!game_on && !other) { next_f = now; return; }
    if (next_f < now - 1000) next_f = now;
    while (next_f <= now) {
        sim_frame *f = &sim_frames[sim_nframes % SIM_FRAMES];
        /* no two frames are the same work: a spread of 5 %, and now and then a much heavier one */
        double calm = S->calm > 0 ? S->calm : 1, jc = 1.0 + nrand() * JITTER / 0.577 * calm, jg = 1.0 + nrand() * JITTER / 0.577 * calm;
        if (urand() < 0.004) jg *= 1.5;
        double floor_ft = fmax(limit_now > 0 ? 1000.0 / limit_now : 0.0, 0.5);
        *f = (sim_frame){ sim_apps[sim_front].pid, next_f, fmax(floor_ft, S->serial ? o->t_cpu * jc + o->t_gpu * jg : fmax(o->t_cpu * jc, o->t_gpu * jg)), o->t_cpu * jc, o->t_gpu * jg };
        if (S->vsync && f->ft > floor_ft * 1.0001) {
            f->ft = floor_ft * ceil(f->ft / floor_ft - 0.0001);
            if (w_on) w_miss++;
        }
        if (other) {
            f->ft = 1000.0 / S->other_fps;
            f->cpu = f->gpu = 2.0;
        } else {
            /* one frame in 40 is slower, by what the CPU's settings do to the 1% lows */
            if (!S->vsync && ++slow % 40 == 0) f->ft *= o->fps / o->low1;
            if (S->load_s && next_f >= next_load) {
                next_load = next_f + S->load_s * 1000.0 * (0.7 + 0.6 * urand());
                load_end = next_f + S->load_len * 1000.0;
            }
            if (next_f < load_end) { f->ft = 125; f->cpu = 120; f->gpu = 8; }
            if (S->hitch_s && next_f >= next_hitch) {
                f->ft += S->hitch_ms;
                f->cpu += S->hitch_ms;
                next_hitch = next_f + S->hitch_s * 1000.0 * (0.7 + 0.6 * urand());
                hitched++;
            }
            if (S->wait_in_cpu) f->cpu = f->ft - 0.3;
            if (S->uneven && sim_nframes % (uint32_t)S->uneven == 0) { f->gpu *= 2; f->ft = fmax(f->ft, f->gpu); }
        }
        if (S->fg > 0 && !other) {
            double full = f->ft;
            sim_frame *g = &sim_frames[++sim_nframes % SIM_FRAMES];
            f->ft = full * S->fg;
            *g = (sim_frame){ f->pid, next_f + f->ft, full - f->ft, f->cpu, f->gpu };
            f->cpu = 0.2;
            f->gpu = 1.0;
            next_f += f->ft;
            f = g;
            w_frames += w_on;
        }
        next_f += f->ft;
        sim_nframes++;
        w_frames += w_on;
    }
}

static void plant(double dt)
{
    T += (uint64_t)dt;
    double tsec = (double)(T - T0) / 1000.0;
    int changed = S->change_s && tsec >= S->change_s;
    if (changed) gscale = S->change_gpu;
    if (changed && S->change_all) cscale = S->change_gpu;
    if (S->every) gscale = scenes[(int)tsec / S->every % PH_ARRAY(scenes)];
    if (S->tdp2_s && tsec >= S->tdp2_s) {
        tdp_w = S->tdp2;
        if (S->tdp_clk) tdp_clk.max_mhz = S->tdp2 * 1000;
    }
    limit_now = S->limit2_s && tsec >= S->limit2_s ? S->limit2 : S->limit;
    int paused = S->pause_s && tsec >= S->pause_s && tsec < S->pause_s + 5;
    sim_front = S->other_s && tsec >= S->other_s && tsec < S->other_s + S->other_len ? APP_OTHER : APP_GAME;
    game_on = (!S->quit_s || tsec < S->quit_s) && !paused && sim_front == APP_GAME;
    if (S->plan_s && tsec >= S->plan_s) plan = 1;
    clk_broken = S->broken_s && tsec >= S->broken_s && tsec < S->broken_s + S->broken_len;
    if (S->refuse) clk_broken = gpu_broken = (tsec >= S->quit_s && tsec < S->quit_s + S->refuse) || T < refuse_end;
    if (S->target2_s && tsec >= S->target2_s) ctls[K_FPS].val = S->target2;
    if (S->user_s && tsec >= S->user_s && !rows[0].active) {
        /* as main.c loads a profile: a row AutoTDP holds is left alone */
        rows[0].val = S->user_p;
        rows[0].active = 1;
        if (!autotdp_owns(&rows[0])) rows[0].set(&rows[0], S->user_p);
        wp_commit();
    }
    if (commit_t && T >= commit_t) {
        commit_t = 0;
        wp_commit();
        if (S->clobber && cap_cpu != cpu_clk.max_mhz) cap_cpu = cpu_clk.max_mhz;
    }
    /* the scene wobbles: about 3% either way, over a couple of seconds */
    double a = dt / 2000.0, sd = 0.05 * (S->calm > 0 ? S->calm : 1);
    wob_c += -wob_c * a + nrand() * sqrt(a) * sd;
    wob_g += -wob_g * a + nrand() * sqrt(a) * sd;
    int np = cur_np(), ne = cur_ne();
    unc_at = cap_unc;
    /* the firmware holds an average over a few seconds */
    tdp_at = S->tdp_clk ? tdp_at + (cap_tdp / 1000.0 - tdp_at) * (1.0 - exp(-dt / 2000.0)) : tdp_w;
    eval(cap_cpu, cap_gpu, np, ne, epp_now(), 1.0 + wob_c, 1.0 + wob_g, &now_pv);
    pv *o = &now_pv;
    draw_frames((double)T);
    simfps_run();
    double fps = game_on ? o->fps : 0.0;
    fps_avg += (fps - fps_avg) * (1.0 - exp(-dt / 500.0));
    double p = game_on ? o->p_sys : 5.0;
    /* the battery reports the average since its last update */
    e_acc += p * dt;
    if (S->bat_upd && T - bat_t >= (uint64_t)S->bat_upd) {
        bat_val = (int)(e_acc / (double)(T - bat_t) * 100.0 + 0.5) * 10;
        e_acc = 0;
        bat_t = T;
    }
    if (S->broken_s && clk_broken && tsec > S->broken_s + 16) {     /* by then it has written it again */
        wchar_t t[128];
        fmt_status(NULL, 0, t, 128);
        if (!wcsstr(t, L"cannot be set") || st.cpu_mhz) untold++;
    }
    int is_short = game_on && o->fps * (S->fg > 0 ? 2 : 1) < ctls[K_FPS].val * 0.95;
    if (tsec > 60 && game_on && (!changed || tsec > S->change_s + 30)) {
        stat_all += dt;
        if (is_short) stat_short += dt;
    }
    if (changed && tsec < S->change_s + 10 && is_short) ch_short += dt;
    if (T >= stat_t0 && game_on) { stat_p += o->p_sys * dt; stat_n += dt; }
    int total = np + ne;
    w_on = game_on && tsec >= S->from && (!S->to || tsec < S->to);
    if (w_on) {
        w_n += dt;
        w_p += o->p_sys * dt;
        w_f += o->fps * dt;
        w_cap += cap_cpu * dt;
        w_unc += cap_unc * dt;
        w_cores += total * dt;
        if (is_short) { w_short += dt; w_run += dt; w_gap = fmax(w_gap, w_run); }
        else w_run = 0;
    }
    /* how long until AutoTDP works on a game that has just come to the front */
    if (game_on && !was_game) { back_t = T; seen_ms = -1; }
    was_game = game_on;
    if (game_on && seen_ms < 0 && st.fps > 0.0f) seen_ms = (int)(T - back_t);
    if (S->pause_s) {
        /* just before the pause, near its end (everything back to Windows'), and a
           few seconds after it (where the search was) */
        if (tsec < S->pause_s) { pre_cores = total; pre_trial = tr.kind; }
        if (paused && tsec >= S->pause_s + 4 && pause_restored < 0)
            pause_restored = ws_get(&G_EPP1) == (S->user_epp ? (DWORD)S->user_epp : 33) &&
                             ws_get(&G_CPMIN0) == (S->user_epp ? 20 : 5) && ws_get(&G_CPMAX0) == 100 && ws_get(&G_CPMAX1) == 100;
        if (tsec >= S->pause_s + 8 && post_cores < 0) post_cores = total;
    }
    if (game_on) {
        if (!S->user_s || tsec > S->user_s + 2) max_p = IMAX(max_p, np);
        min_p = IMIN(min_p, np);
        min_e = IMIN(min_e, ne);
        min_total = IMIN(min_total, total);
    }
    int epp = epp_now();
    if (tsec > S->dur_s * 2 / 3 && (np != last_np || ne != last_ne || epp != last_epp)) churn++;
    last_np = np;
    last_ne = ne;
    last_epp = epp;
}

static DWORD sim_wait(HANDLE h, DWORD ms)
{
    if (h == fake_thr) return WAIT_OBJECT_0;
    if (h != stop_ev) return WaitForSingleObject(h, ms);
    for (DWORD t = 0; t < ms; t += 50) plant(50);
    return T >= T_end ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

/* the stop event and fps.c's "frames are coming" */
static DWORD sim_waits(DWORD n, const HANDLE *h, BOOL all, DWORD ms)
{
    (void)n; (void)all;
    for (DWORD t = 0; t < ms; t += 50) {
        plant(50);
        if (T >= T_end) return WAIT_OBJECT_0;
        if (simfps_take(h[1])) return WAIT_OBJECT_0 + 1;
    }
    return WAIT_TIMEOUT;
}

static HANDLE sim_thread(LPSECURITY_ATTRIBUTES a, SIZE_T s, LPTHREAD_START_ROUTINE f, LPVOID p, DWORD fl, LPDWORD id)
{
    (void)a; (void)s; (void)f; (void)p; (void)fl; (void)id;
    return fake_thr;
}

static void sim_sleep(DWORD ms) { for (DWORD t = 0; t < ms; t += 50) plant(50); }

/* the main window's timers, run by timers() */
static struct { TIMERPROC f; uint64_t t; } tm[32];
static UINT_PTR sim_timer(HWND h, UINT_PTR id, UINT ms, TIMERPROC f)
{
    (void)h;
    tm[id].f = f;
    tm[id].t = T + ms;
    return id;
}
static BOOL sim_untimer(HWND h, UINT_PTR id) { (void)h; tm[id].t = 0; return TRUE; }
static void timers(int ms)
{
    for (int t = 0; t < ms; t += 50) {
        plant(50);
        for (int i = 0; i < PH_ARRAY(tm); i++) if (tm[i].t && T >= tm[i].t) tm[i].f(g_main, WM_TIMER, (UINT_PTR)i, 0);
    }
}

static int gpu_util(ph_clk *d, int *pct) { (void)d; *pct = (int)(now_pv.t_gpu / now_pv.ft * 100); return 0; }

static BOOL sim_close(HANDLE h) { return h == fake_thr ? TRUE : CloseHandle(h); }

int ph_power_read(ph_power *p)
{
    double parts = game_on ? now_pv.p_cpu + now_pv.p_gpu : 1.2;
    p->sys_mw = S->bat_upd ? bat_val : -1;
    p->pkg_mw = S->parts ? (int)(parts * 1000.0 * (1.0 + nrand() * 0.02)) : -1;
    p->gpu_mw = -1;
    p->parts_mw = p->pkg_mw;
    return p->sys_mw >= 0 || p->parts_mw >= 0 ? 0 : -1;
}

/* the CPU's time per logical CPU, as NtQuerySystemInformation(8) gives it */
static LONG NTAPI sim_nqsi(ULONG cls, PVOID buf, ULONG len, PULONG ret)
{
    static sppi acc[MAXLP];
    static uint64_t last;
    if (cls != 8) return -1;
    int n = g_plat.nlogical;
    uint64_t dt = last ? (T - last) * 10000 : 0;
    last = T;
    int np = cur_np(), ne = cur_ne(), main_p = np > 0;
    int fp = main_p ? np - 1 : 0, wp_ = IMIN(fp, S->threads), we = IMIN(main_p ? ne : ne - 1, S->threads - wp_);
    for (int lp = 0; lp < n; lp++) {
        double b = 0.02;
        int core = g_plat.core_of[lp], first = lp == 0 || g_plat.core_of[lp - 1] != core;
        int pcore = core < NP, idx = pcore ? core : core - NP;
        int parked = pcore ? idx >= np : idx >= ne;
        if (parked) b = 0.0;
        else if (game_on && first) {
            if (pcore && main_p && idx == 0) b = now_pv.bm;
            else if (!pcore && !main_p && idx == 0) b = now_pv.bm;
            else if (pcore && idx - 1 < wp_) b = now_pv.bw;
            else if (!pcore && idx - (main_p ? 0 : 1) < we) b = now_pv.bw;
        }
        if (S->spin && lp == 1) b = 1.0;        /* beside the main thread: core 0 is never parked */
        b = PH_CLAMP(b, 0.0, 1.0);
        uint64_t busy = (uint64_t)((double)dt * b);
        acc[lp].idle.QuadPart += (LONGLONG)(dt - busy);
        acc[lp].kernel.QuadPart += (LONGLONG)(dt - busy);
        acc[lp].user.QuadPart += (LONGLONG)busy;
    }
    ULONG need = (ULONG)(n * sizeof(sppi));
    if (len < need) return -1;
    memcpy(buf, acc, need);
    if (ret) *ret = need;
    return 0;
}

static BOOL WINAPI sim_cpusets(PSYSTEM_CPU_SET_INFORMATION info, ULONG len, PULONG ret, HANDLE proc, ULONG fl)
{
    (void)proc; (void)fl;
    int n = g_plat.nlogical, np = cur_np(), ne = cur_ne();
    ULONG need = (ULONG)(n * sizeof(SYSTEM_CPU_SET_INFORMATION));
    if (ret) *ret = need;
    if (len < need) return FALSE;
    for (int lp = 0; lp < n; lp++) {
        SYSTEM_CPU_SET_INFORMATION *e = &info[lp];
        memset(e, 0, sizeof *e);
        e->Size = sizeof *e;
        e->Type = CpuSetInformation;
        e->CpuSet.Id = 0x100 + lp;
        e->CpuSet.LogicalProcessorIndex = (BYTE)lp;
        int core = g_plat.core_of[lp], pcore = core < NP, idx = pcore ? core : core - NP;
        e->CpuSet.CoreIndex = (BYTE)core;
        e->CpuSet.EfficiencyClass = g_plat.cls[lp];
        if (pcore ? idx >= np : idx >= ne) e->CpuSet.AllFlags = SYSTEM_CPU_SET_INFORMATION_PARKED;
    }
    return TRUE;
}

static FARPROC sim_gpa(HMODULE m, LPCSTR name)
{
    if (!strcmp(name, "NtQuerySystemInformation")) return (FARPROC)(void *)sim_nqsi;
    if (!strcmp(name, "GetSystemCpuSetInformation")) return (FARPROC)(void *)sim_cpusets;
    return GetProcAddress(m, name);
}

/* ---------- the best the machine can do ---------- */

typedef struct { double p; int c, g, np, ne, epp, unc; } best;

static best oracle(int target)
{
    best b = { 1e9 };
    double w0 = tdp_at;
    int pmin = NE ? 0 : (NP + 1) / 2, emin = NE ? 1 : 0;
    for (double w = S->tdp_clk ? 5 : S->tdp; w <= S->tdp; w += 0.5)
    for (int c = 800; c <= 4800; c += 100)
        for (int g = S->no_gpu ? 2000 : 400; g <= 2000; g += 50)
            for (int np = pmin; np <= NP; np++)
                for (int ne = IMAX(emin, 2 - np); ne <= NE; ne++)
                    for (int e = 0; e <= 80; e += 20)
                        for (int u = S->unc ? 800 : UNC_TOP; u <= UNC_TOP; u += 400) {
                            pv o;
                            unc_at = u;
                            tdp_at = w;
                            eval(c, g, np, ne, e, 1.0, 1.0, &o);
                            if (o.fps < target * 0.975 || o.p_sys >= b.p) continue;
                            b = (best){ o.p_sys, c, g, np, ne, e, u };
                        }
    unc_at = UNC_TOP;
    tdp_at = w0;
    return b;
}

/* the same scene with every limit off: what the machine draws without AutoTDP */
static pv stock(void)
{
    pv o;
    unc_at = UNC_TOP;
    tdp_at = S->tdp;
    eval(4800, 2000, NP, NE, 33, 1.0, 1.0, &o);
    return o;
}

/* ---------- scenarios ---------- */

static const scen scens[] = {
    { "GPU-bound, game limits 60, battery + package, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 600, 1 },
    { "same, Windows rounds parking down", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 0, 0, 1, 0, 600, 1 },
    { "CPU-heavy, uncapped, target 60, 8 cores", 0, 26, 70, 20, 6, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 1 },
    { "light, target 30, battery only (5 s updates), hybrid", 1, 8, 10, 10, 3, 0, 30, 5000, 0, 1, 0, 1, 0, 900, 1 },
    { "scene change: GPU work x1.6 at 300 s, 8 cores", 0, 6, 16, 15, 4, 0, 60, 2000, 1, 1, 300, 1.6f, 0, 600, 1 },
    { "target out of reach, 8 cores", 0, 6, 16, 45, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 0 },
    { "no power reading, GPU-bound, hybrid", 1, 6, 12, 18, 4, 60, 60, 0, 0, 1, 0, 1, 0, 500, 1 },
    { "game quits at 300 s, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 300, 360, 1 },
    { "main thread heavy, uncapped, target 60, hybrid", 1, 40, 20, 14, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 1 },
    { "many busy threads (parking costs frames), hybrid", 1, 8, 160, 14, 11, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 1 },
    { "crash while running, 8 cores", 0, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 200, 1, 1 },
    { "user limits P-cores to 50%, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 500, 1, 0, 50 },
    { "no frames for 5 s at 400 s (alt-tab), hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 600, 1, 0, 0, 400 },

#define GAME45 0, 9, 16, 24, 4, 45, 45, 2000, 1, 1, 0, 1, 0      /* 8 cores, GPU-bound, limits itself to 45 */
    { "45 ms stutter about once a minute", GAME45, 900, 1, .hitch_ms = 45, .hitch_s = 60, .from = 240, .over = 0.12f },
    { "100 ms stutter about once a minute, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 900, 1,
      .hitch_ms = 100, .hitch_s = 60, .from = 240, .over = 0.12f },
    { "250 ms stutter about every 30 s", GAME45, 900, 1, .hitch_ms = 250, .hitch_s = 30, .from = 240, .over = 0.12f },
    { "3 s of loading at 8 fps about every 2 minutes", GAME45, 900, 1, .load_s = 120, .load_len = 3, .from = 240, .over = 0.16f },
    { "8 W package limit, target 40 just out of reach", 0, 9, 16, 24, 4, 0, 40, 2000, 1, 1, 0, 1, 0, 700, 0, .tdp = 8, .from = 240, .off = 1.05f },
    { "11 W package limit, target 75 out of reach", 0, 9, 16, 24, 4, 0, 75, 2000, 1, 1, 0, 1, 0, 700, 0, .tdp = 11, .from = 240, .off = 1.03f },
    { "same, firmware slows both parts alike", 0, 9, 16, 24, 4, 0, 75, 2000, 1, 1, 0, 1, 0, 700, 0, .tdp = 11, .tdp_even = 1, .from = 240, .off = 1.0f },
    { "10 W package limit, target 60, hybrid", 1, 6, 12, 18, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 0, .tdp = 10, .from = 240, .over = 0.12f },
    { "14 W package limit, target 50 in reach", 0, 9, 16, 24, 4, 0, 50, 2000, 1, 1, 0, 1, 0, 700, 1, .tdp = 14, .from = 240, .over = 0.12f },
    { "11 W package limit, CPU-bound, target 60 out of reach", 0, 40, 120, 12, 6, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 0, .tdp = 11, .from = 240, .off = 1.1f },
    { "no GPU clock, uncapped game far above the target", 0, 9, 16, 20, 4, 0, 45, 2000, 1, 1, 0, 1, 0, 600, 1, .no_gpu = 1, .from = 240, .over = 0.12f },
    { "no GPU clock, the GPU cannot reach the target", 0, 9, 16, 40, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 0, .no_gpu = 1, .from = 60, .off = 0.98f },
    { "no GPU clock, game limits 45", GAME45, 600, 1, .no_gpu = 1, .from = 240, .over = 0.05f },
    { "a browser in front for 25 s", GAME45, 700, 1, .other_s = 450, .other_len = 25, .other_fps = 12, .other_kind = SIM_WINDOW,
      .from = 480, .to = 640, .over = 0.12f },
    { "a full-screen program in front for 25 s", GAME45, 700, 1, .other_s = 450, .other_len = 25, .other_fps = 60,
      .from = 480, .to = 640, .over = 0.12f },
    { "a browser for 25 s, AutoTDP is on for the game only", GAME45, 700, 1, .other_s = 450, .other_len = 25, .other_fps = 12,
      .other_kind = SIM_WINDOW, .stops = 1, .from = 480, .to = 640, .over = 0.12f },
    { "the user's own EPP and core minimum, alt-tab at 100 s", GAME45, 200, 1, .user_epp = 50, .pause_s = 100, .from = 60 },
    { "a browser in front from the start", GAME45, 60, 1, .other_s = 1, .other_len = 59, .other_fps = 60, .other_kind = SIM_WINDOW, .no_game = 1 },
    { "a thread that never sleeps", GAME45, 700, 1, .spin = 1, .from = 300, .over = 0.06f },
    { "the limiter waits inside the CPU time", GAME45, 700, 1, .wait_in_cpu = 1, .from = 300, .over = 0.06f },
    { "30 fps menu for 500 s, then 60 fps play, heavy GPU", 1, 6, 12, 32, 4, 30, 60, 2000, 1, 1, 0, 1, 0, 700, 1,
      .limit2_s = 500, .limit2 = 60, .from = 500, .gap_s = 3 },
    { "30 fps menu for 900 s, then 60 fps play, very heavy GPU", 0, 6, 12, 33, 4, 30, 60, 2000, 1, 1, 0, 1, 0, 1100, 1,
      .limit2_s = 900, .limit2 = 60, .from = 900, .gap_s = 3 },
    { "game locked to 40, target 60", 0, 9, 16, 24, 4, 40, 60, 2000, 1, 1, 0, 1, 0, 900, 0, .from = 240, .like = 40, .over = 0.12f },
    { "game locked to 138, target 144, hybrid", 1, 4, 8, 8, 4, 138, 144, 2000, 1, 1, 0, 1, 0, 900, 0, .from = 240, .like = 138, .over = 0.12f },
    { "power plan switched at 300 s, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 500, 1, .plan_s = 300, .from = 360, .over = 0.12f },
    { "a profile allows 2 P-cores from 100 s on, hybrid", 1, 8, 160, 14, 11, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1,
      .user_s = 100, .user_p = 2, .from = 240, .over = 0.12f },
    { "Windows rewrites the CPU cap with every power setting", 0, 26, 70, 20, 6, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 1,
      .clobber = 1, .from = 240, .over = 0.11f },
    { "the CPU clock cannot be set for 60 s", GAME45, 500, 1, .broken_s = 200, .broken_len = 60, .from = 380, .over = 0.12f },
    { "windowed game with a saved profile", GAME45, 500, 1, .windowed = 1, .profile = 1, .from = 300, .over = 0.12f },
    { "a real change: GPU work x1.4 at 300 s, hybrid", 1, 6, 12, 18, 4, 0, 60, 2000, 1, 1, 300, 1.4f, 0, 600, 1, .from = 400, .over = 0.12f },
    { "a real change: CPU and GPU, x1.6, game limits 45", 0, 12, 40, 24, 4, 45, 45, 2000, 1, 1, 300, 1.6f, 0, 600, 1, .from = 400, .over = 0.12f },
    { "out of reach for the GPU, then the CPU is the limit", 0, 30, 40, 42, 6, 0, 60, 2000, 1, 1, 250, 0.45f, 0, 500, 1,
      .from = 270, .sht = 0.03f, .over = 0.12f },
    { "every 6th frame takes twice the GPU's time", 0, 9, 16, 14, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 500, 1, .uneven = 6, .from = 60,
      .fmin = 58 },
    { "6 s of loading at 8 fps about every 2 minutes", GAME45, 900, 1, .load_s = 120, .load_len = 6, .from = 240, .over = 0.16f },
    { "20 s of loading at 8 fps about every 2 minutes", GAME45, 900, 1, .load_s = 120, .load_len = 20, .from = 240, .over = 0.2f },
    { "GPU work x4.5 at 300 s, then out of reach", 0, 6, 16, 18, 4, 0, 60, 2000, 1, 1, 300, 4.5f, 0, 600, 0, .from = 300, .off = 0.97f },
    { "the target goes from 60 to 61 at 300 s", 0, 6, 16, 18, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 1, .target2_s = 300, .target2 = 61,
      .from = 300, .to = 420, .like = 61, .over = 0.15f },
    { "the target goes from 60 to 50 at 300 s", 0, 6, 16, 18, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 600, 1, .target2_s = 300, .target2 = 50,
      .from = 300, .to = 420, .like = 50, .over = 0.15f },
    { "the target goes from 45 to 60 at 300 s", 0, 6, 16, 18, 4, 0, 45, 2000, 1, 1, 0, 1, 0, 600, 1, .target2_s = 300, .target2 = 60,
      .from = 300, .to = 420, .like = 60, .over = 0.15f, .gap_s = 2 },
    { "generated frames, unevenly paced, GPU work x1.4 at 300 s", 1, 6, 12, 18, 4, 0, 120, 2000, 1, 1, 300, 1.4f, 0, 340, 1,
      .fg = 0.2f, .from = 300, .to = 320, .sht = 0.05f, .gap_s = 1 },
    { "generated frames, unevenly paced", 1, 6, 12, 18, 4, 0, 120, 2000, 1, 1, 0, 1, 0, 600, 1, .fg = 0.1f, .from = 240, .sht = 0.01f },
    { "both clocks refuse for 5 s when the game quits and at the stop", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 200, 260, 1,
      .refuse = 5 },
    { "a game without a frame, 1080p on a 1200p screen", GAME45, 300, 1, .windowed = SIM_BARS, .from = 200, .over = 0.15f },
    { "a game without a frame, a line short of its screen", GAME45, 300, 1, .windowed = SIM_LINE, .from = 200, .over = 0.15f },
    { "a program without a frame, maximized", GAME45, 60, 1, .other_s = 1, .other_len = 59, .other_fps = 60, .other_kind = SIM_WORK, .no_game = 1 },
    { "a program with a frame as wide as the screen", GAME45, 60, 1, .other_s = 1, .other_len = 59, .other_fps = 60, .other_kind = SIM_WIDE, .no_game = 1 },
    { "uncore clock, a game that hardly uses memory, hybrid", 1, 6, 12, 18, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 1,
      .unc = 1, .unc_c = 0.04f, .unc_g = 0.03f, .from = 300, .over = 0.12f, .sht = 0.03f },
    { "uncore clock, a game that lives off memory, hybrid", 1, 8, 20, 18, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 1,
      .unc = 1, .unc_c = 0.5f, .unc_g = 0.5f, .from = 300, .over = 0.12f, .sht = 0.03f },
    { "uncore clock, GPU work x1.5 at 350 s, hybrid", 1, 6, 12, 16, 4, 60, 60, 2000, 1, 1, 350, 1.5f, 0, 700, 1,
      .unc = 1, .unc_c = 0.1f, .unc_g = 0.2f, .from = 350, .over = 0.14f, .sht = 0.04f, .gap_s = 3 },
    { "a fixed GPU clock that the chip ignores", 0, 6, 16, 22, 4, 0, 80, 2000, 1, 1, 0, 1, 0, 300, 0, .deaf = 1, .from = 60, .off = 0.8f },
#define TDPCLK .no_gpu = 1, .tdp_clk = 1
    { "the TDP for want of a GPU clock, game far above the target", 0, 9, 16, 20, 4, 0, 45, 2000, 1, 1, 0, 1, 0, 600, 1, TDPCLK, .tdp = 25,
      .from = 240, .over = 0.12f, .sht = 0.03f },
    { "the TDP, game limits 45", GAME45, 600, 1, TDPCLK, .tdp = 25, .from = 240, .over = 0.12f, .sht = 0.03f },
    { "the TDP, GPU work x1.5 at 300 s", 0, 9, 16, 16, 4, 0, 45, 2000, 1, 1, 300, 1.5f, 0, 600, 1, TDPCLK, .tdp = 25, .from = 340,
      .over = 0.18f, .sht = 0.03f },
    { "the TDP, target out of reach", 0, 9, 16, 24, 4, 0, 75, 2000, 1, 1, 0, 1, 0, 700, 0, TDPCLK, .tdp = 11, .from = 240, .off = 0.97f },
    { "the TDP, firmware slows both parts alike", 0, 9, 16, 20, 4, 0, 45, 2000, 1, 1, 0, 1, 0, 600, 1, TDPCLK, .tdp = 25, .tdp_even = 1,
      .from = 240, .over = 0.14f, .sht = 0.03f },
    { "the TDP, the CPU is the limit", 0, 40, 60, 12, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 1, TDPCLK, .tdp = 25, .tdp_even = 1, .from = 60,
      /* the best here is a TDP so low that it slows a GPU that would run at full clock with little to do: real ones slow by themselves */
      .over = 0.28f, .sht = 0.03f, .gap_s = 2 },
    /* "best" knows no uneven frames: to have one in a thousand late takes an eighth more clock */
    { "V-Sync at 60 Hz", 0, 9, 16, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 700, 1, .vsync = 1, .miss = 15, .from = 240, .over = 0.25f },
    { "V-Sync at 40 Hz, hybrid", 1, 9, 16, 24, 4, 40, 40, 2000, 1, 1, 0, 1, 0, 700, 1, .vsync = 1, .miss = 15, .from = 240, .over = 0.19f },
    { "a light game, target 30: well below a quarter of the GPU's range", 0, 5, 9, 10, 4, 0, 30, 2000, 1, 1, 0, 1, 0, 600, 1, .from = 240,
      .over = 0.1f },
    { "a very light game, target 40: the GPU at its lowest clock, the CPU below its floor", 0, 8, 5, 4.3f, 2, 0, 40, 2000, 1, 1, 0, 1, 0, 600, 1, .from = 120,
      .fmax = 56, .sht = 0.03f },
    { "the same, and the GPU tells its clock and load", 0, 8, 5, 4.3f, 2, 0, 40, 2000, 1, 1, 0, 1, 0, 600, 1, .from = 120, .tells = 1,
      .fmax = 56, .sht = 0.03f },
    { "a heavy CPU beside a GPU at its lowest clock: no more frames than asked for", 0, 28, 5, 3, 2, 0, 40, 2000, 1, 1, 0, 1, 0, 600, 1, .from = 120,
      .gceil = 300, .fmax = 42, .sht = 0.03f },
    { "a GPU ceiling that is too low for the target", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 300, 0, .gceil = 900, .from = 60 },
    { "the same ceiling, found under another TDP", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 500, 1, .gceil = 900, .stale = 1,
      .from = 240, .over = 0.12f },
    { "a turbo limit of the user's", 0, 26, 70, 20, 6, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .turbo = 3000, .from = 240, .over = 0.12f },
    { "the same game again two minutes later: no search from the top", 0, 9, 16, 20, 4, 0, 45, 2000, 1, 1, 0, 1, 0, 460, 1, .other_s = 300,
      .other_len = 120, .other_fps = 60, .from = 422, .to = 452, .over = 0.13f },
    /* critique of 1.8.0, 27: one level of unrest and one change a run could not show that it stops in a calm scene, or what other chips do */
    { "calm: hardly any ups and downs", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .calm = 0.2f, .from = 60, .over = 0.12f, .sht = 0.02f },
    { "calm, a heavy CPU", 0, 26, 70, 20, 6, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .calm = 0.2f, .from = 60, .over = 0.12f, .sht = 0.02f },
    { "another scene every 20 s", 0, 9, 16, 20, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 640, 1, .every = 20, .from = 80, .over = 0.2f, .sht = 0.03f, .gap_s = 2 },
    { "another scene every 20 s, hybrid", 1, 9, 16, 20, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 640, 1, .every = 20, .from = 80, .over = 0.2f, .sht = 0.03f, .gap_s = 2 },
    { "a main thread of 14 Mcycles, a voltage floor at 2.3 GHz", 0, 14, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .vfloor = 2300, .from = 120,
      .over = 0.12f, .sht = 0.02f },
    { "V-Sync, another scene every 20 s", 0, 9, 16, 16, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 640, 1, .vsync = 1, .miss = 60, .every = 20, .from = 80 },
    { "the CPU's part first, then the GPU's", 0, 10, 16, 14, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .serial = 1, .from = 60, .over = 0.2f, .sht = 0.04f },
    { "a GPU limit that the chip ignores: the TDP takes over", 0, 9, 16, 14, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .deaf = 2, .tdp_clk = 1, .tdp = 25,
      .from = 120, .over = 0.15f, .sht = 0.03f },
    { "11 W, out of reach, then 20 W at 300 s", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 500, 1, TDPCLK, .tdp = 11, .tdp2_s = 300, .tdp2 = 20,
      .from = 304, .sht = 0.03f, .gap_s = 2 },
    { "the user's own max clocks are ceilings", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 300, 0, .topc = 3000, .topg = 900, .from = 60 },
    /* second look at 1.9: what one change after a calm start does. A menu that needs next to nothing, then play: the way up from the lowest TDP */
    { "the TDP, a light menu for 300 s, then play", 0, 3, 4, 1.5f, 4, 0, 60, 2000, 1, 1, 300, 10.0f, 0, 600, 1, TDPCLK, .tdp = 25, .from = 306, .sht = 0.03f,
      .gap_s = 3, .over = 0.2f },
    { "the same with a target of 30, and the CPU does more too", 0, 4, 6, 2.2f, 4, 0, 30, 2000, 1, 1, 300, 11.0f, 0, 600, 1, TDPCLK, .tdp = 20, .change_all = 1,
      .from = 310, .sht = 0.03f, .gap_s = 3 },
    { "the TDP, a light game and no power reading", 0, 6, 10, 5, 4, 0, 40, 0, 0, 1, 0, 1, 0, 400, 1, TDPCLK, .tdp = 25, .from = 240, .over = 0.15f, .sht = 0.03f },
    { "8 W, out of reach with a GPU clock, then 25 W at 300 s", 0, 36, 54, 14, 5, 0, 60, 2000, 1, 1, 0, 1, 0, 500, 1, .tdp = 8, .tdp2_s = 300, .tdp2 = 25,
      .from = 304, .sht = 0.03f, .gap_s = 2 },
    { "10 W, out of reach with a GPU clock, then an easier scene", 0, 36, 54, 18, 5, 0, 60, 2000, 1, 1, 300, 0.3f, 0, 500, 1, .tdp = 10,
      .from = 304, .sht = 0.03f, .gap_s = 2 },
    { "EPP keeps its place in 6 s of loading and other scenes", 0, 26, 50, 16, 5, 0, 60, 2000, 1, 1, 0, 1, 0, 700, 1, .load_s = 90, .load_len = 6, .every = 40,
      .from = 60, .epp_free = 8 },
    { "an EPP that does hold the CPU back, then an easier scene", 0, 60, 40, 12, 5, 0, 60, 2000, 1, 1, 300, 0.6f, 0, 700, 1, .epp_hold = 30, .change_all = 1,
      .from = 30, .to = 300, .sht = 0.04f, .epp_free = 700, .epp_back = 420 },
    /* the two parts work at the same time and each has time to spare: a late frame is no reason to raise both */
    { "V-Sync at 40 Hz, both parts busy", 0, 24, 40, 22, 5, 40, 40, 2000, 1, 1, 0, 1, 0, 700, 1, .vsync = 1, .miss = 15, .from = 240, .over = 0.07f },
    /* a GPU that has time to spare draws all of the TDP that is left: a CPU that has just what it needs does not keep it there, nor below that */
    { "V-Sync, the TDP, both parts busy", 0, 20, 30, 18, 5, 60, 60, 2000, 1, 1, 0, 1, 0, 700, 1, TDPCLK, .tdp = 25, .vsync = 1, .miss = 20, .from = 240, .over = 0.22f },
    { "V-Sync, a TDP of 15 W that is all needed at times", 0, 28, 40, 18, 5, 60, 60, 2000, 1, 1, 0, 1, 0, 700, 1, TDPCLK, .tdp = 15, .vsync = 1, .miss = 22,
      .from = 240, .over = 0.30f },
    { "max clocks of Windows and of the GPU page are ceilings", 0, 9, 16, 24, 4, 0, 60, 2000, 1, 1, 0, 1, 0, 300, 0, .winc = 3000, .drvg = 900, .from = 60 },
    { "Windows keeps one P-core awake, hybrid", 1, 6, 12, 18, 4, 60, 60, 2000, 1, 1, 0, 1, 0, 400, 1, .keep_p = 1, .from = 200, .over = 0.12f },
};

static void machine(int hybrid)
{
    memset(&g_plat, 0, sizeof g_plat);
    g_plat.vendor = hybrid ? VENDOR_INTEL : VENDOR_AMD;
    g_plat.epp = 1;
    NP = hybrid ? 4 : 8;
    NE = hybrid ? 8 : 0;
    int lp = 0;
    for (int c = 0; c < NP; c++)
        for (int t = 0; t < 2; t++) { g_plat.cls[lp] = (uint8_t)(hybrid ? 1 : 0); g_plat.core_of[lp++] = (uint8_t)c; }
    for (int c = 0; c < NE; c++) { g_plat.cls[lp] = 0; g_plat.core_of[lp++] = (uint8_t)(NP + c); }
    g_plat.nlogical = lp;
    g_plat.ncores = NP + NE;
    g_plat.hybrid = hybrid;
    g_plat.max_class = hybrid ? 1 : 0;
    g_plat.n_class1 = hybrid ? NP * 2 : 0;
    g_plat.n_class0 = hybrid ? NE : NP * 2;
    g_plat.ncores1 = hybrid ? NP : 0;
    g_plat.ncores0 = hybrid ? NE : NP;
}

static int restored(const char *when, int epp)
{
    DWORD pmax = S->user_pmax ? (DWORD)S->user_pmax : S->user_s ? (DWORD)(S->user_p * 100 / NP) : 100;
    if (S->user_epp) epp = S->user_epp;
    int ok = ws_get(&G_EPP0) == (DWORD)epp && ws_get(&G_EPP1) == (DWORD)epp && ws_get(&G_CPMAX0) == 100 && ws_get(&G_CPMAX1) == pmax &&
             ws_get(&G_CPMIN0) == (S->user_epp ? 20 : 5) && ws_get(&G_CPMIN1) == 5;
    if (!ok)
        printf("    FAIL settings not restored %s: EPP %lu/%lu CPMAX %lu/%lu CPMIN %lu/%lu\n", when, ws_get(&G_EPP0),
               ws_get(&G_EPP1), ws_get(&G_CPMAX0), ws_get(&G_CPMAX1), ws_get(&G_CPMIN0), ws_get(&G_CPMIN1));
    return ok;
}

/* ---------- what the scenarios from 13 up check ---------- */

enum { RUN_SHOW, RUN_BASE, RUN_QUIET };
#define N_BASIC 13

static int in_table;

static int judge(const scen *s, int ok, int mode)
{
    pv off = stock();
    best b = oracle(s->like ? s->like : s->target);
    if (s->every) {
        b.p = 0;
        for (int i = 0; i < PH_ARRAY(scenes); i++) { gscale = scenes[i]; b.p += oracle(s->target).p / PH_ARRAY(scenes); }
    }
    double n = w_n > 0 ? w_n : 1, p = w_p / n, f = w_f / n, fc = w_frames / n * 1000, sh = w_short / n;
    double over = b.c ? p / b.p - 1 : 0, rel = f / off.fps;
    int f_over = s->over > 0 && over > s->over, f_off = s->off > 0 && rel < s->off, f_sht = s->sht > 0 && sh > s->sht,
        f_gap = s->gap_s && w_gap > s->gap_s * 1000.0, f_seen = s->other_s && !s->no_game && !s->stops && (seen_ms < 0 || seen_ms > 1200),
        f_min = (s->fmin > 0 && fc < s->fmin) || (s->fmax > 0 && fc > s->fmax), f_user = s->user_s && max_p > s->user_p, f_tries = s->broken_s && (untold || broken_tries > s->broken_len * 3 / 2);
    double miss = w_miss / n * 60000;
    int f_miss = s->vsync && miss > s->miss;
    ok &= !f_miss;
    if (s->vsync && (mode == RUN_SHOW || in_table)) printf("  %.1f late frames a minute\n", miss);
    if (f_miss) printf("    FAIL seed %d: %.1f late frames a minute\n", seed, miss);
    int f_deaf = s->deaf == 1 ? gpu_refused != 1 : s->deaf && gpu_side() != &tdp_clk, f_unc = cap_unc != UNC_TOP;
    ok &= !f_deaf && !f_unc && !f_over && !f_off && !f_sht && !f_gap && !f_seen && !f_min && !(s->pause_s && pause_restored != 1) && !f_user && !f_tries;
    if (mode == RUN_SHOW || in_table)
        printf("  %.2f W (off %.2f, best %.2f), %.1f fps (off %.1f), short %.1f%%, %.1f s in one go; %.1f frames counted; CPU %.0f, %.1f cores\n",
               p, off.p_sys, b.c ? b.p : 0.0, f, off.fps, sh * 100, w_gap / 1000, fc, w_cap / n, w_cores / n);
    if ((mode == RUN_SHOW || in_table) && s->other_s && !s->stops)
        printf("  the game was seen %d ms after it came to the front; PresentMon read %d times in %d s\n", seen_ms, simfps_wakes, s->dur_s);
    if (f_deaf) printf("    FAIL seed %d: a clock that is ignored was given up %d times\n", seed, gpu_refused);
    if (f_unc) printf("    FAIL seed %d: the uncore stays at %d MHz\n", seed, cap_unc);
    if (s->unc && (mode == RUN_SHOW || in_table)) printf("  uncore %.0f MHz, best %d\n", w_unc / n, b.unc);
    if (f_over) printf("    FAIL seed %d: power %.1f%% above the best\n", seed, over * 100);
    if (f_off) printf("    FAIL seed %d: %.1f%% of the frame rate without AutoTDP\n", seed, rel * 100);
    if (f_sht) printf("    FAIL seed %d: frames short %.1f%% of the time\n", seed, sh * 100);
    if (f_seen) printf("    FAIL seed %d: the game was seen %d ms after it came back\n", seed, seen_ms);
    if (s->pause_s && pause_restored != 1) printf("    FAIL seed %d: the user's settings were not back during the pause\n", seed);
    if (f_min) printf("    FAIL seed %d: %.1f frames a second, not %.1f\n", seed, fc, s->fmax > 0 ? s->fmax : s->fmin);
    if (f_user) printf("    FAIL seed %d: %d P-cores in use, the profile allows %d\n", seed, max_p, s->user_p);
    if (f_tries) printf("    FAIL seed %d: %d tries to set the clock in %d s%s\n", seed, broken_tries, s->broken_len,
                        untold ? ", and it was shown as set" : "");
    if (f_gap) printf("    FAIL seed %d: frames short for %.1f s in one go\n", seed, w_gap / 1000);
    return ok;
}

/* mode: 0 print and check, 1 the clocks-only baseline (no checks), 2 check quietly */

/* after a plan switch both plans, each with its own values */
static int restored_all(const char *when)
{
    if (!plan) return restored(when, 33);
    int ok = 1;
    plan = 0;
    ok &= restored(when, 33);
    plan = 1;
    if (ws_get(&G_EPP0) != 60 || ws_get(&G_EPP1) != 60 || ws_get(&G_CPMAX0) != 100 || ws_get(&G_CPMAX1) != 100 || ws_get(&G_CPMIN1) != 10) {
        printf("    FAIL the new plan is not back to its own settings %s: EPP %lu CPMAX %lu/%lu\n", when, ws_get(&G_EPP1),
               ws_get(&G_CPMAX0), ws_get(&G_CPMAX1));
        ok = 0;
    }
    return ok;
}

static int run(int idx, int cores, int epp_mode, double *power, int mode)
{
    const scen *s = &scens[idx];
    S = s;
    machine(s->hybrid);
    nws[0] = nws[1] = ws_writes = plan = 0;
    commit_t = 0;
    gscale = cscale = 1.0;
    epp_low = epp_late = no_watts = 0;
    tdp_w = s->tdp;
    wob_c = wob_g = fps_avg = e_acc = 0;
    limit_now = s->limit;
    bat_val = -1;
    rng = 88172645463325252ull + (uint64_t)idx * 7919 + (uint64_t)seed * 104729;
    T += 100000;
    T0 = bat_t = T;
    T_end = T0 + (uint64_t)s->dur_s * 1000;
    stat_t0 = T0 + (uint64_t)(s->quit_s ? s->quit_s - 60 : s->dur_s - 60) * 1000;
    stat_p = stat_n = stat_short = stat_all = 0;
    min_p = min_e = min_total = 99;
    max_p = 0;
    pause_restored = pre_cores = post_cores = -1;
    churn = 0;
    cap_cpu = cpu_clk.max_mhz;
    cap_gpu = gpu_clk.max_mhz;
    game_on = 1;
    no_gpu = s->no_gpu;
    has_tdp = s->tdp_clk;
    tdp_clk.max_mhz = cap_tdp = (int)(s->tdp * 1000);
    tdp_at = s->tdp;
    stale_ceil = s->stale;
    autotdp_forget();               /* each one is a game never seen before */
    has_unc = s->unc;
    cap_unc = UNC_TOP;
    gpu_refused = gpu_clk.off = 0;
    gpu_deaf = s->deaf;
    gpu_clk.fixed = s->deaf == 1;
    gpu_clk.cur = s->deaf || s->tells ? gpu_cur : NULL;
    gpu_clk.util = s->deaf || s->tells ? gpu_util : NULL;
    gpu_clk.refused = s->deaf == 1 ? gpu_gone : NULL;
    has_profile = s->profile;
    clk_broken = gpu_broken = broken_tries = 0;
    refuse_end = 0;
    memset(tm, 0, sizeof tm);
    sim_front = was_game = hitched = untold = 0;
    sim_apps[APP_GAME].kind = s->windowed;
    sim_apps[APP_OTHER].kind = s->other_kind;
    for (int i = 0; i < PH_ARRAY(rows); i++) rows[i].active = 0;
    next_f = (double)T;
    next_hitch = (double)T + s->hitch_s * 1000.0 * urand();
    next_load = (double)T + s->load_s * 1000.0 * urand();
    load_end = 0;
    w_on = 0;
    w_frames = w_p = w_f = w_n = w_short = w_gap = w_run = ch_short = w_cap = w_cores = w_unc = w_miss = 0;
    seen_ms = -1;
    simfps_init();

    ctls[K_TARGET].val = 2;
    ctls[K_FPS].val = s->target;
    ctls[K_TARGET].active = ctls[K_FPS].active = 1;
    ctls[K_GPUCEIL].val = s->gceil;
    ctls[K_CPUMAX].val = s->topc; ctls[K_CPUMAX].active = s->topc > 0;
    ctls[K_GPUMAX].val = s->topg; ctls[K_GPUMAX].active = s->topg > 0;
    ctls[K_CORES].val = cores;
    ctls[K_EPP].val = epp_mode;
    if (s->user_pmax) {         /* as his plan has it, not as something that Phawx ON wrote */
        wset *w = ws_find(plan, &G_CPMAX1);
        w->ac = w->dc = (DWORD)s->user_pmax;
    }
    if (s->turbo) ph_ctl_apply(ph_ctl_find("cpu.turbo_p"), s->turbo);
    if (s->winc) ph_ctl_apply(ph_ctl_find("cpu.freqcap"), s->winc), ph_ctl_apply(ph_ctl_find("cpu.freqcap_p"), s->winc);
    if (s->drvg) ph_ctl_apply(ph_ctl_find("intelgpu.maxclk"), s->drvg);
    if (s->user_epp) { ph_ctl_apply(ph_ctl_find("power.epp"), s->user_epp); ph_ctl_apply(ph_ctl_find("cpu.parkmin"), 20); }
    for (int i = 0; i < 20; i++) plant(50);

    g_slog = 1;
    slog_rows = slog_closed = 0;
    memset(&slog_last, 0, sizeof slog_last);
    slog_exe[0] = 0;
    if (start_locked()) { printf("    FAIL AutoTDP did not start\n"); return 0; }
    int ok = 1;
    if (s->stops) {
        T_end = T0 + (uint64_t)(s->other_s + 2) * 1000;
        worker(NULL);
        autotdp_stop();
        while (T < T0 + (uint64_t)(s->other_s + s->other_len + 2) * 1000) plant(50);
        T_end = T0 + (uint64_t)s->dur_s * 1000;
        if (start_locked()) ok = 0;
        slog_closed = 0;
    }
    worker(NULL);
    /* "EPP 0 while active" keeps it at 0 without a game too */
    if (s->quit_s) ok &= restored("once the game quit", epp_mode == EPP_ZERO ? 0 : 33);
    wchar_t st1[128], st2[128];
    fmt_status(NULL, 0, st1, 128);
    fmt_power(NULL, 0, st2, 128);
    int end_c = cap_cpu, end_g = cap_gpu, end_np = cur_np(), end_ne = cur_ne(), end_epp = epp_now();
    /* what the sliders show is what AutoTDP applied */
    if (!s->quit_s && !s->no_game) {
        ph_ctl pc = { .key = "cpu.cores_p", .flags = CF_AUTOTDP }, ec = { .key = s->hybrid ? "cpu.cores_e" : "cpu.cores", .flags = CF_AUTOTDP };
        ph_ctl ep = { .key = "power.epp", .flags = CF_AUTOTDP }, mn = { .key = "cpu.parkmin", .flags = CF_AUTOTDP };
        int32_t v;
        int bad = 0;
        publish(ph_ms(), 0, 0, (float)fps_avg, -1, -1.0f, 0);
        if (autotdp_live(&ctls[K_CPUMAX], &v) == 0 || (v != cap_cpu && !s->clobber)) bad = 1;
        if (!no_gpu && !s->deaf && (autotdp_live(&ctls[K_GPUMAX], &v) == 0 || v != cap_gpu)) bad = 2;
        if (!autotdp_live(&ep, &v) || v != end_epp) bad = 3;
        /* a kind of core it does not manage (at its floor already, as the user set) stays the user's */
        if (s->hybrid && (kn[KN_CORE1].on ? !autotdp_live(&pc, &v) || v != kn[KN_CORE1].cur : autotdp_owns(&pc))) bad = 4;
        if (kn[KN_CORE0].on ? !autotdp_live(&ec, &v) || v != kn[KN_CORE0].cur : autotdp_owns(&ec)) bad = 5;
        if (!cores && (autotdp_owns(&pc) || autotdp_owns(&ec))) bad = 6;   /* not its to hold */
        if (autotdp_live(&mn, &v)) bad = 7;                                  /* a percentage, no live count */
        if (bad) { printf("    FAIL the sliders would not show what AutoTDP applied (%d)\n", bad); ok = 0; }
    }
    /* what the rows say where there is no GPU clock */
    int told = 0;
    for (int i = 0; i < K_COUNT; i++) {
        wchar_t t[128] = L"";
        if (ctls[i].type == CT_STATUS && !(ctls[i].flags & CF_HIDDEN)) { ctls[i].fmt(&ctls[i], 0, t, 128); told |= wcsstr(t, L"No GPU clock control") != NULL; }
    }
    if (told != (no_gpu || s->deaf) || (no_gpu && !s->no_game && !wcsstr(st1, L"out of reach") && !wcsstr(st1, s->tdp_clk ? L"TDP" : L"no GPU control"))) {
        printf("    FAIL no GPU clock control: %d, told: %d, status \"%ls\"\n", no_gpu, told, st1);
        ok = 0;
    }
    if (s->gceil && !s->fmax && !wcsstr(st1, L"ceiling") == !s->stale) { printf("    FAIL a ceiling in the way, status \"%ls\"\n", st1); ok = 0; }
    if ((s->topc && (dc.ceil != s->topc || cap_cpu > s->topc)) || (s->topg && (dg.ceil != s->topg || cap_gpu > s->topg || !wcsstr(st1, L"GPU max clock")))) {
        printf("    FAIL the user's max clocks: %d %d, status \"%ls\"\n", cap_cpu, cap_gpu, st1);
        ok = 0;
    }
    if (s->winc && (dc.ceil != s->winc || cap_cpu > s->winc || dg.ceil != s->drvg || cap_gpu > s->drvg || !wcsstr(st1, L"GPU max clock"))) {
        printf("    FAIL the max clocks of Windows and of the GPU page: %d of %d, %d of %d, status \"%ls\"\n", cap_cpu, dc.ceil, cap_gpu, dg.ceil, st1);
        ok = 0;
    }
    if (s->epp_free && (epp_low > s->epp_free || epp_late)) { printf("    FAIL EPP under 50 for %d s, %d s of it without a reason\n", epp_low, epp_late); ok = 0; }
    if (s->epp_hold && !epp_low) { printf("    FAIL EPP 0 was never used\n"); ok = 0; }
    /* the power that the row and the log show, also where it is looked at once a second only */
    if (s->calm && no_watts > 20) { printf("    FAIL no power shown for %d s\n", no_watts); ok = 0; }
    if (s->turbo && (dc.ceil != s->turbo || cap_cpu > s->turbo)) { printf("    FAIL a turbo limit of %d, ceiling %d\n", s->turbo, dc.ceil); ok = 0; }
    if (s->crash) {
        autotdp_crash_release(GetCurrentThreadId());
        dom_release(&dc); dom_release(&dg); kn_restore();     /* by then the backends have done this */
        if (autotdp_running()) { printf("    FAIL still running after a crash\n"); ok = 0; }
    }
    if (s->no_game && (end_epp != 33 || end_np != NP || end_c != cpu_clk.max_mhz || simfps_wakes > s->dur_s * 4)) {
        printf("    FAIL tuned with no game in front: CPU %d, %d cores, EPP %d; PresentMon read %d times in %d s\n", end_c, end_np,
               end_epp, simfps_wakes, s->dur_s);
        ok = 0;
    }
    if (s->refuse) {
        /* the drivers refused as the game quit, and do again as AutoTDP is turned off in a game */
        if (cap_cpu != cpu_clk.max_mhz || cap_gpu != gpu_clk.max_mhz) { printf("    FAIL clock caps left on once the game quit\n"); ok = 0; }
        dc.cur = 2000; dg.cur = 900;
        dom_apply(&dc, 1); dom_apply(&dg, 1);
        clk_broken = gpu_broken = 1;
        refuse_end = T + (uint64_t)s->refuse * 1000;
        g_main = (HWND)1;
        autotdp_stop();
        if (cap_cpu != 2000 || cap_gpu != 900) { printf("    FAIL the clocks did not refuse\n"); ok = 0; }
        timers((s->refuse * 3 + 4) * 1000);
        g_main = NULL;
        if (tm[TM_CAPS].t) { printf("    FAIL it still tries to free the clocks\n"); ok = 0; }
    }
    autotdp_stop();
    ok &= restored_all("after stop");
    if (cap_cpu != cpu_clk.max_mhz || cap_gpu != gpu_clk.max_mhz || cap_tdp != tdp_clk.max_mhz) {
        printf("    FAIL clock caps left on after stop\n");
        ok = 0;
    }
    /* the session log: a row a second while the game draws frames, closed at stop */
    int game_s = (s->quit_s ? s->quit_s : s->dur_s) - (s->pause_s ? 5 : 0) - (s->other_kind == SIM_WINDOW ? s->other_len : 0);
    /* (the crash path leaves files alone) */
    if (s->no_game) { }
    else if (slog_rows < game_s - 8 || slog_rows > game_s + 1 || slog_closed != !s->crash || slog_last.fps <= 0.0f ||
        slog_last.target <= 0 || lstrcmpW(slog_exe, L"game.exe")) {
        printf("    FAIL session log: %d rows for %d s of game, closed %d times\n", slog_rows, game_s, slog_closed);
        ok = 0;
    }
    g_slog = 0;
    /* with no main window (exiting) a stop leaves auto.on alone: it starts again next time */
    if (ctls[K_ON].active || ctls[K_ON].val) {
        printf("    FAIL a stop while exiting changed auto.on\n");
        ok = 0;
    }
    double p = stat_n > 0 ? stat_p / stat_n : 0;
    *power = p;
    if (mode == RUN_BASE) return ok;

    if (idx >= N_BASIC) return judge(s, ok, mode);

    best b = oracle(s->target);
    double shortf = stat_all > 0 ? stat_short / stat_all : 0;
    int floor_ok = s->hybrid ? min_e >= 1 && min_total >= 2 : min_total >= (NP + 1) / 2;
    int f_frames = s->reachable && shortf > 0.03, f_power = s->reachable && !s->quit_s && p > b.p * 1.12;
    int f_churn = s->dur_s >= 400 && churn > s->dur_s / 40;   /* a short run is still searching */
    int f_user = s->user_pmax && max_p > (s->user_pmax * NP + 99) / 100;
    /* a trial running when the frames stopped is abandoned, so only then may the cores differ */
    int f_pause = s->pause_s && (pause_restored != 1 || (post_cores != pre_cores && !pre_trial));
    ok &= !f_frames && !f_power && floor_ok && !f_churn && !f_user && !f_pause;
    if (mode == RUN_QUIET) {
        if (f_frames || f_power || !floor_ok || f_churn || f_user || f_pause)
            printf("    seed %d: frames short %.1f%%, power +%.1f%%, fewest cores %d, changes late %d%s%s\n", seed,
                   shortf * 100, (p / b.p - 1) * 100, min_total, churn, f_user ? ", too many P-cores" : "",
                   f_pause ? ", pause not handled" : "");
        return ok;
    }
    printf("  end: CPU %d GPU %d, %d P + %d E cores, EPP %d   [%ls | %ls]\n", end_c, end_g, end_np, end_ne, end_epp, st1, st2);
    if (b.c) {
        printf("  best: CPU %d GPU %d, %d P + %d E cores, EPP %d\n", b.c, b.g, b.np, b.ne, b.epp);
        printf("  power %.2f W, best %.2f W (+%.1f%%), ", p, b.p, (p / b.p - 1) * 100);
    } else {
        printf("  best: the target is out of reach\n  power %.2f W, ", p);
    }
    printf("without AutoTDP %.2f W; frames short %.1f%% of the time; fewest cores %d (%d P, %d E); changes late %d\n",
           stock().p_sys, shortf * 100, min_total, min_p, min_e, churn);
    if (f_frames) printf("    FAIL frame rate held only %.1f%% of the time\n", 100 - shortf * 100);
    if (f_power) printf("    FAIL power %.1f%% above the best\n", (p / b.p - 1) * 100);
    if (!floor_ok) printf("    FAIL went below the core floor\n");
    if (f_churn) printf("    FAIL still changing settings late: %d\n", churn);
    if (s->user_pmax) printf("  most P-cores used %d (the user allows %d)\n", max_p, (s->user_pmax * NP + 99) / 100);
    if (f_user) printf("    FAIL used more P-cores than the user allows\n");
    if (s->pause_s)
        printf("  pause: settings back to Windows' %s; cores %d before, %d after%s\n", pause_restored == 1 ? "yes" : "no",
               pre_cores, post_cores, pre_trial ? " (a trial was running)" : "");
    if (f_pause) printf("    FAIL the pause was not handled\n");
    return ok;
}

/* the longest lines of the Quick page beside their labels, at 100 % and 150 %: ui.c draws them in
   Segoe UI 12 px between the pin column and the edge of its 380 px. The font that stands in for it
   here is as wide within a few percent: 5 % to spare. */
static int fit(int k)
{
    int bad = 0;
    wchar_t t[128];
    HDC d = CreateCompatibleDC(NULL);
    ctls[k].fmt(&ctls[k], 0, t, PH_ARRAY(t));
    for (int q = 96; q <= 144; q += 48) {
        SIZE a, b;
        HFONT f = CreateFontW(-12 * q / 96, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ o = SelectObject(d, f);
        GetTextExtentPoint32W(d, ctls[k].label, lstrlenW(ctls[k].label), &a);
        GetTextExtentPoint32W(d, t, lstrlenW(t), &b);
        bad |= b.cx * 105 / 100 > (380 - 16 - 20 - 8 - 16) * q / 96 - a.cx;
        DeleteObject(SelectObject(d, o));
    }
    DeleteDC(d);
    if (bad) printf("    FAIL too long beside \"%ls\": \"%ls\"\n", ctls[k].label, t);
    return !bad;
}

static int texts_fit(void)
{
    int ok = 1;
    static scen none = { .target = 60 };
    S = &none;
    machine(1);
    running = 1;
    for (int trial = TK_NONE; trial <= TK_ALL; trial++)
        for (int i = 0; i < 8; i++) {
            st = (ph_auto_state){ .fps = 188, .target = 188, .cpu_mhz = 5800, .gpu_mhz = i & 1 ? 2800 : 0,
                                  .bottleneck = i & 2 ? 1 : 2, .power_mw = i & 4 ? 88800 : 188000, .cores = 20, .cores_on = 20,
                                  .cores_max = 24, .epp = 60, .trial = trial };
            ok &= fit(K_POWER) & fit(K_STATUS);
        }
    for (int by = 1; by <= 7; by++) {
        st = (ph_auto_state){ .fps = 188, .target = 188, .asked = 240, .cpu_mhz = 5800, .tdp_mw = 120000, .limit = by == 4 ? 0 : by };
        ok &= fit(K_STATUS) & fit(K_HINT);
        st.turbo = 2; st.ceil_mhz = 5800;
        ok &= fit(K_STATUS) & fit(K_HINT);
    }
    for (int i = 0; i < 6; i++) {
        /* no PresentMon, no service, no game; on and off */
        running = i & 1;
        memset(&st, 0, sizeof st);
        fake_pm = 1 + i / 2;
        ok &= fit(K_STATUS);
    }
    running = fake_pm = 0;
    return ok;
}

/* the target nobody has picked, the lower one that is offered, and the clocks that are kept */
static int targets(void)
{
    static const struct { int hz, def, fps; } want[] = { { 60, 0, 60 }, { 120, 5, 60 }, { 90, 1, 45 }, { 144, 2, 48 }, { 165, 2, 55 }, { 180, 5, 60 }, { 40, 0, 40 }, { 0, 0, 60 } };
    ph_ctl *t = &ctls[K_TARGET], *f = &ctls[K_FPS];
    int ok = 1;
    for (int i = 0; i < PH_ARRAY(want); i++) {
        t->active = f->active = 0;
        target_def(want[i].hz);
        if (t->val == want[i].def && target_fixed() == want[i].fps) continue;
        printf("    FAIL %d Hz: target %d, %d FPS\n", want[i].hz, t->val, target_fixed());
        ok = 0;
    }
    /* the user's own stays, and the numbers of the first three */
    t->active = 1; t->val = TG_RATE;
    target_def(120);
    ok &= t->val == TG_RATE && f->val == 60 && !target_fixed() && !lstrcmpW(target_ch[0], L"Refresh rate") && !lstrcmpW(target_ch[1], L"Half refresh") && !lstrcmpW(target_ch[2], L"Custom");
    t->val = 3; ok &= target_fixed() == 30;
    t->val = 5; ok &= target_fixed() == 60;
    /* Custom without a number of its own is 60, as in 1.8.0, and an old number is not the target of somebody who picked none */
    t->val = TG_CUSTOM; f->active = 0; target_def(144); ok &= target_fixed() == 60;
    t->active = 0; f->active = 1; f->val = 90; target_def(144);
    ok &= t->val == TG_CUSTOM && target_fixed() == 48 && f->val == 48 && f->def == 48 && !f->active;
    /* the same number at each multiple that a screen which follows it may go to; moved, it is the user's */
    target_def(48); ok &= target_fixed() == 48;
    target_def(90); ok &= target_fixed() == 45 && t->val == TG_HALF;
    target_def(45); ok &= target_fixed() == 45;
    target_def(144); set_fps(f, 50); f->val = 50; f->active = 1; target_def(144);
    ok &= t->active && t->val == TG_CUSTOM && target_fixed() == 50 && f->def == 60;
    hz_now = 120; ok &= easier(52) == 40 && easier(39) == 30 && easier(61) == 60;
    hz_now = 90; ok &= easier(52) == 45;
    hz_now = 60;
    st = (ph_auto_state){ .fps = 47, .target = 47, .asked = 60, .limit = 2, .easier = 45 };
    wchar_t b[64];
    fmt_easier(NULL, 0, b, 64);
    set_easier(&ctls[K_EASIER], 0);
    ok &= !lstrcmpW(b, L"Use 45 FPS") && t->val == TG_CUSTOM && f->val == 45;
    st.easier = 40;
    fmt_easier(NULL, 0, b, 64);
    set_easier(&ctls[K_EASIER], 0);
    ok &= target_fixed() == 40 && t->val == 4;
    /* what it found is the most it may use, until the same row is pressed again; the user's own come back then */
    st = (ph_auto_state){ .fps = 60, .cpu_mhz = 1850, .gpu_mhz = 1125 };
    ctls[K_CPUMAX].step = 100; ctls[K_GPUMAX].step = 50; ctls[K_GPUMAX].flags &= (uint16_t)~CF_HIDDEN;
    InterlockedExchange(&running, 1);
    set_keep(&ctls[K_KEEP], 0);
    dom_start(&dc, &cpu_clk); dom_start(&dg, &gpu_clk);
    dom_limits(&dc, 0, 2500);
    dom_limits(&dg, 0, 1100);
    ok &= V(K_CPUMAX) == 1900 && V(K_GPUMAX) == 1150 && dc.ceil == 1900 && dc.by_top && dg.ceil == 1100 && !dg.by_top;
    set_keep(&ctls[K_KEEP], 0);
    ok &= !ctls[K_CPUMAX].active && !ctls[K_GPUMAX].active;
    ph_ctl *cm = &ctls[K_CPUMAX], *gm = &ctls[K_GPUMAX];
    cm->val = 2500; cm->active = 1;
    fmt_keep(NULL, 0, b, 64); ok &= !b[0];
    set_keep(&ctls[K_KEEP], 0); fmt_keep(NULL, 0, b, 64);
    ok &= cm->val == 1900 && gm->val == 1150 && b[0];
    gm->val = 1000;                 /* changed since: that is the user's again */
    set_keep(&ctls[K_KEEP], 0); fmt_keep(NULL, 0, b, 64);
    ok &= cm->val == 2500 && cm->active && gm->val == 1000 && gm->active && !b[0];
    cm->active = gm->active = 0;
    /* a TDP that is only known from the device is not written where a clock slows the GPU */
    has_tdp = 1; tdp_clk.max_mhz = 15000; cap_tdp = 1; tdp_clk.rated = 1;
    tdp_hold(1); ok &= cap_tdp == 1;
    tdp_clk.rated = 0;
    tdp_hold(1); ok &= cap_tdp == 15000;
    /* the user's own TDP goes in the middle of a game: what was held for it goes too */
    tdp_clk.max_mhz = 9000; tdp_hold(1); ok &= cap_tdp == 9000;
    tdp_clk.max_mhz = 15000; tdp_clk.rated = 1; tdp_hold(1); ok &= cap_tdp == 15000;
    tdp_clk.rated = 0;
    tdp_hold(0);
    /* the sweet spot of Test clocks is a limit for play without AutoTDP; the same clock set by hand is one for both */
    ctls[K_GPUMAX].active = 1; ctls[K_GPUMAX].val = sweet_mhz = 1500;
    dom_limits(&dg, 0, 0);
    ok &= dg.ceil == gpu_clk.max_mhz && !dg.by_top;
    sweet_mhz = 0;
    dom_limits(&dg, 0, 0);
    ok &= dg.ceil == 1500 && dg.by_top;
    /* Keep these clocks counts for AutoTDP beside a sweet spot, above it as well as at just that clock, and gives it back */
    for (int at = 1500; at <= 1650; at += 150) {
        gm->active = 1; gm->val = sweet_mhz = 1500; st.gpu_mhz = at;
        set_keep(&ctls[K_KEEP], 0);
        dom_limits(&dg, 0, 0);
        ok &= gm->val == at && dg.ceil == at && dg.by_top == 1;
        set_keep(&ctls[K_KEEP], 0);
        dom_limits(&dg, 0, 0);
        ok &= gm->active && gm->val == 1500 && dg.ceil == gpu_clk.max_mhz;
    }
    cm->active = cm->val = sweet_mhz = 0;
    ctls[K_GPUMAX].active = 0; ctls[K_GPUMAX].val = 0;
    /* without a game a fixed clock goes back to what the driver has for that time, whatever ceiling Test clocks found;
       it is not fixed for that alone, and a maximum of the user's own stays */
    gpu_clk.fixed = 1; dom_start(&dg, &gpu_clk); dom_limits(&dg, 0, 1500); cap_gpu = 777;
    full_speed(); dom_idle(&dg, 1); ok &= cap_gpu == 777;
    dg.cur = 600; dom_apply(&dg, 0); ok &= cap_gpu == 600;
    full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == gpu_clk.max_mhz;
    gm->active = 1; gm->val = 1200; dom_limits(&dg, 0, 1500); full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 1200;
    /* fixed at it, though, only where the driver's own clock for that time is higher, as on the charger */
    gpu_clk.rest = gpu_rest;
    rest_mhz = 1400; full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 1200;
    rest_mhz = 900; full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 900;
    dom_limits(&dg, 0, 1500); full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 900 && dg.ceil == 1200;
    rest_mhz = 2000; full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 1200;
    /* also where Test clocks found a lower ceiling than that: it is not the user's */
    dom_limits(&dg, 0, 1000); full_speed(); dom_idle(&dg, 0); ok &= cap_gpu == 1200 && dg.ceil == 1000 && !dg.by_top;
    gpu_clk.rest = NULL;
    gm->active = gm->val = 0; dom_limits(&dg, 0, 0); dom_release(&dg); gpu_clk.fixed = 0;
    /* a TDP that goes up, as on the charger: the lever that was at the top goes with it, one below stays */
    has_tdp = 1;
    tdp_clk.max_mhz = 11000;
    dom_start(&dg, &tdp_clk);
    dom_limits(&dg, 0, 0);
    tdp_clk.max_mhz = 20000;
    dom_limits(&dg, 0, 0);
    ok &= dg.cur == 20000;
    dg.cur = 9000;
    tdp_clk.max_mhz = 25000;
    dom_limits(&dg, 0, 0);
    ok &= dg.cur == 9000;
    /* tries of EPP 0 that gave nothing make the next one wait, but not in another game */
    kn[KN_EPP].on = 1; kn[KN_EPP].home = kn[KN_EPP].cur = EPP_HOME; dc.cur = dc.ceil;
    for (int g = 0; g < 2; g++) {
        uint64_t t = 1000000 + (uint64_t)g * 9000000, end;
        kn_reset();
        for (int n = g ? 1 : 5; n; n--) {
            while (!brake) epp_brake(t += 250, 50.0f, 1);
            while (brake) epp_brake(t += 250, 50.0f, 1);
        }
        end = brake_next - t;
        ok &= g ? end <= 5000 : end > 300000;
    }
    /* a pause or alt-tab is no other game, and another one between does not mix them up */
    kn_reset();
    fails = 4; holds = 2; brake_next = T + 320000;
    leave(L"a.exe", 60, 0, 0, T);
    enter(L"b.exe", 60, T + 1000);
    ok &= !fails && !holds && !brake_next;
    leave(L"b.exe", 60, 0, 0, T + 3000);
    enter(L"a.exe", 60, T + 4000);
    ok &= fails == 4 && holds == 2 && brake_next == T + 320000;
    leave(L"a.exe", 60, 0, 0, T + 5000);
    enter(L"a.exe", 40, T + 6000);
    ok &= !fails && !holds && !brake_next;
    memset(away, 0, sizeof away);
    kn_reset();
    has_tdp = 0;
    InterlockedExchange(&running, 0);
    memset(&st, 0, sizeof st);
    dom_start(&dc, NULL); dom_start(&dg, NULL);
    t->active = f->active = 0;
    if (!ok) printf("    FAIL targets and kept clocks: \"%ls\", target %d, %d FPS\n", b, t->val, f->val);
    return ok;
}

/* what is kept in the settings: each GPU's own floor and ceiling, and where games settled */
static int keep_row(void)
{
    static scen none = { .target = 60 };
    S = &none;
    machine(0);
    no_gpu = gpu_clk.off = has_tdp = has_unc = stale_ceil = nini = 0;
    ph_ctl *f = &ctls[K_GPUFLOOR], *c = &ctls[K_GPUCEIL];
    f->val = 500; f->active = 1; c->val = 1800; c->active = 1;
    limits_follow();
    int ok = f->val == 500 && c->val == 1800;
    g_main = (HWND)1;
    ctls[K_TARGET].active = 1;
    set_target(&ctls[K_TARGET], ctls[K_TARGET].val = 2);
    ctls[K_FPS].val = 48; ctls[K_FPS].active = 1;
    followed = -1;
    timers(1000);
    ok &= followed == 0;            /* AutoTDP is off */
    InterlockedExchange(&running, 1);
    set_fps(&ctls[K_FPS], 48);
    timers(1000);
    ok &= followed == 48;
    ctls[K_TARGET].val = 0;
    set_target(&ctls[K_TARGET], 0);
    timers(1000);
    ok &= followed == 0;
    ctls[K_TARGET].active = ctls[K_FPS].active = 0;
    InterlockedExchange(&running, 0);
    g_main = NULL;
    set_gpudom(&ctls[K_GPUDOM], 1);
    ok &= !f->active && !f->val && !c->active && !c->val;
    c->val = 2600; c->active = 1;
    set_gpudom(&ctls[K_GPUDOM], 0);
    ok &= f->val == 500 && f->active && c->val == 1800 && c->active;
    set_gpudom(&ctls[K_GPUDOM], 1);
    ok &= !f->active && c->val == 2600 && c->active;
    /* started again, and that card is gone */
    lim_of[0] = 0;
    gpu2 = gpu_sel = 0;
    limits_follow();
    ok &= f->val == 500 && c->val == 1800;
    if (!ok) printf("    FAIL floor %d, ceiling %d\n", f->val, c->val);
    f->val = c->val = f->active = c->active = 0;

    dom_start(&dc, &cpu_clk);
    dom_start(&dg, &gpu_clk);
    dom_limits(&dc, 0, 0);
    dom_limits(&dg, 0, 0);
    kn_setup();
    kn_sync();
    for (int i = 0; i < 40; i++) {
        wchar_t e[32];
        ph_swprintf(e, 32, L"G\x00E4me %d.exe", i);
        dc.cur = 2000 + i * 10;
        dg.cur = 1000 + i * 5;
        memo_put(e, 60);
    }
    autotdp_save();
    memset(memos, 0, sizeof memos);
    memo_load();
    enter(L"g\x00E4ME 39.exe", 60, T + AWAY_MS * 9);
    int near_ = dc.cur >= 2390 && dc.cur <= 2600 && dg.cur >= 1195 && dg.cur <= 1300;
    enter(L"G\x00E4me 39.exe", 40, T + AWAY_MS * 9);
    int other = dc.cur == dc.soft && dg.cur == dg.soft;
    enter(L"G\x00E4me 2.exe", 60, T + AWAY_MS * 9);
    int old = dc.cur == dc.soft;
    /* a line that someone has edited */
    cfg_set_str(MEMO_SEC, "0", "60 0 99999999999 -5 1 1 1 1 broken.exe");
    cfg_set_str(MEMO_SEC, "1", "60 0 1");
    memset(memos, 0, sizeof memos);
    memo_load();
    enter(L"broken.exe", 60, T + AWAY_MS * 9);
    int sane = dc.cur <= dc.ceil && dc.cur >= dc.floor && dg.cur <= dg.ceil && dg.cur >= dg.floor && !memos[1].exe[0];
    autotdp_forget();
    if (!near_ || !other || !old || !sane || memos[0].exe[0] || cfg_get_str(MEMO_SEC, "0", (char[8]){ 0 }, 8)) {
        printf("    FAIL where games settled: %d %d %d %d\n", near_, other, old, sane);
        ok = 0;
    }
    dom_start(&dc, NULL);
    dom_start(&dg, NULL);
    nini = 0;
    return ok;
}

int main(int argc, char **argv)
{
    int only = -1, seeds = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) seeds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t")) in_table = 1;
        else only = atoi(argv[i]);
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    S = &scens[0];
    machine(S->hybrid);
    autotdp_register_ctls();
    if (in_table) {
        /* for comparing two versions: the numbers of every scenario and seed */
        for (int i = 0; i < PH_ARRAY(scens); i++) {
            if (only >= 0 && i != only) continue;
            for (seed = 1; seed <= seeds; seed++) {
                double p;
                printf("[%d.%d] ", i, seed);
                int ok = run(i, 1, EPP_TUNE, &p, RUN_QUIET);
                if (i < N_BASIC) printf("  %.2f W, short %.2f%%, ch10 %.1f%%\n", p, stat_all > 0 ? stat_short / stat_all * 100 : 0, ch_short / 100);
                else if (scens[i].change_s) printf("        ch10 %.1f%%\n", ch_short / 100);
                if (!ok) printf("        not ok\n");
            }
        }
        return 0;
    }
    if (seeds > 1) {
        /* the same scenarios with other scenes: only the failures and the spread */
        int fails = 0;
        for (int i = 0; i < (int)PH_ARRAY(scens); i++) {
            if (only >= 0 && i != only) continue;
            double lo = 1e9, hi = 0, sum = 0;
            int bad = 0;
            for (seed = 1; seed <= seeds; seed++) {
                double p;
                if (!run(i, 1, EPP_TUNE, &p, RUN_QUIET)) { bad++; printf("  [%d] seed %d failed\n", i, seed); }
                best b = i < N_BASIC || scens[i].over > 0 ? oracle(scens[i].like ? scens[i].like : scens[i].target) : (best){ 0 };
                if (i >= N_BASIC) p = w_p / (w_n > 0 ? w_n : 1);
                double r = b.c ? p / b.p : 1.0;
                lo = r < lo ? r : lo;
                hi = r > hi ? r : hi;
                sum += r;
            }
            printf("[%d] %-55s %d/%d ok, power vs best +%.1f%% .. +%.1f%% (mean +%.1f%%)\n", i, scens[i].name,
                   seeds - bad, seeds, (lo - 1) * 100, (hi - 1) * 100, (sum / seeds - 1) * 100);
            fails += bad;
        }
        return fails ? 1 : 0;
    }
    int fails = 0;
    if (only < 0) {
        printf("the texts on the Quick page\n");
        int ok = keep_row();
        printf("  kept in the settings: %s\n", ok ? "ok" : "FAILED");
        fails += !ok;
        ok = targets();
        printf("  targets: %s\n", ok ? "ok" : "FAILED");
        fails += !ok;
        ok = texts_fit();
        printf("  %s\n", ok ? "ok" : "FAILED");
        fails += !ok;
    }
    for (int i = 0; i < (int)PH_ARRAY(scens); i++) {
        if (only >= 0 && i != only) continue;
        printf("[%d] %s\n", i, scens[i].name);
        double p, p_old;
        int ok = run(i, 1, EPP_TUNE, &p, RUN_SHOW);
        if (!ok) {
            /* the scenes are chance: one unlucky one is no fault, two of three are */
            seed = 101;
            ok = run(i, 1, EPP_TUNE, &p, RUN_SHOW);
            seed = 102;
            ok = ok && run(i, 1, EPP_TUNE, &p, RUN_SHOW);
            seed = 0;
            printf("  %s\n", ok ? "with two other scenes it is fine" : "and with other scenes");
        }
        /* the same with only the clocks, as AutoTDP was before */
        if (i < N_BASIC) {
            int v = verbose;
            verbose = 0;
            run(i, 0, EPP_ZERO, &p_old, RUN_BASE);
            verbose = v;
            printf("  clocks only: %.2f W, so %.1f%% saved by cores and EPP\n", p_old, (1 - p / p_old) * 100);
        }
        printf("  %s\n", ok ? "ok" : "FAILED");
        fails += !ok;
    }
    printf(fails ? "%d scenario(s) failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
