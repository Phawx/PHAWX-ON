#include "phawx.h"

/* Firmware and vendor software set power limits of their own, at any moment, and Windows sets
   the CPU's clock limit anew when a power setting becomes active. While a value of ours is in
   force it is looked at now and then: every few seconds in a game or on the charger, slower on
   battery without a game or when nobody has used the PC for a while. With nothing set there is no
   timer. What to do about a changed value is up to the backend. */

#define QUICK_MS 1000       /* somebody else keeps changing it, and the user wants ours */
#define FAST_MS  5000
#define SLOW_MS  30000
#define SOON_MS  400        /* after a power setting became active */
#define IDLE_MS  120000
#define PLAN_MS  4000       /* what AutoTDP held in the old plan: by then it has let go of it (plan_check) */

static struct { void (*look)(void); volatile LONG on; } w[4];

/* the main window's thread has the timer */
static void post(int why) { if (g_main) PostMessageW(g_main, WM_TIMER, (WPARAM)(TM_WATCH + why), 0); }

void ph_watch(void (*look)(void), int on)
{
    int i = 0;
    while (i < PH_ARRAY(w) - 1 && w[i].look && w[i].look != look) i++;
    if (!w[i].look && !on) return;
    w[i].look = look;
    LONG was = InterlockedExchange(&w[i].on, on);
    if (on > was || (on && !was)) post(WT_START);
}

static int any(void)
{
    int n = 0;
    for (int i = 0; i < PH_ARRAY(w); i++) n |= w[i].look && w[i].on;
    return n;
}

void ph_watch_plan(void) { post(WT_PLAN); }
void ph_watch_soon(void) { if (any()) post(WT_SOON); }

static int covers_screen(void)
{
    RECT r;
    MONITORINFO mi = { .cbSize = sizeof mi };
    HWND f;
    wchar_t exe[64];
    DWORD pid;
    if (ph_fg_app(&pid, exe, PH_ARRAY(exe)) != FG_APP || !(f = GetForegroundWindow()) || !GetWindowRect(f, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(f, MONITOR_DEFAULTTONEAREST), &mi)) return 0;
    return r.right - r.left >= mi.rcMonitor.right - mi.rcMonitor.left && r.bottom - r.top >= mi.rcMonitor.bottom - mi.rcMonitor.top;
}

/* a gamepad is no input to Windows: a game counts, not the time since the last key */
static UINT every(void)
{
    LASTINPUTINFO li = { .cbSize = sizeof li };
    for (int i = 0; i < PH_ARRAY(w); i++) if (w[i].look && w[i].on == 2) return QUICK_MS;
    if (autotdp_running() || covers_screen()) return FAST_MS;
    return !g_plat.on_ac || (GetLastInputInfo(&li) && GetTickCount() - li.dwTime > IDLE_MS) ? SLOW_MS : FAST_MS;
}

void ph_watch_tick(int why)
{
    if (!g_main) return;
    if (why == WT_PLAN) {
        KillTimer(g_main, TM_WATCH + WT_PLAN);
        if (wp_moved()) SetTimer(g_main, TM_WATCH + WT_PLAN, PLAN_MS, NULL);
        return;
    }
    if (why == WT_TIMER)
        for (int i = 0; i < PH_ARRAY(w); i++) if (w[i].look && w[i].on) w[i].look();
    /* Windows may put it together with other wake-ups */
    if (any()) SetCoalescableTimer(g_main, TM_WATCH, why == WT_SOON ? SOON_MS : every(), NULL, why == WT_SOON ? 0 : 1000);
    else KillTimer(g_main, TM_WATCH);
}

/* ---------- insisting ----------
   After three tries a changed limit is left alone for ten minutes, so that two programs do not
   fight all day. In a game on battery the fight is worth it where the other value is the higher
   one: the maker's TDP costs watts there. A lower one that somebody sets is never raised by force. */

static int set_keep(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
static int sub_keep(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, L"When other software sets more", n);
    return TONE_DIM;
}
static const wchar_t *const keep_ch[] = { L"Off", L"Always", L"On battery", NULL };     /* saved by place: 1 was "On" while this was a switch */
static const uint8_t keep_order[] = { 0, 2, 1 };
static ph_ctl keep = { .key = "cpu.keep", .label = L"Keep my limits in games", .type = CT_CHOICE, .page = PG_CPU, .order = 104, .choices = keep_ch,
                       .shown = keep_order, .max = 2, .def = 2, .set = set_keep, .sub = sub_keep };

void ph_watch_row(void) { ph_register_ctl(&keep); }
int ph_watch_insist(void) { return (keep.val == 1 || (keep.val && !g_plat.on_ac)) && (autotdp_running() || covers_screen()); }
