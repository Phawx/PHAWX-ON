#include "phawx.h"
#include <shellapi.h>
#include <dbt.h>
#include "cpu/smu.h"

HWND g_main;
HINSTANCE g_inst;

static NOTIFYICONDATAW nid;
static UINT wm_taskbar;
static HWINEVENTHOOK fg_hook;
static wchar_t cur_profile[PROF_LEN];      /* the game whose profile is in force, "" = the global settings */
static int profiles_on;
static int advanced;
static int autostart_state = -1;
static HICON tray_icon;
static volatile LONG cleaned, hw_restored;
static HPOWERNOTIFY sleep_note;

#define ID_OPEN   1
#define ID_AUTO   2
#define ID_START  3
#define ID_EXIT   4
#define ID_SAVEP  5

enum { TM_SAVE = 10, TM_PROFILE = 11, TM_TRAY = 12, TM_CHECK = 14, TM_DISPLAY = 22 };   /* 13 is TM_FANS, 15 to 20 others */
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
    lstrcpynW(nid.szTip, autotdp_running() ? L"Phawx ON - AutoTDP on" : L"Phawx ON - AutoTDP off", PH_ARRAY(nid.szTip));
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
    lstrcpynW(nid.szTip, autotdp_running() ? L"Phawx ON - AutoTDP on" : L"Phawx ON - AutoTDP off", PH_ARRAY(nid.szTip));
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

/* through its row: on battery it becomes the battery's value, like a change in the menu */
void app_auto_toggle(void)
{
    ph_ctl *c = ph_ctl_find("auto.on");
    if (!c || cfg_dc_edit(c, cfg_dc_in(), !autotdp_running())) return;
    cfg_mark_dirty();
    ui_refresh();
}

static void tray_menu(int x, int y)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Open menu");
    AppendMenuW(m, MF_STRING | (autotdp_running() ? MF_CHECKED : 0), ID_AUTO, L"AutoTDP");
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
    case ID_AUTO: app_auto_toggle(); app_tray_update(); break;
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

static const wchar_t *unsafe_text(void)
{
    return ph_exe_fixable() ? L"Unsafe folder: use Make this folder safe" : L"Extract the zip into Program Files first";
}

int app_autostart_set(int on)
{
    on = on != 0;
    if (on == app_autostart_get()) return 0;
    if (on && !ph_exe_safe()) { ui_toast(unsafe_text()); return -1; }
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
    /* a task of another copy: asked again, that copy may be deleted one day */
    if (st != TASK_OTHER) cfg_set_int("global", "app.task", seen);
}

static void app_save(void)
{
    cfg_hold(1);
    cfg_save_all(cur_profile);
    autotdp_save();
    cfg_hold(0);
}

/* After a write that failed: tried again, more and more seldom. What another program holds open
   for a moment is not worth a word */
static void save_again(void)
{
    static int tries;
    if (!cfg_unsaved()) {
        if (tries) ui_toast(L"Settings are saved again");
        tries = 0;
        return;
    }
    if (!tries++) ui_toast(cfg_why());
    if (tries < 40) SetTimer(g_main, TM_SAVE, tries < 10 ? 3000 : 60000, NULL);
}

/* saved values the hardware refused, in one toast: their rows say it too */
static int report_failed(void)
{
    const ph_ctl *f = NULL;
    int k = 0;
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        const ph_ctl *c = ph_ctl_at(i);
        if (c->failed && c->active) { f = c; k++; }
    }
    if (!k) return 0;
    wchar_t m[96];
    if (k > 1) ph_swprintf(m, PH_ARRAY(m), L"%d saved settings could not be applied", k);
    else ph_swprintf(m, PH_ARRAY(m), L"%s could not be applied", f->label ? f->label : L"A saved setting");
    ui_toast(m);
    return 1;
}

static void apply_all(void)
{
    ph_apply_all(0);
    report_failed();
}

/* ---------- per-game profiles ---------- */

#define NRECENT 8
typedef struct { wchar_t exe[64], path[512]; } prog;
static prog recent[NRECENT];            /* programs that were in front, the last one first */

static void recent_add(const prog *p)
{
    int k = 0;
    while (k < NRECENT - 1 && (lstrcmpiW(recent[k].exe, p->exe) || lstrcmpiW(recent[k].path, p->path))) k++;
    MoveMemory(&recent[1], &recent[0], (size_t)k * sizeof *recent);
    recent[0] = *p;
}

static HANDLE game_proc, game_wait;     /* the game cur_profile belongs to */
static DWORD game_pid;

const wchar_t *app_profile(void) { return cur_profile; }

static void profile_name(const wchar_t *exe)
{
    static wchar_t ask[224];
    lstrcpynW(cur_profile, exe ? exe : L"", PH_ARRAY(cur_profile));
    ph_ctl *d = ph_ctl_find("app.delprof");
    if (!d) return;
    ph_swprintf(ask, PH_ARRAY(ask), L"Delete the profile of %s? The global settings take over.", cur_profile);
    d->desc = ask;
    d->flags = (uint16_t)(cur_profile[0] ? d->flags | CF_CONFIRM : d->flags & ~CF_CONFIRM);
}

static void CALLBACK game_ended(PVOID p, BOOLEAN timeout)
{
    (void)p; (void)timeout;
    PostMessageW(g_main, WM_TIMER, TM_PROFILE, 0);
}

static void game_track(DWORD pid)
{
    if (pid == game_pid) return;
    if (game_wait) UnregisterWaitEx(game_wait, INVALID_HANDLE_VALUE);
    if (game_proc) CloseHandle(game_proc);
    game_wait = NULL;
    game_pid = pid;
    game_proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
}

/* Load global then the given profile; controls that were active and are no longer
   are put back to default instead of keeping the previous profile's value. */
