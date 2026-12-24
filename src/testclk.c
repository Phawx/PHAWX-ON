#include "phawx.h"
#include <math.h>

/* Test clocks: the clocks between which AutoTDP should look on this very machine.

   AutoTDP finds the least clock that holds a frame rate by itself, but it does not know
   where the clocks stop doing anything: a CPU listed at 5.1 GHz that never gets past 4.6,
   a GPU that runs out of its power limit at 2.2, and at the other end the clock below
   which the same work costs more energy, not less. Both are different on every machine.

   So this loads one part at a time as hard as it goes, moves that part's clock limit
   through its range, and measures how much work gets done and what the package draws:
   - ceiling: the clock where more of it adds no more work;
   - floor: the clock that does the work for the least energy;
   - for the GPU also the sweet spot: the clocks at which the whole package does the most work per
     watt, up to where that has fallen by a fifth. Above it, speed gets expensive;
   - uncore: the same two by memory bandwidth and by how long a single read takes;
   - an iGPU that only takes a fixed clock (cpu/amd.c): whether the chip follows at all.
     Only then is that clock turned on;
   - memory: its speed and bandwidth, and that of a graphics card at each clock it takes, to show.

   Nothing is overclocked: no value is ever above what the backend offers as its highest.
   Each part goes through its range down and up again, so that a machine that gets warm
   does not make the later points look worse than they are. The two ways are compared: where
   they differ, something else was at work, and nothing is made of it.

   All of it at the user's own TDP, which is what the PC is played at. A ceiling that a power limit
   makes is not the chip's: the load is heavier than a game, which gets further within the same
   watts, and the limit holds the clock there anyway. So none is stored then. One of the CPU's goes
   with the TDP it was found at, see testclk_ceil_ok.

   The same window tests undervolts, further down; "Cycle the clocks" does it without a window.

   The worker only moves the clock domains and, for undervolts, the voltage. Everything else
   (settings, AutoTDP, the window) is the main thread's. */

#define SETTLE_MS 350
#define MAX_PTS   12
#define HOT_C     93            /* or a little below the temperature limit in force, see start() */
#define OTHERS    0.6           /* processors that other programs keep busy, from which on a reading is theirs too */
#define A_LITTLE  0.2           /* ... and from which on the result says that one was there */
#define DEEP      0.8           /* of the best work per watt: where the sweet spot ends */

typedef struct { int mhz; double work, work2, mw, down, up, mdown, mup; int held; } pt;

enum { W_NONE, W_TDP, W_HOT, W_CARD, W_UNKNOWN, W_BUSY };
typedef struct {
    int tested, reacts;
    int floor, ceil;            /* 0 = none needed; ceil -1 = not known this time */
    int why;                    /* W_*: why not */
} rail;

enum { TC_IDLE, TC_RUN, TC_DONE };
enum { END_OK, END_USER, END_POWER, END_SLEEP, END_FLAT, END_NOTHING, END_FOUND, END_NOROOM, END_NOEFFECT, END_UNSOUND, END_HELD, END_FAILED };
enum { M_CLOCKS, M_UVTEST, M_UVFIND, M_CYCLE };

static volatile LONG state, stop_tc, why;
static int mode;
static HANDLE worker_h;
static HWND win;
static rail r_cpu, r_gpu, r_unc;
static ph_clk *c_cpu, *c_gpu, *c_unc, *c_mem;
static int fixed_ok;                    /* the fixed iGPU clock: 1 it follows, -1 it does not */
static int fixed_used;                  /* ... and it has had one */
static int ram_mts, ram_gbs, vram_mhz, vram_pct;
static volatile LONG spent_ms, all_ms;  /* progress */
static const wchar_t *volatile what, *volatile phase;
static int sweet_lo, sweet_hi, sweet_work, sweet_mw;   /* the GPU's sweet spot; at its end, % of the speed and watts of the top */
static double others_sum;               /* what other programs kept busy, over all samples */
static int others_n;
static volatile LONG now_mhz, now_mw;
static int was_auto, tdp_low;           /* tdp_low: a higher one is to be had without a question */
static int tdp_at;                      /* the TDP in force during the test, mW, 0 = not known */
static int32_t tdp_ask;                 /* the TDP row's first question, which an answer takes away */
static wchar_t lines[8][96];
static int nlines, held, btn_sel;

static int can_use(void);
static void sweet_use(void);
static int32_t tdp_now(void);

/* what the battery holds, %; 100 where the charger is connected */
static int charge(void)
{
    SYSTEM_POWER_STATUS s;
    return GetSystemPowerStatus(&s) && s.ACLineStatus == 0 && s.BatteryLifePercent <= 100 ? s.BatteryLifePercent : 100;
}

/* ---------- what the points say ---------- */

static double top_work(const pt *p, int n, int second)
{
    double m = 0;
    for (int i = 0; i < n; i++) { double w = second ? p[i].work2 : p[i].work; if (w > m) m = w; }
    return m;
}

/* where the work stops growing with the clock, on the domain's grid. The points are in
   rising order. Below that clock the work goes up in proportion, so the last point clearly
   short of the top tells how much more clock it takes. */
static int edge(const pt *p, int n, int second, int step)
{
    double top = top_work(p, n, second);
    int k = -1;
    for (int i = 0; i < n; i++) if ((second ? p[i].work2 : p[i].work) < top * 0.97) k = i;
    if (k < 0) return p[0].mhz;
    if (k == n - 1) return p[n - 1].mhz;
    double w = second ? p[k].work2 : p[k].work;
    int m = w > 0 ? (int)((double)p[k].mhz * top / w + 0.5) : p[k + 1].mhz;
    m = (m + step - 1) / step * step;
    return PH_CLAMP(m, p[k].mhz + step, p[n - 1].mhz);
}

/* the power readings come so late that each still holds some of the point before */
static int slow_power(const pt *p, int n, double base)
{
    double late = 0;
    for (int i = 1; i < n - 1; i++) late += (p[i].mdown - p[i].mup) / (p[i].mw - base) / (n - 2);
    if (late > 0.12) ph_log("test clocks: the power reading is too slow (%.0f %%)", late * 100);
    return late > 0.12;
}

/* the lowest clock that costs hardly more energy for the same work than the best one.
   base: what the package draws anyway in a game. 0 = the readings do not say: the loaded part
   is not in them, or they come so late that each still holds some of the point before, which
   makes the way down read higher than the way up all along. */
static int cheapest(const pt *p, int n, double base)
{
    double best = 0;
    for (int i = 0; i < n; i++) {
        if (p[i].mw <= base + 200 || p[i].work <= 0) return 0;
        double e = (p[i].mw - base) / p[i].work;
        if (!i || e < best) best = e;
    }
    if (slow_power(p, n, base)) return 0;
    for (int i = 0; i < n; i++) if ((p[i].mw - base) / p[i].work <= best * 1.03) return p[i].mhz;
    return 0;
}

/* From the clock with the most work for all that the package draws, which is what the battery pays, to
   the one where that has fallen to DEEP of it. No further than the work goes on growing. */
static void sweet_spot(const pt *p, int n, int step)
{
    int b;
    double best = 0, w = 0, mw = 0, top = top_work(p, n, 0);
    sweet_lo = sweet_hi = 0;
    for (int i = 0; i < n; i++) {
        if (p[i].mw <= 200 || p[i].work <= 0) return;
        double e = p[i].work / p[i].mw;
        if (e > best) best = e;
    }
    if (slow_power(p, n, 0)) return;
    /* where the TDP holds the clock, all limits above it do the same: the lowest of them */
    for (b = 0; p[b].work / p[b].mw < best * 0.985; b++) { }
    int end = edge(p, n, 0, step), hi = p[n - 1].mhz;
    for (int i = b; i < n; i++) {
        double e = p[i].work / p[i].mw / best;
        if (e >= DEEP) continue;
        double e0 = p[i - 1].work / p[i - 1].mw / best, k = (e0 - DEEP) / (e0 - e);
        hi = (int)(p[i - 1].mhz + k * (p[i].mhz - p[i - 1].mhz)) / step * step;
        break;
    }
    if (hi > end) hi = end;
    sweet_lo = p[b].mhz;
    sweet_hi = hi > sweet_lo ? hi : sweet_lo;
    for (int i = 0; i < n; i++) {
        double k = i && p[i].mhz >= sweet_hi && p[i - 1].mhz < sweet_hi ? (double)(sweet_hi - p[i - 1].mhz) / (p[i].mhz - p[i - 1].mhz) : -1;
        if (p[i].mhz == sweet_hi) { w = p[i].work; mw = p[i].mw; break; }
        if (k >= 0) { w = p[i - 1].work + k * (p[i].work - p[i - 1].work); mw = p[i - 1].mw + k * (p[i].mw - p[i - 1].mw); break; }
    }
    sweet_work = (int)(w / top * 100 + 0.5);
    sweet_mw = (int)(mw / p[n - 1].mw * 100 + 0.5);
}

/* a clock that changes nothing is no limit: the driver or the firmware ignores it */
static int follows(const pt *p, int n)
{
    return n >= 2 && p[0].mhz * 10 <= p[n - 1].mhz * 8 && p[0].work < top_work(p, n, 0) * 0.9;
}

static void judge(rail *r, const pt *p, int n, double base, int step, int top)
{
    r->tested = n > 0;
    r->reacts = follows(p, n);
    r->floor = r->ceil = 0;
    if (!r->reacts) return;
    int c = edge(p, n, 0, step);
    r->ceil = c < top ? c : 0;
    int f = cheapest(p, n, base);
    if (f) r->floor = PH_CLAMP(f, p[0].mhz, c * 7 / 10 / step * step);
}

/* the uncore: more of it is only good for memory. The floor keeps most of that, so that
   AutoTDP's own trials decide between them by the power they save. */
static void judge_unc(rail *r, const pt *p, int n, int step, int top)
{
    r->tested = n > 0;
    r->reacts = n >= 2 && (p[0].work < top_work(p, n, 0) * 0.93 || p[0].work2 < top_work(p, n, 1) * 0.93);
    r->floor = r->ceil = 0;
    if (!r->reacts) return;
    int a = edge(p, n, 0, step), b = edge(p, n, 1, step), c = a > b ? a : b;
    r->ceil = c < top ? c : 0;
    for (int i = 0; i < n; i++)
        if (p[i].work >= top_work(p, n, 0) * 0.5 && p[i].work2 >= top_work(p, n, 1) * 0.7) { r->floor = p[i].mhz; break; }
    if (r->floor > c - step) r->floor = c - step;
}

/* ---------- measuring ---------- */

static int over(void) { return stop_tc; }

static int hots;                        /* points that were measured too hot after all */
static int cool_ms;                     /* time left for waiting until the chip is cooler */
static int hot_c = HOT_C;

static void rest(int ms) { for (int t = 0; t < ms && !over(); t += 50) Sleep(50); }

static void finish(int w) { if (!InterlockedExchange(&stop_tc, 1)) InterlockedExchange(&why, w); }

static int is_card(const ph_clk *d) { return d && d->vendor && !d->igpu; }

/* What the loaded part and the rest of the chip draw, -1 where the part is not in the reading. The
   battery's own gauge is good enough to show, but follows seconds later. */
static double power_now(int card)
{
    ph_power p;
    if (ph_power_read(&p)) return -1;
    double all = p.parts_mw > 0 ? p.parts_mw : p.sys_mw;
    if (all > 0) InterlockedExchange(&now_mw, (LONG)all);
    return p.parts_mw > 0 && (card ? p.gpu_mw : p.pkg_mw) >= 0 ? p.parts_mw : -1;
}

typedef struct { double work, mw; int others, held; } reading;

static void spent(int ms) { InterlockedExchangeAdd(&spent_ms, ms); }

/* Work per second and the draw over ms, with the clock at mhz. Too hot: the chip slows
   itself, so the reading would be about the cooler. Then it waits and tries once more. */
static int sample(ph_clk *d, int mhz, int ms, reading *o)
{
    const int card = is_card(d);
    for (int go = 0;; go++) {
        if (over() || (d && d->set_max(d, mhz))) return -1;
        InterlockedExchange(&now_mhz, mhz);
        rest(SETTLE_MS);
        power_now(card);                            /* the counters start here */
        ld_others();
        double t0 = ph_qpc_ms(), w0 = ld_done(), sum = 0;
        int n = 0, all = 0, hot = 0, c, by[2] = { 0 };
        for (; ph_qpc_ms() - t0 < ms && !over(); all++) {
            Sleep(125);
            double p = power_now(card);
            if (p > 0) { sum += p; n++; }
            if (!ph_cpu_temp(&c) && c >= hot_c) hot++;
            int h = d && d->held ? d->held(d) : -1;
            for (int k = 0; k < 2; k++) if (h > 0 && (h >> k & 1)) by[k]++;
        }
        if (over()) return -1;
        double dt = ph_qpc_ms() - t0;
        double busy = ld_others();
        o->others = busy > OTHERS;
        if (busy >= 0) { others_sum += busy; others_n++; }
        o->work = (ld_done() - w0) / dt * 1000.0;
        if (o->work <= 0) return -1;                /* the load has ended, with the graphics driver for example */
        o->mw = n * 2 > all ? sum / n : 0;
        o->held = (by[0] * 2 > all ? HB_POWER : 0) | (by[1] * 2 > all ? HB_HEAT : 0);
        if (hot * 125 < ms / 2) return 0;
        if (go || cool_ms <= 0) { hots++; return 0; }
        if (d) d->set_max(d, d->min_mhz);
        for (int i = 0; i < 40 && !over() && cool_ms > 0 && !ph_cpu_temp(&c) && c > hot_c - 13; i++, cool_ms -= 500) rest(500);
    }
}

