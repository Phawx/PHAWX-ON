#include "phawx.h"

/* Test clocks: the clocks between which AutoTDP should look on this very machine.

   AutoTDP finds the least clock that holds a frame rate by itself, but it does not know
   where the clocks stop doing anything: a CPU listed at 5.1 GHz that never gets past 4.6,
   a GPU that runs out of its power limit at 2.2, and at the other end the clock below
   which the same work costs more energy, not less. Both are different on every machine.

   So this loads one part at a time as hard as it goes, moves that part's clock limit
   through its range, and measures how much work gets done and what the package draws:
   - ceiling: the clock where more of it adds no more work;
   - floor: the clock that does the work for the least energy;
   - uncore: the same two by memory bandwidth and by how long a single read takes;
   - an iGPU that only takes a fixed clock (cpu/amd.c): whether the chip follows at all.
     Only then is that clock turned on;
   - memory: its speed and bandwidth, and that of a graphics card at each clock it takes, to show.

   Nothing is overclocked: no value is ever above what the backend offers as its highest.
   Each part goes through its range down and up again, so that a machine that gets warm
   does not make the later points look worse than they are. The two ways are compared: where
   they differ, something else was at work, and nothing is made of it.

   A ceiling that a power limit makes belongs to that limit. It is stored with the TDP it was
   found at, and only where the user could not have had more; see testclk_ceil_ok.

   The same window tests undervolts, further down.

   The worker only moves the clock domains and, for undervolts, the voltage. Everything else
   (settings, AutoTDP, the window) is the main thread's. */

#define SETTLE_MS 350
#define MAX_PTS   12
#define HOT_C     93            /* or a little below the temperature limit in force, see start() */
#define OTHERS    0.6           /* processors that other programs keep busy, from which on a reading is theirs too */

typedef struct { int mhz; double work, work2, mw, down, up, mdown, mup; int held; } pt;

enum { W_NONE, W_TDP, W_HOT, W_CARD, W_UNKNOWN, W_BUSY };
typedef struct {
    int tested, reacts;
    int floor, ceil;            /* 0 = none needed; ceil -1 = not known this time */
    int why;                    /* W_*: why not */
} rail;

enum { TC_IDLE, TC_RUN, TC_DONE };
enum { END_OK, END_USER, END_POWER, END_SLEEP, END_NOTHING, END_FOUND, END_NOROOM, END_UNSOUND, END_HELD, END_FAILED };
enum { M_CLOCKS, M_UVTEST, M_UVFIND };

static volatile LONG state, stop_tc, why;
static int mode;
static HANDLE worker_h;
static HWND win;
static rail r_cpu, r_gpu, r_unc;
static ph_clk *c_cpu, *c_gpu, *c_unc, *c_mem;
static int fixed_ok;                    /* the fixed iGPU clock: 1 it follows, -1 it does not */
static int fixed_used;                  /* ... and it has had one */
static int ram_mts, ram_gbs, vram_mhz, vram_pct;
static volatile LONG step_i, step_n;    /* progress */
static const wchar_t *volatile what;
static volatile LONG now_mhz, now_mw;
static int was_auto, tdp_set, tdp_active, tdp_low;
static int tdp_at;                      /* the TDP in force during the test, mW, 0 = not known */
static int32_t tdp_ask;                 /* the TDP row's first question, which an answer takes away */
static int32_t tdp_val;
static wchar_t lines[8][96];
static int nlines, held, btn_sel;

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

/* the lowest clock that costs hardly more energy for the same work than the best one.
   base: what the package draws anyway in a game. 0 = the readings do not say: the loaded part
   is not in them, or they come so late that each still holds some of the point before, which
   makes the way down read higher than the way up all along. */
