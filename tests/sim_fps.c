/* The real src/fps.c for the AutoTDP simulation, on the simulation's clock.

   Its worker runs as a fiber: whenever it waits, control goes back to the simulation,
   which wakes it once its time has come. PresentMon, the window in front and the
   processes are made up by autotdp_sim.c (sim.h); everything from choosing the program
   to the frame rate windows is the shipped code. */

#include "phawx.h"
#include "sim.h"

static HANDLE f_event(void *sa, BOOL manual, BOOL on, const wchar_t *name);
static BOOL f_set(HANDLE h), f_reset(HANDLE h), f_close(HANDLE h);
static DWORD f_wait(HANDLE h, DWORD ms), f_waits(DWORD n, const HANDLE *h, BOOL all, DWORD ms);
static HANDLE f_thread(void *sa, SIZE_T st, LPTHREAD_START_ROUTINE fn, void *p, DWORD fl, DWORD *id);
static BOOL f_qpc(LARGE_INTEGER *v), f_qpf(LARGE_INTEGER *v);
static HWND f_front(void);
static DWORD f_wpid(HWND w, DWORD *pid);
static HANDLE f_open(DWORD acc, BOOL inh, DWORD pid);
static BOOL f_image(HANDLE h, DWORD fl, wchar_t *b, DWORD *n);
static BOOL f_rect(HWND w, RECT *r), f_moninfo(HMONITOR m, MONITORINFO *i), f_zoomed(HWND w);
static HMONITOR f_mon(HWND w, DWORD fl);
static LONG_PTR f_style(HWND w, int i);

#define CreateEventW f_event
#define SetEvent f_set
#define ResetEvent f_reset
#define CloseHandle f_close
#define WaitForSingleObject f_wait
#define WaitForMultipleObjects f_waits
#define CreateThread f_thread
#define QueryPerformanceCounter f_qpc
#define QueryPerformanceFrequency f_qpf
#define GetForegroundWindow f_front
#define GetWindowThreadProcessId f_wpid
#define OpenProcess f_open
#define QueryFullProcessImageNameW f_image
#define GetWindowRect f_rect
#define MonitorFromWindow f_mon
#undef GetMonitorInfoW
#define GetMonitorInfoW f_moninfo
#undef GetMonitorInfo
#define GetMonitorInfo f_moninfo
#define IsZoomed f_zoomed
#undef GetWindowLongPtrW
#define GetWindowLongPtrW f_style
#undef GetWindowLongW
#define GetWindowLongW f_style
#if __has_include("foreground.c")
#include "foreground.c"
#endif
#include "fps.c"
#undef CreateEventW
#undef SetEvent
#undef ResetEvent
#undef CloseHandle
#undef WaitForSingleObject
#undef WaitForMultipleObjects
#undef CreateThread
#undef GetWindowRect
#undef IsZoomed

/* ---------- events, waits and the worker's fiber ---------- */

static struct { int used, manual, on; } ev[8];
static void *main_fiber, *fps_fiber;
static int fiber_done, in_fiber;
static uint64_t due;
static const HANDLE *wait_h;
static DWORD wait_n;
#define FPS_THREAD ((HANDLE)(intptr_t)0x7001)
#define EV(h) ((int)(intptr_t)(h) - 0x100)

int simfps_wakes;

static HANDLE f_event(void *sa, BOOL manual, BOOL on, const wchar_t *name)
{
    (void)sa; (void)name;
    for (int i = 0; i < 8; i++)
        if (!ev[i].used) {
            ev[i].used = 1;
            ev[i].manual = manual;
            ev[i].on = on;
            return (HANDLE)(intptr_t)(0x100 + i);
        }
    return NULL;
}
static BOOL f_set(HANDLE h) { ev[EV(h)].on = 1; return TRUE; }
static BOOL f_reset(HANDLE h) { ev[EV(h)].on = 0; return TRUE; }
static BOOL f_close(HANDLE h) { (void)h; return TRUE; }

static int take(HANDLE h)
{
    int i = EV(h), on = ev[i].on;
    if (on && !ev[i].manual) ev[i].on = 0;
    return on;
}
int simfps_take(HANDLE h) { return take(h); }

static DWORD f_waits(DWORD n, const HANDLE *h, BOOL all, DWORD ms)
{
    (void)all;
    for (DWORD i = 0; i < n; i++) if (take(h[i])) return WAIT_OBJECT_0 + i;
    if (!ms || !in_fiber) return WAIT_TIMEOUT;
    due = ms == INFINITE ? UINT64_MAX : ph_ms() + ms;
    wait_h = h;
    wait_n = n;
    SwitchToFiber(main_fiber);
    for (DWORD i = 0; i < n; i++) if (take(h[i])) return WAIT_OBJECT_0 + i;
    return WAIT_TIMEOUT;
}