static int begin(int kind, int vendor, int igpu)
{
    if (ld_begin(kind, vendor, igpu)) return -1;
    for (int i = 0; i < 160 && ld_done() <= 0 && !ld_errors() && !over(); i++) Sleep(50);      /* it gets its memory ready first */
    return over() || (ld_done() <= 0 && !ld_errors()) ? -1 : 0;
}

/* the points of a domain, rising. low: so many of them up to 2400 MHz, where a CPU in a handheld plays */
static int points(const ph_clk *d, pt *p, int want, int low_pct, int low)
{
    int step = d->step_mhz > 0 ? d->step_mhz : 50, lo = d->max_mhz * low_pct / 100;
    if (lo < d->min_mhz) lo = d->min_mhz;
    int n = 0, mid = 2400;
    if (low && (d->max_mhz < mid * 5 / 4 || lo > mid - low * step)) low = 0;
    for (int i = 0; i < want; i++) {
        int from = lo, to = d->max_mhz, k = i, of = want - 1;
        if (low && i < low) { to = mid; of = low - 1; }
        else if (low) { from = mid; k = i - low + 1; of = want - low; }
        int m = i == want - 1 ? d->max_mhz : (from + (int)((int64_t)(to - from) * k / of) + step / 2) / step * step;
        m = PH_CLAMP(m, d->min_mhz, d->max_mhz);
        if (!n || m > p[n - 1].mhz) p[n++] = (pt){ .mhz = m };
    }
    return n;
}

enum { V_SAME, V_FADED, V_OTHERS };       /* both ways agree; slower and slower at the top; they do not */

/* Down and up through the points. Slower at the highest clocks the second time is heat, or a power
   limit that let more through at first. Any other difference is somebody else's work. */
static int sweep(ph_clk *d, pt *p, int n, int ms, int second)
{
    int busy = 0, off = 0, fade = 0, at_top = 1;
    double top = 0;
    for (int k = 0; k < 2 * n; k++) {
        int i = k < n ? n - 1 - k : k - n;
        reading r;
        if (sample(d, p[i].mhz, ms, &r)) return -1;
        spent(SETTLE_MS + ms);
        busy += r.others;
        p[i].held |= r.held;
        if (k < n) { p[i].down = r.work; p[i].mdown = r.mw; }
        else { p[i].up = r.work; p[i].mup = r.mw; }
        if (r.work > top) top = r.work;
    }
    for (int i = n - 1; i >= 0; i--) {
        double w = (p[i].down + p[i].up) / 2, x = (p[i].down - p[i].up) / top;
        if (second) p[i].work2 = w;
        else { p[i].work = w; p[i].mw = p[i].mdown > 0 && p[i].mup > 0 ? (p[i].mdown + p[i].mup) / 2 : 0; }
        if (x <= 0.03) at_top = 0;
        if (at_top) fade += x > 0.06 ? 3 : 1;
        else if (x > 0.06 || x < -0.06) off++;
    }
    return busy > n / 2 || off ? V_OTHERS : fade >= 3 ? V_FADED : V_SAME;
}

/* One part, and once more where the two ways do not agree: another program may have ended, and a chip
   that was let above its power limit for the first half minute keeps to it by then. */
static int measure(int kind, ph_clk *d, pt *p, int n, int ms, int second)
{
    for (int go = 0;; go++) {
        ph_clk *g = c_gpu ? c_gpu : d;
        int r = begin(kind, g->vendor, g->igpu) ? -1 : sweep(d, p, n, ms, second);
        ld_end();
        if (over()) return -1;
        if (r <= V_SAME || go) return r;
        ph_log("test clocks: the two ways do not agree, once more");
        InterlockedExchangeAdd(&all_ms, 2 * n * (SETTLE_MS + ms));
    }
}

/* programs that are just finishing something: wait a little for them */
static void calm(void)
{
    ld_others();
    for (int i = 0; i < 10 && !over(); i++) { rest(1000); if (ld_others() <= OTHERS) break; }
}

/* What the chip draws with everything else awake, as it is in a game: one slow core that keeps the
   memory and all on the way to it busy. Deep idle would charge all that to the clock under test. */
static double awake_draw(void)
{
    double s = 0;
    int n = 0;
    InterlockedExchange(&now_mhz, 0);
    if (c_cpu) c_cpu->set_max(c_cpu, c_cpu->min_mhz);
    if (!begin(LD_WALK, 0, 0)) {
        rest(700);
        power_now(is_card(c_gpu));
        for (int i = 0; i < 6 && !over(); i++) {
            rest(250);
            double p = power_now(is_card(c_gpu));
            if (p > 0) { s += p; n++; }
        }
    }
    ld_end();
    if (c_cpu) c_cpu->reset(c_cpu);
    return n ? s / n : 0;
}

enum { N_CPU = 10, N_GPU = 10, N_UNC = 8 };

/* close enough to the TDP for that to be what stopped it */
static int at_tdp(double mw) { return mw > 0 && tdp_at > 0 && mw > tdp_at * 0.85; }

/* One core for where the clock ends, since it goes the highest; all of them for the energy. */
static void test_cpu(double base)
{
    pt one[MAX_PTS], all[MAX_PTS];
    int n = points(c_cpu, one, N_CPU, 20, 6), step = c_cpu->step_mhz > 0 ? c_cpu->step_mhz : 100;
    memcpy(all, one, sizeof all);
    what = L"CPU, one core";
    hots = 0;
    int r = measure(LD_CORE, c_cpu, one, n, 500, 0), hot_one = hots;
    if (r < 0 || over()) return;
    if (r == V_OTHERS) { r_cpu.why = W_BUSY; return; }
    judge(&r_cpu, one, n, 0, step, c_cpu->max_mhz);
    if (r_cpu.ceil && (hot_one || r == V_FADED)) { r_cpu.ceil = -1; r_cpu.why = W_HOT; }    /* where the cooler ends, not the chip */
    if (r_cpu.ceil && at_tdp(one[n - 1].mw)) { r_cpu.ceil = -1; r_cpu.why = W_TDP; }
    r_cpu.floor = 0;
    if (!r_cpu.reacts) return;
    what = L"CPU, all cores";
    r = measure(LD_CORES, c_cpu, all, n, 800, 0);
    c_cpu->reset(c_cpu);
    if (r < 0 || over()) return;
    /* all of them run into the TDP at the top, first a high one and then a lower one: the floor is far below */
    if (r != V_OTHERS) {
        rail a;
        judge(&a, all, n, base, step, c_cpu->max_mhz);
        r_cpu.floor = a.floor;
        if (r_cpu.ceil > 0 && r_cpu.floor > r_cpu.ceil * 7 / 10) r_cpu.floor = r_cpu.ceil * 7 / 10 / step * step;
    }
    for (int i = 0; i < n; i++)
        ph_log("test clocks: CPU %d MHz: one core %.0f, all %.0f at %.1f W", one[i].mhz, one[i].work, all[i].work, all[i].mw / 1000);
}

/* Does the chip take a fixed clock at all? Half of the highest one against a quarter, since a low TDP
   keeps the chip from more than that; where the two do the same work, again lower down. The clock the
   driver reports says it as well, where there is one. 1 yes, -1 no, 0 it cannot be told. */
static int takes_clock(ph_clk *d)
{
    double mw = 0;
    int hi = d->max_mhz / 2, step = d->step_mhz > 0 ? d->step_mhz : 50;
    for (int go = 0; go < 3; go++) {
        int mhz[2], real[2] = { 0 };
        double w[2];
        mhz[1] = PH_CLAMP(hi / step * step, d->min_mhz, d->max_mhz);
        mhz[0] = PH_CLAMP(hi / 2 / step * step, d->min_mhz, d->max_mhz);
        if (mhz[0] * 10 > mhz[1] * 8) break;
        for (int k = 1; k >= 0; k--) {
            reading r;
            if (sample(d, mhz[k], 700, &r)) return 0;
            w[k] = r.work;
            mw = r.mw;
            if (!d->cur || d->cur(d, &real[k])) real[k] = 0;
        }
        double q = w[0] / w[1], e = (double)mhz[0] / mhz[1];
        int near_ = 1;
        for (int k = 0; k < 2; k++) near_ &= real[k] > mhz[k] * 88 / 100 && real[k] < mhz[k] * 112 / 100;
        ph_log("test clocks: fixed clock %d and %d MHz: %.2f of the work, reads %d and %d", mhz[0], mhz[1], q, real[0], real[1]);
        if ((q < (1 + e) / 2 && q > e / 2) || (near_ && q < 0.93)) return 1;
        hi = mhz[0];
    }
    if (mw > 0 ? !at_tdp(mw) : !tdp_low) return -1;
    r_gpu.why = W_TDP;                              /* not even its lowest clocks fit */
    return 0;
}

static void test_gpu(double base)
{
    pt p[MAX_PTS];
    int n = points(c_gpu, p, N_GPU, 20, 0), step = c_gpu->step_mhz > 0 ? c_gpu->step_mhz : 50, card = is_card(c_gpu);
    what = L"GPU";
    if (c_gpu->fixed) {
        fixed_used = 1;
        int r = begin(LD_GPU, c_gpu->vendor, c_gpu->igpu) ? 0 : takes_clock(c_gpu);
        ld_end();
        if (r) fixed_ok = r;
        if (r <= 0) { c_gpu->reset(c_gpu); r_gpu.tested = r < 0; return; }
    }
    hots = 0;
    int r = measure(LD_GPU, c_gpu, p, n, 900, 0);
    c_gpu->reset(c_gpu);
    if (r < 0 || over()) return;
    if (r == V_OTHERS) { r_gpu.why = W_BUSY; return; }
    judge(&r_gpu, p, n, base, step, c_gpu->max_mhz);
    if (r_gpu.reacts) sweet_spot(p, n, step);
    int top = p[n - 1].held | p[n - 2].held;
    double mw = p[n - 1].mw;
    /* An end that a limit makes is not the GPU's own: a game's work is lighter and gets further with it */
    int y = hots || (top & HB_HEAT) ? W_HOT : top & HB_POWER ? (card ? W_CARD : W_TDP) : !card && at_tdp(mw) ? W_TDP : r == V_FADED ? W_HOT :
            card ? (c_gpu->held && c_gpu->held(c_gpu) >= 0 ? W_NONE : W_UNKNOWN) : tdp_at && mw > 0 ? W_NONE : W_UNKNOWN;
    if (r_gpu.ceil && y) { r_gpu.ceil = -1; r_gpu.why = y; }
    for (int i = 0; i < n; i++) ph_log("test clocks: GPU %d MHz: %.0f at %.1f W%s", p[i].mhz, p[i].work, p[i].mw / 1000, p[i].held ? ", held back" : "");
}

/* the lowest clock of a graphics card's memory that still moves nearly as much: to show, for its row */
static void test_vram(void)
{
    double w[2] = { 0 };
    what = L"GPU memory";
    vram_mhz = vram_pct = 0;
    if (!c_mem || begin(LD_GCOPY, c_mem->vendor, 0)) { ld_end(); return; }
    for (int i = 0; i < c_mem->nlist && !over(); i++) {
        reading r;
        if (sample(c_mem, (int)c_mem->list[i], 700, &r)) break;
        spent(SETTLE_MS + 700);
        if (!i) w[0] = r.work;
        if (r.work < w[0] * 0.9) break;
        vram_mhz = (int)c_mem->list[i];
        vram_pct = (int)(r.work / w[0] * 100 + 0.5);
    }
    ld_end();
    c_mem->reset(c_mem);
    if (vram_mhz) ph_log("test clocks: GPU memory: %d MHz keeps %d %% of %.0f GB/s", vram_mhz, vram_pct, w[0] / 1e9);
}

static void test_mem(void)
{
    reading r;
    what = L"Memory";
    ram_mts = ld_ram_speed();
    if (!begin(LD_COPY, 0, 0) && !sample(NULL, 0, 1000, &r)) ram_gbs = (int)(r.work / 1e9 + 0.5);
    ld_end();
    spent(SETTLE_MS + 1000);
    if (!c_unc || over()) return;
    pt p[MAX_PTS];
    int n = points(c_unc, p, N_UNC, 25, 0);
    what = L"Uncore, bandwidth";
    int s = measure(LD_COPY, c_unc, p, n, 500, 0);
    if (s == V_SAME && !over()) {
        what = L"Uncore, delay";
        s = measure(LD_WALK, c_unc, p, n, 400, 1);
    }
    c_unc->reset(c_unc);
    if (s < 0 || over()) return;
    if (s != V_SAME) { r_unc.why = s == V_FADED ? W_HOT : W_BUSY; return; }
    judge_unc(&r_unc, p, n, c_unc->step_mhz > 0 ? c_unc->step_mhz : 100, c_unc->max_mhz);
    for (int i = 0; i < n; i++)
        ph_log("test clocks: uncore %d MHz: %.1f GB/s, %.0f ns", p[i].mhz, p[i].work / 1e9, p[i].work2 > 0 ? 1e9 / p[i].work2 : 0);
}

