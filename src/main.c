#include "phawx.h"
#include <shellapi.h>

HWND g_main;
HINSTANCE g_inst;

static NOTIFYICONDATAW nid;
static UINT wm_taskbar;
static HWINEVENTHOOK fg_hook;
static wchar_t cur_profile[64];
static int profiles_on;
static int advanced;
static int autostart_state = -1;
static HICON tray_icon;
static volatile LONG cleaned, hw_restored;

#define ID_OPEN   1
#define ID_AUTO   2
#define ID_START  3
#define ID_EXIT   4
#define ID_SAVEP  5
#define HK_MENU   1
#define HK_TDP_UP 2         /* ... HK_GPU_DN: the step hotkeys, in step_keys order */
#define HK_GPU_DN 5

enum { TM_SAVE = 10, TM_PROFILE = 11, TM_TRAY = 12, TM_CHECK = 14 };   /* 13 is TM_FANS */
#define WM_PH_DIRTY (WM_APP + 20)
#define FIRMWARE_MS 5000    /* after resume or a new power source, firmware sets its own limits a moment later */

static void tray_add(void)
{
    if (!g_main) return;
    if (!tray_icon)
        tray_icon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_main;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_PH_TRAY;
    nid.hIcon = tray_icon;
    lstrcpynW(nid.szTip, autotdp_running() ? L"Phawx ON - AutoTDP active" : L"Phawx OFF", PH_ARRAY(nid.szTip));
    Shell_NotifyIconW(NIM_DELETE, &nid);
    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        SetTimer(g_main, TM_TRAY, 3000, NULL);
        return;
    }
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

void app_tray_update(void)
{
    if (!g_main) return;
    lstrcpynW(nid.szTip, autotdp_running() ? L"Phawx ON - AutoTDP active" : L"Phawx OFF", PH_ARRAY(nid.szTip));
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void tray_menu(int x, int y)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Open menu");
    AppendMenuW(m, MF_STRING | (autotdp_running() ? MF_CHECKED : 0), ID_AUTO,
                autotdp_running() ? L"Phawx ON (AutoTDP)" : L"Phawx OFF (AutoTDP)");
    AppendMenuW(m, MF_STRING | (app_autostart_get() ? MF_CHECKED : 0), ID_START, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");
    SetMenuDefaultItem(m, ID_OPEN, FALSE);
    SetForegroundWindow(g_main);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, x, y, 0, g_main, NULL);
    DestroyMenu(m);
    PostMessageW(g_main, WM_NULL, 0, 0);
    switch (id) {
    case ID_OPEN: ui_show(1); break;
    case ID_AUTO: if (autotdp_running()) autotdp_stop(); else autotdp_start(); app_tray_update(); ui_refresh(); break;
    case ID_START: app_autostart_set(!app_autostart_get()); break;
    case ID_EXIT: app_quit(); break;
    }
}

/* "On" means that the task starts this very exe. */
int app_autostart_get(void)
{
    if (autostart_state < 0) autostart_state = task_state();
    return autostart_state == TASK_ON || autostart_state == TASK_OLD;
}

#define EXTRACT_AGAIN L"Extract the zip again into Program Files"

int app_autostart_set(int on)
{
    on = on != 0;
    if (on == app_autostart_get()) return 0;
    if (on && !ph_exe_safe()) { ui_toast(EXTRACT_AGAIN); return -1; }
    int r = task_set(on);
    autostart_state = -1;
    return r;
}

/* Once per folder: a task from 1.5 or older gets the settings it needs on battery,
   and one whose Phawx ON was renamed or moved follows it here. The folder's hash is
   remembered, so other starts do not ask the Task Scheduler. */
static void autostart_check(void)
{
    wchar_t exe[MAX_PATH];
    unsigned h = 2166136261u;
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    for (DWORD i = 0; i < n; i++) h = (h ^ exe[i]) * 16777619u;
    int seen = (int)(h >> 1 | 1);
    if (cfg_get_int("global", "app.task", 0) == seen) return;
    int st = autostart_state = task_state();
    if (st < 0) return;
    if (st == TASK_OLD || st == TASK_MOVED) {
        /* tried again at the next start, by then perhaps from a safe folder */
        if (!ph_exe_safe() || task_set(1)) return;
        autostart_state = TASK_ON;
        ph_log("autostart: task repaired");
    }
    cfg_set_int("global", "app.task", seen);
}