static void profile_switch(const wchar_t *exe)
{
    ui_drop();
    int n = ph_ctl_count();
    uint8_t *was = (uint8_t *)ph_alloc((size_t)(n > 0 ? n : 1));
    for (int i = 0; was && i < n; i++) was[i] = cfg_dc_able(ph_ctl_at(i)) && ph_ctl_at(i)->active;
    /* clear the plugged-in set; the profile brings its own battery values */
    cfg_dc_use(0);
    for (int i = 0; i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!cfg_dc_able(c)) continue;
        c->active = 0;
        c->val = c->def;
    }
    cfg_load_profile(NULL);
    if (exe && exe[0]) cfg_load_profile(exe);
    cfg_dc_use(!g_plat.on_ac);
    for (int i = 0; was && i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (was[i] && !c->active && !c->lent && !autotdp_owns(c)) ph_ctl_reset(c);
    }
    ph_free(was);
    profile_name(exe);
    apply_all();
    ui_refresh();
}

/* the game whose profile is in force has not ended; when it does, everything is looked at again */
static int game_runs(void)
{
    if (!game_proc || WaitForSingleObject(game_proc, 0) != WAIT_TIMEOUT) return 0;
    if (!game_wait) RegisterWaitForSingleObject(&game_wait, game_proc, game_ended, NULL, INFINITE, WT_EXECUTEONLYONCE);
    return 1;
}

/* "Keep a game's profile": on a handheld one game runs, and what comes in front of it is an overlay,
   a chat or a launcher, for a moment. Another program that takes the whole screen is what the user
   is at now, so there it ends all the same. A full-screen overlay is on top of all and see-through. */
static int kept(DWORD pid)
{
    const ph_ctl *k = ph_ctl_find("app.keepprof");
    HWND w = GetForegroundWindow();
    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (!cur_profile[0] || pid == game_pid || !k || !k->val) return 0;
    if (ph_full_screen(w) && !(ex & WS_EX_TOPMOST && ex & (WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP))) return 0;
    return game_runs();
}

/* What is in front decides: a game with a profile puts it in force, any other program
   ends it, unless it is kept. The desktop, taskbar and File Explorer end it only once the
   game has gone, so a look at a folder does not switch everything twice. */
static void profile_check(void)
{
    prog p;
    wchar_t name[PROF_LEN];
    DWORD pid;
    int fg = ph_fg_app(&pid, p.exe, PH_ARRAY(p.exe));
    if (fg == FG_APP) { ph_proc_path(pid, p.path, PH_ARRAY(p.path)); recent_add(&p); }
    if (fg == FG_NONE || (testclk_running() && !testclk_cycling())) return;
    /* the mode on trial belongs to the settings it was chosen in; the answer takes 15 s at most */
    if (ui_mode_trial()) { SetTimer(g_main, TM_PROFILE, 1500, NULL); return; }
    if (fg == FG_SHELL) {
        if (!cur_profile[0]) { cfg_front(L""); return; }
        if (game_runs()) return;
    }
    int has = fg == FG_APP && profiles_on && cfg_profile_of(p.exe, p.path, name);
    if (!has && fg == FG_APP && kept(pid)) return;
    if (has) cfg_front(NULL);
    if (has ? lstrcmpiW(name, cur_profile) != 0 : cur_profile[0] != 0) {
        app_save();
        profile_switch(has ? name : NULL);
    }
    game_track(has ? pid : 0);
    if (has) return;
    cfg_front(fg == FG_APP ? p.exe : L"");
    /* the profile of that name is another file's */
    static DWORD told;
    if (fg == FG_APP && profiles_on && pid != told && cfg_has_profile(p.exe)) {
        wchar_t m[128];
        told = pid;
        ph_swprintf(m, PH_ARRAY(m), L"Another %s: it has no profile yet", p.exe);
        ui_toast(m);
    }
}

void app_front_again(void) { if (g_main) SetTimer(g_main, TM_PROFILE, 200, NULL); }

static void CALLBACK fg_proc(HWINEVENTHOOK h, DWORD ev, HWND w, LONG o, LONG c, DWORD t, DWORD tm)
{
    (void)h; (void)ev; (void)w; (void)o; (void)c; (void)t; (void)tm;
    SetTimer(g_main, TM_PROFILE, 1500, NULL);
}

static void profile_saved(const wchar_t *exe)
{
    /* saving a profile only makes sense with switching on, so turn it on rather than
       leave the user stuck in a profile that never switches back */
    int turned_on = 0;
    ph_ctl *p = ph_ctl_find("app.profiles");
    if (!profiles_on && p && ph_ctl_apply(p, 1) == 0) { turned_on = 1; cfg_mark_dirty(); }
    wchar_t m[128];
    for (int i = 0; i < 5 && cfg_flush(); i++) Sleep(60);
    ph_swprintf(m, 128, turned_on ? L"Profiles are on, saved for %s" : L"Saved profile for %s", exe);
    ui_toast(cfg_unsaved() ? cfg_why() : m);
    profiles_list();
}

static int act_save_profile(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    prog p;
    wchar_t name[PROF_LEN];
    DWORD pid;
    int fg = ph_fg_app(&pid, p.exe, PH_ARRAY(p.exe));
    if (fg == FG_APP) ph_proc_path(pid, p.path, PH_ARRAY(p.path));
    if (fg != FG_APP || (!cfg_profile_of(p.exe, p.path, name) && kept(pid))) {
        if (!cur_profile[0]) { ui_toast(L"No game detected"); return -1; }
        lstrcpyW(name, cur_profile);
        ph_proc_path(pid = game_pid, p.path, PH_ARRAY(p.path));
    } else cfg_profile_name(p.exe, p.path, name);
    cfg_hold(1);
    if (cur_profile[0]) app_save();
    else cfg_front(p.exe);      /* it may have come to the front just now */
    cfg_save_profile(name);
    cfg_profile_path(name, p.path);
    fps_profile_saved();
    if (!cur_profile[0]) cfg_front_saved();
    cfg_hold(0);
    profile_name(name);
    game_track(pid);
    profile_saved(name);
    return 0;
}