static void test_clocks(void)
{
    what = L"Getting ready";
    cool_ms = 90000;
    calm();
    double base = over() ? 0 : awake_draw();
    if (c_cpu && !over()) test_cpu(base);
    if (c_gpu && !over()) test_gpu(base);
    if (!over()) test_vram();
    if (!over()) test_mem();
}

/* ---------- undervolts ----------
   Each clock has a voltage of its own, and an undervolt that is too deep may fail at any of them, in
   any state. A handheld plays between 400 and 2400 MHz, idles, jumps, and takes one core to the top in
   a menu. So for a value to hold it has to get through all of this, with every result compared with the
   one from without an undervolt:
   - a full load at clocks close together, as far up as the power limit in force lets the chip really go;
   - short bursts on each core alone (or on the GPU), which reach the highest clock at any TDP;
   - jumps between low and high clocks under load;
   - memory, CPU and GPU together, and a minute of next to nothing;
   and Windows must not log an error meanwhile (uvlog.c).

   The clocks are read back: what the chip did not reach was not tested, and the result says how far it
   got. Where no clock can be read the work that is done tells.

   A search goes down in small steps with a short version of that, then takes the last value that held
   through the whole. What is tried is on disk before it is (uv_note_try), for the case that the PC goes
   down with it. And it compares the watts with and without: an undervolt that saves nothing is not
   offered, since some chips take the command and ignore it. */

typedef struct { uint8_t how, kind; int16_t core; int mhz, ms; } step;
#define MAX_STEPS 128

typedef struct { int lo, hi, light; unsigned how; int told; } reach;   /* clocks really reached; a bit for each UH_*; told: they could be read */

static ph_uv *u_now;                    /* the row that is tested */
static int u_short, u_safe;             /* a search: the deepest that held the short test and is above what failed; what an offer may go by, if it is stopped now */
static int u_good, u_bad, u_mhz, u_core, u_how, u_found, u_own;     /* u_own: the user's own value is too deep */
static int u_seen, u_mw, u_of;          /* 1 it saves power, -1 that cannot be told; so much, mW, of what was drawn */
static reach got;                       /* by the value that held */
static ph_uv *u_list[32];
static int u_n;
static reach reached[PH_ARRAY(u_list)]; /* "Test my undervolts" */
static int seen_lo, seen_hi, rounds;    /* "Cycle the clocks" */

static ph_clk *uv_gpu(const ph_uv *u, int off)
{
    for (int i = 0; u->load == UL_GPU && i < ph_gpu_clk_count(); i++) {
        ph_clk *d = ph_gpu_clk_at(i);
        if (d && !d->off == !off && d->set_max && d->reset && d->vendor == u->vendor && d->igpu == u->igpu && d->max_mhz > d->min_mhz) return d;
    }
    return NULL;
}
static ph_clk *uv_clk(const ph_uv *u) { return u->load == UL_CPU ? c_cpu : uv_gpu(u, 0); }

/* a GPU whose clock the test could not set ran at whatever clock it chose */
static int uv_one_clk(const ph_uv *u) { return u->load == UL_GPU && !uv_clk(u); }

static int uv_kind(const ph_uv *u) { return u->load == UL_GPU ? LD_VGPU : u->load == UL_MEM ? LD_VMEM : u->core ? LD_VCORE : LD_VCORES; }
static int uv_arg(const ph_uv *u) { return u->load == UL_CPU ? u->core - 1 : u->vendor; }

/* the clocks: all of them are 200 MHz apart up to 2400, then 400; the short way has six */
static int clocks(const ph_clk *d, int all, int *m)
{
    static const int few[] = { 800, 1200, 1600, 2000, 2400 };
    int step = d->step_mhz > 0 ? d->step_mhz : 50, n = 0;
    for (int i = 0, v = d->min_mhz; n < 40; i++) {
        if (all) { if (i) v = v < 2400 ? v / 200 * 200 + 200 : v + 400; }
        else if (i >= PH_ARRAY(few)) break;
        else v = few[i];
        if (v >= d->max_mhz * 97 / 100) break;
        if (v >= d->min_mhz && (!n || v / step * step > m[n - 1])) m[n++] = v / step * step;
    }
    if (n && m[0] < d->min_mhz) m[0] = d->min_mhz;
    m[n++] = d->max_mhz;
    return n;
}

static int with_gpu(void) { return ph_gpu_clk_count() > 0 && ph_gpu_clk_at(0) != NULL; }

static int plan_steps(const ph_uv *u, int all, step *s)
{
    int m[48], n = 0, kind = uv_kind(u), arg = uv_arg(u), cores = PH_CLAMP(g_plat.ncores, 1, 64);
    ph_clk *d = uv_clk(u);
#define ADD(...) (s[n++] = (step){ __VA_ARGS__ })
    if (u->load == UL_MEM) {
        ADD(UH_MEM, LD_VMEM, -1, 0, all ? 8000 : 2000);
        ADD(UH_IDLE, LD_VQUIET, -1, 0, all ? 30000 : 2000);
        return n;
    }
    int k = d ? clocks(d, all, m) : 0;
    for (int i = 0; i < k; i++) ADD(UH_FULL, (uint8_t)kind, (int16_t)arg, m[i], all ? 2500 : 1200);
    if (!d) ADD(UH_FULL, (uint8_t)kind, (int16_t)arg, 0, all ? 10000 : 4000);
    if (u->load == UL_GPU) ADD(UH_LIGHT, LD_VGLIGHT, (int16_t)arg, 0, all ? 20000 : 2000);
    else for (int i = 0; i < (u->core ? 1 : cores); i++) ADD(UH_LIGHT, LD_VLIGHT, (int16_t)(u->core ? arg : i), 0, all ? 4000 : u->core ? 2000 : PH_CLAMP(5600 / cores, 250, 700));
    if (d) ADD(UH_JUMP, (uint8_t)kind, (int16_t)arg, 0, all ? 7500 : 1500);
    if (u->load == UL_CPU && !u->core) ADD(UH_MEM, LD_VMEM, -1, 0, all ? 4000 : 800);
    if (all && !u->core && with_gpu()) ADD(UH_BOTH, LD_VBOTH, 0, 0, 5000);
    if (u->load == UL_CPU) ADD(UH_IDLE, LD_VQUIET, (int16_t)(u->core ? arg : -1), 0, all ? u->core ? 15000 : 60000 : 2000);
#undef ADD
    return n;
}

static int plan_ms(const ph_uv *u, int all)
{
    step s[MAX_STEPS];
    int t = 0;
    for (int n = plan_steps(u, all, s); n--; ) t += s[n].ms + (s[n].how == UH_FULL ? 300 : 0) + 100;
    return t;
}

static int find_step(const ph_uv *u) { int s = u->stage * 2 / 5 / u->step * u->step; return s > u->step ? s : u->step; }

#define SAVE_MS 13000                   /* both watts, twice, where they agree at once */

static int uv_time(int find)
{
    int t = 0;
    for (int i = 0; i < u_n; i++) {
        const ph_uv *u = u_list[i];
        t += 700 + plan_ms(u, 1);
        if (find) t += abs((u->deepest - u->orig) / find_step(u)) * plan_ms(u, 0) + 2 * SAVE_MS;
    }
    return t;
}

/* MHz while busy: of the cores that were loaded since the last call, or of the GPU now. 0 = not to be read */
static int real_mhz(const ph_uv *u, int core)
{
    int m[PH_MAX_CORES], v = 0, n = 0, pct;
    if (u->load == UL_GPU) {
        ph_clk *d = uv_clk(u);
        if (!d) d = uv_gpu(u, 1);
        if (d && d->cur) return d->cur(d, &v) || v < 0 ? 0 : v;
        return u->igpu && u->vendor == 0x1002 && !ph_igpu_read(&v, &pct) && v > 0 ? v : 0;
    }
    int c = ph_core_aperf(m, PH_MAX_CORES), top = 0;
    if (core >= 0) return core < c && m[core] > 0 ? m[core] : 0;
    /* two kinds of core have two clocks: those that go with the fastest one */
    for (int i = 0; i < c; i++) if (m[i] > top) top = m[i];
    for (int i = 0; i < c; i++) if (m[i] * 5 > top * 4) { v += m[i]; n++; }
    return n ? v / n : 0;
}

static int flat(void) { return charge() <= 20; }

/* 0 every result was right, 1 one was not or the graphics driver has gone, -1 stopped, -2 no load */
static int uv_run(const ph_uv *u, const step *s, ph_clk *d, int *real, double *rate)
{
    int gpu = s->kind == LD_VGPU || s->kind == LD_VGLIGHT, seen = 0, busy = s->how == UH_FULL, wait = busy ? 300 : 0;
    ph_clk *g = with_gpu() ? ph_gpu_clk_at(0) : NULL;
    int arg = s->kind == LD_VBOTH ? (u->load == UL_GPU ? u->vendor : g ? g->vendor : 0) : s->core;
    int r = ld_begin(s->kind, arg, s->kind == LD_VBOTH && u->load != UL_GPU ? !g || g->igpu : u->igpu) ? -2 : 0, hop = 0;
    double t0 = ph_qpc_ms(), from = 0, w0 = 0;
    if (real) *real = 0;
    if (rate) *rate = 0;
    if (!gpu) real_mhz(u, s->core);
    for (int i = 0; !r; i++) {
        double t = ph_qpc_ms() - t0;
        if (over()) r = -1;
        else if (ld_errors()) r = 1;
        else if (ld_done() <= 0 && t > 8000) r = -2;
        else if (ld_done() > 0 && t >= wait + s->ms) break;
        else {
            if (s->how == UH_JUMP && d && t >= hop * 150) {
                const int to[] = { d->min_mhz, 2400, 1200, d->max_mhz, d->min_mhz, d->max_mhz, 1200, d->max_mhz };
                d->set_max(d, PH_CLAMP(to[hop++ % PH_ARRAY(to)], d->min_mhz, d->max_mhz));
            }
            Sleep(50);
            if (!from && ph_qpc_ms() - t0 >= wait && ld_done() > 0) { from = ph_qpc_ms(); w0 = ld_done(); if (!gpu && busy) real_mhz(u, s->core); }
            if (i % 10 == 0) power_now(0);
            if (gpu && real && from && i % 4 == 0) { int v = real_mhz(u, -1); if (v > seen) seen = v; }
        }
    }
    if (r >= 0 && real) *real = gpu ? seen : real_mhz(u, s->kind == LD_VCORE || s->kind == LD_VLIGHT ? s->core : -1);
    if (!r && rate && from && ph_qpc_ms() > from) *rate = (ld_done() - w0) / (ph_qpc_ms() - from);
    ld_end();
    if (!r && flat()) { finish(END_FLAT); r = -1; }
    return r;
}

static void log_step(const ph_uv *u, int v, const step *s, int real) { ph_log("undervolt test: %s at %d, part %d, %d MHz: %d reached", u->key, v, s->how, s->mhz, real); }

/* Everything in the plan, with v in force; safe: the last value that is known to hold. only: one part of it (UH_*),
   or -1. What fails is noted. */