static int cheapest(const pt *p, int n, double base)
{
    double best = 0, late = 0;
    for (int i = 0; i < n; i++) {
        if (p[i].mw <= base + 200 || p[i].work <= 0) return 0;
        double e = (p[i].mw - base) / p[i].work;
        if (!i || e < best) best = e;
        if (i && i < n - 1) late += (p[i].mdown - p[i].mup) / (p[i].mw - base) / (n - 2);
    }
    if (late > 0.12) { ph_log("test clocks: the power reading is too slow for a floor (%.0f %%)", late * 100); return 0; }
    for (int i = 0; i < n; i++) if ((p[i].mw - base) / p[i].work <= best * 1.03) return p[i].mhz;
    return 0;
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
        o->others = ld_others() > OTHERS;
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

/* the points of a domain, rising. Low clocks do not need to be close together. */
static int points(const ph_clk *d, pt *p, int want, int low_pct)
{
    int step = d->step_mhz > 0 ? d->step_mhz : 50, lo = d->max_mhz * low_pct / 100;
    if (lo < d->min_mhz) lo = d->min_mhz;
    int n = 0;
    for (int i = 0; i < want; i++) {
        int m = i == want - 1 ? d->max_mhz : (lo + (int)((int64_t)(d->max_mhz - lo) * i / (want - 1)) + step / 2) / step * step;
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
        InterlockedIncrement(&step_i);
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
        InterlockedExchangeAdd(&step_n, 2 * n);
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
static int at_tdp(double mw) { return mw > 0 ? tdp_at > 0 && mw > tdp_at * 0.85 : tdp_low; }

/* One core for where the clock ends, since it goes the highest; all of them for the energy. */
static void test_cpu(double base)
{
    pt one[MAX_PTS], all[MAX_PTS];
    int n = points(c_cpu, one, N_CPU, 20), step = c_cpu->step_mhz > 0 ? c_cpu->step_mhz : 100;
    memcpy(all, one, sizeof all);
    what = L"CPU, one core";
    hots = 0;
    int r = measure(LD_CORE, c_cpu, one, n, 500, 0), hot_one = hots;
    if (r < 0 || over()) return;
    if (r == V_OTHERS) { r_cpu.why = W_BUSY; return; }
    judge(&r_cpu, one, n, 0, step, c_cpu->max_mhz);
    if (r_cpu.ceil && (hot_one || r == V_FADED)) { r_cpu.ceil = -1; r_cpu.why = W_HOT; }    /* where the cooler ends, not the chip */
    if (r_cpu.ceil && tdp_low && at_tdp(one[n - 1].mw)) { r_cpu.ceil = -1; r_cpu.why = W_TDP; }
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
    if (!tdp_low || !at_tdp(mw)) return -1;
    r_gpu.why = W_TDP;                              /* not even its lowest clocks fit */
    return 0;
}

static void test_gpu(double base)
{
    pt p[MAX_PTS];
    int n = points(c_gpu, p, N_GPU, 20), step = c_gpu->step_mhz > 0 ? c_gpu->step_mhz : 50, card = is_card(c_gpu);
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
    int top = p[n - 1].held | p[n - 2].held;
    /* An end that a limit makes is not the GPU's own. A graphics card has its own power limit, the same one
       in a game, whose work is lighter and gets further with it. */
    int y = hots || (top & HB_HEAT) ? W_HOT : card && (top & HB_POWER) ? W_CARD : !card && tdp_low ? W_TDP : r == V_FADED ? W_HOT :
            card ? (c_gpu->held && c_gpu->held(c_gpu) >= 0 ? W_NONE : W_UNKNOWN) : tdp_at ? W_NONE : W_UNKNOWN;
    if (!card && r == V_FADED && at_tdp(p[n - 1].mw)) y = W_TDP;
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
        InterlockedIncrement(&step_i);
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
    InterlockedIncrement(&step_i);
    if (!c_unc || over()) return;
    pt p[MAX_PTS];
    int n = points(c_unc, p, N_UNC, 25);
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
   An undervolt that is too deep does not show at one clock: each clock has a voltage of its own, and
   the one that fails may be any of them. So the load runs at clocks from low to high, on all cores at
   once and on each one alone, where it gets the highest, then on the way to the memory, and every result is compared with the one
   from without an undervolt.

   To find one, it goes down in small steps, each through all of that. What is tried is on disk before
   it is (uv_note_try), for the case that the PC goes down with it. */

#define UV_MS   3000            /* at each clock */
#define UV_ONE  800             /* each core alone */

static const uint8_t uv_pct[] = { 30, 50, 70, 85, 100 };        /* of the highest clock */
static ph_uv *u_now;                    /* the row that is tested */
static int u_good, u_bad, u_mhz, u_core, u_found, u_own;   /* u_own: the user's own value is too deep */
static ph_uv *u_list[32];
static int u_n;

static ph_clk *uv_gpu(const ph_uv *u, int off)
{
    for (int i = 0; u->load == UL_GPU && i < ph_gpu_clk_count(); i++) {
        ph_clk *d = ph_gpu_clk_at(i);
        if (d && !d->off == !off && d->set_max && d->reset && d->vendor == u->vendor && d->igpu == u->igpu && d->max_mhz > d->min_mhz) return d;
    }
    return NULL;
}
static ph_clk *uv_clk(const ph_uv *u) { return u->load == UL_CPU ? c_cpu : uv_gpu(u, 0); }

/* a GPU whose clock the test could not set ran at whatever clock it chose, mostly one */
static int uv_one_clk(const ph_uv *u) { return u->load == UL_GPU && !uv_clk(u); }
static const wchar_t *uv_passed(const ph_uv *u) { return uv_clk(u) ? L"passed at every clock" : uv_one_clk(u) ? L"passed, but at one clock only" : L"passed"; }

static int uv_kind(const ph_uv *u) { return u->load == UL_GPU ? LD_VGPU : u->load == UL_MEM ? LD_VMEM : u->core ? LD_VCORE : LD_VCORES; }
static int uv_steps(const ph_uv *u) { return uv_clk(u) ? PH_ARRAY(uv_pct) + (u->load == UL_CPU && !u->core ? g_plat.ncores + 1 : 0) : 1; }

/* 0 every result was right, 1 one was not or the graphics driver has gone, -1 stopped, -2 no load */
static int uv_run(const ph_uv *u, int kind, int core, int ms)
{
    int r = ld_begin(kind, kind == LD_VCORE ? core : u->vendor, u->igpu) ? -2 : 0;
    double t0 = ph_qpc_ms();
    for (int i = 0; !r; i++) {
        if (over()) r = -1;
        else if (ld_errors()) r = 1;
        else if (ld_done() <= 0 && ph_qpc_ms() - t0 > 8000) r = -2;
        else if (ld_done() > 0 && ph_qpc_ms() - t0 >= ms) break;
        else {
            Sleep(50);
            if (i % 10 == 0) power_now(0);
        }
    }
    ld_end();
    return r;
}

/* all clocks, with v in force; the first one that fails is noted */
static int uv_walk(ph_uv *u, int v, int find)
{
    ph_clk *d = uv_clk(u);
    int steps = uv_steps(u);
    for (int i = 0; i < steps; i++) {
        int one = i >= PH_ARRAY(uv_pct), step = d && d->step_mhz > 0 ? d->step_mhz : 50;
        int mhz = d ? one ? d->max_mhz : PH_CLAMP(d->max_mhz * uv_pct[i] / 100 / step * step, d->min_mhz, d->max_mhz) : 0;
        uv_trying t = { .find = find, .v = v, .mhz = mhz, .good = u_good };
        lstrcpynA(t.key, u->key, (int)sizeof t.key);
        uv_note_try(&t);
        InterlockedExchange(&now_mhz, mhz);
        if (d && (!i || !one || i == PH_ARRAY(uv_pct)) && d->set_max(d, mhz)) return -2;
        int core = i - PH_ARRAY(uv_pct), mem = one && core == g_plat.ncores;
        int r = uv_run(u, mem ? LD_VMEM : one ? LD_VCORE : uv_kind(u), one ? core : u->core - 1, one && !mem ? UV_ONE : UV_MS);
        if (r) {
            if (r == 1) {
                u_mhz = mhz;
                u_core = mem ? 0 : one ? core + 1 : u->core;
                ph_log("undervolt test: %s at %d fails at %d MHz, core %d", u->key, v, mhz, u_core);
            }
            return r;
        }
        InterlockedIncrement(&step_i);
    }
    return 0;
}

static int find_step(const ph_uv *u) { int s = u->stage * 2 / 5 / u->step * u->step; return s > u->step ? s : u->step; }

static void test_uv(void)
{
    static wchar_t t[64];
    /* the right results, with no undervolt anywhere */
    what = L"Getting ready";
    ld_forget();
    uv_hold(1);
    for (int i = 0; i < u_n; i++) {
        int r = uv_run(u_list[i], uv_kind(u_list[i]), PH_CLAMP(u_list[i]->core - 1, 0, 63), 600);
        if (r == -1) return;
        if (r) { u_now = u_list[i]; finish(r == 1 ? END_UNSOUND : END_NOTHING); return; }
    }
    if (mode == M_UVTEST) {
        uv_hold(0);
        for (int i = 0; i < u_n && !over(); i++) {
            u_now = u_list[i];
            what = u_now->label;
            int r = uv_walk(u_now, u_now->now, 0);
            ph_clk *d = uv_clk(u_now);
            if (d) d->reset(d);
            if (r == 1) { u_bad = u_now->now; finish(END_FAILED); }
            else if (r == -2) finish(END_NOTHING);
        }
        finish(END_HELD);
        return;
    }
    ph_uv *u = u_now = u_list[0];
    int s = u->deepest < 0 ? -1 : 1, st = find_step(u), r = 0;
    u_good = u->orig;
    for (int v = u->orig + s * st; (u->deepest - v) * s >= 0 && !over(); v += s * st) {
        wchar_t x[24];
        uv_text(u, v, x, PH_ARRAY(x));
        ph_swprintf(t, PH_ARRAY(t), L"%s %s", u->label, x);
        what = t;
        uv_trying y = { .find = 1, .v = v, .good = u_good };
        lstrcpynA(y.key, u->key, (int)sizeof y.key);
        uv_note_try(&y);
        if (uv_put(u, v)) break;                    /* the firmware takes no more: that is an end too */
        if ((r = uv_walk(u, v, 1))) { if (r == 1) u_bad = v; break; }
        u_good = v;
    }
    /* a driver that was reset needs a moment */
    for (int i = 0; uv_put(u, u->orig) && i < 8; i++) rest(1000);
    if (over()) return;
    u_found = uv_pick(u, u_good);
    finish(r == -2 ? END_NOTHING : u_found == u->orig ? END_NOROOM : END_FOUND);
}

static DWORD WINAPI tc_worker(LPVOID p)
{
    (void)p;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    if (mode == M_CLOCKS) test_clocks();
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
        [W_NONE] = L"not known", [W_TDP] = L"the TDP is too low", [W_HOT] = L"too hot", [W_CARD] = L"its power limit held it back",
        [W_UNKNOWN] = L"its power limit cannot be read", [W_BUSY] = L""
    };
    if (!d) return;
    int hi = r->ceil > 0 ? r->ceil : d->max_mhz;
    if (r->why == W_BUSY) say(L"%s: another program was busy. Close it and test again", name);
    else if (!r->tested) say(r->why ? L"%s: could not be tested, %s" : L"%s: could not be tested", name, y[r->why]);
    else if (!r->reacts) say(L"%s: does not follow the clock limit", name);
    else if (r->ceil < 0 && r->floor) say(L"%s: from %d MHz. Top clock not found, %s", name, r->floor, y[r->why]);
    else if (r->ceil < 0) say(L"%s: top clock not found, %s", name, y[r->why]);
    else if (r->floor) say(L"%s: %d to %d MHz", name, r->floor, hi);
    else say(L"%s: up to %d MHz", name, hi);
}

/* the last run, kept as "2 tdp date cpu cpu gpu gpu uncore uncore ram card name": each pair is the floor and the
   ceiling as they were stored, the name that of the GPU's clock control. 1.7.0 kept four numbers. */
static struct { int ver, tdp, date, f[3], c[3], ram, card; wchar_t gpu[48]; } rec;

static void rec_read(void)
{
    char t[256], *p = t;
    memset(&rec, 0, sizeof rec);
    if (!cfg_get_str("global", "tc.result", t, sizeof t)) return;
    int *const f[] = { &rec.ver, &rec.tdp, &rec.date, &rec.f[0], &rec.c[0], &rec.f[1], &rec.c[1], &rec.f[2], &rec.c[2], &rec.ram, &rec.card };
    int i = 0;
    for (; i < PH_ARRAY(f) && *p; i++) {
        for (*f[i] = 0; *p >= '0' && *p <= '9'; p++) *f[i] = *f[i] * 10 + *p - '0';
        if (*p == ' ') p++;
        else if (*p) break;
    }
    if (rec.ver != 2 || i < PH_ARRAY(f)) { memset(&rec, 0, sizeof rec); return; }
    MultiByteToWideChar(CP_UTF8, 0, p, -1, rec.gpu, PH_ARRAY(rec.gpu));
    rec.gpu[PH_ARRAY(rec.gpu) - 1] = 0;
}

static void rec_write(void)
{
    char t[256], g[96] = "";
    SYSTEMTIME s;
    GetLocalTime(&s);
    if (c_gpu && c_gpu->name) WideCharToMultiByte(CP_UTF8, 0, c_gpu->name, -1, g, sizeof g - 1, NULL, NULL);
#define P(r) (r).floor, (r).ceil > 0 ? (r).ceil : 0
    ph_snprintf(t, sizeof t, "2 %d %d %d %d %d %d %d %d %d %d %s", tdp_at, s.wYear * 10000 + s.wMonth * 100 + s.wDay, P(r_cpu), P(r_gpu), P(r_unc),
                ram_mts, is_card(c_gpu), g);
#undef P
    cfg_set_str("global", "tc.result", t);
    rec_read();
}

/* Called by AutoTDP. A ceiling from a test under a lower TDP says where that TDP ended, and one for another
   GPU says nothing. A graphics card has a power limit of its own, so the TDP is nothing to it. */
int testclk_ceil_ok(int gpu, int mhz)
{
    static volatile LONG tdp_now;
    static volatile ULONGLONG when;
    if (!rec.ver || mhz <= 0 || mhz != rec.c[gpu != 0]) return 1;
    if (gpu) {
        const ph_clk *d = ph_gpu_clk();
        if (d && d->name && rec.gpu[0] && lstrcmpW(d->name, rec.gpu)) return 0;
        if (rec.card) return 1;
    }
    if (!rec.tdp) return 1;
    ULONGLONG t = ph_ms();
    if (!when || t - when > 2000) {
        ph_ctl *c = ph_tdp_ctl();
        int32_t v = 0;
        if (c && (c->active ? (v = c->val, 0) : !c->get || c->get(c, &v))) v = 0;
        InterlockedExchange(&tdp_now, v);
        when = t;
    }
    return tdp_now <= rec.tdp + rec.tdp / 10 + 500;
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
    if (held && tdp_at && !is_card(c_gpu) && (r_cpu.ceil > 0 || r_gpu.ceil > 0))
        say(L"The top clocks hold up to a TDP of %d W. Test again for a higher one", (tdp_at + 500) / 1000);
    rows_show();
    cfg_mark_dirty();
}

static void uv_results(void)
{
    wchar_t a[24], b[24];
    ph_uv *u = u_now;
    uv_note_try(NULL);
    if (u_own) say(L"Your own value is deeper than what held, so it is off now");
    if (!u || (why != END_FOUND && why != END_NOROOM && why != END_UNSOUND && why != END_HELD && why != END_FAILED)) return;
    uv_text(u, u_good, a, PH_ARRAY(a));
    uv_text(u, u_bad, b, PH_ARRAY(b));
    if (why == END_FOUND || why == END_NOROOM) {
        if (u_good != u->orig) say(L"%s: %s %s", u->label, a, uv_passed(u));
        if (u_bad && u_mhz) say(L"%s gave wrong results at %d MHz", b, u_mhz);
        else if (u_bad) say(L"%s gave wrong results", b);
        if (uv_one_clk(u) && uv_gpu(u, 1)) say(L"For a test at every clock turn on iGPU clock control (GPU page)");
    }
    if (why == END_FOUND) {
        uv_offer(u, u_found, u_good, u_bad, u_mhz);
        uv_text(u, u_found, a, PH_ARRAY(a));
        say(L"With room to spare: %s. Use it?", a);
    }
    if (why == END_UNSOUND) say(L"The PC does not compute correctly at its normal voltage. Do not undervolt it");
    if (why == END_HELD) for (int i = 0; i < u_n; i++) { uv_text(u_list[i], u_list[i]->now, a, PH_ARRAY(a)); say(L"%s: %s %s", u_list[i]->label, a, uv_passed(u_list[i])); }
    if (why == END_FAILED) {
        if (u_core) say(L"%s: %s gave wrong results at %d MHz on core %d", u->label, b, u_mhz, u_core);
        else if (u_mhz) say(L"%s: %s gave wrong results at %d MHz", u->label, b, u_mhz);
        else say(L"%s: %s gave wrong results", u->label, b);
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
    if (mode == M_UVTEST && why == END_FAILED && u_now) uv_fail(u_now, UB_TEST);
    if (mode == M_UVFIND && u_now) u_own = uv_proved(u_now, u_good, u_bad);
    if (mode != M_CLOCKS) uv_hold(0);
    own_back();
    if (tdp_set) {
        ph_ctl *t = ph_tdp_ctl();
        tdp_set = 0;
        if (t && tdp_active) ph_ctl_apply(t, tdp_val);
        else if (t) ph_ctl_reset(t);
    }
}

static void ended(void)
{
    if (state != TC_RUN) return;
    if (worker_h) { WaitForSingleObject(worker_h, INFINITE); CloseHandle(worker_h); worker_h = NULL; }
    put_back();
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

static void text_in(HDC m, RECT *r, int size, int h, int bold, COLORREF col, const wchar_t *s)
{
    HFONT f = CreateFontW(-px(size, h), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          L"Segoe UI");
    HGDIOBJ o = SelectObject(m, f);
    SetTextColor(m, col);
    DrawTextW(m, s, -1, r, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    DeleteObject(SelectObject(m, o));
}

static void text(HDC m, int y, int h, int size, int bold, COLORREF col, const wchar_t *s, int w)
{
    RECT r = { w / 12, px(y, h), w - w / 12, px(y + 120, h) };
    text_in(m, &r, size, h, bold, col, s);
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
        int a = step_i, b = step_n > 0 ? step_n : 1;
        RECT br = { w / 4, px(400, hh), w - w / 4, px(412, hh) }, fr = br;
        fr.right = fr.left + (int)((int64_t)(br.right - br.left) * PH_CLAMP(a, 0, b) / b);
        HBRUSH b1 = CreateSolidBrush(C_BTN), b2 = CreateSolidBrush(C_ACC);
        FillRect(m, &br, b1);
        FillRect(m, &fr, b2);
        DeleteObject(b1);
        DeleteObject(b2);
        const wchar_t *wh = what;
        int mhz = now_mhz, mw = now_mw;
        if (mhz && mw > 0) ph_swprintf(t, PH_ARRAY(t), L"%s: %d MHz, %d.%d W", wh, mhz, mw / 1000, mw / 100 % 10);
        else if (mhz) ph_swprintf(t, PH_ARRAY(t), L"%s: %d MHz", wh, mhz);
        else lstrcpynW(t, wh ? wh : L"", PH_ARRAY(t));
        text(m, 430, hh, 22, 0, C_DIM, t, w);
    } else {
        static const wchar_t *const head[] = {
            [END_OK] = L"AutoTDP now stays between these clocks", [END_USER] = L"Stopped", [END_POWER] = L"Stopped: the charger came or went",
            [END_SLEEP] = L"Stopped: the PC went to sleep", [END_NOTHING] = L"Nothing to use was found",
            [END_FOUND] = L"An undervolt was found", [END_NOROOM] = L"No undervolt holds with room to spare",
            [END_UNSOUND] = L"Wrong results without an undervolt", [END_HELD] = L"The undervolts passed", [END_FAILED] = L"An undervolt failed"
        };
        text(m, 180, hh, 40, 1, C_TEXT, head[PH_CLAMP(why, 0, PH_ARRAY(head) - 1)], w);
        for (int i = 0; i < nlines; i++) text(m, 260 + 40 * i, hh, 24, 0, C_DIM, lines[i], w);
    }
    int two = done && why == END_FOUND, dx = two ? px(130, hh) : 0;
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
        text_in(m, &q, 22, hh, 1, C_TEXT, i ? L"Use it" : done ? L"Close" : stop_tc ? L"Stopping" : L"Stop");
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
        if (use && why == END_FOUND) uv_take();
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
        else if (state == TC_DONE && why == END_FOUND && PtInRect(&btn2, p)) answer(1);
        return 0;
    }
    case WM_CLOSE: answer(0); return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        win = NULL;
        input_menu_open(0);
        if (state == TC_DONE) InterlockedExchange(&state, TC_IDLE);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int testclk_running(void) { return state == TC_RUN; }
int testclk_open(void) { return win != NULL; }

/* the gamepad, while the window is there */
void testclk_nav(int action)
{
    if (action == IN_BACK) answer(0);
    else if (action == IN_OK && state == TC_DONE) answer(btn_sel);
    else if ((action == IN_LEFT || action == IN_RIGHT) && state == TC_DONE && why == END_FOUND) {
        btn_sel = !btn_sel;
        if (win) InvalidateRect(win, NULL, FALSE);
    }
}

static int low_battery(void)
{
    SYSTEM_POWER_STATUS s;
    return GetSystemPowerStatus(&s) && s.ACLineStatus == 0 && s.BatteryLifePercent <= 30;
}

/* a TDP the user has set low would make every part look slow. The highest one that the
   TDP row takes without a question; only on the charger. */
static void open_tdp(void)
{
    ph_ctl *t = ph_tdp_ctl();
    int32_t v = 0;
    tdp_set = tdp_low = tdp_at = 0;
    if (!t || (t->flags & CF_HIDDEN)) return;
    if (t->active) v = t->val;
    else if (!t->get || t->get(t, &v)) return;
    tdp_at = v;
    int32_t want = tdp_ask < t->max ? tdp_ask : t->max;
    if (tdp_ask <= 0 || v >= want) return;
    tdp_low = 1;
    if (!g_plat.on_ac) return;
    tdp_active = t->active;
    tdp_val = t->val;
    tdp_set = 1;
    if (ph_ctl_apply(t, want)) ph_log("test clocks: the TDP could not be raised");
    else { tdp_low = 0; tdp_at = want; }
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
    if (low_battery()) { ui_toast(L"Plug in the charger first"); return -1; }
    was_auto = autotdp_running();
    if (was_auto) autotdp_stop();
    mode = m;
    c_cpu = ph_cpu_clk();
    c_gpu = m == M_CLOCKS ? ph_gpu_clk() : NULL;
    if (!c_gpu && m == M_CLOCKS) { c_gpu = ph_gpu_clk_at(0); if (c_gpu && !c_gpu->off) c_gpu = NULL; }
    c_unc = ph_unc_clk();
    c_mem = m == M_CLOCKS ? ph_mem_clk() : NULL;
    if (!usable(c_cpu)) c_cpu = NULL;
    if (!usable(c_gpu)) c_gpu = NULL;
    if (!usable(c_unc)) c_unc = NULL;
    r_cpu = r_gpu = r_unc = (rail){ 0 };
    fixed_ok = fixed_used = ram_gbs = ram_mts = vram_mhz = nlines = btn_sel = 0;
    u_now = NULL;
    u_good = u_bad = u_mhz = u_core = u_found = u_own = 0;
    stop_tc = why = step_i = now_mhz = now_mw = 0;
    step_n = 1 + (c_cpu ? 4 * N_CPU : 0) + (c_gpu ? 2 * N_GPU : 0) + (c_unc ? 4 * N_UNC : 0) + (c_mem ? c_mem->nlist : 0);
    if (m != M_CLOCKS) {
        step_n = 0;
        for (int i = 0; i < u_n; i++) step_n += uv_steps(u_list[i]) * (m == M_UVFIND ? abs((u_list[i]->deepest - u_list[i]->orig) / find_step(u_list[i])) : 1);
    }
    what = L"";

    static ATOM cls;
    if (!cls) {
        WNDCLASSW wc = { .lpfnWndProc = proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"PhawxON.test",
                         .hCursor = LoadCursorW(NULL, IDC_ARROW) };
        cls = RegisterClassW(&wc);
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
    open_tdp();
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

enum { R_HDR, R_TEST, R_HINT, R_CPU, R_GPU, R_UNC, R_WHEN, R_FORGET, R_UHDR, R_PART, R_FIND, R_UTEST, R_N };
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

static void vis(int i, int on) { if (on) rows[i].flags &= (uint16_t)~CF_HIDDEN; else rows[i].flags |= CF_HIDDEN; }

static void rows_show(void)
{
    vis(R_HINT, !rec.ver);
    vis(R_CPU, rec.ver && rec.f[0] + rec.c[0]);
    vis(R_GPU, rec.ver && rec.f[1] + rec.c[1]);
    vis(R_UNC, rec.ver && rec.f[2] + rec.c[2]);
    vis(R_WHEN, rec.ver);
    vis(R_FORGET, rec.ver);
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

static ph_ctl rows[R_N] = {
#define INFO(l, f, a) { .label = l, .type = CT_INFO, .page = PG_CPU, .order = 397, .fmt = f, .arg = a, .flags = CF_HIDDEN }
    [R_HDR] = { .label = L"Clocks for AutoTDP", .type = CT_HEADER, .page = PG_CPU, .order = 395 },
    [R_TEST] = { .key = "auto.testclk", .label = L"Test clocks", .type = CT_ACTION, .page = PG_CPU, .order = 396, .set = act_test,
      .flags = CF_NOSAVE | CF_CONFIRM },
    [R_HINT] = { .label = L"Test clocks result", .type = CT_STATUS, .page = PG_CPU, .order = 397, .flags = CF_NOSAVE, .get = get_hint, .fmt = fmt_hint },
    [R_CPU] = INFO(L"CPU", fmt_rail, 0), [R_GPU] = INFO(L"GPU", fmt_rail, 1), [R_UNC] = INFO(L"Uncore", fmt_rail, 2),
    [R_WHEN] = INFO(L"Tested", fmt_when, 0),
    [R_FORGET] = { .key = "auto.testforget", .label = L"Forget the results", .type = CT_ACTION, .page = PG_CPU, .order = 398, .set = act_forget,
      .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN | CF_CONFIRM,
      .desc = L"The clocks that the test found go. AutoTDP then no longer knows which clocks save nothing, until you test again: "
              L"two to four minutes on the charger." },
    [R_UHDR] = { .label = L"Undervolt test", .type = CT_HEADER, .page = PG_CPU, .order = 126 },
    [R_PART] = { .key = "uv.part", .label = L"Look for", .type = CT_CHOICE, .page = PG_CPU, .order = 127, .choices = part_ch, .set = set_part,
      .flags = CF_NOSAVE },
    [R_FIND] = { .key = "uv.find", .label = L"Find an undervolt", .type = CT_ACTION, .page = PG_CPU, .order = 128, .set = act_find,
      .flags = CF_NOSAVE | CF_CONFIRM,
      .desc = L"This lowers the voltage step by step until something fails, with every clock under full load. The PC may well freeze or "
              L"restart, and work that is not saved is lost. Save and close everything, plug in the charger, and do not use the PC until "
              L"it is done. It takes up to ten minutes. After a freeze, start Phawx ON again: it knows what failed." },
    [R_UTEST] = { .key = "uv.test", .label = L"Test my undervolts", .type = CT_ACTION, .page = PG_CPU, .order = 129, .set = act_uvtest,
      .flags = CF_NOSAVE | CF_CONFIRM,
      .desc = L"This checks the undervolts in use at every clock under full load. If one is too deep, the PC may freeze or restart, and work "
              L"that is not saved is lost. Save and close everything, plug in the charger, and do not use the PC until it is done. A pass is "
              L"a good sign and no proof: a game can ask for more." },
};

void testclk_register_ctls(void)
{
#define DESC L"Phawx ON takes direct control of the CPU, GPU and memory clocks and runs them at full load for two to four minutes. Save your " \
             L"work, close all other programs, plug in the charger, and do not use the PC until it is done."
    static const wchar_t plain[] = DESC, fixed[] = DESC L" This iGPU then keeps a fixed clock until the PC sleeps or restarts.";
#undef DESC
    ph_clk *g = ph_gpu_clk_at(0);
    ph_ctl *t = ph_tdp_ctl();
    int n = 0;
    tdp_ask = t ? t->ask : 0;
    rec_read();
    rows_show();
    for (int i = 0; i < uv_count() && n < PH_ARRAY(part_ch) - 1; i++) if (!(uv_at(i)->row.flags & CF_HIDDEN)) part_ch[n++] = uv_at(i)->label;
    if (ph_cpu_clk() || g || ph_unc_clk()) {
        rows[R_TEST].desc = g && g->fixed ? fixed : plain;
        ph_register_ctls(rows, R_UHDR);
    }
    if (n) {
        rows[R_PART].max = n - 1;
        vis(R_PART, n > 1);
        ph_register_ctls(rows + R_UHDR, R_N - R_UHDR);
    }
}
