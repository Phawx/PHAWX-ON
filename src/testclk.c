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
   - memory: its speed and bandwidth, to show. No driver lets go of a limit for it.

   Nothing is overclocked: no value is ever above what the backend offers as its highest.
   Each part goes through its range down and up again, so that a machine that gets warm
   does not make the later points look worse than they are.

   The worker only moves the clock domains. Everything else (settings, AutoTDP, the window)
   is the main thread's. */

#define SETTLE_MS 350
#define MAX_PTS   12
#define HOT_C     93

typedef struct { int mhz; double work, work2, mw; int n; } pt;

typedef struct {
    int tested, reacts;
    int floor, ceil;            /* 0 = none needed; ceil -1 = not known this time */
} rail;

enum { TC_IDLE, TC_RUN, TC_DONE };
enum { END_OK, END_USER, END_POWER, END_SLEEP, END_NOTHING };

static volatile LONG state, stop_tc, why;
static HANDLE worker_h;
static HWND win;
static rail r_cpu, r_gpu, r_unc;
static ph_clk *c_cpu, *c_gpu, *c_unc;
static int fixed_ok;                    /* the fixed iGPU clock: 1 it follows, -1 it does not */
static int ram_mts, ram_gbs;
static volatile LONG step_i, step_n;    /* progress */
static const wchar_t *volatile what;
static volatile LONG now_mhz, now_mw;
static int was_auto, tdp_set, tdp_active, tdp_low;
static int32_t tdp_ask;                 /* the TDP row's first question, which an answer takes away */
static int32_t tdp_val;
static wchar_t lines[8][96];
static int nlines, held;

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
   idle: what the package draws anyway. 0 = the readings do not say. */
static int cheapest(const pt *p, int n, double idle)
{
    double best = 0;
    for (int i = 0; i < n; i++) {
        if (p[i].mw <= idle + 200 || p[i].work <= 0) return 0;
        double e = (p[i].mw - idle) / p[i].work;
        if (!i || e < best) best = e;
    }
    for (int i = 0; i < n; i++) if ((p[i].mw - idle) / p[i].work <= best * 1.03) return p[i].mhz;
    return 0;
}

/* a clock that changes nothing is no limit: the driver or the firmware ignores it */
static int follows(const pt *p, int n)
{
    return n >= 2 && p[0].mhz * 10 <= p[n - 1].mhz * 8 && p[0].work < top_work(p, n, 0) * 0.9;
}