static int uv_walk(ph_uv *u, int v, int safe, int all, int only)
{
    static const wchar_t *const name[] = { [UH_FULL] = L"full load", [UH_LIGHT] = L"light load", [UH_JUMP] = L"jumping clocks", [UH_IDLE] = L"next to idle",
        [UH_MEM] = L"memory", [UH_BOTH] = L"CPU and GPU" };
    step s[MAX_STEPS];
    ph_clk *d = uv_clk(u);
    int n = plan_steps(u, all, s), set = -1, end = 0, base = 0;
    double base_rate = 0;
    uint64_t since = uv_log_now();
    reach g = { 0 };
    for (int i = 0; i < n; i++) {
        if (only >= 0 && s[i].how != only) continue;
        int cost = s[i].ms + (s[i].how == UH_FULL ? 300 : 0) + 100, real = 0, mhz = s[i].mhz ? s[i].mhz : d ? d->max_mhz : 0;
        spent(cost);
        /* the power limit has ended it already: a higher limit is the same clock again */
        if (s[i].how == UH_FULL && end && s[i].mhz > end) continue;
        /* without a limit nobody knows how far it gets, before it has */
        uv_trying t = { .find = mode == M_UVFIND ? UT_FIND : UT_TEST, .v = v, .mhz = s[i].how == UH_FULL && s[i].mhz < (d ? d->max_mhz : 0) ? mhz : 0, .good = safe, .how = s[i].how, .all = all };
        lstrcpynA(t.key, u->key, (int)sizeof t.key);
        uv_note_try(&t);
        phase = name[s[i].how];
        InterlockedExchange(&now_mhz, s[i].how == UH_FULL ? mhz : 0);
        if (d && set != mhz) { if (d->set_max(d, mhz)) return -2; set = mhz; }
        double rate;
        int r = uv_run(u, &s[i], d, &real, &rate);
        if (s[i].how == UH_JUMP) set = -1;
        if (r == -2 && s[i].how != UH_FULL && s[i].how != UH_LIGHT) continue;       /* no GPU to load beside it */
        if (r) {
            if (r == 1) {
                u_how = s[i].how;
                u_mhz = s[i].how == UH_FULL ? real ? real : mhz : 0;
                u_core = s[i].kind == LD_VCORE || s[i].kind == LD_VLIGHT ? s[i].core + 1 : 0;
                ph_log("undervolt test: %s at %d fails: part %d at %d MHz, core %d", u->key, v, u_how, mhz, u_core);
            }
            return r;
        }
        g.how |= 1u << s[i].how;
        if (all) log_step(u, v, &s[i], real);
        if (s[i].how == UH_LIGHT && real > g.light) g.light = real;
        if (s[i].how != UH_FULL) continue;
        if (real) g.told = 1;
        /* no clock to read: the work goes with it */
        if (!base && mhz) { base = mhz; base_rate = rate; }
        else if (base_rate > 0) {
            /* also where the clock that is read says less than the work does: some drivers' readings stand still */
            int by_work = PH_CLAMP((int)(base * rate / base_rate + 0.5), 0, mhz);
            if (!real || (real < mhz * 95 / 100 && by_work >= mhz * 97 / 100)) real = by_work;
        }
        if (!real) real = mhz;
        if (d && real < mhz * 95 / 100) end = mhz;
        if (!g.lo || real < g.lo) g.lo = real;
        if (real > g.hi) g.hi = real;
    }
    /* errors that the chip corrected, or a driver that came back before the load noticed */
    if (all) rest(1500);
    if (uv_log_since(since)) { u_how = UH_LOG; u_mhz = u_core = 0; ph_log("undervolt test: Windows logged an error with %s at %d", u->key, v); return 1; }
    got = g;
    return over() ? -1 : 0;
}

/* Watts for the same work with v and without, in turn, twice: 1 it saves some, 0 it does not, -1 stopped, -2 that cannot
   be told, 2 it failed. At a clock well above the lowest voltage, where an undervolt has something to take away.
   A load that has just begun may draw far more than the TDP for the first seconds, less each moment, and that alone looks
   like a saving. So the two readings without it have to agree better than the ones with it differ from them; else it goes
   on, up to SAVE_N readings, and the last four count. */
#define SAVE_N 14
static int saves(ph_uv *u, int v, int good)
{
    ph_clk *d = uv_clk(u);
    int kind = uv_kind(u), r = 0, yes = 0;
    double c[SAVE_N], e[SAVE_N], idle = 0;
    if (u->unsure) return -2;                       /* one of twelve cores: lost in what the others draw */
    phase = L"measuring the watts";
    InterlockedExchange(&now_mhz, 0);
    if (uv_put(u, u->orig)) return -2;
    rest(500);
    power_now(is_card(d));
    for (int i = 0; i < 4 && !over(); i++) { rest(200); double p = power_now(is_card(d)); if (p > 0) idle += p / 4; }
    if (d) d->set_max(d, PH_CLAMP(u->load == UL_CPU ? PH_CLAMP(d->max_mhz * 7 / 10, 2600, 3600) : d->max_mhz * 7 / 10, d->min_mhz, d->max_mhz));
    if (ld_begin(kind, uv_arg(u), u->igpu)) return -2;
    for (int i = 0; i < 160 && ld_done() <= 0 && !ld_errors() && !over(); i++) Sleep(50);
    rest(500);
    int k = 0;
    for (;; k++) {
        uv_trying t = { .find = UT_FIND, .v = v, .good = good, .how = UH_FULL, .all = good == u->orig };
        lstrcpynA(t.key, u->key, (int)sizeof t.key);
        if (k & 1) uv_note_try(&t);
        if (uv_put(u, k & 1 ? v : u->orig)) { r = -2; break; }
        rest(600);
        power_now(is_card(d));
        double t0 = ph_qpc_ms(), w0 = ld_done(), sum = 0;
        int n = 0, all = 0;
        for (; ph_qpc_ms() - t0 < 2300 && !over(); all++) { Sleep(125); double p = power_now(is_card(d)); if (p > 0) { sum += p; n++; } }
        double w = (ld_done() - w0) / (ph_qpc_ms() - t0);
        c[k] = n ? sum / n : 0;
        e[k] = w > 0 ? c[k] / w : 0;
        if (ld_errors()) r = 2;
        else if (over()) r = -1;
        else if (n * 2 < all || w <= 0) r = -2;
        if (r) break;
        if (k < 3 || !(k & 1)) continue;
        double a = (e[k - 3] + e[k - 1]) / 2, b = (e[k - 2] + e[k]) / 2, part = 1 - b / a;
        u_of = (int)((c[k - 3] + c[k - 1]) / 2);
        u_mw = (int)(part * u_of);
        ph_log("undervolt test: %s at %d: %.2f %.2f %.2f %.2f W, %.1f %% less for the same work", u->key, v, c[k - 3] / 1000, c[k - 2] / 1000, c[k - 1] / 1000, c[k] / 1000, part * 100);
        yes = e[k - 2] < a && e[k] < e[k - 1] && (part >= 0.03 || (part >= 0.01 && u_mw >= 200));
        if (fabs(e[k - 3] - e[k - 1]) <= (yes ? a - b : a * 0.03)) break;
        if (k + 2 >= SAVE_N) { r = -2; break; }
        InterlockedExchangeAdd(&all_ms, SAVE_MS / 2);
    }
    ld_end();
    if (d) d->reset(d);
    if (r) return r;
    /* the loaded part is not in the reading at all (perhaps on a Steam Deck's chip) */
    return c[k] < idle * 1.2 + 300 ? -2 : yes;
}

/* Down until something fails, then the whole test for the last value that held. */
static void find_uv(void)
{
    static wchar_t t[64];
    ph_uv *u = u_now = u_list[0];
    int s = u->deepest < 0 ? -1 : 1, st = find_step(u), r = 0, asked = 0, mhz, how, all;
    int known = uv_failed_at(u, &mhz, &how, &all), last_v = u->deepest, short_i = 0;
    /* it went down in the whole test, which says little about where it ends: from half of that on */
    if (known && all) last_v = u->orig + (known - u->orig) / 2;
#define NAME(v) do { wchar_t x[24]; uv_text(u, v, x, PH_ARRAY(x)); ph_swprintf(t, PH_ARRAY(t), L"%s %s", u->label, x); what = t; } while (0)
    u_good = u_short = u_safe = u->orig;
    for (int v = u->orig + s * st; (last_v - v) * s >= 0 && !over(); v += s * st) {
        /* this one took the PC down the last time, or gave wrong results: once is enough */
        if (known && (v - known) * s >= 0) { u_bad = known; u_mhz = mhz; u_how = how; ph_log("undervolt search: %d failed before", known); break; }
        NAME(v);
        uv_trying y = { .find = UT_FIND, .v = v, .good = u_good };
        lstrcpynA(y.key, u->key, (int)sizeof y.key);
        uv_note_try(&y);
        if (uv_put(u, v)) break;                    /* the firmware takes no more: that is an end too */
        if ((r = uv_walk(u, v, u_good, 0, -1))) {
            if (r != 1) break;
            u_bad = v;
            /* the log is a little late: it may have been the one before */
            if (u_how == UH_LOG && u_good != u->orig) u_good -= s * st;
            u_short = u_safe = u_good;
            break;
        }
        u_good = u_short = u_safe = v;
        short_i++;
        /* does it do anything? Asked early, for a chip that ignores it, and again where the drop may be larger */
        int deep = (v - u->orig) * s;
        if (!u_seen && deep >= u->stage * (asked ? 4 : 2)) {
            asked++;
            int e = saves(u, v, v - s * st);
            if (e == -1) return;
            if (e == 2) { u_bad = v; u_good = u_short = u_safe = v - s * st; u_how = UH_FULL; r = 1; break; }
            u_seen = e == 1 ? 1 : e == -2 ? -1 : 0;
            if (!u_seen && asked == 2) { finish(END_NOEFFECT); return; }
        }
    }
    if (r == -2) { finish(END_NOTHING); return; }
    if (over()) return;
    /* Now all of it, for that value. Should it fail there, one step less deep is tried; and should that fail too, the end
       lies anywhere between here and none: halving finds it soon, with the part that failed alone. In steps from here on. */
    int held_i = 0, bad_i = 0, i = (u_good - u->orig) * s / st, part = -1;
    if (known && all && !u_bad) { u_bad = known; u_mhz = mhz; u_how = how; bad_i = ((known - u->orig) * s + st - 1) / st; part = how < UH_LOG ? how : -1; }
    while (i > 0) {
        int v = u->orig + s * st * i, last = !bad_i || bad_i - i <= 1;
        u_good = u->orig;                               /* should the PC go down: no other one has held all of it */
        NAME(v);
        uv_trying y = { .find = UT_FIND, .v = v, .good = u_good };
        lstrcpynA(y.key, u->key, (int)sizeof y.key);
        uv_note_try(&y);
        int ms = (last ? plan_ms(u, 1) : 0) + (part >= 0 && i != held_i ? plan_ms(u, 1) / 3 : 0);
        InterlockedExchange(&spent_ms, 0);              /* the short ones that were left out */
        InterlockedExchange(&all_ms, ms + SAVE_MS + (last ? 0 : plan_ms(u, 1)));
        r = uv_put(u, v) ? -2 : i > short_i ? uv_walk(u, v, u_good, 0, -1) : 0;
        if (!r && i > short_i) short_i = i;
        if (!r) r = part >= 0 && i != held_i ? uv_walk(u, v, u_good, 1, part) : 0;
        if (!r && last) r = uv_walk(u, v, u_good, 1, -1);
        if (r < 0) { if (r == -2) finish(END_NOTHING); return; }
        if (!r) {
            u_good = u_safe = v;
            held_i = i;
            if (last) break;
            i = (i + bad_i + 1) / 2;
            continue;
        }
        u_bad = v;
        part = u_how == UH_LOG ? -1 : u_how;
        if (i <= held_i) held_i = 0;                    /* another part of it fails here */
        int first = !bad_i;
        bad_i = i;
        u_short = v - s * st;
        /* a second one that the short test let through says that its word is worth little here */
        u_safe = first ? u_short : u->orig + s * st * held_i;
        i = first ? i - 1 : bad_i - held_i <= 1 ? held_i : (held_i + bad_i) / 2;
    }
    if (i <= 0) u_good = u->orig;
    if (over()) return;
    u_found = uv_pick(u, u_good);
    if (u_found == u->orig) { finish(END_NOROOM); return; }
    NAME(u_found);
    int e = saves(u, u_found, u->orig);
    if (e == -1) return;
    if (e == 2) {
        u_bad = u_found; u_how = UH_FULL; u_mhz = u_core = 0;
        u_good = u->orig;
        u_short = u_found - s * st;
        finish(END_NOROOM);
        return;
    }
    u_seen = e == 1 ? 1 : e == -2 ? -1 : 0;
    finish(u_seen ? END_FOUND : END_NOEFFECT);
#undef NAME
}

static void test_uv(void)
{
    /* the right results, with no undervolt anywhere */
    what = L"Getting ready";
    ld_forget();
    uv_hold(1);
    for (int i = -1; i < u_n; i++) {
        /* first the GPU for the part where both work */
        ph_clk *g = with_gpu() ? ph_gpu_clk_at(0) : NULL;
        ph_uv both = { .load = UL_GPU, .vendor = g ? g->vendor : 0, .igpu = g ? g->igpu : 1 };
        const ph_uv *u = i < 0 ? &both : u_list[i];
        if (i < 0 && !g) continue;
        step s = { UH_MEM, (uint8_t)uv_kind(u), (int16_t)(u->load == UL_CPU && !u->core ? 0 : uv_arg(u)), 0, 600 };
        int r = uv_run(u, &s, NULL, NULL, NULL);
        if (r == -1) return;
        if (r && i >= 0) { u_now = u_list[i]; finish(r == 1 ? END_UNSOUND : END_NOTHING); return; }
        if (i >= 0) spent(700);
    }
    if (mode == M_UVFIND) {
        find_uv();
        /* a driver that was reset needs a moment */
        for (int i = 0; uv_put(u_now, u_now->orig) && i < 8; i++) rest(1000);
        return;
    }
    uv_hold(0);
    for (int i = 0; i < u_n && !over(); i++) {
        u_now = u_list[i];
        what = u_now->label;
        int r = uv_walk(u_now, u_now->now, u_now->orig, 1, -1);
        ph_clk *d = uv_clk(u_now);
        if (d) d->reset(d);
        reached[i] = got;
        if (r == 1) { u_bad = u_now->now; finish(END_FAILED); }
        else if (r == -2) finish(END_NOTHING);
    }
    finish(END_HELD);
}

/* ---------- cycle the clocks ----------
   The clock limits of CPU, GPU and uncore go through their range again and again, 15 s each, while the user
   plays or leaves the PC alone, for as long as they like. That tries the undervolts in use in all the states that
   no test load has. A load of next to nothing runs beside it, whose results are compared. */

#define CYCLE_MS 15000