static int act_del_profile(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (!cur_profile[0]) { ui_toast(L"No active game profile"); return -1; }
    app_save();
    cfg_del_profile(cur_profile);
    profile_switch(NULL);
    profile_check();        /* the game may still be in front */
    profiles_list();
    ui_toast(L"Profile deleted");
    return 0;
}

/* ---------- the profiles of programs that are not in front ----------
   Two lists on the Settings page: the saved ones, and the programs seen since Phawx ON
   started, with a file dialog for any other. Read anew when the page opens. */

static wchar_t *saved_buf;
static const wchar_t **saved_ch;        /* never NULL once the page was open */
static int saved_at, new_at;
static prog new_nm[NRECENT];           /* a copy: recent[] goes on while the page is open */
static const wchar_t *new_ch[NRECENT + 2];
static const wchar_t other_file[] = L"Pick a file";
enum { PF_HDR, PF_SAVED, PF_DEL, PF_COPY, PF_NEW, PF_MAKE, PF_N };
static ph_ctl pf[PF_N];

static void show(ph_ctl *c, int on) { if (c) c->flags = (uint16_t)(on ? c->flags & ~CF_HIDDEN : c->flags | CF_HIDDEN); }

static void del_text(void)
{
    static wchar_t ask[224];
    ph_swprintf(ask, PH_ARRAY(ask), L"Delete the profile of %s, its battery values too?", saved_ch ? saved_ch[saved_at] : L"");
    pf[PF_DEL].desc = ask;
}

void profiles_list(void)
{
    int n, k = 0, m = 0;
    wchar_t keep[PROF_LEN] = L"", want[64] = L"", name[PROF_LEN];
    wchar_t *b = cfg_profiles(&n);
    const wchar_t **ch = b ? ph_alloc(((size_t)n + 2) * sizeof *ch) : NULL;
    if (!ch) { ph_free(b); return; }
    if (saved_ch && saved_ch[saved_at]) lstrcpynW(keep, saved_ch[saved_at], PH_ARRAY(keep));
    if (new_ch[new_at]) lstrcpynW(want, new_ch[new_at], PH_ARRAY(want));
    saved_at = 0;
    for (const wchar_t *s = b; *s; s += lstrlenW(s) + 1) {
        if (!lstrcmpiW(s, keep)) saved_at = k;
        ch[k++] = s;
    }
    if (!k) ch[k++] = L"None";
    ph_free((void *)saved_ch);
    ph_free(saved_buf);
    saved_ch = ch;
    saved_buf = b;
    pf[PF_SAVED].choices = ch;
    pf[PF_SAVED].max = k - 1;
    for (int i = PF_SAVED; i <= PF_COPY; i++) show(&pf[i], n > 0);
    del_text();
    new_at = 0;
    for (int i = 0; i < NRECENT; i++) {
        if (!recent[i].exe[0] || cfg_profile_of(recent[i].exe, recent[i].path, name)) continue;
        if (!lstrcmpiW(recent[i].exe, want)) new_at = m;
        new_nm[m] = recent[i];
        new_ch[m] = new_nm[m].exe;
        m++;
    }
    new_ch[m++] = other_file;
    new_ch[m] = NULL;
    pf[PF_NEW].max = m - 1;
    /* asked here, when the page opens for the first time: it takes the firmware a moment */
    static int asked;
    if (!asked++) show(ph_ctl_find("app.bios"), !ph_firmware(0));
    ui_refresh();
}

static int get_at(ph_ctl *c, int32_t *o) { *o = *(int *)c->ctx; return 0; }
static int set_at(ph_ctl *c, int32_t v) { *(int *)c->ctx = v; if (saved_ch) del_text(); return 0; }

static int act_del_saved(ph_ctl *c, int32_t v)
{
    if (!saved_buf || !saved_buf[0]) return -1;
    const wchar_t *exe = saved_ch[saved_at];
    if (!lstrcmpiW(exe, cur_profile)) return act_del_profile(c, v);
    cfg_del_profile(exe);
    fps_profile_saved();
    profiles_list();
    ui_toast(L"Profile deleted");
    return 0;
}

/* A profile with the settings in force now, for a program that is not in front: the settings
   themselves stay as they are, except the ones that were made for that program. */
static void profile_for(const prog *p, int copy)
{
    wchar_t m[128], name[PROF_LEN], from[PROF_LEN];
    if (cfg_profile_of(p->exe, p->path, name)) {
        ph_swprintf(m, PH_ARRAY(m), L"%s has a profile already", name);
        ui_toast(m);
        return;
    }
    cfg_profile_name(p->exe, p->path, name);
    cfg_hold(1);
    if (copy) {     /* of the profile shown in the list */
        lstrcpynW(from, saved_ch[saved_at], PROF_LEN);
        app_save();
        cfg_copy_profile(from, name);
        SetTimer(g_main, TM_PROFILE, 200, NULL);        /* it may be in front now */
    } else if (cur_profile[0]) { app_save(); cfg_save_profile(name); }
    else {
        cfg_front(p->exe);
        cfg_save_profile(name);
        cfg_front_saved();
        profile_switch(NULL);
        SetTimer(g_main, TM_PROFILE, 200, NULL);        /* and what is in front counts again */
    }
    cfg_profile_path(name, p->path);
    cfg_hold(0);
    fps_profile_saved();
    profile_saved(name);
}