/* Settings are saved into the active game profile for CF_PROFILE controls, and into
   the global section for everything else, so a game profile never leaks into global. */
static void app_save(void)
{
    if (!cur_profile[0]) { cfg_save(); return; }
    cfg_save_profile(cur_profile);
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!c || !c->key || (c->flags & (CF_NOSAVE | CF_PROFILE))) continue;
        if (c->type == CT_ACTION || c->type == CT_INFO || c->type == CT_HEADER) continue;
        if (c->active) cfg_set_int("global", c->key, c->val);
        else cfg_set_str("global", c->key, "d");
        c->dirty = 0;
    }
}

/* Load global then the given profile; controls that were active and are no longer
   are put back to default instead of keeping the previous profile's value. */
static void profile_switch(const wchar_t *exe)
{
    int n = ph_ctl_count();
    uint8_t *was = (uint8_t *)ph_alloc((size_t)(n > 0 ? n : 1));
    for (int i = 0; i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!c || !c->key || !(c->flags & CF_PROFILE) || (c->flags & CF_NOSAVE)) continue;
        if (c->type == CT_ACTION || c->type == CT_INFO || c->type == CT_HEADER) continue;
        if (was) was[i] = c->active;
    }
    /* clear the plugged-in set; the profile brings its own battery values */
    cfg_dc_use(0);
    for (int i = 0; i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!c || !c->key || !(c->flags & CF_PROFILE) || (c->flags & CF_NOSAVE)) continue;
        if (c->type == CT_ACTION || c->type == CT_INFO || c->type == CT_HEADER) continue;
        c->active = 0;
        c->val = c->def;
    }
    cfg_load_profile(NULL);
    if (exe && exe[0]) cfg_load_profile(exe);
    cfg_dc_use(!g_plat.on_ac);
    for (int i = 0; was && i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (was[i] && !c->active && !autotdp_owns(c)) ph_ctl_reset(c);
    }
    ph_free(was);
    if (exe && exe[0]) lstrcpynW(cur_profile, exe, PH_ARRAY(cur_profile));
    else cur_profile[0] = 0;
    ph_apply_all(0);
    ui_refresh();
}

static void exe_of_window(HWND w, wchar_t *out, int n)
{
    out[0] = 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    wchar_t p[MAX_PATH];
    DWORD cch = MAX_PATH;
    if (QueryFullProcessImageNameW(h, 0, p, &cch)) {
        wchar_t *s = p + lstrlenW(p);
        while (s > p && s[-1] != L'\\') s--;
        lstrcpynW(out, s, n);
    }
    CloseHandle(h);
}

static void profile_check(void)
{
    if (!profiles_on) return;
    wchar_t exe[64];
    exe_of_window(GetForegroundWindow(), exe, 64);
    if (!exe[0] || !lstrcmpiW(exe, L"explorer.exe")) return;
    int has = cfg_has_profile(exe);
    if (has && lstrcmpiW(exe, cur_profile)) {
        app_save();
        profile_switch(exe);
    } else if (!has && cur_profile[0]) {
        app_save();
        profile_switch(NULL);
    }
}

static void CALLBACK fg_proc(HWINEVENTHOOK h, DWORD ev, HWND w, LONG o, LONG c, DWORD t, DWORD tm)
{
    (void)h; (void)ev; (void)w; (void)o; (void)c; (void)t; (void)tm;
    SetTimer(g_main, TM_PROFILE, 1500, NULL);
}