static void cycle(void)
{
    int mc[48], mg[48], nc = c_cpu ? clocks(c_cpu, 1, mc) : 0, ng = c_gpu ? clocks(c_gpu, 1, mg) : 0;
    const ph_uv cpu = { .load = UL_CPU };
    if (!nc && !ng) { finish(END_NOTHING); return; }
    /* the right results, for a moment without an undervolt */
    uv_hold(1);
    ld_forget();
    int no = ld_begin(LD_VQUIET, -1, 0) || ld_errors();
    ld_end();
    uv_hold(0);
    if (no) { finish(END_NOTHING); return; }
    if (ld_begin(LD_VQUIET, -1, 0)) { finish(END_NOTHING); return; }
    uint64_t since = uv_log_now();
    for (int i = 0; !over(); i++) {
        int c = nc ? mc[i % nc] : 0, g = ng ? mg[i % ng] : 0;
        uv_trying t = { .find = UT_CYCLE, .mhz = nc ? c : g, .how = UH_FULL };
        uv_note_try(&t);
        if (nc) c_cpu->set_max(c_cpu, c);
        if (ng) c_gpu->set_max(c_gpu, g);
        if (c_unc && nc) c_unc->set_max(c_unc, PH_CLAMP((c_unc->min_mhz + (int)((int64_t)(c_unc->max_mhz - c_unc->min_mhz) * (c - mc[0]) / (mc[nc - 1] - mc[0] + 1))) / 100 * 100, c_unc->min_mhz, c_unc->max_mhz));
        InterlockedExchange(&now_mhz, nc ? c : g);
        real_mhz(&cpu, -1);
        for (int k = 0; k < CYCLE_MS / 250 && !over() && !ld_errors(); k++) Sleep(250);
        int m = real_mhz(&cpu, -1);
        if (m > 0 && (!seen_lo || m < seen_lo)) seen_lo = m;
        if (m > seen_hi) seen_hi = m;
        if (ld_errors()) { u_how = UH_IDLE; finish(END_FAILED); }
        else if (uv_log_since(since) & UL_CPU_ERR) { u_how = UH_LOG; finish(END_FAILED); }
        else if (flat()) finish(END_FLAT);
        rounds = (i + 1) / (nc > ng ? nc : ng);
    }
}

static DWORD WINAPI tc_worker(LPVOID p)
{
    (void)p;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | (mode == M_CYCLE ? 0 : ES_DISPLAY_REQUIRED));
    if (mode == M_CLOCKS) test_clocks();
    else if (mode == M_CYCLE) cycle();
    else test_uv();
    ld_end();
    SetThreadExecutionState(ES_CONTINUOUS);
    HWND w = win;
    if (w) PostMessageW(w, WM_APP, 0, 0);
    return 0;
}

/* ---------- the results ---------- */

/* What this run found takes the place of whatever was there; what it could not confirm goes. */
static void put(const char *key, int v)
{
    ph_ctl *c = ph_ctl_find(key);
    if (!c || (c->flags & CF_HIDDEN)) return;
    if (v > 0) ph_ctl_apply(c, PH_CLAMP(v, c->min, c->max));
    else ph_ctl_reset(c);
}

#define say(...) do { if (nlines < PH_ARRAY(lines)) ph_swprintf(lines[nlines++], PH_ARRAY(lines[0]), __VA_ARGS__); } while (0)

static void line(const wchar_t *name, const rail *r, const ph_clk *d)
{
    static const wchar_t *const y[] = {
        [W_NONE] = L"not known", [W_TDP] = L"the TDP ends it first", [W_HOT] = L"too hot", [W_CARD] = L"its power limit held it back",
        [W_UNKNOWN] = L"its power limit cannot be read", [W_BUSY] = L""
    };
    if (!d) return;
    int hi = r->ceil > 0 ? r->ceil : d->max_mhz;
    if (r->why == W_BUSY) say(L"%s: another program was busy. Close it and test again", name);
    else if (!r->tested) say(r->why ? L"%s: could not be tested, %s" : L"%s: could not be tested", name, r->why == W_TDP ? L"the TDP is too low" : y[r->why]);
    else if (!r->reacts) say(L"%s: does not follow the clock limit", name);
    else if (r->ceil < 0 && r->floor) say(L"%s: from %d MHz. Top clock not found, %s", name, r->floor, y[r->why]);
    else if (r->ceil < 0) say(L"%s: top clock not found, %s", name, y[r->why]);
    else if (r->floor) say(L"%s: %d to %d MHz", name, r->floor, hi);
    else say(L"%s: up to %d MHz", name, hi);
}

/* the last run, kept as "3 tdp date cpu cpu gpu gpu uncore uncore ram card sweet sweet name": each pair is the floor
   and the ceiling as they were stored, the name that of the GPU's clock control. 1.8.0 had no sweet spot, 1.7.0
   only four numbers. */
static struct { int ver, tdp, date, f[3], c[3], ram, card, lo, hi; wchar_t gpu[48]; } rec;

static void rec_read(void)
{
    char t[256], *p = t;
    memset(&rec, 0, sizeof rec);
    if (!cfg_get_str("global", "tc.result", t, sizeof t)) return;
    int *const f[] = { &rec.ver, &rec.tdp, &rec.date, &rec.f[0], &rec.c[0], &rec.f[1], &rec.c[1], &rec.f[2], &rec.c[2], &rec.ram, &rec.card, &rec.lo, &rec.hi };
    int i = 0, n = PH_ARRAY(f);
    for (; i < n && *p; i++) {
        for (*f[i] = 0; *p >= '0' && *p <= '9'; p++) *f[i] = *f[i] * 10 + *p - '0';
        if (!i && rec.ver == 2) n -= 2;
        if (*p == ' ') p++;
        else if (*p) break;
    }
    if (rec.ver < 2 || rec.ver > 3 || i < n) { memset(&rec, 0, sizeof rec); return; }
    MultiByteToWideChar(CP_UTF8, 0, p, -1, rec.gpu, PH_ARRAY(rec.gpu));
    rec.gpu[PH_ARRAY(rec.gpu) - 1] = 0;
}

/* as it is, in 1.8.0's form */
static void rec_put(void)
{
    char t[256], g[96] = "";
    WideCharToMultiByte(CP_UTF8, 0, rec.gpu, -1, g, sizeof g - 1, NULL, NULL);
    ph_snprintf(t, sizeof t, "2 %d %d %d %d %d %d %d %d %d %d %s", rec.tdp, rec.date, rec.f[0], rec.c[0], rec.f[1], rec.c[1], rec.f[2], rec.c[2], rec.ram, rec.card, g);
    cfg_set_str("global", "tc.result", t);
}

static void rec_write(void)
{
    char t[256], g[96] = "";
    SYSTEMTIME s;
    GetLocalTime(&s);
    if (c_gpu && c_gpu->name) WideCharToMultiByte(CP_UTF8, 0, c_gpu->name, -1, g, sizeof g - 1, NULL, NULL);
#define P(r) (r).floor, (r).ceil > 0 ? (r).ceil : 0
    ph_snprintf(t, sizeof t, "3 %d %d %d %d %d %d %d %d %d %d %d %d %s", tdp_at, s.wYear * 10000 + s.wMonth * 100 + s.wDay, P(r_cpu), P(r_gpu), P(r_unc),
                ram_mts, is_card(c_gpu), sweet_lo, sweet_hi, g);
#undef P
    cfg_set_str("global", "tc.result", t);
    rec_read();
}

/* Called by AutoTDP. A ceiling from a test under a lower TDP says where that TDP ended, and one for another
   GPU says nothing. 1.8.0 also kept an iGPU's where the TDP had made it, which cannot be told any more. */
int testclk_ceil_ok(int gpu, int mhz)
{
    static volatile LONG tdp;
    static volatile ULONGLONG when;
    if (!rec.ver || mhz <= 0 || mhz != rec.c[gpu != 0]) return 1;
    if (gpu) {
        const ph_clk *d = ph_gpu_clk();
        return !(d && d->name && rec.gpu[0] && lstrcmpW(d->name, rec.gpu)) && (rec.card || rec.ver > 2);
    }
    if (!rec.tdp) return 1;
    ULONGLONG t = ph_ms();
    if (!when || t - when > 2000) {
        InterlockedExchange(&tdp, tdp_now());
        when = t;
    }
    return tdp <= rec.tdp + rec.tdp / 10 + 500;
}

static void rows_show(void);

/* 1.7.0 kept only where each clock ended: "cpu gpu uncore memory", with the highest clock there is where it
   found no end. Its floors and ceilings came from a faulty test, so those go: a ceiling that is still that
   number, and the floor that came with it. What the user has set since stays. */
static int old_test;                    /* that happened, and no test has run since */

int testclk_cfg_loaded(void)
{
    static const char *const key[3][2] = { { "auto.cpuceil", "auto.cpufloor" }, { "auto.gpuceil", "auto.gpufloor" }, { "auto.uncceil", "auto.uncfloor" } };
    char t[256];
    int r[4] = { 0 }, n = 0, gone = 0;
    old_test = 0;
    if (rec.ver == 2 && !rec.card && rec.c[1]) {
        /* 1.8.0 took the clock where the TDP ended an iGPU for the end of the chip. It is not used (testclk_ceil_ok), so
           it is not shown either. Another one that the user has set since stays, and so does the rest of that test */
        ph_ctl *c = ph_ctl_find("auto.gpuceil");
        if (!c || !c->active || c->val != rec.c[1]) return 0;
        ph_log("test clocks: auto.gpuceil from 1.8.0 dropped");
        cfg_set_str("global", "auto.gpuceil", NULL);
        ph_ctl_reset(c);
        rec.c[1] = 0;
        rec_put();
        rows_show();
        return 1;
    }
    if (rec.ver || !cfg_get_str("global", "tc.result", t, sizeof t)) return 0;
    if (!strcmp(t, "1")) { old_test = 1; return 0; }
    const char *p = t;
    for (; *p && n < 4; n++) {
        while (*p >= '0' && *p <= '9') r[n] = r[n] * 10 + *p++ - '0';
        while (*p == ' ') p++;
    }
    if (*p) n = 0;
    for (int i = 0; n == 4 && i < 3; i++) {
        /* from the file: a row cuts a value to the range of the clock control that is there now */
        int v = cfg_get_int("global", key[i][0], 0);
        ph_ctl *c = ph_ctl_find(key[i][0]);
        if (!r[i] || !c || (v ? v != r[i] : c->max != r[i])) continue;
        for (int k = 0; k < 2; k++) {
            if (!cfg_get_int("global", key[i][k], 0)) continue;
            ph_log("test clocks: %s from 1.7.0 dropped", key[i][k]);
            cfg_set_str("global", key[i][k], NULL);
            if ((c = ph_ctl_find(key[i][k]))) ph_ctl_reset(c);
            gone = 1;
        }
    }
    cfg_set_str("global", "tc.result", gone ? "1" : NULL);
    old_test = gone;
    return gone;
}

static void results(void)
{
    /* a chip that does not follow its fixed clock loses it, also where it had been allowed */
    if (fixed_ok) {
        ph_ctl *f = ph_ctl_find("gpu.igpufix");
        if (f && !(f->flags & CF_HIDDEN)) ph_ctl_apply(f, fixed_ok > 0);
    }
    autotdp_limits_of_gpu();            /* or the pair is filed under the GPU that was in use before */
#define PUT(d, r, hi, lo) if (d) { put(hi, (r).reacts ? (r).ceil : 0); put(lo, (r).reacts ? (r).floor : 0); }
    PUT(c_cpu, r_cpu, "auto.cpuceil", "auto.cpufloor")
    PUT(c_gpu, r_gpu, "auto.gpuceil", "auto.gpufloor")
    PUT(c_unc, r_unc, "auto.uncceil", "auto.uncfloor")
#undef PUT
    line(L"CPU", &r_cpu, c_cpu);
    line(L"GPU", &r_gpu, c_gpu);
    line(L"Uncore", &r_unc, c_unc);
    if (ram_gbs > 0) {
        ph_ctl *f = ph_ctl_find("cpu.fclk");
        const wchar_t *lim = f && !(f->flags & CF_HIDDEN) ? L"" : L". No limit can be set on this PC";
        if (ram_mts) say(L"Memory: %d MT/s, %d GB/s%s", ram_mts, ram_gbs, lim);
        else say(L"Memory: %d GB/s%s", ram_gbs, lim);
    }
    if (vram_mhz) say(L"GPU memory: %d MHz still moves %d %% of the data", vram_mhz, vram_pct);
    held = r_cpu.reacts || r_gpu.reacts || r_unc.reacts;
    if (!held) InterlockedCompareExchange(&why, END_NOTHING, END_OK);
    old_test = 0;
    if (held) rec_write();
    else { cfg_set_str("global", "tc.result", NULL); rec_read(); }
    if (sweet_hi) {
        if (sweet_hi > sweet_lo) say(L"The GPU does the most per watt from %d to %d MHz", sweet_lo, sweet_hi);
        else say(L"The GPU does the most per watt at %d MHz", sweet_hi);
        if (can_use()) say(L"Without AutoTDP: a GPU max clock of %d MHz has %d %% of the speed for %d %% of the watts", sweet_hi, sweet_work, sweet_mw);
    }
    double bg = others_n ? others_sum / others_n : 0;
    if (held && bg > A_LITTLE) say(L"Another program was at work meanwhile (%d %% of a core): this may be off a little", (int)(bg * 100));
    else if (held && tdp_at) say(L"Tested at your TDP of %d W", (tdp_at + 500) / 1000);
    rows_show();
    cfg_mark_dirty();
}