static int act_make_profile(ph_ctl *c, int32_t v)
{
    (void)v;
    int copy = c == &pf[PF_COPY];
    if (copy && (!saved_buf || !saved_buf[0])) return -1;
    if (!new_ch[new_at] || new_ch[new_at] == other_file) ph_pick_file(copy ? PICK_COPY : PICK_PROFILE, L"The game's program file", L"*.exe");
    else {
        prog p = new_nm[new_at];        /* the list is made anew on the way */
        profile_for(&p, copy);
    }
    return 0;
}

static int sub_copy(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"For the program below: %s", new_ch[new_at] ? new_ch[new_at] : other_file);
    return TONE_DIM;
}

/* the answer of a file dialog, on the main thread */
static void picked(int what, const wchar_t *path)
{
    prog p;
    const wchar_t *s = path + lstrlenW(path);
    if (what >= PICK_PROGRAM) { hotkeys_picked(what - PICK_PROGRAM, path); return; }
    if (what == PICK_COPY && (!saved_buf || !saved_buf[0])) return;
    while (s > path && s[-1] != L'\\') s--;
    lstrcpynW(p.exe, s, PH_ARRAY(p.exe));       /* cut like the name of a program in front */
    lstrcpynW(p.path, path, PH_ARRAY(p.path));
    profile_for(&p, what == PICK_COPY);
}

static ph_ctl pf[PF_N] = {
    [PF_HDR] = { .label = L"Profiles of other programs", .type = CT_HEADER, .page = PG_SETTINGS, .order = 14 },
    [PF_SAVED] = { .key = "app.savedprof", .label = L"Saved profiles", .type = CT_CHOICE, .page = PG_SETTINGS, .order = 14,
                   .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .acts = 1, .get = get_at, .set = set_at, .ctx = &saved_at },
    [PF_DEL] = { .key = "app.delsaved", .label = L"Delete this profile", .type = CT_ACTION, .page = PG_SETTINGS, .order = 14,
                 .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN, .set = act_del_saved },
    [PF_COPY] = { .key = "app.copyprof", .label = L"Copy this profile", .type = CT_ACTION, .page = PG_SETTINGS, .order = 14,
                  .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .set = act_make_profile, .sub = sub_copy },
    [PF_NEW] = { .key = "app.newprof", .label = L"New profile for", .type = CT_CHOICE, .page = PG_SETTINGS, .order = 14,
                 .flags = CF_NOSAVE | CF_NOPIN, .choices = new_ch, .acts = 1, .get = get_at, .set = set_at, .ctx = &new_at },
    [PF_MAKE] = { .key = "app.makeprof", .label = L"Save the settings now as its profile", .type = CT_ACTION, .page = PG_SETTINGS, .order = 14,
                  .flags = CF_NOSAVE | CF_NOPIN, .set = act_make_profile },
};

static void fmt_profile(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, cur_profile[0] ? cur_profile : L"None in use", n);
}

static int set_profiles(ph_ctl *c, int32_t v)
{
    /* the game in front does not come to the front again */
    if (v && !profiles_on && g_main) SetTimer(g_main, TM_PROFILE, 200, NULL);
    profiles_on = v;
    show(ph_ctl_find("app.keepprof"), v);
    if (!v && cur_profile[0]) { c->val = 0; app_save(); profile_switch(NULL); game_track(0); profile_check(); }
    return 0;
}

static int set_keep(ph_ctl *c, int32_t v) { (void)c; (void)v; if (g_main) SetTimer(g_main, TM_PROFILE, 200, NULL); return 0; }
static int sub_keep(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, c->val ? L"While it runs, behind other windows too" : L"Ends when another program is in front", n);
    return TONE_DIM;
}

/* ---------- TDP and GPU clock steps (hotkeys.c has the keys) ---------- */

/* a CPU Phawx ON can set the TDP of, but the driver is not there (it is looked for
   at start only) */
static int tdp_needs_driver(void)
{
    return !drv_ok() && !ph_tdp_ctl() &&
           (g_plat.vendor == VENDOR_INTEL || (g_plat.vendor == VENDOR_AMD && smu_detect() != AF_UNKNOWN));
}

static int act_need_driver(ph_ctl *c, int32_t v) { (void)c; (void)v; ui_show_page(PG_PLUGINS); return 0; }

/* one control step, applied to the value in force, shown in a toast */
int app_step(int gpu, int dir)
{
    ph_ctl *c = gpu ? ph_ctl_find("auto.gpumax") : ph_tdp_ctl();
    if (!c || (c->flags & CF_HIDDEN) || !c->set) {
        const ph_clk *g = ph_gpu_clk_at(0);     /* one that the user has not allowed yet */
        ui_toast(gpu ? g && g->off ? L"Turn on iGPU clock control (GPU page) first" : L"No GPU clock control on this device" : tdp_needs_driver() ? L"TDP needs PawnIO: see Plugins" :
                 L"No TDP control on this device");
        return -1;
    }
    if (autotdp_owns(c)) {
        ui_toast(gpu ? L"AutoTDP is managing the GPU clock" : L"AutoTDP is managing the TDP");
        return -1;
    }
    int set = ui_set();
    int32_t cur, lo = c->min, hi = c->max;
    int on = cfg_dc_get(c, set, &cur), was = cur;
    if (gpu) {
        /* 0 is "no cap": the domain's full speed */
        ph_clk *d = ph_gpu_clk();
        if (d && d->min_mhz > lo) lo = d->min_mhz;
        if (!on || cur <= 0) cur = hi;
    } else if (!on) {
        int32_t hv;
        cur = c->get && (!c->dc || set == cfg_dc_in()) && c->get(c, &hv) == 0 ? hv : c->def;
    }
    int32_t v = ph_ctl_step(c, cur, dir, lo, hi);
    wchar_t b[48], m[96];
    int ask = cfg_ask(c, v);        /* the question is asked in the menu, not over a running game */
    if (ask) v = cur;
    else if (!on || v != was) {
        if (cfg_dc_edit(c, set, v)) {
            ph_swprintf(m, PH_ARRAY(m), L"Could not apply %s", c->label ? c->label : L"setting");
            ui_toast(m);
            return -1;
        }
        cfg_mark_dirty();
        ui_refresh();
    }
    if (c->fmt) c->fmt(c, v, b, PH_ARRAY(b));
    else ph_swprintf(b, PH_ARRAY(b), L"%d", (int)v);
    ph_swprintf(m, PH_ARRAY(m), L"%s: %s%s%s", c->label ? c->label : L"", b, set == cfg_dc_in() ? L"" : set ? L" on battery" : L" plugged in",
                ask ? L". Go higher in the menu first" :
                v >= hi && dir > 0 ? L" (highest)" : v <= lo && dir < 0 ? L" (lowest)" : L"");
    ui_toast(m);
    return ask ? -1 : 0;
}