static int act_save_profile(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    wchar_t exe[64];
    ph_fps f;
    exe[0] = 0;
    if (fps_sample(&f) && f.exe[0]) lstrcpynW(exe, f.exe, 64);
    if (!exe[0] && cur_profile[0]) lstrcpynW(exe, cur_profile, 64);
    if (!exe[0]) { ui_toast(L"No game detected"); return -1; }
    if (cur_profile[0] && lstrcmpiW(exe, cur_profile)) app_save();
    cfg_save_profile(exe);
    fps_profile_saved();
    lstrcpynW(cur_profile, exe, PH_ARRAY(cur_profile));
    /* saving a profile only makes sense with switching on, so turn it on rather than
       leave the user stuck in a profile that never switches back */
    int turned_on = 0;
    ph_ctl *p = ph_ctl_find("app.profiles");
    if (!profiles_on && p && ph_ctl_apply(p, 1) == 0) { turned_on = 1; cfg_mark_dirty(); }
    wchar_t m[128];
    ph_swprintf(m, 128, turned_on ? L"Saved profile for %s, per-game profiles on" : L"Saved profile for %s", exe);
    ui_toast(m);
    return 0;
}

static int act_del_profile(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (!cur_profile[0]) { ui_toast(L"No active game profile"); return -1; }
    app_save();
    cfg_del_profile(cur_profile);
    profile_switch(NULL);
    ui_toast(L"Profile deleted");
    return 0;
}

static int set_profiles(ph_ctl *c, int32_t v)
{
    (void)c;
    profiles_on = v;
    if (!v && cur_profile[0]) { app_save(); profile_switch(NULL); }
    return 0;
}

/* ---------- TDP and GPU clock step hotkeys ---------- */

static const struct { UINT mod, vk; } step_keys[] = {
    { MOD_CONTROL | MOD_ALT, VK_UP }, { MOD_CONTROL | MOD_ALT, VK_DOWN },
    { MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_UP }, { MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_DOWN },
};
static int step_on = -1, step_taken;

static void stepkeys_register(int on)
{
    on = on != 0;
    if (!g_main || on == step_on) return;
    step_on = on;
    step_taken = 0;
    for (int i = 0; i < PH_ARRAY(step_keys); i++) {
        UnregisterHotKey(g_main, HK_TDP_UP + i);
        if (on && !RegisterHotKey(g_main, HK_TDP_UP + i, step_keys[i].mod | MOD_NOREPEAT, step_keys[i].vk)) {
            ph_log("hotkey %d is taken (%lu)", i, GetLastError());
            step_taken++;
        }
    }
}

/* one control step, applied to the value in force, shown in a toast */
static void step_hotkey(int id)
{
    int gpu = id >= HK_TDP_UP + 2, dir = (id - HK_TDP_UP) % 2 ? -1 : 1;
    ph_ctl *c = gpu ? ph_ctl_find("auto.gpumax") : ph_tdp_ctl();
    if (!c || (c->flags & CF_HIDDEN) || !c->set) {
        ui_toast(gpu ? L"No GPU clock control on this device" : L"No TDP control on this device");
        return;
    }
    if (autotdp_owns(c)) {
        ui_toast(gpu ? L"AutoTDP is managing the GPU clock" : L"AutoTDP is managing the TDP");
        return;
    }
    int32_t cur = c->val, lo = c->min, hi = c->max;
    if (gpu) {
        /* 0 is "no cap": the domain's full speed */
        ph_clk *d = ph_gpu_clk();
        if (d && d->min_mhz > lo) lo = d->min_mhz;
        if (!c->active || cur <= 0) cur = hi;
    } else if (!c->active) {
        int32_t hv;
        cur = c->get && c->get(c, &hv) == 0 ? hv : c->def;
    }
    int32_t v = ph_ctl_step(c, cur, dir, lo, hi);
    wchar_t b[48], m[96];
    if (!c->active || v != c->val) {
        if (ph_ctl_apply(c, v)) {
            ph_swprintf(m, PH_ARRAY(m), L"Could not apply %s", c->label ? c->label : L"setting");
            ui_toast(m);
            return;
        }
        cfg_mark_dirty();
        ui_refresh();
    }
    if (c->fmt) c->fmt(c, c->val, b, PH_ARRAY(b));
    else ph_swprintf(b, PH_ARRAY(b), L"%d", (int)c->val);
    ph_swprintf(m, PH_ARRAY(m), L"%s: %s%s", c->label ? c->label : L"", b,
                c->val >= hi && dir > 0 ? L" (highest)" : c->val <= lo && dir < 0 ? L" (lowest)" : L"");
    ui_toast(m);
}