static void enter(void)
{
    simfps_wakes++;
    in_fiber = 1;
    SwitchToFiber(fps_fiber);
    in_fiber = 0;
}

static DWORD f_wait(HANDLE h, DWORD ms)
{
    if (h != FPS_THREAD) return f_waits(1, &h, FALSE, ms);
    if (ms && !fiber_done) enter();         /* fps_stop: it sees quit_ev and returns */
    return fiber_done ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

static VOID CALLBACK fiber_main(void *p)
{
    (void)p;
    worker(NULL);
    fiber_done = 1;
    for (;;) SwitchToFiber(main_fiber);
}

static HANDLE f_thread(void *sa, SIZE_T st, LPTHREAD_START_ROUTINE fn, void *p, DWORD fl, DWORD *id)
{
    (void)sa; (void)st; (void)fn; (void)p; (void)fl; (void)id;
    if (!main_fiber) main_fiber = ConvertThreadToFiber(NULL);
    if (fps_fiber) DeleteFiber(fps_fiber);
    fps_fiber = CreateFiber(256 * 1024, fiber_main, NULL);
    fiber_done = 0;
    due = ph_ms();
    wait_n = 0;
    return FPS_THREAD;
}

/* the simulated time has moved on: let the worker run if it would have woken by now */
void simfps_run(void)
{
    if (!thr || fiber_done || !fps_fiber) return;
    int go = ph_ms() >= due;
    for (DWORD i = 0; i < wait_n && !go; i++) go = ev[EV(wait_h[i])].on;
    if (go) enter();
}

/* ---------- the clock, windows and processes ---------- */

static BOOL f_qpc(LARGE_INTEGER *v) { v->QuadPart = (LONGLONG)(ph_ms() * 1000); return TRUE; }   /* 1 MHz */
static BOOL f_qpf(LARGE_INTEGER *v) { v->QuadPart = 1000000; return TRUE; }
static HWND f_front(void) { return (HWND)(intptr_t)(1 + sim_front); }
static DWORD f_wpid(HWND w, DWORD *pid) { *pid = sim_apps[(intptr_t)w - 1].pid; return 1; }
static HANDLE f_open(DWORD acc, BOOL inh, DWORD pid) { (void)acc; (void)inh; return (HANDLE)(intptr_t)pid; }
static BOOL f_image(HANDLE h, DWORD fl, wchar_t *b, DWORD *n)
{
    (void)fl;
    for (int i = 0; i < SIM_APPS; i++)
        if (sim_apps[i].pid == (DWORD)(intptr_t)h) { ph_swprintf(b, (int)*n, L"C:\\games\\%s", sim_apps[i].exe); return TRUE; }
    return FALSE;
}
static BOOL f_rect(HWND w, RECT *r)
{
    static const RECT at[] = {
        [SIM_FULL] = { 0, 0, 1920, 1200 }, [SIM_WINDOW] = { 200, 100, 1500, 900 }, [SIM_ZOOMED] = { -8, -8, 1928, 1208 },
        [SIM_BARS] = { 0, 60, 1920, 1140 }, [SIM_LINE] = { 0, 0, 1920, 1199 }, [SIM_WORK] = { 0, 0, 1920, 1152 },
        [SIM_WIDE] = { 0, 60, 1920, 1140 }
    };
    *r = at[sim_apps[(intptr_t)w - 1].kind];
    return TRUE;
}
static BOOL f_zoomed(HWND w) { return sim_apps[(intptr_t)w - 1].kind == SIM_ZOOMED; }
static HMONITOR f_mon(HWND w, DWORD fl) { (void)w; (void)fl; return (HMONITOR)1; }
static BOOL f_moninfo(HMONITOR m, MONITORINFO *i)
{
    (void)m;
    i->rcMonitor = (RECT){ 0, 0, 1920, 1200 };
    i->rcWork = (RECT){ 0, 0, 1920, 1152 };
    return TRUE;
}
static LONG_PTR f_style(HWND w, int i)
{
    (void)i;
    int k = sim_apps[(intptr_t)w - 1].kind;
    return k == SIM_WINDOW || k == SIM_ZOOMED || k == SIM_WIDE ? (LONG_PTR)WS_OVERLAPPEDWINDOW : (LONG_PTR)WS_POPUP;
}

/* ---------- PresentMon ---------- */

static pm_str s_qpc = { "PM_METRIC_CPU_START_QPC" }, s_cpu = { "PM_METRIC_CPU_BUSY" }, s_gpu = { "PM_METRIC_GPU_BUSY" },
              s_none = { "PM_STAT_NONE" };
static pm_key k_q = { 1, 1, &s_qpc }, k_c = { 1, 2, &s_cpu }, k_g = { 1, 3, &s_gpu }, k_n = { 2, 0, &s_none };
static const void *keys_m[] = { &k_q, &k_c, &k_g }, *keys_s[] = { &k_n };
static pm_arr a_m = { keys_m, 3 }, a_s = { keys_s, 1 };
static pm_enum e_m = { 1, &s_qpc, &s_qpc, &a_m }, e_s = { 2, &s_none, &s_none, &a_s };
static const void *enums[] = { &e_m, &e_s };
static pm_tinfo t_u64 = { 5, 5, 0 }, t_dbl = { 0, 0, 0 };
static pm_metric m_q = { 1, 2, 0, 0, &t_u64 }, m_c = { 2, 2, 0, 0, &t_dbl }, m_g = { 3, 2, 0, 0, &t_dbl };
static const void *mets[] = { &m_q, &m_c, &m_g };
static pm_arr a_met = { mets, 3 }, a_en = { enums, 2 };
static pm_root root = { &a_met, &a_en };

static uint32_t rd;                 /* next frame to hand out */

static pm_status p_open(pm_session *s) { *s = (void *)1; return 0; }
static pm_status p_close(pm_session s) { (void)s; return 0; }
static pm_status p_track(pm_session s, uint32_t pid) { (void)s; (void)pid; rd = sim_nframes; return 0; }
static pm_status p_untrack(pm_session s, uint32_t pid) { (void)s; (void)pid; return 0; }
static pm_status p_intro(pm_session s, const pm_root **r) { (void)s; *r = &root; return 0; }
static pm_status p_intro_free(const pm_root *r) { (void)r; return 0; }
static pm_status p_reg(pm_session s, pm_fquery *q, pm_elem *e, uint64_t n, uint32_t *sz)
{
    (void)s;
    for (uint64_t i = 0; i < n; i++) { e[i].offset = i * 8; e[i].size = 8; }
    *sz = (uint32_t)n * 8;
    *q = (void *)1;
    return 0;
}
static pm_status p_free(pm_fquery q) { (void)q; return 0; }
static pm_status p_flush(pm_session s, uint32_t ms) { (void)s; (void)ms; return 0; }
static pm_status p_consume(pm_fquery q, uint32_t pid, uint8_t *b, uint32_t *n)
{
    uint32_t k = 0;
    double now = (double)ph_ms();
    (void)q;
    if (sim_nframes - rd > SIM_FRAMES) rd = sim_nframes - SIM_FRAMES;
    for (; rd != sim_nframes && k < *n; rd++) {
        const sim_frame *f = &sim_frames[rd % SIM_FRAMES];
        if (f->start + f->ft > now) break;          /* not shown yet */
        if (f->pid != pid) continue;
        int64_t t = (int64_t)(f->start * 1000.0);
        memcpy(b + k * 24, &t, 8);
        memcpy(b + k * 24 + 8, &f->cpu, 8);
        memcpy(b + k * 24 + 16, &f->gpu, 8);
        k++;
    }
    *n = k;
    return 0;
}

/* before every run: PresentMon is there, nothing is tracked, no frame is remembered */
void simfps_init(void)
{
    pm.dll = (HMODULE)1;
    pm.open = p_open;
    pm.close = p_close;
    pm.track = p_track;
    pm.untrack = p_untrack;
    pm.intro = p_intro;
    pm.intro_free = p_intro_free;
    pm.reg_frames = p_reg;
    pm.consume = p_consume;
    pm.free_frames = p_free;
    pm.flush_period = p_flush;
    rd = sim_nframes;
    simfps_wakes = 0;
}

/* what only pm_load would call */
int reg_get_str(HKEY r, const wchar_t *p, const wchar_t *n, wchar_t *o, DWORD c) { (void)r; (void)p; (void)n; (void)o; (void)c; return -1; }
int ph_program_files(wchar_t *o, int n) { (void)o; (void)n; return -1; }
int ph_file_version(const wchar_t *p, int v[3], wchar_t *d, int n) { (void)p; (void)v; (void)d; (void)n; return -1; }
void ph_fmt_version(wchar_t *o, int n, const int v[3]) { (void)o; (void)n; (void)v; }
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