/* The end of the sweet spot as GPU max clock, for play without AutoTDP: only where it saves clearly more than it
   costs. An iGPU that takes just one clock has a row of its own for that. */
static ph_ctl *sweet_row(void)
{
    ph_ctl *c = ph_ctl_find("gpu.igpuclk");
    if (!c || (c->flags & CF_HIDDEN)) c = ph_ctl_find("auto.gpumax");
    return c && !(c->flags & CF_HIDDEN) ? c : NULL;
}

static int can_use(void)
{
    if (mode == M_CLOCKS) return why == END_OK && sweet_hi && sweet_mw <= 95 && sweet_mw + 3 <= sweet_work && sweet_row() != NULL;
    return why == END_FOUND;
}

/* It is for play without AutoTDP, which finds less than that by itself and may need more in a heavy game. So it is
   remembered that this clock came from here; another one that the user sets binds AutoTDP as well. */
static volatile LONG sweet_max;
int testclk_sweet(int mhz) { return mhz > 0 && mhz == sweet_max; }

static int sweet_set(int mhz)
{
    ph_ctl *c = sweet_row();
    wchar_t t[80];
    if (!c || ph_ctl_apply(c, mhz)) return -1;
    if (!lstrcmpA(c->key, "auto.gpumax")) { sweet_max = c->val; cfg_set_int("global", "tc.sweetmax", c->val); }
    cfg_mark_dirty();
    ph_swprintf(t, PH_ARRAY(t), L"%s: %d MHz", c->label, (int)c->val);
    ui_toast(t);
    ui_refresh();
    return 0;
}
static void sweet_use(void) { sweet_set(sweet_hi); }

static void say_held(const ph_uv *u, int v, const reach *g)
{
    wchar_t a[24], l[40] = L"";
    uv_text(u, v, a, PH_ARRAY(a));
    if (u->load == UL_MEM) { say(L"%s: %s held at memory load and next to idle", u->label, a); return; }
#define TENS(x) (((x) + 5) / 10 * 10)
    if (g->light) ph_swprintf(l, PH_ARRAY(l), L" up to %d MHz", TENS(g->light));
    if (!g->hi || (uv_one_clk(u) && !g->told)) say(L"%s: %s held at full load, at the clock the GPU chose", u->label, a);
    else if (g->lo < g->hi) say(L"%s: %s held from %d to %d MHz at full load", u->label, a, TENS(g->lo), TENS(g->hi));
    else say(L"%s: %s held at %d MHz at full load", u->label, a, TENS(g->hi));
    say(L"It also held light load%s%s%s", l, g->how >> UH_JUMP & 1 ? L", jumping clocks" : L"", g->how >> UH_IDLE & 1 ? L" and next to idle" : L"");
}

static void uv_results(void)
{
    wchar_t a[24], b[24], w[40];
    ph_uv *u = u_now;
    uv_note_try(NULL);
    if (u_own) say(L"Your own value is deeper than what held, so it is off now");
    if (u && mode == M_UVFIND && u_bad) uv_failed(u, u_bad, u_mhz, u_how);
    if (!u || why == END_NOTHING) return;
    uv_text(u, u_good, a, PH_ARRAY(a));
    uv_text(u, u_bad, b, PH_ARRAY(b));
    uv_where(u_how, u_mhz, w, PH_ARRAY(w));
    int cut = mode == M_UVFIND && (why == END_USER || why == END_POWER || why == END_SLEEP || why == END_FLAT);
    if (cut) {
        /* as after a freeze: what has held so far is not lost. Without a look at the watts it is not worth much */
        int v = uv_pick(u, u_safe);
        if (u_safe == u->orig) return;
        uv_text(u, u_safe, a, PH_ARRAY(a));
        say(L"%s held so far, in the short test", a);
        if (v == u->orig || !u_seen) return;
        uv_offer(u, v, u_safe, 0, 0, UH_CUT, 0, 0);
        uv_text(u, v, a, PH_ARRAY(a));
        say(L"%s is on offer on the Quick page. Better let the search get to its end", a);
        return;
    }
    if (why == END_NOEFFECT) {
        uv_no_effect(u, 1);
        uv_offer(u, u->orig, 0, 0, 0, 0, 0, 0);
        uv_text(u, u_found ? u_found : u_good, a, PH_ARRAY(a));
        say(L"With %s and without, the same work takes the same watts: %d.%d W", a, u_of / 1000, u_of / 100 % 10);
        say(u_found ? L"So little less voltage is not worth the risk" : L"This chip may take the command and ignore it");
        return;
    }
    if (why == END_NOROOM) uv_offer(u, u->orig, 0, 0, 0, 0, 0, 0);  /* also one from an earlier search */
    if (why == END_FOUND || why == END_NOROOM) {
        if (u_good != u->orig) say_held(u, u_good, &got);
        if (u_bad) say(u_how == UH_LOG ? L"%s%s" : L"%s gave wrong results%s", b, w);
        if (uv_one_clk(u) && uv_gpu(u, 1)) say(L"For more clocks turn on iGPU clock control (GPU page) first");
    }
    if (why == END_FOUND) {
        uv_no_effect(u, 0);
        uv_offer(u, u_found, u_good, u_bad, u_mhz, u_how, u_seen > 0 ? u_mw : 0, 1);
        uv_text(u, u_found, a, PH_ARRAY(a));
        if (u_seen > 0) say(L"With room to spare: %s. It saved %d.%d of %d.%d W here. Use it?", a, u_mw / 1000, u_mw / 100 % 10, u_of / 1000, u_of / 100 % 10);
        else say(L"With room to spare: %s. What it saves cannot be read here. Use it?", a);
    }
    if (why == END_UNSOUND) say(L"The PC does not compute correctly at its normal voltage. Do not undervolt it");
    if (why == END_HELD) for (int i = 0; i < u_n && nlines < PH_ARRAY(lines) - 1; i++) say_held(u_list[i], u_list[i]->now, &reached[i]);
    if (why == END_FAILED) {
        if (u_how == UH_LOG) say(L"%s: %s%s", u->label, b, w);
        else if (u_core) say(L"%s: %s gave wrong results%s on core %d", u->label, b, w, u_core);
        else say(L"%s: %s gave wrong results%s", u->label, b, w);
        say(L"It is off now. Set a smaller one");
    }
}

/* The user's own limits would be taken for the chip's. */
static const char *const own[] = {
    "auto.cpumax", "auto.gpumax", "cpu.turbo_p", "cpu.turbo_e", "cpu.turbo_1", "cpu.turbo_2", "cpu.turbo_3", "cpu.turbo_4", "cpu.turbo_5",
    "cpu.turbo_6", "cpu.turbo_7", "cpu.turbo_8", "cpu.uncmax", "cpu.uncmin", "cpu.freqcap", "cpu.freqcap_p", "cpu.cores", "cpu.cores_p",
    "cpu.cores_e", "cpu.cpb", "power.maxstate", "power.boost", "cpu.fclk", "gpu.igpumin", "gpu.igpumax", "gpu.igpuclk", "nvidia.maxclk",
    "nvidia.minclk", "nvidia.memclk", "amdgpu.maxclk", "amdgpu.minclk", "intelgpu.maxclk", "intelgpu.minclk", "arc.maxclk", "arc.minclk",
    /* how eagerly Windows and the chip raise clocks. In this order they come back as they were: the kinds of core
       after all of them, and Calm CPU last, which leaves alone what has a row of its own */
    "power.epp", "cpu.epp_p", "cpu.epp_e", "power.mode", "power.boostpol", "power.calm"
};
static struct { ph_ctl *c; int32_t v; uint8_t dirty; } mine[PH_ARRAY(own)];
static int n_mine;

static void own_off(void)
{
    n_mine = 0;
    for (int i = 0; i < PH_ARRAY(own); i++) {
        ph_ctl *c = ph_ctl_find(own[i]);
        if (!c || !c->active || !c->set || (c->flags & CF_HIDDEN)) continue;
        mine[n_mine].c = c;
        mine[n_mine].dirty = c->dirty;
        mine[n_mine++].v = c->val;
        ph_ctl_reset(c);
    }
    wp_commit();
}

static void own_back(void)
{
    for (int i = 0; i < n_mine; i++) {
        ph_ctl *c = mine[i].c;
        if (ph_ctl_apply(c, mine[i].v)) { c->val = mine[i].v; c->active = 1; c->failed = 1; }
        c->dirty = mine[i].dirty;
    }
    n_mine = 0;
    wp_commit();
}

/* main thread, once the worker has ended: everything as it was, plus what was found */
static void put_back(void)
{
    if (c_cpu) c_cpu->reset(c_cpu);
    if (c_gpu && (mode == M_CLOCKS || !c_gpu->off)) c_gpu->reset(c_gpu);
    if (c_unc) c_unc->reset(c_unc);
    if (c_mem) c_mem->reset(c_mem);
    /* first what failed, or it is set once more */
    if (mode == M_UVTEST && why == END_FAILED && u_now) { uv_fail(u_now, u_how == UH_LOG ? UB_ERRORS : UB_TEST); uv_failed(u_now, u_bad, u_mhz, u_how); }
    if (mode == M_UVFIND && u_now) u_own = uv_proved(u_now, u_short, u_bad);
    if (mode == M_CYCLE && why == END_FAILED)
        for (int i = 0; i < u_n; i++) if (u_how != UH_LOG || u_list[i]->load != UL_GPU) uv_fail(u_list[i], u_how == UH_LOG ? UB_ERRORS : UB_TEST);
    if (mode == M_UVTEST || mode == M_UVFIND) uv_hold(0);
    own_back();
}

/* "Cycle the clocks" has no window to say it in */
static void cycle_over(void)
{
    static wchar_t t[120];
    wchar_t w[40];
    uv_note_try(NULL);
    uv_where(u_how, u_mhz, w, PH_ARRAY(w));
    if (why == END_FLAT) lstrcpynW(t, L"Battery low, cycling stopped. Nothing failed", PH_ARRAY(t));
    else if (why == END_FAILED) ph_swprintf(t, PH_ARRAY(t), L"Cycling: wrong results%s. Undervolts off", w);
    else if (why == END_NOTHING) lstrcpynW(t, L"No clock can be set here", PH_ARRAY(t));
    else if (seen_hi) ph_swprintf(t, PH_ARRAY(t), L"Cycling stopped. Held from %d to %d MHz", seen_lo, seen_hi);
    else lstrcpynW(t, L"Cycling stopped. Nothing failed", PH_ARRAY(t));
    HWND w0 = win;
    InterlockedExchange(&state, TC_IDLE);
    if (w0) DestroyWindow(w0);
    rows_show();
    ui_toast(t);
    app_front_again();                              /* another program may be in front by now */
}

static void ended(void)
{
    if (state != TC_RUN) return;
    if (worker_h) { WaitForSingleObject(worker_h, INFINITE); CloseHandle(worker_h); worker_h = NULL; }
    put_back();
    if (mode == M_CYCLE) {
        ph_log("cycling: ended (%ld) after %d rounds, %d to %d MHz", (long)why, rounds, seen_lo, seen_hi);
        cycle_over();
        /* the limits of the user's own went with the ones that were cycled */
        for (int i = 0; i < PH_ARRAY(own); i++) {
            ph_ctl *c = ph_ctl_find(own[i]);
            if (!c || !c->active || !c->set || !(c->flags & CF_AUTOTDP) || (c->flags & CF_HIDDEN)) continue;
            uint8_t d = c->dirty;
            ph_ctl_apply(c, c->val);
            c->dirty = d;
        }
        wp_commit();
        /* a profile may have come or gone meanwhile */
        ph_ctl *a = ph_ctl_find("auto.on");
        if (a ? a->active && a->val : was_auto) { int r = autotdp_start(); if (a) a->failed = r != 0; }
        was_auto = 0;
        ui_refresh();
        return;
    }
    if (mode != M_CLOCKS) uv_results();
    else if (!stop_tc) results();
    if (stop_tc && !nlines) {
        if (why == END_NOTHING) say(L"This could not be loaded here");
        else say(fixed_used ? L"No setting was changed. The iGPU stays at a fixed clock until the PC sleeps or restarts" : L"Nothing was changed.");
    }
    ph_log("test clocks: ended (%ld): CPU %d-%d, GPU %d-%d, uncore %d-%d at %d mW", (long)why, r_cpu.floor, r_cpu.ceil, r_gpu.floor, r_gpu.ceil,
           r_unc.floor, r_unc.ceil, tdp_at);
    btn_sel = 0;
    InterlockedExchange(&state, TC_DONE);
    if (was_auto) { was_auto = 0; autotdp_start(); }
    ui_refresh();
}

/* ---------- the window: the whole screen, so that nobody plays on under it ---------- */