static int set_stepkeys(ph_ctl *c, int32_t v) { (void)c; stepkeys_register(v); return 0; }
static int sub_stepkeys(const ph_ctl *c, wchar_t *b, int n)
{
    if (step_on > 0 && step_taken) {
        lstrcpynW(b, L"Some of these keys are taken by another app", n);
        return TONE_BAD;
    }
    lstrcpynW(b, L"Ctrl+Alt+Up/Down for TDP, add Shift for the GPU clock", n);
    return TONE_DIM;
}

static int set_slog(ph_ctl *c, int32_t v) { (void)c; InterlockedExchange(&g_slog, v != 0); return 0; }
static int act_logs(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    wchar_t d[MAX_PATH];
    if (slog_dir(d, MAX_PATH) || ph_open_url(d)) { ui_toast(L"Could not open the logs folder"); return -1; }
    return 0;
}

static int set_autostart(ph_ctl *c, int32_t v) { (void)c; return app_autostart_set(v) == 0 ? 0 : -1; }
static int get_autostart(ph_ctl *c, int32_t *o) { (void)c; *o = app_autostart_get(); return 0; }
static int sub_autostart(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    if (!ph_exe_safe()) { lstrcpynW(b, EXTRACT_AGAIN, n); return TONE_BAD; }
    lstrcpynW(b, autostart_state == TASK_OTHER ? L"Now starts a copy in another folder" : L"Hidden in the tray when you sign in", n);
    return TONE_DIM;
}
static int act_combo(ph_ctl *c, int32_t v) { (void)c; (void)v; input_capture_combo(); ui_toast(L"Hold the new button combo..."); return 0; }
static int set_adv(ph_ctl *c, int32_t v) { (void)c; advanced = v; ui_refresh(); return 0; }
static int set_uiscale(ph_ctl *c, int32_t v) { (void)c; ui_set_scale(v); return 0; }
static int act_quit(ph_ctl *c, int32_t v) { (void)c; (void)v; app_quit(); return 0; }
static int act_reset_all(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (autotdp_running()) autotdp_stop();
    int kept = 0;
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *k = ph_ctl_at(i);
        if (k->key && k->active && k->type != CT_ACTION) ph_ctl_reset(k);
        kept |= k->flags & CF_KEPT;
    }
    /* and no battery values: both sets are at Default now */
    for (int i = 0, n = ph_ctl_count(); i < n; i++) ph_ctl_at(i)->dc = 0;
    wp_commit();
    app_save();
    ui_toast(kept ? L"Reverted, but some limits stay until Windows restarts" : L"All settings reverted to defaults");
    return 0;
}

static void fmt_combo(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    if (input_capturing()) lstrcpynW(b, L"Press combo...", n);
    else combo_to_text(input_combo(), b, n);
}

static void fmt_drv(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    if (drv_ok()) MultiByteToWideChar(CP_UTF8, 0, drv_name(), -1, b, n);
    else lstrcpynW(b, L"Not loaded", n);
}

static void fmt_cpu(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, g_plat.cpu_name, n);
}

static void fmt_ver(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, L"Phawx ON " PH_VERSION_W, n);
}