static int set_stepkeys(ph_ctl *c, int32_t v) { (void)c; hotkeys_steps(v); return 0; }
static int sub_stepkeys(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, c->val ? L"Their keys are under Hotkeys below" : L"Ctrl+Alt+Up/Down: TDP, with Shift: GPU", n);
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
    if (!ph_exe_safe()) { lstrcpynW(b, unsafe_text(), n); return TONE_BAD; }
    lstrcpynW(b, autostart_state == TASK_OTHER ? L"Now starts a copy in another folder" : L"Hidden in the tray when you sign in", n);
    return TONE_DIM;
}
/* a folder moved in from Downloads still belongs to the user */
static int act_secure(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (ph_exe_secure()) { ui_toast(L"Failed. Delete the folder, extract the zip again"); return -1; }
    return app_restart();
}
static int act_combo(ph_ctl *c, int32_t v) { (void)c; (void)v; input_capture_combo(-1); ui_toast(L"Hold the new button combo..."); return 0; }
static void rel_combo(ph_ctl *c) { (void)c; input_set_combo(0); }
static int sub_combo(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    const wchar_t *k = hotkeys_menu();
    if (k) ph_swprintf(b, n, L"On a keyboard: %s", k);
    else lstrcpynW(b, L"Its key is taken by another app: see Hotkeys", n);
    return k ? TONE_DIM : TONE_BAD;
}
static int set_adv(ph_ctl *c, int32_t v) { (void)c; advanced = v; ui_refresh(); return 0; }
static int set_uiscale(ph_ctl *c, int32_t v) { (void)c; ui_set_scale(v); return 0; }
static int act_quit(ph_ctl *c, int32_t v) { (void)c; (void)v; app_quit(); return 0; }
static int act_bios(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    if (!ph_firmware(1)) return 0;
    ui_toast(L"Windows refused the restart");
    return -1;
}
static int relaunch(const wchar_t *how);
static int act_uninstall(ph_ctl *c, int32_t v) { (void)c; (void)v; return relaunch(L"/uninstall"); }
static int act_reset_all(ph_ctl *c, int32_t v)
{
    (void)c; (void)v;
    /* out of the game's profile first, which keeps what it has; loading the global
       values now would only bring them back */
    if (cur_profile[0]) { app_save(); profile_name(NULL); game_track(0); }
    if (autotdp_running()) autotdp_stop();
    int kept = 0;
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *k = ph_ctl_at(i);
        if (k->active && (k->type == CT_ACTION ? k->release != NULL : k->key || k->type == CT_CURVE)) ph_ctl_reset(k);
        kept |= k->flags & CF_KEPT;
    }
    /* and no battery values: both sets are at Default now */
    for (int i = 0, n = ph_ctl_count(); i < n; i++) ph_ctl_at(i)->dc = 0;
    uv_forget();
    autotdp_forget();
    sleep_forget();
    wp_commit();
    cfg_save_fresh();
    cfg_front_sync(1);      /* a profile saved later must not bring the old values back */
    profile_check();
    ui_toast(kept ? L"Reverted. Some limits need a Windows restart" : L"All settings reverted to defaults");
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

static void fmt_plugins(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; lstrcpynW(b, L"Plugins page", n); }

static void fmt_ver(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, L"Phawx ON " PH_VERSION_W, n);
}

static ph_ctl need_driver = { .label = L"TDP needs PawnIO", .type = CT_ACTION, .page = PG_QUICK, .order = 20,
                              .set = act_need_driver, .fmt = fmt_plugins, .flags = CF_NOSAVE | CF_NOPIN };

/* plugins and Start with Windows refuse until then; a toast at the start alone is easily missed */
static int get_folder(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_BAD; return 0; }
static void fmt_folder(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    lstrcpynW(b, ph_exe_fixable() ? L"Unsafe folder: see the Settings page" : L"Extract the zip into Program Files", n);
}
static ph_ctl folder_row = { .label = L"", .type = CT_STATUS, .page = PG_QUICK, .order = -1, .get = get_folder, .fmt = fmt_folder,
                             .flags = CF_NOSAVE | CF_NOPIN };

static ph_ctl secure_row = {
    .key = "app.secure", .label = L"Make this folder safe", .type = CT_ACTION, .page = PG_SETTINGS, .order = 2, .set = act_secure,
    .desc = L"Only administrators can change the folder of Phawx ON and everything in it from then on. Phawx ON restarts. "
             L"Do this only if the files are the ones you downloaded.",
    .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM };

static ph_ctl app_ctls[] = {
    { .key = NULL, .label = L"Menu", .type = CT_HEADER, .page = PG_SETTINGS, .order = 0 },
    { .key = "app.combo", .label = L"Open menu combo", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_combo, .fmt = fmt_combo,
      .sub = sub_combo, .release = rel_combo, .flags = CF_NOSAVE | CF_OPTIONAL, .order = 1 },
    { .key = "app.autostart", .label = L"Start with Windows", .type = CT_TOGGLE, .page = PG_SETTINGS, .set = set_autostart, .get = get_autostart,
      .sub = sub_autostart, .flags = CF_NOSAVE, .acts = 1, .order = 2 },
    { .key = "app.advanced", .label = L"Show advanced options", .type = CT_TOGGLE, .page = PG_SETTINGS, .set = set_adv, .order = 3 },
    { .key = "app.stepkeys", .label = L"TDP and GPU hotkeys", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 1,
      .set = set_stepkeys, .sub = sub_stepkeys, .order = 7 },
    { .key = "app.uiscale", .label = L"UI scale", .type = CT_SLIDER, .page = PG_SETTINGS, .min = 75, .max = 200, .step = 5,
      .def = 100, .unit = L"%", .fmt = fmt_pct, .set = set_uiscale, .order = 4 },
    { .key = NULL, .label = L"Profiles", .type = CT_HEADER, .page = PG_SETTINGS, .order = 10 },
    { .key = "app.profiles", .label = L"Per-game profiles", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 0, .set = set_profiles, .order = 11 },
    { .key = "app.saveprof", .label = L"Save profile for current game", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_save_profile, .flags = CF_NOSAVE, .order = 12 },
    { .key = "app.delprof", .label = L"Delete current game profile", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_del_profile, .fmt = fmt_profile,
      .flags = CF_NOSAVE, .order = 13 },
    { .key = "app.keepprof", .label = L"Keep a game's profile", .type = CT_TOGGLE, .page = PG_SETTINGS, .def = 1,
      .set = set_keep, .sub = sub_keep, .flags = CF_HIDDEN, .order = 13 },
    { .key = "app.resetall", .label = L"Revert everything to defaults", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_reset_all,
      .desc = L"Put every setting back to Default, on battery too? Saved game profiles stay, but per-game profiles are turned off.",
      .flags = CF_NOSAVE | CF_DANGER, .order = 14 },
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
    { .key = "app.bios", .label = L"Restart into the BIOS", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_bios,
      .desc = L"Restart Windows now and open the BIOS setup? Save your work first. If you change something there, "
              L"Windows may ask for the BitLocker recovery key.",
      .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN, .order = 31 },
    { .key = "app.uninstall", .label = L"Uninstall Phawx ON", .type = CT_ACTION, .page = PG_SETTINGS, .set = act_uninstall,
      .desc = L"Put back everything that Phawx ON changed, and no longer start it with Windows? It closes. "
              L"Its folder stays, with your settings and profiles, until you delete it.",
      .flags = CF_NOSAVE | CF_NOPIN | CF_DANGER, .order = 32 },
};

int ph_advanced(void) { return advanced; }

void app_quit(void)
{
    if (g_main) DestroyWindow(g_main);
}

/* The new instance waits on the single-instance mutex until this one has exited
   and restored the hardware. The quit is posted so it happens after the control
   that asked for it has finished. */
static int relaunch(const wchar_t *how)
{
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 16];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!len || len >= MAX_PATH || !g_main) return -1;
    ph_swprintf(cmd, PH_ARRAY(cmd), L"\"%s\" %s", exe, how);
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

int app_restart(void) { return relaunch(L"/restart"); }

/* Restore everything that must not outlive the process. Runs once, from
   WM_ENDSESSION or the end of wWinMain. g_main is cleared first so AutoTDP does not
   record itself as switched off. */