#define C_BG   RGB(24, 24, 28)
#define C_TEXT RGB(236, 236, 242)
#define C_DIM  RGB(148, 148, 160)
#define C_WARN RGB(240, 188, 72)
#define C_ACC  RGB(64, 214, 128)
#define C_BTN  RGB(54, 56, 67)

static RECT btn, btn2;                  /* the second one: use what was found */
static int px(int v, int h) { return MulDiv(v, h, 800); }      /* sizes for a screen 800 lines high */

/* returns its height; measure: does no more than that */
static int text_in(HDC m, RECT *r, int size, int h, int bold, COLORREF col, const wchar_t *s, int measure)
{
    HFONT f = CreateFontW(-px(size, h), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          L"Segoe UI");
    HGDIOBJ o = SelectObject(m, f);
    SetTextColor(m, col);
    RECT q = *r;
    int k = DrawTextW(m, s, -1, &q, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    if (r->bottom <= r->top) r->bottom = r->top + k;
    if (!measure) DrawTextW(m, s, -1, r, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    DeleteObject(SelectObject(m, o));
    return k;
}

static void text(HDC m, int y, int h, int size, int bold, COLORREF col, const wchar_t *s, int w)
{
    RECT r = { w / 12, px(y, h), w - w / 12, px(y + 120, h) };
    text_in(m, &r, size, h, bold, col, s, 0);
}

static void paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC d = BeginPaint(h, &ps);
    RECT r;
    GetClientRect(h, &r);
    int w = r.right, hh = r.bottom, done = state == TC_DONE;
    HDC m = CreateCompatibleDC(d);
    HBITMAP bm = CreateCompatibleBitmap(d, w, hh);
    HGDIOBJ ob = SelectObject(m, bm);
    HBRUSH bg = CreateSolidBrush(C_BG);
    FillRect(m, &r, bg);
    DeleteObject(bg);
    SetBkMode(m, TRANSPARENT);
    wchar_t t[160];
    if (!done) {
        text(m, 180, hh, 40, 1, C_TEXT, mode == M_CLOCKS ? L"Testing the clocks" : mode == M_UVTEST ? L"Testing the undervolts" : L"Looking for an undervolt", w);
        text(m, 250, hh, 24, 0, C_WARN, L"Do not use this PC until it is done. Phawx ON controls the hardware directly.", w);
        if (mode != M_CLOCKS) text(m, 300, hh, 22, 0, C_WARN, L"It may freeze or restart. If it freezes, hold the power button. What failed is remembered.", w);
        int b = all_ms > 0 ? all_ms : 1, a = PH_CLAMP(spent_ms, 0, b), left = (b - a + 59999) / 60000;
        RECT br = { w / 4, px(400, hh), w - w / 4, px(412, hh) }, fr = br;
        fr.right = fr.left + (int)((int64_t)(br.right - br.left) * PH_CLAMP(a, 0, b) / b);
        HBRUSH b1 = CreateSolidBrush(C_BTN), b2 = CreateSolidBrush(C_ACC);
        FillRect(m, &br, b1);
        FillRect(m, &fr, b2);
        DeleteObject(b1);
        DeleteObject(b2);
        const wchar_t *wh = what, *ph = phase;
        wchar_t x[48];
        int mhz = now_mhz, mw = now_mw;
        if (mhz) ph_swprintf(x, PH_ARRAY(x), L": %d MHz", mhz);
        else x[0] = 0;
        ph_swprintf(t, PH_ARRAY(t), L"%s%s%s%s", wh ? wh : L"", ph ? L", " : L"", ph ? ph : L"", x);
        if (mw > 0) { ph_swprintf(x, PH_ARRAY(x), L", %d.%d W", mw / 1000, mw / 100 % 10); lstrcatW(t, x); }
        text(m, 430, hh, 22, 0, C_DIM, t, w);
        ph_swprintf(t, PH_ARRAY(t), L"About %d min left", left > 0 ? left : 1);
        text(m, 470, hh, 22, 0, C_DIM, t, w);
    } else {
        static const wchar_t *const head[] = {
            [END_OK] = L"AutoTDP now stays between these clocks", [END_USER] = L"Stopped", [END_POWER] = L"Stopped: the charger came or went",
            [END_SLEEP] = L"Stopped: the PC went to sleep", [END_NOTHING] = L"Nothing to use was found", [END_FLAT] = L"Stopped: the battery is low",
            [END_NOEFFECT] = L"This undervolt saves nothing here",
            [END_FOUND] = L"An undervolt was found", [END_NOROOM] = L"No undervolt holds with room to spare",
            [END_UNSOUND] = L"Wrong results without an undervolt", [END_HELD] = L"The undervolts passed", [END_FAILED] = L"An undervolt failed"
        };
        text(m, 180, hh, 40, 1, C_TEXT, head[PH_CLAMP(why, 0, PH_ARRAY(head) - 1)], w);
        /* as large as it fits above the buttons */
        for (int size = 24, y = 0; size >= 18 && !y; size -= 3)
            for (int go = size > 18 ? 0 : 1; go < 2; go++) {
                y = px(248, hh);
                for (int i = 0; i < nlines; i++) {
                    RECT q = { w / 14, y, w - w / 14, y };
                    y += text_in(m, &q, size, hh, 0, C_DIM, lines[i], !go) + px(7, hh);
                }
                if (!go && y > px(536, hh)) { y = 0; break; }
            }
    }
    int two = done && can_use(), dx = two ? px(130, hh) : 0;
    btn = (RECT){ w / 2 + dx - px(110, hh), px(540, hh), w / 2 + dx + px(110, hh), px(596, hh) };
    btn2 = (RECT){ w / 2 - dx - px(110, hh), px(540, hh), w / 2 - dx + px(110, hh), px(596, hh) };
    for (int i = 0; i <= two; i++) {
        RECT q = i ? btn2 : btn, o = q;
        if (two && btn_sel == i) {
            InflateRect(&o, px(3, hh), px(3, hh));
            HBRUSH f = CreateSolidBrush(C_ACC);
            FillRect(m, &o, f);
            DeleteObject(f);
        }
        HBRUSH bb = CreateSolidBrush(C_BTN);
        FillRect(m, &q, bb);
        DeleteObject(bb);
        q.top += px(12, hh);
        if (mode == M_CLOCKS && i) ph_swprintf(t, PH_ARRAY(t), L"Use %d MHz", sweet_hi);
        text_in(m, &q, 22, hh, 1, C_TEXT, i ? mode == M_CLOCKS ? t : L"Use it" : done ? L"Close" : stop_tc ? L"Stopping" : L"Stop", 0);
    }
    BitBlt(d, 0, 0, w, hh, m, 0, 0, SRCCOPY);
    DeleteObject(SelectObject(m, ob));
    DeleteDC(m);
    EndPaint(h, &ps);
}

/* Stop, or Close once it is done */
static void answer(int use)
{
    if (state == TC_RUN) finish(END_USER);
    else {
        if (use && mode == M_CLOCKS) sweet_use();
        else if (use && why == END_FOUND) uv_take();
        if (win) DestroyWindow(win);
    }
    if (win) InvalidateRect(win, NULL, FALSE);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: InvalidateRect(h, NULL, FALSE); return 0;
    case WM_APP: ended(); InvalidateRect(h, NULL, FALSE); return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) answer(0);
        else if (w == VK_RETURN && state == TC_DONE) answer(btn_sel);
        else if (w == VK_LEFT || w == VK_RIGHT || w == VK_TAB) testclk_nav(IN_LEFT);
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
        if (PtInRect(&btn, p)) answer(0);
        else if (state == TC_DONE && can_use() && PtInRect(&btn2, p)) answer(1);
        return 0;
    }
    case WM_CLOSE: answer(0); return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        win = NULL;
        if (mode != M_CYCLE) input_menu_open(0);
        if (state == TC_DONE) InterlockedExchange(&state, TC_IDLE);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int testclk_running(void) { return state == TC_RUN; }
int testclk_cycling(void) { return state == TC_RUN && mode == M_CYCLE; }
int testclk_open(void) { return win != NULL && mode != M_CYCLE; }

/* the gamepad, while the window is there */
void testclk_nav(int action)
{
    if (action == IN_BACK) answer(0);
    else if (action == IN_OK && state == TC_DONE) answer(btn_sel);
    else if ((action == IN_LEFT || action == IN_RIGHT) && state == TC_DONE && can_use()) {
        btn_sel = !btn_sel;
        if (win) InvalidateRect(win, NULL, FALSE);
    }
}

/* The TDP in force: the row's, or the lower one that counts: the highest on battery, or the firmware's second limit */
static int32_t tdp_now(void)
{
    const ph_ctl *c = ph_tdp_ctl();
    const ph_clk *d = ph_tdp_clk();
    int32_t v = 0;
    if (!c || (c->flags & CF_HIDDEN)) return 0;
    if (c->active) v = c->val;
    else if (!c->get || c->get((ph_ctl *)c, &v)) v = 0;
    return d && !d->rated && (v <= 0 || d->max_mhz < v) ? d->max_mhz : v;
}

/* The TDP is left as it is: that is what the PC is played at. A low one makes the upper clocks look slow,
   and what it ends is not taken for the chip's end. */
static void read_tdp(void)
{
    const ph_ctl *t = ph_tdp_ctl();
    int32_t v = tdp_now();
    tdp_at = v;
    tdp_low = t && v > 0 && tdp_ask > 0 && v < (tdp_ask < t->max ? tdp_ask : t->max);
}

/* The temperature limit is the user's to keep. Where it is low the chip slows itself there and never gets to
   HOT_C, so what counts as hot goes with it. */
static int hot_at(void)
{
    ph_ctl *t = ph_ctl_find("cpu.tctl");
    int32_t v = 0;
    if (!t || (t->flags & CF_HIDDEN)) return HOT_C;
    if (t->active) v = t->val;
    else if (!t->get || t->get(t, &v)) return HOT_C;
    return v >= 40 && v - 2 < HOT_C ? v - 2 : HOT_C;
}

static int usable(const ph_clk *d) { return d && d->set_max && d->reset && d->max_mhz > d->min_mhz; }

static int start(int m)
{
    if (win || state != TC_IDLE) return 0;
    /* a battery that runs flat in the middle looks like an undervolt that failed */
    if (charge() < (m == M_CLOCKS ? 30 : 50)) { ui_toast(m == M_CLOCKS ? L"The battery is too low: charge it to 30 %" : L"The battery is too low: charge it to 50 %"); return -1; }
    was_auto = autotdp_running();
    if (was_auto) autotdp_stop();
    mode = m;
    c_cpu = ph_cpu_clk();
    c_gpu = m == M_CLOCKS || m == M_CYCLE ? ph_gpu_clk() : NULL;
    if (!c_gpu && m == M_CLOCKS) { c_gpu = ph_gpu_clk_at(0); if (c_gpu && !c_gpu->off) c_gpu = NULL; }
    c_unc = ph_unc_clk();
    c_mem = m == M_CLOCKS ? ph_mem_clk() : NULL;
    if (!usable(c_cpu)) c_cpu = NULL;
    if (!usable(c_gpu)) c_gpu = NULL;
    if (!usable(c_unc)) c_unc = NULL;
    r_cpu = r_gpu = r_unc = (rail){ 0 };
    fixed_ok = fixed_used = ram_gbs = ram_mts = vram_mhz = nlines = btn_sel = 0;
    sweet_lo = sweet_hi = others_n = 0;
    others_sum = 0;
    u_now = NULL;
    u_good = u_short = u_safe = u_bad = u_mhz = u_core = u_found = u_own = u_how = u_seen = u_mw = u_of = seen_lo = seen_hi = rounds = 0;
    memset(&got, 0, sizeof got);
    stop_tc = why = spent_ms = now_mhz = now_mw = 0;
    all_ms = 5000 + (c_cpu ? 2 * N_CPU * (2 * SETTLE_MS + 1300) : 0) + (c_gpu ? 2 * N_GPU * (SETTLE_MS + 900) : 0) + (c_unc ? 2 * N_UNC * (2 * SETTLE_MS + 900) : 0) +
             (c_mem ? c_mem->nlist * (SETTLE_MS + 700) : 0);
    if (m == M_UVTEST || m == M_UVFIND) all_ms = uv_time(m == M_UVFIND);
    phase = NULL;
    what = L"";

    static ATOM cls;
    if (!cls) {
        WNDCLASSW wc = { .lpfnWndProc = proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"PhawxON.test",
                         .hCursor = LoadCursorW(NULL, IDC_ARROW) };
        cls = RegisterClassW(&wc);
    }
    if (m == M_CYCLE) {
        win = CreateWindowExW(0, L"PhawxON.test", L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!win) return -1;
        InterlockedExchange(&state, TC_RUN);
        /* settings are saved meanwhile, and AutoTDP is only resting */
        ph_ctl *a = ph_ctl_find("auto.on");
        if (a && was_auto) a->val = 1;
        ph_log("cycling: CPU %ls, GPU %ls, uncore %s", c_cpu ? c_cpu->name : L"-", c_gpu ? c_gpu->name : L"-", c_unc ? "yes" : "no");
        rows_show();
        ui_refresh();
        worker_h = CreateThread(NULL, 0, tc_worker, NULL, 0, NULL);
        if (!worker_h) { finish(END_USER); ended(); return -1; }
        return 0;
    }
    ui_show(0);
    POINT at;
    GetCursorPos(&at);
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &mi);
    win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"PhawxON.test", m == M_CLOCKS ? L"Phawx ON - Test clocks" : L"Phawx ON - Undervolt test", WS_POPUP, mi.rcMonitor.left,
                          mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, NULL, NULL,
                          GetModuleHandleW(NULL), NULL);
    if (!win) return -1;
    InterlockedExchange(&state, TC_RUN);
    read_tdp();
    own_off();
    hot_c = hot_at();
    ShowWindow(win, SW_SHOW);
    SetForegroundWindow(win);
    SetFocus(win);
    SetTimer(win, 1, 500, NULL);
    input_menu_open(1);
    ph_log("%s: CPU %ls, GPU %ls%s, uncore %s", m == M_CLOCKS ? "test clocks" : m == M_UVTEST ? "undervolt test" : "undervolt search", c_cpu ? c_cpu->name : L"-", c_gpu ? c_gpu->name : L"-",
           c_gpu && c_gpu->off ? " (not allowed yet)" : "", c_unc ? "yes" : "no");
    worker_h = CreateThread(NULL, 0, tc_worker, NULL, 0, NULL);
    if (!worker_h) { finish(END_USER); ended(); return -1; }
    return 0;
}