static ph_ctl app_ctls[] = {
    { .key = NULL, .label = L"Menu", .type = CT_HEADER, .page = PG_SETTINGS, .order = 0 },
    { .key = "app.combo", .label = L"Open menu combo", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_combo, .fmt = fmt_combo, .flags = CF_NOSAVE, .order = 1 },
    { .key = "app.autostart", .label = L"Start with Windows", .type = CT_TOGGLE, .page = PG_SETTINGS, .set = set_autostart, .get = get_autostart, .sub = sub_autostart, .flags = CF_NOSAVE, .order = 2 },
    { .key = "app.advanced", .label = L"Show advanced options", .type = CT_TOGGLE, .page = PG_SETTINGS, .set = set_adv, .order = 3 },
    { .key = "app.stepkeys", .label = L"TDP and GPU hotkeys", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 1,
      .set = set_stepkeys, .sub = sub_stepkeys, .order = 5 },
    { .key = "app.uiscale", .label = L"UI scale", .type = CT_SLIDER, .page = PG_SETTINGS, .min = 75, .max = 200, .step = 5,
      .def = 100, .unit = L"%", .fmt = fmt_pct, .set = set_uiscale, .order = 4 },
    { .key = NULL, .label = L"Profiles", .type = CT_HEADER, .page = PG_SETTINGS, .order = 10 },
    { .key = "app.profiles", .label = L"Per-game profiles", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 0, .set = set_profiles, .order = 11 },
    { .key = "app.saveprof", .label = L"Save profile for current game", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_save_profile, .flags = CF_NOSAVE, .order = 12 },
    { .key = "app.delprof", .label = L"Delete current game profile", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_del_profile, .flags = CF_NOSAVE, .order = 13 },
    { .key = "app.resetall", .label = L"Revert everything to defaults", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_reset_all, .flags = CF_NOSAVE | CF_DANGER, .order = 14 },
    { .key = NULL, .label = L"Session log", .type = CT_HEADER, .page = PG_SETTINGS, .order = 15 },
    { .key = "app.sessionlog", .label = L"Save a session log", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 0,
      .set = set_slog, .order = 16 },
    { .key = "app.openlogs", .label = L"Open logs folder", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_logs,
      .flags = CF_NOSAVE, .order = 17 },
    { .key = NULL, .label = L"About", .type = CT_HEADER, .page = PG_SETTINGS, .order = 20 },
    { .key = NULL, .label = L"Version", .type = CT_INFO, .page = PG_SETTINGS, .fmt = fmt_ver, .order = 21 },
    { .key = NULL, .label = L"CPU", .type = CT_INFO, .page = PG_SETTINGS, .fmt = fmt_cpu, .order = 22 },
    { .key = NULL, .label = L"Hardware driver", .type = CT_INFO, .page = PG_SETTINGS, .fmt = fmt_drv, .order = 23 },
    { .key = "app.quit", .label = L"Exit Phawx", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_quit, .flags = CF_NOSAVE, .order = 30 },
};

int ph_advanced(void) { return advanced; }

void app_quit(void)
{
    if (g_main) DestroyWindow(g_main);
}

/* The new instance waits on the single-instance mutex until this one has exited
   and restored the hardware. The quit is posted so it happens after the control
   that asked for it has finished. */
int app_restart(void)
{
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 16];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!len || len >= MAX_PATH || !g_main) return -1;
    ph_swprintf(cmd, PH_ARRAY(cmd), L"\"%s\" /restart", exe);
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        ui_toast(L"Could not restart Phawx ON");
        return -1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    PostMessageW(g_main, WM_CLOSE, 0, 0);
    return 0;
}

/* Restore everything that must not outlive the process. Runs once, from
   WM_ENDSESSION or the end of wWinMain. g_main is cleared first so AutoTDP does not
   record itself as switched off. */
static void app_cleanup(void)
{
    if (InterlockedExchange(&cleaned, 1)) return;
    HWND m = g_main;
    fans_stop();                       /* before the backends hand the fans back */
    if (m) {
        KillTimer(m, TM_SAVE);
        KillTimer(m, TM_PROFILE);
        KillTimer(m, TM_TRAY);
        KillTimer(m, TM_FANS);
        KillTimer(m, TM_CHECK);
        UnregisterHotKey(m, HK_MENU);
        for (int i = HK_TDP_UP; i <= HK_GPU_DN; i++) UnregisterHotKey(m, i);
    }
    if (fg_hook) { UnhookWinEvent(fg_hook); fg_hook = NULL; }
    ui_show(0);
    g_main = NULL;
    autotdp_stop();
    fps_stop();
    input_shutdown();
    app_save();
    if (!InterlockedExchange(&hw_restored, 1)) {
        ph_backends_shutdown();
        drv_close();
    }
    if (m) Shell_NotifyIconW(NIM_DELETE, &nid);
}