static void app_cleanup(void)
{
    if (InterlockedExchange(&cleaned, 1)) return;
    HWND m = g_main;
    testclk_abort(0);
    fans_stop();                       /* before the backends hand the fans back */
    if (m) {
        KillTimer(m, TM_SAVE);
        KillTimer(m, TM_PROFILE);
        KillTimer(m, TM_TRAY);
        KillTimer(m, TM_FANS);
        KillTimer(m, TM_CHECK);
        KillTimer(m, TM_BAG);
        KillTimer(m, TM_DEVICES);
        hotkeys_stop();
    }
    if (fg_hook) { UnhookWinEvent(fg_hook); fg_hook = NULL; }
    if (sleep_note) { UnregisterSuspendResumeNotification(sleep_note); sleep_note = NULL; }
    game_track(0);
    ui_mode_revert();
    ui_show(0);
    display_follow(0);      /* the user's own refresh rate again */
    g_main = NULL;
    autotdp_stop();
    fps_stop();
    input_shutdown();
    app_save();
    for (int i = 0; i < 10 && cfg_flush(); i++) Sleep(100);     /* else it lies beside phawx.ini for the next start */
    hwinfo_off();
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
    testclk_crash();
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

/* the row can be held back to the default combo only when there is another one */
static void combo_sync(void)
{
    ph_ctl *c = ph_ctl_find("app.combo");
    if (c) c->active = input_combo() != 0;
}

/* reading the pad takes nothing away from the game: said once */
static void pad_hint(void)
{
    if (!ui_visible() || cfg_get_int("global", "app.padhint", 0)) return;
    cfg_set_int("global", "app.padhint", 1);
    ui_toast(L"The game still sees the controller");
}

/* Awake again: what the chip may have dropped is written anew, whether it did or not */
static int asleep;
static void woke(int what)
{
    static uint64_t last;
    if (!asleep && last && ph_ms() - last <= 3000) { if (what == PBT_APMRESUMEAUTOMATIC) wake_slept(); return; }
    asleep = 0;
    last = ph_ms();
    wake_event(what);
    uv_slept();
    ph_backends_resume();
    /* plugged in or out while asleep */
    int ac = platform_on_ac();
    if (ac != g_plat.on_ac) { g_plat.on_ac = ac; cfg_dc_power(!ac); }
    apply_all();
    autotdp_resume();
    SetTimer(g_main, TM_CHECK, FIRMWARE_MS, NULL);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PH_TRAY:
        switch (LOWORD(l)) {
        case NIN_SELECT:
        case NIN_KEYSELECT: if (!testclk_open()) ui_toggle(); break;
        case WM_CONTEXTMENU: if (!testclk_running() || testclk_cycling()) tray_menu((short)LOWORD(w), (short)HIWORD(w)); break;
        }
        return 0;
    case WM_PH_TOGGLE:
        if (testclk_open()) return 0;
        ui_toggle();
        if (w == TOGGLE_PAD) pad_hint();
        return 0;
    case WM_PH_NAV: if (testclk_open()) testclk_nav((int)w); else ui_nav((int)w); return 0;
    case WM_PH_HOLD: ui_hold((int)w, (int)l); return 0;
    case WM_PH_REFRESH: combo_sync(); ui_refresh(); app_tray_update(); return 0;
    case WM_PH_UPDATE: plugins_update((void *)w, (void *)l); return 0;
    case WM_HOTKEY:
        if (testclk_open()) return 0;
        hotkeys_fire((int)w);
        return 0;
    case WM_PH_PAD: if (!testclk_open()) hotkeys_pad((int)w); return 0;
    case WM_PH_PICKED:
        if (!l) return 0;
        if (!testclk_open()) picked((int)w, (const wchar_t *)l);
        ph_free((void *)l);
        return 0;
    case WM_INPUT: input_on_rawinput(h, l); return DefWindowProcW(h, m, w, l);
    case WM_INPUT_DEVICE_CHANGE: input_on_devchange(); return 0;
    case WM_PH_DIRTY: SetTimer(h, TM_SAVE, 2000, NULL); return 0;
    case WM_TIMER:
        if (w == TM_SAVE) {
            if (testclk_running() && !testclk_cycling()) return 0;      /* the TDP in force then is the test's */
            if (ui_mode_trial()) return 0;      /* nothing is saved before "Keep this mode?" is answered */
            KillTimer(h, TM_SAVE);
            app_save();
            save_again();
        }
        else if (w == TM_TRAY) { KillTimer(h, TM_TRAY); tray_add(); }
        else if (w == TM_PROFILE) { KillTimer(h, TM_PROFILE); profile_check(); }
        else if (w == TM_FANS) fans_tick();
        else if (w == TM_HOTKEY) hotkeys_tick();
        else if (w == TM_HWINFO) hwinfo_tick();
        else if (w >= TM_WATCH && w <= TM_WATCH + WT_PLAN) ph_watch_tick((int)w - TM_WATCH);
        else if (w == TM_SCREENS) {
            static int tries;
            KillTimer(h, TM_SCREENS);
            if (cleaned) return 0;
            if (radeon_display_screens() && ++tries < 4) SetTimer(h, TM_SCREENS, 5000, NULL);
            else tries = 0;
            intel_display_screens(cur_profile);
            ui_refresh();
        }
        else if (w == TM_DISPLAY) { KillTimer(h, TM_DISPLAY); return wndproc(h, WM_DISPLAYCHANGE, 0, 0); }
        else if (w == TM_CHECK) { KillTimer(h, TM_CHECK); ph_backends_tick(); }
        else if (w == TM_BAG) wake_tick();
        else if (w == TM_DEVICES) { KillTimer(h, TM_DEVICES); if (!cleaned) sleep_devices(); }
        else input_on_timer();
        return 0;
    case WM_PH_SLEEP:
        if (!cleaned && sleep_msg((int)w)) woke(asleep ? PBT_APMRESUMEAUTOMATIC : 0);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (w == WTS_SESSION_UNLOCK || w == WTS_SESSION_LOGON) wake_user();
        return 0;
    case WM_DEVICECHANGE:
        if (w == DBT_DEVNODES_CHANGED && !cleaned) SetTimer(h, TM_DEVICES, 2000, NULL);     /* it comes many times in a row */
        return TRUE;
    case WM_POWERBROADCAST:
        if (cleaned) return TRUE;       /* logging off: everything is back already */
        /* A PC with the old kind of sleep may send each of these twice, by itself and because they were asked for */
        if (w == PBT_APMSUSPEND) {
            static uint64_t at;
            if (asleep && ph_ms() - at < 3000) return TRUE;
            asleep = 1;
            at = ph_ms();
            /* marked as asleep now: a message about the screens may come before the one about waking up */
            uv_check();
            testclk_abort(1);
            uv_slept();
            fans_sleep();
            wake_event((int)w);
        } else if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) woke((int)w);
        else if (w == PBT_APMPOWERSTATUSCHANGE) {
            int ac = platform_on_ac();
            if (ac != g_plat.on_ac) {
                testclk_abort(0);
                g_plat.on_ac = ac;
                cfg_dc_power(!ac);      /* the other set of values, if any differ */
                apply_all();
                SetTimer(h, TM_CHECK, FIRMWARE_MS, NULL);
                ui_refresh();
            }
        }
        return TRUE;
    case WM_DISPLAYCHANGE:
        uv_check();                     /* a graphics driver that was reset sends this too */
        uv_log_soon();
        /* the limits in force are the test's: nothing is saved or put in force before it is over */
        if (testclk_running() && !testclk_cycling()) { SetTimer(h, TM_DISPLAY, 2000, NULL); return 0; }
        if (display_changed()) {
            ui_mode_revert();
            app_save();                 /* the old monitor's choices, under its own keys */
            display_use(cur_profile);
            display_follow_again();
        }
        if (display_plugged()) SetTimer(h, TM_SCREENS, 2000, NULL);
        ui_refresh();
        return 0;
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
    uv_start();
    ph_backends_init();
    for (int i = 0, n = ph_ctl_count(); i < n; i++)
        if (ph_ctl_at(i)->active && ph_ctl_at(i)->release) ph_ctl_reset(ph_ctl_at(i));
    ph_backends_shutdown();
    int left = task_set(0);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\PhawxON");
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON");
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\PhawxON.Boot");
    wchar_t m[1400], dev[600];
    int gone = wake_left(dev, PH_ARRAY(dev));       /* read out of the journal at the start, still there */
    ph_swprintf(m, PH_ARRAY(m), L"%s%s%s%s\n\nThis folder has your settings and profiles:\n%s",
                left ? L"The startup task PhawxON could not be removed. Delete it in Windows' Task Scheduler, "
                       L"then delete the PhawxON folder."
                     : L"Phawx ON no longer starts with Windows. You can delete the PhawxON folder now.",
                gone ? L"\n\nThese devices did not get back what they had, most likely because they are not plugged in: " : L"", dev,
                gone ? L".\nWhether one may wake the PC is a box in Windows' Device Manager, on its Power Management page." : L"", cfg_dir());
    MessageBoxW(NULL, m, PH_APPNAME_W, MB_OK | MB_SETFOREGROUND);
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
    /* One per PC as well: another Windows user's copy, behind the sign-in screen, holds the same chip
       and the same journal. At sign-in it may be closing, and there nobody asked for a message */
    int tray = cmd && wcsstr(cmd, L"/tray") != NULL;
    HANDLE pc = CreateMutexW(NULL, TRUE, L"Global\\PhawxON.single");
    if (!pc || GetLastError() == ERROR_ALREADY_EXISTS) {
        DWORD wr = pc ? WaitForSingleObject(pc, tray || restart || remove ? 15000 : 3000) : WAIT_TIMEOUT;
        if (wr != WAIT_OBJECT_0 && wr != WAIT_ABANDONED) {
            if (!tray) MessageBoxW(NULL, L"Phawx ON is already running for another Windows user. Two copies would undo each other's settings.\n\n"
                                         L"Close it there or sign that user out, then start it again.", PH_APPNAME_W, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
            if (pc) CloseHandle(pc);
            if (mtx) { ReleaseMutex(mtx); CloseHandle(mtx); }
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
    if (!g_main) return 1;
    wm_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    if (wm_taskbar) ChangeWindowMessageFilterEx(g_main, wm_taskbar, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_main, WM_PH_TOGGLE, MSGFLT_ALLOW, NULL);

    cfg_dir();
    platform_detect();
    g_plat.on_ac = platform_on_ac();
    if (remove) { uninstall(); return 0; }
    uv_start();
    ph_backends_init();
    uv_register_ctls();
    autotdp_register_ctls();
    testclk_register_ctls();
    ph_register_ctls(app_ctls, PH_ARRAY(app_ctls));
    ph_register_ctls(pf, PF_N);
    hotkeys_register_ctls();
    if (tdp_needs_driver()) ph_register_ctl(&need_driver);
    if (!ph_exe_safe()) ph_register_ctl(&folder_row);
    if (!ph_exe_safe() && ph_exe_fixable()) ph_register_ctl(&secure_row);
    cfg_load();
    int uv_new = uv_cfg_loaded(), test_new = testclk_cfg_loaded();
    int rails_new = autotdp_cfg_loaded();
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
    /* with Modern Standby only a program that asks is told about sleep and waking */
    sleep_note = RegisterSuspendResumeNotification(g_main, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!sleep_note) ph_log("main: no word of sleep and waking (%lu)", GetLastError());
    sleep_start();

    ui_init(hi);
    input_init(g_main);
    combo_sync();
    tray_add();
    hotkeys_start();
    fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, fg_proc, 0, 0,
                              WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetTimer(g_main, TM_PROFILE, 1500, NULL);       /* a game may be in front already */

    if (auto_on) { aon->active = 1; aon->failed = autotdp_start() != 0; }
    if (restart) ui_show_page(PG_PLUGINS);
    else if (cmd && !wcsstr(cmd, L"/tray") && !cfg_get_int("global", "app.silent", 0)) ui_show(1);
    /* One message, after the menu has opened: that hides an earlier one. First what is said only once,
       about the settings file and what 1.7.0 had set and this version does not go on with */
    static const wchar_t *const found[] = { [CFG_COPY] = L"phawx.ini was damaged. A copy is used",
        [CFG_DAMAGED] = L"phawx.ini was damaged: check your settings", [CFG_IN_USE] = L"phawx.ini is in use: changes are not saved" };
    if (cfg_found() >= CFG_COPY) ui_toast(found[cfg_found()]);
    else if (cfg_odd()) ui_toast(L"Undervolt off: its number in phawx.ini is wrong");
    else if (uv_new == 2) ui_toast(L"Undervolt off: it was not set everywhere");
    else if (uv_new) ui_toast(test_new ? L"One undervolt for all now. Test clocks again" :
                                    L"One undervolt for all games: the smallest");
    else if (test_new) ui_toast(L"Test clocks was wrong before. Run it again");
    else if (rails_new) ui_toast(L"Floors and ceilings are for all games now");
    else if (!report_failed() && !ph_exe_safe()) ui_toast(ph_exe_fixable() ? L"Unsafe folder: see Settings" : L"Extract the zip into Program Files");
    app_tray_update();
    autostart_check();
    cfg_backup();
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
    if (pc) { ReleaseMutex(pc); CloseHandle(pc); }
    if (mtx) { ReleaseMutex(mtx); CloseHandle(mtx); }
    return 0;
}