/* The power source changed, sleep, exit: the hardware is back when this returns. */
void testclk_abort(int sleep)
{
    if (state != TC_RUN) return;
    finish(sleep ? END_SLEEP : END_POWER);
    ended();
    if (win) InvalidateRect(win, NULL, FALSE);
}

static int act_test(ph_ctl *c, int32_t v) { (void)c; (void)v; return start(M_CLOCKS); }

/* the crash path: no joining, the backends put the clocks back */
void testclk_crash(void)
{
    InterlockedExchange(&stop_tc, 1);
    ld_abandon();
    HANDLE h = worker_h;
    if (h && GetThreadId(h) != GetCurrentThreadId()) WaitForSingleObject(h, 300);     /* or it sets one more clock after them */
}

/* ---------- rows ---------- */

enum { R_HDR, R_TEST, R_HINT, R_CPU, R_GPU, R_SWEET, R_UNC, R_WHEN, R_FORGET, R_UHDR, R_PART, R_FIND, R_UTEST, R_CYCLE, R_STOP, R_N };
static ph_ctl rows[R_N];

static int get_hint(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_DIM; return 0; }
static void fmt_hint(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, old_test ? L"Test again: the old results were wrong and are gone." : L"Finds the clocks that AutoTDP should stay between.", n);
}

/* what is in force, also where the user has changed it since */
static void fmt_rail(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    static const char *const key[3][2] = { { "auto.cpufloor", "auto.cpuceil" }, { "auto.gpufloor", "auto.gpuceil" }, { "auto.uncfloor", "auto.uncceil" } };
    int x[2];
    (void)v;
    for (int i = 0; i < 2; i++) { ph_ctl *k = ph_ctl_find(key[c->arg][i]); x[i] = k && k->active ? (int)k->val : 0; }
    if (x[0] && x[1]) ph_swprintf(b, n, L"%d to %d MHz", x[0], x[1]);
    else if (x[0] || x[1]) ph_swprintf(b, n, x[0] ? L"From %d MHz" : L"Up to %d MHz", x[0] + x[1]);
    else lstrcpynW(b, L"No limit found", n);
}

static void fmt_when(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    SYSTEMTIME s = { .wYear = (WORD)(rec.date / 10000), .wMonth = (WORD)(rec.date / 100 % 100), .wDay = (WORD)(rec.date % 100) };
    wchar_t d[48];
    (void)c; (void)v;
    if (!GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &s, NULL, d, PH_ARRAY(d))) d[0] = 0;
    if (rec.tdp) ph_swprintf(b, n, L"%s, TDP %d W", d, (rec.tdp + 500) / 1000);
    else lstrcpynW(b, d, n);
}

static void fmt_sweet(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    if (rec.hi > rec.lo) ph_swprintf(b, n, L"%d to %d MHz", rec.lo, rec.hi);
    else ph_swprintf(b, n, L"%d MHz", rec.hi);
}
static int sub_sweet(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"A: %d MHz, not for AutoTDP", rec.hi);
    return TONE_DIM;
}
static int act_sweet(ph_ctl *c, int32_t v) { (void)c; (void)v; return sweet_set(rec.hi); }

static void vis(int i, int on) { if (on) rows[i].flags &= (uint16_t)~CF_HIDDEN; else rows[i].flags |= CF_HIDDEN; }

static void rows_show(void)
{
    vis(R_HINT, !rec.ver);
    vis(R_CPU, rec.ver && rec.f[0] + rec.c[0]);
    vis(R_GPU, rec.ver && rec.f[1] + rec.c[1]);
    vis(R_SWEET, rec.hi > 0 && sweet_row() != NULL);
    vis(R_UNC, rec.ver && rec.f[2] + rec.c[2]);
    vis(R_WHEN, rec.ver);
    vis(R_FORGET, rec.ver);
    vis(R_STOP, testclk_cycling());
    rows[R_CYCLE].label = testclk_cycling() ? L"Stop cycling the clocks" : L"Cycle the clocks";
    if (testclk_cycling()) rows[R_CYCLE].flags &= (uint16_t)~CF_CONFIRM;
    else rows[R_CYCLE].flags |= CF_CONFIRM;
}

static int act_forget(ph_ctl *c, int32_t v)
{
    static const char *const key[] = { "auto.cpufloor", "auto.cpuceil", "auto.gpufloor", "auto.gpuceil", "auto.uncfloor", "auto.uncceil" };
    (void)c; (void)v;
    for (int i = 0; i < PH_ARRAY(key); i++) put(key[i], 0);
    cfg_set_str("global", "tc.result", NULL);
    rec_read();
    rows_show();
    cfg_mark_dirty();
    ui_toast(L"Results forgotten");
    ui_refresh();
    return 0;
}

static const wchar_t *part_ch[33];
static int set_part(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }

static int act_find(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    int k = 0;
    u_n = 0;
    for (int i = 0; i < uv_count() && !u_n; i++) {
        ph_uv *u = uv_at(i);
        if (u->row.flags & CF_HIDDEN) continue;
        if (k++ == rows[R_PART].val) u_list[u_n++] = u;
    }
    if (!u_n) { ui_toast(L"This undervolt is not there any more"); return -1; }
    return start(M_UVFIND);
}

static int act_uvtest(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    u_n = 0;
    for (int i = 0; i < uv_count() && u_n < PH_ARRAY(u_list); i++) if (uv_at(i)->now != uv_at(i)->orig) u_list[u_n++] = uv_at(i);
    if (!u_n) { ui_toast(L"No undervolt is in use"); return -1; }
    return start(M_UVTEST);
}

/* a press while it runs ends it */
static int act_cycle(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (testclk_cycling()) { finish(END_USER); return 0; }
    u_n = 0;
    for (int i = 0; i < uv_count() && u_n < PH_ARRAY(u_list); i++) if (uv_at(i)->now != uv_at(i)->orig) u_list[u_n++] = uv_at(i);
    if (!u_n) { ui_toast(L"No undervolt is in use"); return -1; }
    if (start(M_CYCLE)) return -1;
    ui_toast(L"Cycling: play, or leave the PC alone");
    return 0;
}

static int sub_cycle(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    if (stop_tc && testclk_cycling()) lstrcpynW(b, L"Stopping", n);
    else if (testclk_cycling()) ph_swprintf(b, n, L"Up to %d MHz now, round %d", (int)now_mhz, rounds + 1);
    else lstrcpynW(b, L"Tries your undervolts while you play or idle", n);
    return TONE_DIM;
}

static ph_ctl rows[R_N] = {
#define INFO(l, f, a) { .label = l, .type = CT_INFO, .page = PG_CPU, .order = 397, .fmt = f, .arg = a, .flags = CF_HIDDEN }
    [R_HDR] = { .label = L"Clocks for AutoTDP", .type = CT_HEADER, .page = PG_CPU, .order = 395 },
    [R_TEST] = { .key = "auto.testclk", .label = L"Test clocks", .type = CT_ACTION, .page = PG_CPU, .order = 396, .set = act_test,
      .flags = CF_NOSAVE | CF_CONFIRM },
    [R_HINT] = { .label = L"Test clocks result", .type = CT_STATUS, .page = PG_CPU, .order = 397, .flags = CF_NOSAVE, .get = get_hint, .fmt = fmt_hint },
    [R_CPU] = INFO(L"CPU", fmt_rail, 0), [R_GPU] = INFO(L"GPU", fmt_rail, 1), [R_UNC] = INFO(L"Uncore", fmt_rail, 2),
    [R_SWEET] = { .key = "auto.sweet", .label = L"Best GPU speed per watt", .type = CT_ACTION, .page = PG_CPU, .order = 397, .set = act_sweet, .fmt = fmt_sweet,
      .sub = sub_sweet, .flags = CF_NOSAVE | CF_HIDDEN },
    [R_WHEN] = INFO(L"Tested", fmt_when, 0),
    [R_FORGET] = { .key = "auto.testforget", .label = L"Forget the results", .type = CT_ACTION, .page = PG_CPU, .order = 398, .set = act_forget,
      .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN | CF_CONFIRM,
      .desc = L"The clocks that the test found go. AutoTDP then no longer knows which clocks save nothing, until you test again: "
              L"about three minutes." },
    [R_UHDR] = { .label = L"Undervolt test", .type = CT_HEADER, .page = PG_CPU, .order = 126 },
    [R_PART] = { .key = "uv.part", .label = L"Look for", .type = CT_CHOICE, .page = PG_CPU, .order = 127, .choices = part_ch, .set = set_part,
      .flags = CF_NOSAVE },
    [R_FIND] = { .key = "uv.find", .label = L"Find an undervolt", .type = CT_ACTION, .page = PG_CPU, .order = 128, .set = act_find,
      .flags = CF_NOSAVE | CF_CONFIRM,
      .desc = L"This lowers the voltage step by step until something fails: full load, light load and idle, from the lowest clocks up. The PC "
              L"may well freeze or restart, and work that is not saved is lost. Save and close everything, and do not use the PC until it is "
              L"done: about ten minutes, longer if something fails. On battery it needs half a charge. After a freeze, start Phawx ON again: it knows what failed." },
    [R_UTEST] = { .key = "uv.test", .label = L"Test my undervolts", .type = CT_ACTION, .page = PG_CPU, .order = 129, .set = act_uvtest,
      .flags = CF_NOSAVE | CF_CONFIRM,
      .desc = L"This checks the undervolts in use under full load, light load and next to idle, about three minutes for each. If one is too deep, "
              L"the PC may freeze or restart, and work that is not saved is lost. Save and close everything, and do not use the PC until it is "
              L"done. A pass is a good sign and no proof: a game can ask for more." },
    [R_CYCLE] = { .key = "uv.cycle", .label = L"Cycle the clocks", .type = CT_ACTION, .page = PG_CPU, .order = 130, .set = act_cycle, .sub = sub_cycle,
      .flags = CF_NOSAVE | CF_CONFIRM,
      .desc = L"The highest clocks go up step by step, 15 seconds each, again and again until you stop it, while you play or leave the PC alone. "
              L"It tries the undervolts in use at every step. If one is too deep, the PC may freeze or restart: do not play a game that has "
              L"not been saved. AutoTDP rests meanwhile. To stop it, open the menu: the row is on the Quick page. It also ends when the PC "
              L"goes to sleep, which it does by itself on battery, or when the charger comes or goes." },
    [R_STOP] = { .key = "uv.cyclestop", .label = L"Stop cycling the clocks", .type = CT_ACTION, .page = PG_QUICK, .order = -2, .set = act_cycle, .sub = sub_cycle,
      .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN },
};

void testclk_register_ctls(void)
{
#define DESC L"Phawx ON takes direct control of the CPU, GPU and memory clocks and runs them at full load for about three minutes, at the " \
             L"TDP that you have set. Save your work, close all other programs, and do not use the PC until it is done."
    static const wchar_t plain[] = DESC, fixed[] = DESC L" This iGPU then keeps a fixed clock until the PC sleeps or restarts.";
#undef DESC
    ph_clk *g = ph_gpu_clk_at(0);
    ph_ctl *t = ph_tdp_ctl();
    int n = 0;
    tdp_ask = t ? t->ask : 0;
    sweet_max = cfg_get_int("global", "tc.sweetmax", 0);
    rec_read();
    rows_show();
    for (int i = 0; i < uv_count() && n < PH_ARRAY(part_ch) - 1; i++) if (!(uv_at(i)->row.flags & CF_HIDDEN)) part_ch[n++] = uv_at(i)->label;
    if (ph_cpu_clk() || g || ph_unc_clk()) {
        rows[R_TEST].desc = g && g->fixed ? fixed : plain;
        ph_register_ctls(rows, R_UHDR);
        rows_show();
    }
    if (n) {
        rows[R_PART].max = n - 1;
        vis(R_PART, n > 1);
        ph_register_ctls(rows + R_UHDR, R_N - R_UHDR);
    }
}