static DWORD crash_tid;
static volatile LONG crashed;
static HANDLE restore_done;

/* also when a fault stopped app_cleanup halfway: ph_backends_shutdown then only
   runs the backends it had not finished */
static DWORD WINAPI crash_restore(LPVOID p)
{
    (void)p;
    ph_restore_tid = GetCurrentThreadId();
    fans_stop();
    autotdp_crash_release(crash_tid);
    ph_backends_shutdown();
    drv_close();
    ph_log("crash: hardware restored");
    if (restore_done) SetEvent(restore_done);
    return 0;
}

/* The thread that crashed sees to it that the restore gets to its end. A step that takes
   more than a second hangs in a library that the crash left locked, or has crashed as well:
   it is left behind, and a fresh thread goes on with the next one. */
static void run_restore(void)
{
    LONG at;
    for (int i = 0; i < 8; i++) {
        HANDLE t = CreateThread(NULL, 0, crash_restore, NULL, 0, NULL);
        do {
            at = ph_shutdown_n;
            if (!t || WaitForSingleObject(t, 1000) == WAIT_OBJECT_0) return;
        } while (ph_shutdown_n != at);
    }
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
    plugins_crash_note(ep);
    if (!InterlockedExchange(&crashed, 1)) {
        InterlockedExchange(&hw_restored, 1);
        g_main = NULL;
        crash_tid = GetCurrentThreadId();
        run_restore();
    } else if (restore_done) {
        WaitForSingleObject(restore_done, 15000);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PH_TRAY:
        switch (LOWORD(l)) {
        case NIN_SELECT:
        case NIN_KEYSELECT: ui_toggle(); break;
        case WM_CONTEXTMENU: tray_menu((short)LOWORD(w), (short)HIWORD(w)); break;
        }
        return 0;
    case WM_PH_TOGGLE: ui_toggle(); return 0;
    case WM_PH_NAV: ui_nav((int)w); return 0;
    case WM_PH_HOLD: ui_hold((int)w, (int)l); return 0;
    case WM_PH_REFRESH: ui_refresh(); app_tray_update(); return 0;
    case WM_PH_UPDATE: plugins_update((void *)w, (void *)l); return 0;
    case WM_HOTKEY:
        if (w == HK_MENU) ui_toggle();
        else if (w >= HK_TDP_UP && w <= HK_GPU_DN) step_hotkey((int)w);
        return 0;
    case WM_INPUT: input_on_rawinput(h, l); return DefWindowProcW(h, m, w, l);
    case WM_INPUT_DEVICE_CHANGE: input_on_devchange(); return 0;
    case WM_PH_DIRTY: SetTimer(h, TM_SAVE, 2000, NULL); return 0;
    case WM_TIMER:
        if (w == TM_SAVE) { KillTimer(h, TM_SAVE); app_save(); }
        else if (w == TM_TRAY) { KillTimer(h, TM_TRAY); tray_add(); }
        else if (w == TM_PROFILE) { KillTimer(h, TM_PROFILE); profile_check(); }
        else if (w == TM_FANS) fans_tick();
        else if (w == TM_CHECK) { KillTimer(h, TM_CHECK); ph_backends_tick(); }
        else input_on_timer();
        return 0;
    case WM_POWERBROADCAST:
        if (cleaned) return TRUE;       /* logging off: everything is back already */
        if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) {
            static uint64_t last;
            if (ph_ms() - last > 3000) {
                last = ph_ms();
                ph_backends_resume();
                /* plugged in or out while asleep */
                int ac = platform_on_ac();
                if (ac != g_plat.on_ac) { g_plat.on_ac = ac; cfg_dc_power(!ac); }
                ph_apply_all(0);
                SetTimer(h, TM_CHECK, FIRMWARE_MS, NULL);
            }
        } else if (w == PBT_APMPOWERSTATUSCHANGE) {
            int ac = platform_on_ac();
            if (ac != g_plat.on_ac) {
                g_plat.on_ac = ac;
                cfg_dc_power(!ac);      /* the other set of values, if any differ */
                ph_apply_all(0);
                SetTimer(h, TM_CHECK, FIRMWARE_MS, NULL);
                ui_refresh();
            }
        }
        return TRUE;
    case WM_DISPLAYCHANGE: ui_refresh(); return 0;
    case WM_ENDSESSION:
        if (w) app_cleanup();
        return 0;
    case WM_DESTROY:
        /* cleanup runs after the message loop: here Windows is calling back into
           the app, and a fault in a plugin's shutdown can be swallowed on the way
           out instead of reaching the crash filter */
        PostQuitMessage(0);
        return 0;
    default:
        if (m == wm_taskbar && m) { tray_add(); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}

void cfg_mark_dirty(void)
{
    if (g_main) PostMessageW(g_main, WM_PH_DIRTY, 0, 0);
}

/* Another copy has the single-instance mutex. 1 = it is gone now, go on starting. Else
   its menu was toggled or, when it does not answer, the user was told: a copy stuck in
   a plugin shows no window and no tray icon, so silence would look like a dead app. */
static int second_start(HANDLE mtx, int replace)
{
    HWND o = NULL;
    for (int i = 0; i < 2; i++) {
        DWORD_PTR r;
        o = FindWindowW(L"PhawxON.main", NULL);
        if (!replace && o && SendMessageTimeoutW(o, WM_NULL, 0, 0, SMTO_NORMAL, 4000, &r)) {
            PostMessageW(o, WM_PH_TOGGLE, 0, 0);
            return 0;
        }
        /* closing: it lets go once the hardware is restored */
        DWORD wr = mtx ? WaitForSingleObject(mtx, replace ? 15000 : 2000) : WAIT_TIMEOUT;
        if (wr == WAIT_OBJECT_0 || wr == WAIT_ABANDONED) return 1;
        if (replace) break;
    }
    char id[160];
    wchar_t m[512];
    if (!o)
        lstrcpyW(m, L"Phawx ON could not start: another copy is still closing, or another program uses its name.\n\n"
                    L"Try again in a minute. If that does not help, restart Windows.");
    else if (cfg_get_str("plugins", "~loading", id, sizeof id))
        ph_swprintf(m, PH_ARRAY(m), L"Phawx ON is already running, but it is stuck in the plugin %S.\n\n"
                    L"End PhawxON.exe in Task Manager and start it again. It then turns that plugin off.", id);
    else
        lstrcpyW(m, L"Phawx ON is already running, but it does not answer.\n\n"
                    L"End PhawxON.exe in Task Manager and start it again.");
    MessageBoxW(NULL, m, PH_APPNAME_W, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return 0;
}

/* PhawxON.exe /uninstall: what an unclean exit left behind is put back by the backends'
   init, as at any start, and rows an earlier run left changed on purpose show as active
   then. Plugins have no part in that. */
static int no_plugins(void) { return 0; }
static void uninstall(void)
{
    bk_plugins.probe = no_plugins;
    ph_backends_init();
    for (int i = 0, n = ph_ctl_count(); i < n; i++)
        if (ph_ctl_at(i)->active && ph_ctl_at(i)->release) ph_ctl_reset(ph_ctl_at(i));
    ph_backends_shutdown();
    int left = task_set(0);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\PhawxON");
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON");
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON.Boot");
    MessageBoxW(NULL, left ? L"The startup task PhawxON could not be removed. Delete it in Windows' Task Scheduler, "
                             L"then delete the PhawxON folder."
                           : L"Phawx ON no longer starts with Windows. You can delete the PhawxON folder now.",
                PH_APPNAME_W, MB_OK | MB_SETFOREGROUND);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev; (void)show;
    /* elevated: DLLs loaded by name come from System32 only, never the current directory
       or PATH (users can write to parts of PATH). The exe's own folder, which plugins may
       use, is added when only administrators can write there. */
    SetDllDirectoryW(L"");
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    LoadLibraryExW(L"powrprof.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);   /* needed at once and always */
    if (ph_exe_safe()) SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    g_inst = hi;
    int restart = cmd && wcsstr(cmd, L"/restart") != NULL, remove = cmd && wcsstr(cmd, L"/uninstall") != NULL;
    HANDLE mtx = CreateMutexW(NULL, TRUE, L"Local\\PhawxON.single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = remove ? FindWindowW(L"PhawxON.main", NULL) : NULL;
        if (o) PostMessageW(o, WM_CLOSE, 0, 0);
        if (!second_start(mtx, restart || remove)) {
            if (mtx) CloseHandle(mtx);
            return 0;
        }
    }
    restore_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    SetUnhandledExceptionFilter(crash_filter);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE pt = { PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0 };
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);

    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.lpszClassName = L"PhawxON.main";
    RegisterClassW(&wc);
    /* hidden top-level window: message-only windows get no broadcasts (TaskbarCreated,
       WM_POWERBROADCAST, WM_DISPLAYCHANGE, WM_ENDSESSION) and FindWindow cannot see them */
    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, PH_APPNAME_W, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    if (!g_main) { if (mtx) CloseHandle(mtx); return 1; }
    wm_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    if (wm_taskbar) ChangeWindowMessageFilterEx(g_main, wm_taskbar, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_main, WM_PH_TOGGLE, MSGFLT_ALLOW, NULL);

    cfg_dir();
    platform_detect();
    g_plat.on_ac = platform_on_ac();
    if (remove) { uninstall(); return 0; }
    ph_backends_init();
    autotdp_register_ctls();
    ph_register_ctls(app_ctls, PH_ARRAY(app_ctls));
    cfg_load();
    autotdp_cfg_loaded();
    wp_cfg_loaded();
    pins_load();
    /* 1.1 turned per-game profiles off by default; keep them switching for anyone
       who already saved one under 1.0 (asked once, so a later Default sticks) */
    ph_ctl *prof = ph_ctl_find("app.profiles");
    if (!cfg_get_int("global", "app.migrated", 0)) {
        if (prof && !prof->active && cfg_any_profile()) { prof->active = 1; prof->val = 1; prof->dirty = 1; }
        cfg_set_int("global", "app.migrated", 1);
    }
    /* AutoTDP on/off used to be kept apart as autotdp.on; it is the saved auto.on
       now (per game too), which ph_apply_all starts it from */
    ph_ctl *aon = ph_ctl_find("auto.on");
    char aov[8];
    if (cfg_get_str("global", "autotdp.on", aov, sizeof aov)) {
        if (aon && !aon->active && aov[0] == '1') {
            aon->val = aon->active = 1;
            cfg_set_int("global", "auto.on", 1);
        }
        cfg_set_str("global", "autotdp.on", NULL);
    }
    /* but at start, where it always started: once the plugins and the UI are up */
    int auto_on = aon && aon->active && aon->val;
    if (auto_on) aon->active = 0;
    ph_apply_all(0);
    plugins_started();

    ui_init(hi);
    input_init(g_main);
    tray_add();
    RegisterHotKey(g_main, HK_MENU, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P');
    ph_ctl *sk = ph_ctl_find("app.stepkeys");
    stepkeys_register(sk ? sk->val : 1);
    fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, fg_proc, 0, 0,
                              WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    if (auto_on) { aon->active = 1; autotdp_start(); }
    if (restart) ui_show_page(PG_PLUGINS);
    else if (cmd && !wcsstr(cmd, L"/tray") && !cfg_get_int("global", "app.silent", 0)) ui_show(1);
    app_tray_update();
    if (!ph_exe_safe()) ui_toast(L"Unsafe folder. " EXTRACT_AGAIN);
    autostart_check();
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app_cleanup();
    /* a fault on another thread may be restoring right now: do not exit under it */
    if (crashed && restore_done) WaitForSingleObject(restore_done, 15000);
    if (ui_hwnd()) DestroyWindow(ui_hwnd());
    if (tray_icon) DestroyIcon(tray_icon);
    if (mtx) { ReleaseMutex(mtx); CloseHandle(mtx); }
    return 0;
}