static void judge(rail *r, const pt *p, int n, double idle, int step, int top)
{
    r->tested = n > 0;
    r->reacts = follows(p, n);
    r->floor = r->ceil = 0;
    if (!r->reacts) return;
    int c = edge(p, n, 0, step);
    r->ceil = c < top ? c : 0;
    int f = cheapest(p, n, idle);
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

static void rest(int ms) { for (int t = 0; t < ms && !over(); t += 50) Sleep(50); }

static void finish(int w) { if (!InterlockedExchange(&stop_tc, 1)) InterlockedExchange(&why, w); }

static double power_now(void)
{
    ph_power p;
    if (ph_power_read(&p)) return -1;
    return p.parts_mw > 0 ? p.parts_mw : p.sys_mw;
}

/* Work per second and the draw over ms, with the clock at mhz. Too hot: the chip slows
   itself, so the reading would be about the cooler. Then it waits and tries once more. */
static int sample(ph_clk *d, int mhz, int ms, double *work, double *mw)
{
    for (int go = 0;; go++) {
        if (over() || (d && d->set_max(d, mhz))) return -1;
        InterlockedExchange(&now_mhz, mhz);
        rest(SETTLE_MS);
        power_now();                                /* the counters start here */
        double t0 = ph_qpc_ms(), w0 = ld_done(), sum = 0;
        int n = 0, hot = 0, c;
        while (ph_qpc_ms() - t0 < ms && !over()) {
            Sleep(125);
            double p = power_now();
            if (p > 0) { sum += p; n++; InterlockedExchange(&now_mw, (LONG)p); }
            if (!ph_cpu_temp(&c) && c >= HOT_C) hot++;
        }
        if (over()) return -1;
        double dt = ph_qpc_ms() - t0;
        *work = (ld_done() - w0) / dt * 1000.0;
        if (*work <= 0) return -1;                  /* the load has ended, with the graphics driver for example */
        if (mw) *mw = n ? sum / n : 0;
        if (hot * 125 < ms / 2) return 0;
        if (go || cool_ms <= 0) { hots++; return 0; }
        if (d) d->set_max(d, d->min_mhz);
        for (int i = 0; i < 40 && !over() && cool_ms > 0 && !ph_cpu_temp(&c) && c > 80; i++, cool_ms -= 500) rest(500);
    }
}

static int begin(int kind)
{
    if (ld_begin(kind, c_gpu ? c_gpu->vendor : 0, c_gpu ? c_gpu->igpu : 0)) return -1;
    for (int i = 0; i < 160 && ld_done() <= 0 && !over(); i++) Sleep(50);      /* it gets its memory ready first */
    return over() || ld_done() <= 0 ? -1 : 0;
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

static int sweep(ph_clk *d, pt *p, int n, int ms, int second)
{
    for (int k = 0; k < 2 * n; k++) {
        int i = k < n ? n - 1 - k : k - n;
        double w, mw;
        if (sample(d, p[i].mhz, ms, &w, &mw)) return -1;
        InterlockedIncrement(&step_i);
        if (second) p[i].work2 += w / 2;
        else { p[i].work += w / 2; p[i].mw += mw / 2; }
    }
    return 0;
}

static double idle_draw(void)
{
    double s = 0;
    int n = 0;
    InterlockedExchange(&now_mhz, 0);
    rest(1200);
    power_now();
    for (int i = 0; i < 8 && !over(); i++) {
        rest(250);
        double p = power_now();
        if (p > 0) { s += p; n++; }
    }
    return n ? s / n : 0;
}

enum { N_CPU = 10, N_GPU = 10, N_UNC = 8 };

/* One core for where the clock ends, since it goes the highest; all of them for the energy. */
static void test_cpu(double idle)
{
    pt one[MAX_PTS], all[MAX_PTS];
    int n = points(c_cpu, one, N_CPU, 20), step = c_cpu->step_mhz > 0 ? c_cpu->step_mhz : 100;
    memcpy(all, one, sizeof all);
    what = L"CPU, one core";
    hots = 0;
    int bad = begin(LD_CORE) || sweep(c_cpu, one, n, 500, 0), hot_one = hots;
    ld_end();
    if (bad || over()) return;
    what = L"CPU, all cores";
    bad = begin(LD_CORES) || sweep(c_cpu, all, n, 800, 0);
    ld_end();
    c_cpu->reset(c_cpu);
    if (bad || over()) return;
    judge(&r_cpu, one, n, 0, step, c_cpu->max_mhz);
    if (hot_one) r_cpu.ceil = -1;                   /* where the cooler ends, not the chip */
    r_cpu.floor = 0;
    if (r_cpu.reacts) {
        rail a;
        judge(&a, all, n, idle, step, c_cpu->max_mhz);
        r_cpu.floor = a.floor;
    }
    for (int i = 0; i < n; i++)
        ph_log("test clocks: CPU %d MHz: one core %.0f, all %.0f at %.1f W", one[i].mhz, one[i].work, all[i].work, all[i].mw / 1000);
}

static void test_gpu(double idle)
{
    pt p[MAX_PTS];
    int n = points(c_gpu, p, N_GPU, 20), step = c_gpu->step_mhz > 0 ? c_gpu->step_mhz : 50, bad;
    what = L"GPU";
    if (begin(LD_GPU)) { ld_end(); return; }
    if (c_gpu->fixed && c_gpu->off) {
        /* does the chip take it at all: half the clock, about half the work */
        double hi, half;
        bad = sample(c_gpu, c_gpu->max_mhz, 800, &hi, NULL) || sample(c_gpu, c_gpu->max_mhz / 2, 800, &half, NULL);
        if (!bad) fixed_ok = half < hi * 0.85 && half > hi * 0.25 ? 1 : -1;
        if (bad || fixed_ok < 0) { c_gpu->reset(c_gpu); ld_end(); r_gpu.tested = !bad; return; }
    }
    hots = 0;
    bad = sweep(c_gpu, p, n, 900, 0);
    c_gpu->reset(c_gpu);
    ld_end();
    if (bad || over()) return;
    judge(&r_gpu, p, n, idle, step, c_gpu->max_mhz);
    /* the GPU's end under a low TDP or a hot cooler is not the GPU's own */
    if (tdp_low || hots) r_gpu.ceil = -1;
    for (int i = 0; i < n; i++) ph_log("test clocks: GPU %d MHz: %.0f at %.1f W", p[i].mhz, p[i].work, p[i].mw / 1000);
}

static void test_mem(void)
{
    double w;
    what = L"Memory";
    ram_mts = ld_ram_speed();
    if (!begin(LD_COPY) && !sample(NULL, 0, 1000, &w, NULL)) ram_gbs = (int)(w / 1e9 + 0.5);
    ld_end();
    InterlockedIncrement(&step_i);
    if (!c_unc || over()) return;
    pt p[MAX_PTS];
    int n = points(c_unc, p, N_UNC, 25);
    what = L"Uncore, bandwidth";
    int bad = begin(LD_COPY) || sweep(c_unc, p, n, 500, 0);
    ld_end();
    if (!bad && !over()) {
        what = L"Uncore, delay";
        bad = begin(LD_WALK) || sweep(c_unc, p, n, 400, 1);
        ld_end();
    }
    c_unc->reset(c_unc);
    if (bad || over()) return;
    judge_unc(&r_unc, p, n, c_unc->step_mhz > 0 ? c_unc->step_mhz : 100, c_unc->max_mhz);
    for (int i = 0; i < n; i++)
        ph_log("test clocks: uncore %d MHz: %.1f GB/s, %.0f ns", p[i].mhz, p[i].work / 1e9, p[i].work2 > 0 ? 1e9 / p[i].work2 : 0);
}

static DWORD WINAPI tc_worker(LPVOID p)
{
    (void)p;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    what = L"Idle";
    cool_ms = 90000;
    double idle = idle_draw();
    if (c_cpu && !over()) test_cpu(idle);
    if (c_gpu && !over()) test_gpu(idle);
    if (!over()) test_mem();
    ld_end();
    SetThreadExecutionState(ES_CONTINUOUS);
    HWND w = win;
    if (w) PostMessageW(w, WM_APP, 0, 0);
    return 0;
}

/* ---------- the results ---------- */

static void put(const char *key, int v)
{
    ph_ctl *c = ph_ctl_find(key);
    if (v < 0 || !c || (c->flags & CF_HIDDEN)) return;
    if (v > 0) ph_ctl_apply(c, PH_CLAMP(v, c->min, c->max));
    else ph_ctl_reset(c);
}

static void line(const wchar_t *name, const rail *r, const ph_clk *d)
{
    if (!d || nlines >= PH_ARRAY(lines)) return;
    wchar_t *b = lines[nlines++];
    const int n = PH_ARRAY(lines[0]);
    int hi = r->ceil > 0 ? r->ceil : d->max_mhz;
    if (!r->tested) ph_swprintf(b, n, L"%s: could not be tested", name);
    else if (!r->reacts) ph_swprintf(b, n, L"%s: does not follow the clock limit", name);
    else if (r->ceil < 0) ph_swprintf(b, n, L"%s: top clock not found, %s", name, d == c_gpu && tdp_low ? L"the TDP is too low" : L"too hot");
    else if (r->floor) ph_swprintf(b, n, L"%s: %d to %d MHz", name, r->floor, hi);
    else ph_swprintf(b, n, L"%s: up to %d MHz", name, hi);
}

static void results(void)
{
    nlines = 0;
    if (r_cpu.reacts) { put("auto.cpuceil", r_cpu.ceil); put("auto.cpufloor", r_cpu.floor); }
    if (fixed_ok) {
        ph_ctl *f = ph_ctl_find("gpu.igpufix");
        if (f && !(f->flags & CF_HIDDEN)) ph_ctl_apply(f, fixed_ok > 0);
    }
    if (r_gpu.reacts) { put("auto.gpuceil", r_gpu.ceil); put("auto.gpufloor", r_gpu.floor); }
    if (r_unc.reacts) { put("auto.uncceil", r_unc.ceil); put("auto.uncfloor", r_unc.floor); }
    line(L"CPU", &r_cpu, c_cpu);
    line(L"GPU", &r_gpu, c_gpu);
    line(L"Uncore", &r_unc, c_unc);
    if (ram_gbs > 0 && nlines < PH_ARRAY(lines)) {
        if (ram_mts) ph_swprintf(lines[nlines++], PH_ARRAY(lines[0]), L"Memory: %d MT/s, %d GB/s. It has no limit to set", ram_mts, ram_gbs);
        else ph_swprintf(lines[nlines++], PH_ARRAY(lines[0]), L"Memory: %d GB/s. It has no limit to set", ram_gbs);
    }
    held = r_cpu.reacts || r_gpu.reacts || r_unc.reacts;
    if (!held) { InterlockedCompareExchange(&why, END_NOTHING, END_OK); return; }
    char t[160];
    int hc = c_cpu && r_cpu.reacts ? r_cpu.ceil > 0 ? r_cpu.ceil : c_cpu->max_mhz : 0;
    int hg = c_gpu && r_gpu.reacts ? r_gpu.ceil > 0 ? r_gpu.ceil : c_gpu->max_mhz : 0;
    int hu = c_unc && r_unc.reacts ? r_unc.ceil > 0 ? r_unc.ceil : c_unc->max_mhz : 0;
    ph_snprintf(t, sizeof t, "%d %d %d %d", hc, hg, hu, ram_mts);
    cfg_set_str("global", "tc.result", t);
    cfg_mark_dirty();
}

/* main thread, once the worker has ended: everything as it was, plus what was found */
static void put_back(void)
{
    if (c_cpu) c_cpu->reset(c_cpu);
    if (c_gpu) c_gpu->reset(c_gpu);
    if (c_unc) c_unc->reset(c_unc);
    static const char *const own[] = { "auto.cpumax", "auto.gpumax" };      /* the user's limits went with it */
    for (int i = 0; i < 2 && !was_auto; i++) {
        ph_ctl *c = ph_ctl_find(own[i]);
        if (c && c->active && c->val > 0 && !(c->flags & CF_HIDDEN)) ph_ctl_apply(c, c->val);
    }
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
    if (!stop_tc) results();
    ph_log("test clocks: ended (%ld): CPU %d-%d, GPU %d-%d, uncore %d-%d", (long)why, r_cpu.floor, r_cpu.ceil, r_gpu.floor, r_gpu.ceil,
           r_unc.floor, r_unc.ceil);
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

static RECT btn;
static int px(int v, int h) { return MulDiv(v, h, 800); }      /* sizes for a screen 800 lines high */

static void text(HDC m, int y, int h, int size, int bold, COLORREF col, const wchar_t *s, int w)
{
    HFONT f = CreateFontW(-px(size, h), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          L"Segoe UI");
    HGDIOBJ o = SelectObject(m, f);
    RECT r = { w / 12, px(y, h), w - w / 12, px(y + 120, h) };
    SetTextColor(m, col);
    DrawTextW(m, s, -1, &r, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    DeleteObject(SelectObject(m, o));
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
        text(m, 180, hh, 40, 1, C_TEXT, L"Testing the clocks", w);
        text(m, 250, hh, 24, 0, C_WARN, L"Do not use this PC until it is done. Phawx ON controls the hardware directly.", w);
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
            [END_SLEEP] = L"Stopped: the PC went to sleep", [END_NOTHING] = L"No clock limit has an effect here"
        };
        text(m, 180, hh, 40, 1, C_TEXT, head[PH_CLAMP(why, 0, PH_ARRAY(head) - 1)], w);
        if (stop_tc) text(m, 250, hh, 24, 0, C_DIM, L"Nothing was changed.", w);
        else for (int i = 0; i < nlines; i++) text(m, 260 + 40 * i, hh, 24, 0, C_DIM, lines[i], w);
    }
    btn = (RECT){ w / 2 - px(110, hh), px(540, hh), w / 2 + px(110, hh), px(596, hh) };
    HBRUSH bb = CreateSolidBrush(C_BTN);
    FillRect(m, &btn, bb);
    DeleteObject(bb);
    text(m, 552, hh, 22, 1, C_TEXT, done ? L"Close" : stop_tc ? L"Stopping" : L"Stop", w);
    BitBlt(d, 0, 0, w, hh, m, 0, 0, SRCCOPY);
    DeleteObject(SelectObject(m, ob));
    DeleteDC(m);
    EndPaint(h, &ps);
}

/* Stop, or Close once it is done */
static void answer(void)
{
    if (state == TC_RUN) finish(END_USER);
    else if (win) DestroyWindow(win);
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
        if (w == VK_ESCAPE || (w == VK_RETURN && state == TC_DONE)) answer();
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
        if (PtInRect(&btn, p)) answer();
        return 0;
    }
    case WM_CLOSE: answer(); return 0;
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
    if (action == IN_BACK || (action == IN_OK && state == TC_DONE)) answer();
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
    tdp_set = tdp_low = 0;
    if (!t || (t->flags & CF_HIDDEN) || tdp_ask <= 0) return;
    int32_t want = tdp_ask < t->max ? tdp_ask : t->max;
    if (t->active) v = t->val;
    else if (!t->get || t->get(t, &v)) return;
    if (v >= want) return;
    tdp_low = 1;
    if (!g_plat.on_ac) return;
    tdp_active = t->active;
    tdp_val = t->val;
    tdp_set = 1;
    if (ph_ctl_apply(t, want)) ph_log("test clocks: the TDP could not be raised");
    else tdp_low = 0;
}

static int act_test(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (win || state != TC_IDLE) return 0;
    if (low_battery()) { ui_toast(L"Plug in the charger first"); return -1; }
    was_auto = autotdp_running();
    if (was_auto) autotdp_stop();
    c_cpu = ph_cpu_clk();
    c_gpu = ph_gpu_clk();
    if (!c_gpu) { c_gpu = ph_gpu_clk_at(0); if (c_gpu && !c_gpu->off) c_gpu = NULL; }
    c_unc = ph_unc_clk();
    if (c_cpu && (!c_cpu->set_max || !c_cpu->reset || c_cpu->max_mhz <= c_cpu->min_mhz)) c_cpu = NULL;
    if (c_gpu && (!c_gpu->set_max || !c_gpu->reset || c_gpu->max_mhz <= c_gpu->min_mhz)) c_gpu = NULL;
    r_cpu = r_gpu = r_unc = (rail){ 0 };
    fixed_ok = ram_gbs = ram_mts = nlines = 0;
    stop_tc = why = step_i = now_mhz = now_mw = 0;
    step_n = 1 + (c_cpu ? 4 * N_CPU : 0) + (c_gpu ? 2 * N_GPU : 0) + (c_unc ? 4 * N_UNC : 0);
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
    win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"PhawxON.test", L"Phawx ON - Test clocks", WS_POPUP, mi.rcMonitor.left,
                          mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, NULL, NULL,
                          GetModuleHandleW(NULL), NULL);
    if (!win) return -1;
    InterlockedExchange(&state, TC_RUN);
    open_tdp();
    ShowWindow(win, SW_SHOW);
    SetForegroundWindow(win);
    SetFocus(win);
    SetTimer(win, 1, 500, NULL);
    input_menu_open(1);
    ph_log("test clocks: CPU %ls, GPU %ls%s, uncore %s", c_cpu ? c_cpu->name : L"-", c_gpu ? c_gpu->name : L"-",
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

/* the crash path: no joining, the backends put the clocks back */
void testclk_crash(void)
{
    InterlockedExchange(&stop_tc, 1);
    ld_abandon();
    HANDLE h = worker_h;
    if (h && GetThreadId(h) != GetCurrentThreadId()) WaitForSingleObject(h, 300);     /* or it sets one more clock after them */
}

/* ---------- rows ---------- */

static int get_result(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_DIM; return 0; }

static void fmt_result(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    char t[160];
    int r[4] = { 0 };
    static const char *const rows[] = { "auto.cpuceil", "auto.cpufloor", "auto.gpuceil", "auto.gpufloor", "auto.uncceil", "auto.uncfloor" };
    int any = 0;
    for (int i = 0; i < PH_ARRAY(rows); i++) { ph_ctl *k = ph_ctl_find(rows[i]); any |= k && k->active; }
    if (!any || !cfg_get_str("global", "tc.result", t, sizeof t)) {
        lstrcpynW(b, L"Finds the clocks that AutoTDP should stay between.", n);
        return;
    }
    char *p = t;
    for (int i = 0; i < 4; i++) { while (*p == ' ') p++; while (*p >= '0' && *p <= '9') r[i] = r[i] * 10 + *p++ - '0'; }
    static const wchar_t *const nm[] = { L"CPU", L"GPU", L"uncore" };
    int k = 0;
    lstrcpynW(b, L"Tested: ", n);
    for (int i = 0; i < 3; i++) {
        if (!r[i]) continue;
        wchar_t s[40];
        ph_swprintf(s, PH_ARRAY(s), L"%s%s %d", k++ ? L", " : L"", nm[i], r[i]);
        if (lstrlenW(b) + lstrlenW(s) < n - 5) lstrcatW(b, s);
    }
    lstrcatW(b, L" MHz");
}

static ph_ctl rows[] = {
    { .label = L"Clocks for AutoTDP", .type = CT_HEADER, .page = PG_CPU, .order = 395 },
    { .key = "auto.testclk", .label = L"Test clocks", .type = CT_ACTION, .page = PG_CPU, .order = 396, .set = act_test,
      .flags = CF_NOSAVE | CF_CONFIRM },
    { .label = L"Test clocks result", .type = CT_STATUS, .page = PG_CPU, .order = 397, .flags = CF_NOSAVE, .get = get_result, .fmt = fmt_result },
};

void testclk_register_ctls(void)
{
    static const wchar_t plain[] =
        L"Phawx ON takes direct control of the CPU, GPU and memory clocks and runs them at full load for about two minutes. Save your "
        L"work, close games, plug in the charger, and do not use the PC until it is done.";
    static const wchar_t fixed[] =
        L"Phawx ON takes direct control of the CPU, GPU and memory clocks and runs them at full load for about two minutes. Save your "
        L"work, close games, plug in the charger, and do not use the PC until it is done. This iGPU then keeps a fixed clock until "
        L"the PC sleeps or restarts.";
    ph_clk *g = ph_gpu_clk_at(0);
    ph_ctl *t = ph_tdp_ctl();
    tdp_ask = t ? t->ask : 0;
    if (!ph_cpu_clk() && !g && !ph_unc_clk()) return;
    rows[1].desc = g && g->fixed ? fixed : plain;
    ph_register_ctls(rows, PH_ARRAY(rows));
}
