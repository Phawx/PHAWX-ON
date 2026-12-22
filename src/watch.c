#include "phawx.h"

/* Firmware and vendor software set power limits of their own, at any moment, and Windows sets
   the CPU's clock limit anew when a power setting becomes active. While a value of ours is in
   force it is looked at now and then: every few seconds in a game or on the charger, slower on
   battery without a game or when nobody has used the PC for a while. With nothing set there is no
   timer. What to do about a changed value is up to the backend. */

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
    if (InterlockedExchange(&w[i].on, on != 0) != (on != 0) && on) post(WT_START);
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
