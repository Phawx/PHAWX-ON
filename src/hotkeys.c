#include "phawx.h"

/* TDP presets, hotkeys the user picks, the refresh rate that follows the FPS target, and the
   TDP as a sensor for HWiNFO.

   A preset is a TDP value with a name: choosing one sets the TDP row, in the set of values the
   menu shows. It is never in force itself, so the slider, the battery values and the game
   profiles know nothing of presets.

   The keys are read while they are held after a click on the row, not with a keyboard hook:
   a hook in an elevated program slows every key press of the whole desktop. */

/* ---------- presets ---------- */

#define NP 3
static ph_ctl pre[NP + 2];                      /* the Quick row, a header, the three values */
static wchar_t pre_txt[NP][16];
static const wchar_t *pre_ch[NP + 2];

static ph_ctl *value(int i) { return &pre[2 + i]; }

static void name_presets(void)
{
    for (int i = 0; i < NP; i++) fmt_watts_mw(NULL, value(i)->val, pre_txt[i], PH_ARRAY(pre_txt[i]));
}

/* the TDP in the plugged-in (0) or the battery set (1) */
static int tdp_in(int set, int32_t *v)
{
    ph_ctl *t = ph_tdp_ctl();
    if (!t) return -1;
    if (cfg_dc_get(t, set, v)) return 0;
    /* at Default there: only the hardware knows, and only for the set in force */
    return t->get && (!t->dc || set == cfg_dc_in()) ? t->get(t, v) : -1;
}

static int preset_get(ph_ctl *c, int32_t *o)
{
    int32_t v;
    (void)c;
    *o = NP;
    if (tdp_in(ui_set(), &v)) return 0;
    for (int i = 0; i < NP; i++) if ((v + 500) / 1000 == (value(i)->val + 500) / 1000) *o = i;
    return 0;
}

/* changes a row as the menu would: in the set of values that it shows, or that is in force */
static int edit(ph_ctl *c, int32_t v)
{
    int r = cfg_dc_edit(c, ui_set(), v);
    if (r) return r;
    cfg_mark_dirty();
    ui_refresh();
    return 0;
}

/* 0 = done; else why not, in a toast */
static int preset_use(int i)
{
    ph_ctl *t = ph_tdp_ctl();
    if (i < 0 || i >= NP) return 0;
    if (!t || (t->flags & CF_HIDDEN)) { ui_toast(L"No TDP control on this device"); return -1; }
    if (autotdp_owns(t)) { ui_toast(L"AutoTDP is managing the TDP"); return -1; }
    int32_t v = PH_CLAMP(value(i)->val, t->min, t->max);
    /* the question was answered when the preset was set this high */
    if (cfg_ask(t, v)) {
        if (!value(i)->active) { ui_toast(L"Set the TDP this high in the menu first"); return -1; }
        cfg_ask_yes(t);
    }
    if (edit(t, v)) { ui_refused(t); return -1; }
    return 0;
}

static int preset_set(ph_ctl *c, int32_t v) { (void)c; return preset_use(v); }
static int value_set(ph_ctl *c, int32_t v) { c->val = v; name_presets(); return 0; }

static void presets_register(void)
{
    static const wchar_t *const nm[NP] = { L"Low TDP preset", L"Medium TDP preset", L"High TDP preset" };
    static const char *const key[NP] = { "tdp.p1", "tdp.p2", "tdp.p3" };
    static const int32_t def[NP] = { 8000, 12000, 17000 };     /* for a handheld's battery */
    const ph_ctl *t = ph_tdp_ctl();
    if (!t) return;
    for (int i = 0; i < NP; i++) {
        pre_ch[i] = pre_txt[i];
        *value(i) = (ph_ctl){ .key = key[i], .label = nm[i], .type = CT_SLIDER, .page = PG_CPU, .order = 109,
                              .min = t->min, .max = t->max, .step = 1000, .unit = L"W", .fmt = fmt_watts_mw, .set = value_set };
        value(i)->ask = t->ask;
        value(i)->def = value(i)->val = PH_CLAMP(t->ask > 0 && def[i] > t->ask ? t->ask : def[i], t->min, t->max);
    }
    pre_ch[NP] = L"Other";
    name_presets();
    /* shows which preset the TDP is now, and is never in force itself (ph_ctl.acts) */
    pre[0] = (ph_ctl){ .key = "tdp.preset", .label = L"TDP preset", .type = CT_CHOICE, .page = PG_QUICK, .order = 22, .flags = CF_NOSAVE,
                       .def = NP, .val = NP, .acts = 1, .choices = pre_ch, .get = preset_get, .set = preset_set };
    pre[1] = (ph_ctl){ .label = L"TDP presets", .type = CT_HEADER, .page = PG_CPU, .order = 109 };     /* after every power limit */
    ph_register_ctls(pre, PH_ARRAY(pre));
}

/* ---------- what a hotkey can do: 0 = done ---------- */

static int32_t val_of(const ph_ctl *c)
{
    int32_t v;
    cfg_dc_get(c, ui_set(), &v);
    return v;
}

/* the open menu shows the other set of values: the change waits for the charger to come or go */
static const wchar_t *when(void) { return ui_set() == cfg_dc_in() ? L"" : ui_set() ? L" on battery" : L" plugged in"; }

/* "20 W, held at 12 W on battery": a TDP that is above the cap for the battery */
void hotkeys_tdp_text(const ph_ctl *t, int32_t v, wchar_t *b, int n)
{
    wchar_t w[32], cw[32];
    const ph_ctl *cap = ph_ctl_find("cpu.dcmax");
    fmt_watts_mw(NULL, v, w, PH_ARRAY(w));
    if (!ui_set() || !cap || !cap->active || (cap->flags & CF_HIDDEN) || cap->val >= v || lstrcmpA(t->key, "cpu.tdp")) { ph_swprintf(b, n, L"%s%s", w, when()); return; }
    fmt_watts_mw(NULL, cap->val, cw, PH_ARRAY(cw));
    ph_swprintf(b, n, L"%s%s, held at %s%s", w, when(), cw, *when() ? L"" : L" on battery");
}

static void toast_row(const ph_ctl *c)
{
    wchar_t v[48] = L"", m[128];
    int32_t x = val_of(c);
    if (c->type == CT_CHOICE && c->choices) {
        int n = 0;
        while (c->choices[n]) n++;
        if (x >= 0 && x < n) lstrcpynW(v, c->choices[x], PH_ARRAY(v));
    } else if (c->fmt) c->fmt(c, x, v, PH_ARRAY(v));
    else lstrcpynW(v, x ? L"On" : L"Off", PH_ARRAY(v));
    ph_swprintf(m, PH_ARRAY(m), L"%s: %s%s", c->label, v, cfg_dc_able(c) ? when() : L"");
    ui_toast(m);
}

/* the value of a row now: the user's, else the hardware's */
static int32_t now_of(ph_ctl *c)
{
    int32_t v;
    if (!cfg_dc_get(c, ui_set(), &v) && c->get && c->get(c, &v)) v = c->val;
    return v;
}

/* the next choice of a row, from what it holds now */
static int next_of(const char *key, const wchar_t *none)
{
    ph_ctl *c = ph_ctl_find(key);
    int n = 0;
    if (!c || (c->flags & CF_HIDDEN) || !c->set) { ui_toast(none); return -1; }
    if (autotdp_owns(c)) { ui_toast(L"AutoTDP is managing this"); return -1; }
    if (c->type == CT_TOGGLE) n = 2;
    else while (c->choices && c->choices[n]) n++;
    if (n < 2) { ui_toast(none); return -1; }
    if (edit(c, (now_of(c) + 1) % n)) { ui_refused(c); return -1; }
    toast_row(c);
    return 0;
}

static int do_auto(void)
{
    ph_ctl *c = ph_ctl_find("auto.on");
    wchar_t m[64];
    if (!c) return -1;
    int now = ui_set() == cfg_dc_in(), on = !(now ? autotdp_running() : val_of(c));
    if (edit(c, on)) return -1;                             /* it has said why */
    if (now) on = autotdp_running();
    ph_swprintf(m, PH_ARRAY(m), L"AutoTDP: %s%s", on ? L"On" : L"Off", when());
    ui_toast(m);
    return 0;
}

static int use_preset(int i)
{
    wchar_t v[64], m[96];
    if (preset_use(i)) return -1;
    hotkeys_tdp_text(ph_tdp_ctl(), val_of(ph_tdp_ctl()), v, PH_ARRAY(v));
    ph_swprintf(m, PH_ARRAY(m), L"TDP: %s", v);
    ui_toast(m);
    return 0;
}

static int do_preset(void)
{
    int32_t i;
    if (!ph_tdp_ctl()) { ui_toast(L"No TDP control on this device"); return -1; }
    preset_get(NULL, &i);
    /* from a value of its own: to the next higher one */
    if (i == NP) {
        int32_t v = 0;
        tdp_in(ui_set(), &v);
        for (i = 0; i < NP - 1 && value(i)->val <= v; i++) { }
        if (value(i)->val <= v) i = 0;
    } else i = (i + 1) % NP;
    return use_preset(i);
}

static int do_p1(void) { return use_preset(0); }
static int do_p2(void) { return use_preset(1); }
static int do_p3(void) { return use_preset(2); }

static int last_choice(const ph_ctl *c)
{
    int n = 0;
    while (c->choices[n + 1]) n++;
    return n;
}

/* what a choice of the target row stands for: a number of its own, -1 = Custom, 0 = from the refresh rate */
static int target_of(const ph_ctl *t, int32_t i)
{
    int v = 0;
    if (i < 0 || i > last_choice(t)) return 0;
    for (const wchar_t *s = t->choices[i]; *s >= L'0' && *s <= L'9'; s++) v = v * 10 + (*s - L'0');
    return v ? v : !lstrcmpW(t->choices[i], L"Custom") ? -1 : 0;
}

/* 30, 40, 60, then the refresh rate */
static int do_target(void)
{
    static const int fps[] = { 30, 40, 60 };
    ph_ctl *t = ph_ctl_find("auto.target"), *f = ph_ctl_find("auto.fps");
    wchar_t m[64];
    if (!t || !f) return -1;
    /* from the lowest where nobody picked one yet */
    int i = 0, now = t->active || t->dc ? target_of(t, val_of(t)) : 0;
    if (now < 0) now = val_of(f);
    if (now) {
        while (i < PH_ARRAY(fps) && fps[i] <= now) i++;
        if (i == PH_ARRAY(fps)) {
            edit(t, 0);
            ph_swprintf(m, PH_ARRAY(m), L"AutoTDP target: refresh rate%s", when());
            ui_toast(m);
            return 0;
        }
    }
    int32_t k = 0;
    while (k < last_choice(t) && target_of(t, k) != fps[i]) k++;
    edit(t, k);
    if (target_of(t, k) < 0) edit(f, fps[i]);
    ph_swprintf(m, PH_ARRAY(m), L"AutoTDP target: %d FPS%s", fps[i], when());
    ui_toast(m);
    return 0;
}

/* A mode this monitor has not shown before goes through the menu, which asks "Keep this
   mode?" and goes back by itself without an answer. */
static int do_rate(void)
{
    ph_ctl *c = ph_ctl_find("display.refresh");
    int n = 0;
    while (c && c->choices && c->choices[n]) n++;
    if (n < 2 || (c->flags & CF_HIDDEN)) { ui_toast(L"Only one refresh rate here"); return -1; }
    if (c->lent) { ui_toast(L"The screen follows the FPS target"); return -1; }
    int r = ui_change(c, (now_of(c) + 1) % n);
    if (!r) toast_row(c);
    return r < 0 ? -1 : 0;
}
static int do_mode(void) { return next_of("power.mode", L"No power modes here"); }
static int do_fan(void) { return next_of("dev.fanmode", L"No fan control here"); }
static int do_profiles(void) { return next_of("app.profiles", L""); }

static int do_menu(void) { ui_toggle(); return 0; }
static int do_tdpup(void) { return app_step(0, 1); }
static int do_tdpdn(void) { return app_step(0, -1); }
static int do_gpuup(void) { return app_step(1, 1); }
static int do_gpudn(void) { return app_step(1, -1); }

/* ---------- the user's own programs ---------- */

#define NPROG 2
static ph_ctl prog[NPROG];
static const char *const prog_key[NPROG] = { "hk.file1", "hk.file2" };

static int prog_path(int i, wchar_t *w, int n)
{
    char a[MAX_PATH * 3];
    return cfg_get_str("global", prog_key[i], a, sizeof a) && a[0] && MultiByteToWideChar(CP_UTF8, 0, a, -1, w, n) ? 0 : -1;
}

static const wchar_t *base(const wchar_t *p)
{
    const wchar_t *s = p + lstrlenW(p);
    while (s > p && s[-1] != L'\\') s--;
    return s;
}

/* phawx.ini can lie where any program may write to it. That is no way in: ph_run_user starts
   the file with the user's rights, never as administrator. */
static int do_run(int i)
{
    wchar_t p[MAX_PATH], m[MAX_PATH + 32];
    if (prog_path(i, p, PH_ARRAY(p))) {
        ph_swprintf(m, PH_ARRAY(m), L"Pick %s in Settings first", i ? L"program 2" : L"program 1");
        ui_toast(m);
        return -1;
    }
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)) {
        ph_swprintf(m, PH_ARRAY(m), L"Not found: %s", base(p));
        ui_toast(m);
        return -1;
    }
    return ph_run_user(p);
}
static int do_run1(void) { return do_run(0); }
static int do_run2(void) { return do_run(1); }

static int prog_pick(ph_ctl *c, int32_t v)
{
    (void)v;
    ph_pick_file(PICK_PROGRAM + c->arg, L"The program, batch file or shortcut that the hotkey starts", L"*.exe;*.bat;*.cmd;*.ahk;*.lnk");
    return 0;
}

void hotkeys_picked(int i, const wchar_t *path)
{
    char a[MAX_PATH * 3];
    if (i < 0 || i >= NPROG) return;
    int n = path ? lstrlenW(path) : 0;
    if (n > 4 && !lstrcmpiW(path + n - 4, L".ps1")) { ui_toast(L"PowerShell needs a .bat or a shortcut"); return; }
    if (path && !WideCharToMultiByte(CP_UTF8, 0, path, -1, a, sizeof a, NULL, NULL)) return;
    cfg_set_str("global", prog_key[i], path ? a : NULL);
    prog[i].active = path != NULL;
    ui_refresh();
}

static void prog_rel(ph_ctl *c) { hotkeys_picked(c->arg, NULL); }

static void prog_fmt(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    wchar_t p[MAX_PATH];
    (void)v;
    lstrcpynW(b, prog_path(c->arg, p, PH_ARRAY(p)) ? L"None" : base(p), n);
}

/* ---------- the rows ---------- */

#define CA (MOD_CONTROL | MOD_ALT)
#define HK(mod, vk) ((mod) << 8 | (vk))

/* WM_HOTKEY ids; the ones from 2 to 5 have the switch "TDP and GPU hotkeys" */
typedef struct { const char *key; const wchar_t *label; int (*run)(void); uint8_t id; uint16_t def; } act;
static const act acts[] = {
    { "hk.menu", L"Open the menu", do_menu, 1, HK(CA, 'P') },
    { "hk.tdpup", L"TDP up", do_tdpup, 2, HK(CA, VK_UP) },
    { "hk.tdpdn", L"TDP down", do_tdpdn, 3, HK(CA, VK_DOWN) },
    { "hk.gpuup", L"GPU max clock up", do_gpuup, 4, HK(CA | MOD_SHIFT, VK_UP) },
    { "hk.gpudn", L"GPU max clock down", do_gpudn, 5, HK(CA | MOD_SHIFT, VK_DOWN) },
    { "hk.auto", L"AutoTDP on or off", do_auto, 10 },      { "hk.target", L"Next FPS target", do_target, 11 },
    { "hk.preset", L"Next TDP preset", do_preset, 12 },    { "hk.p1", L"Low TDP preset", do_p1, 13 },
    { "hk.p2", L"Medium TDP preset", do_p2, 14 },          { "hk.p3", L"High TDP preset", do_p3, 15 },
    { "hk.rate", L"Next refresh rate", do_rate, 16 },      { "hk.mode", L"Next power mode", do_mode, 17 },
    { "hk.fan", L"Next fan mode", do_fan, 18 },            { "hk.profiles", L"Per-game profiles", do_profiles, 19 },
    { "hk.run1", L"Start program 1", do_run1, 20 },        { "hk.run2", L"Start program 2", do_run2, 21 },
};
#define NA PH_ARRAY(acts)
#define MENU 0
typedef char acts_fit[NA <= INPUT_ACTS ? 1 : -1];

static ph_ctl rows[NA + 1];
static int keys[NA];                                        /* MOD_* << 8 | virtual key; 0 = none */
static uint32_t pads[NA];                                   /* gamepad buttons (input.c); 0 = none */
static uint8_t taken[NA];
static int steps_on = 1;
static int waiting = -1;                                    /* the row that waits for keys */
static uint64_t wait_end;
static int told, warned, let_go;                            /* the key that was warned of, and that it was released since */

/* a key without Ctrl, Alt or Win would be gone for every other program, except the ones that
   no program expects: handhelds put them on their back buttons */
static int alone_ok(int vk) { return vk >= VK_F13 && vk <= VK_F24; }

/* The device's own keys, which many handhelds and tablets have and little else: allowed alone too, after a
   warning, since such a key then does nothing else. The names are Windows' where it has one. */
static const struct { uint8_t vk; const wchar_t *name; } own_key[] = {
    { VK_VOLUME_MUTE, L"Mute" }, { VK_VOLUME_DOWN, L"Volume down" }, { VK_VOLUME_UP, L"Volume up" },
    { VK_MEDIA_NEXT_TRACK, L"Next track" }, { VK_MEDIA_PREV_TRACK, L"Previous track" }, { VK_MEDIA_STOP, L"Stop key" },
    { VK_MEDIA_PLAY_PAUSE, L"Play/pause" }, { VK_LAUNCH_MAIL, L"Mail key" }, { VK_LAUNCH_MEDIA_SELECT, L"Media key" },
    { VK_LAUNCH_APP1, L"App key 1" }, { VK_LAUNCH_APP2, L"App key 2" }, { VK_BROWSER_HOME, L"Browser key" },
    { VK_BROWSER_SEARCH, L"Search key" }, { VK_BROWSER_FAVORITES, L"Favorites key" },
    { VK_INSERT, NULL }, { VK_PAUSE, L"Pause" }, { VK_SCROLL, NULL },
};
static int own_of(int vk)
{
    for (int i = 0; i < PH_ARRAY(own_key); i++) if (own_key[i].vk == vk) return i;
    return -1;
}

static int valid(int k)
{
    int vk = k & 0xFF, mod = k >> 8;
    if (vk < 8 || (mod & ~(MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN))) return 0;
    return alone_ok(vk) || own_of(vk) >= 0 || (mod & (MOD_ALT | MOD_CONTROL | MOD_WIN));
}

static int off(int i) { return !steps_on && acts[i].id >= 2 && acts[i].id <= 5; }

/* the action, other than i, that has these keys; -1 = none */
static int owner_of(int k, int i)
{
    for (int j = 0; k && j < NA; j++) if (j != i && keys[j] == k && !off(j)) return j;
    return -1;
}

static int sub_keys(const ph_ctl *c, wchar_t *b, int n);

static void set_keys(int i, int k)
{
    if (!g_main) return;
    UnregisterHotKey(g_main, acts[i].id);
    taken[i] = 0;
    keys[i] = valid(k) ? k : 0;
    if (keys[i] && !off(i) && !RegisterHotKey(g_main, acts[i].id, (UINT)(k >> 8) | MOD_NOREPEAT, (UINT)(k & 0xFF))) {
        ph_log("hotkey %s is taken (%lu)", acts[i].key, GetLastError());
        taken[i] = 1;
    }
    input_set_action(i, off(i) ? 0 : pads[i]);
    rows[1 + i].active = keys[i] != acts[i].def || pads[i];
    rows[1 + i].sub = taken[i] || pads[i] ? sub_keys : NULL;
}

static void key_name(int k, wchar_t *b, int n)
{
    int vk = k & 0xFF, mod = k >> 8;
    wchar_t v[32] = L"";
    if (!k) { lstrcpynW(b, L"None", n); return; }
    int own = own_of(vk);
    if (own >= 0 && own_key[own].name) lstrcpynW(v, own_key[own].name, PH_ARRAY(v));
    else if (vk >= VK_F1 && vk <= VK_F24) ph_swprintf(v, PH_ARRAY(v), L"F%d", vk - VK_F1 + 1);
    else {
        UINT sc = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
        LONG ext = (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE ? 1 << 24 : 0;
        if (!sc || !GetKeyNameTextW((LONG)(sc << 16) | ext, v, PH_ARRAY(v))) ph_swprintf(v, PH_ARRAY(v), L"key %d", vk);
    }
    ph_swprintf(b, n, L"%s%s%s%s%s", mod & MOD_CONTROL ? L"Ctrl+" : L"", mod & MOD_ALT ? L"Alt+" : L"", mod & MOD_SHIFT ? L"Shift+" : L"",
                mod & MOD_WIN ? L"Win+" : L"", v);
}

const wchar_t *hotkeys_menu(void)
{
    static wchar_t nm[64];
    if (!keys[MENU] || taken[MENU]) return NULL;
    key_name(keys[MENU], nm, PH_ARRAY(nm));
    return nm;
}

static int down(int vk) { return GetAsyncKeyState(vk) < 0; }

static int act_keys(ph_ctl *c, int32_t v)
{
    (void)v;
    waiting = c->arg;
    wait_end = ph_ms() + 8000;
    told = warned = 0;
    for (int i = 0; i < NA; i++) if (keys[i]) UnregisterHotKey(g_main, acts[i].id);     /* so that they reach this */
    SetTimer(g_main, TM_HOTKEY, 30, NULL);
    if (waiting != MENU) input_capture_combo(waiting);      /* the menu's buttons have a row of their own */
    ui_toast(waiting != MENU && input_has_pad() ? L"Press keys, a volume or media key, or Back, Start or Guide with a button" :
             L"Press the new keys, like Ctrl+Alt+1, or a volume or media key");
    return 0;
}

/* a combination that is the action's own again has no line in the file */
static void store(int i)
{
    char k[24];
    if (keys[i] == acts[i].def) cfg_set_str("global", acts[i].key, NULL);
    else cfg_set_int("global", acts[i].key, keys[i]);
    ph_snprintf(k, sizeof k, "pad%s", acts[i].key + 2);
    if (pads[i]) cfg_set_int("global", k, (int)pads[i]);
    else cfg_set_str("global", k, NULL);
}

static void rel_keys(ph_ctl *c)
{
    int i = c->arg, own = owner_of(acts[i].def, i);
    pads[i] = 0;
    set_keys(i, own < 0 ? acts[i].def : 0);
    store(i);
    /* an action whose own keys were in use here has them again */
    for (int j = 0; j < NA; j++)
        if (!keys[j] && acts[j].def && owner_of(acts[j].def, j) < 0) { set_keys(j, acts[j].def); store(j); }
}

static void stop_waiting(void)
{
    waiting = -1;
    KillTimer(g_main, TM_HOTKEY);
    input_capture_end();
    for (int i = 0; i < NA; i++) set_keys(i, keys[i]);
    ui_refresh();
}

/* the new keys of row i, unless they would do nothing or two things */
static void take_keys(int i, int k)
{
    wchar_t nm[64], m[160];
    int own = owner_of(k, i), old = keys[i];
    stop_waiting();
    key_name(k, nm, PH_ARRAY(nm));
    if (own >= 0) ph_swprintf(m, PH_ARRAY(m), L"Already used for: %s", acts[own].label);
    else {
        set_keys(i, k);
        if (taken[i]) {
            set_keys(i, old);
            ph_swprintf(m, PH_ARRAY(m), L"Another program uses %s", nm);
        } else {
            store(i);
            ph_swprintf(m, PH_ARRAY(m), L"%s: %s", acts[i].label, nm);
        }
    }
    ui_refresh();
    ui_toast(m);
}

void hotkeys_tick(void)
{
    if (waiting < 0) return;
    if (ph_ms() > wait_end || down(VK_ESCAPE) || !ui_visible()) { stop_waiting(); return; }
    int mod = (down(VK_CONTROL) ? MOD_CONTROL : 0) | (down(VK_MENU) ? MOD_ALT : 0) | (down(VK_SHIFT) ? MOD_SHIFT : 0) |
              (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0);
    if (warned && !down(warned)) let_go = 1;
    for (int vk = VK_BACK; vk < 0xFF; vk++) {
        if ((vk >= VK_SHIFT && vk <= VK_MENU) || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN || vk == VK_RWIN ||
            vk == VK_CAPITAL || !down(vk)) continue;
        int k = mod << 8 | vk;
        if (valid(k)) {
            if (own_of(vk) < 0 || (mod & (MOD_ALT | MOD_CONTROL | MOD_WIN)) || (vk == warned && let_go)) { take_keys(waiting, k); return; }
            if (vk == warned) continue;
            wchar_t nm[48], m[128];
            warned = vk;
            let_go = 0;
            wait_end = ph_ms() + 8000;
            key_name(k, nm, PH_ARRAY(nm));
            ph_swprintf(m, PH_ARRAY(m), L"%s then does nothing else. Press it again to use it", nm);
            ui_toast(m);
            return;
        }
        if (!told && ((vk >= '0' && vk <= 'Z') || (vk >= VK_F1 && vk <= VK_F12))) { told = 1; ui_toast(L"Add Ctrl, Alt or Win to it"); }
    }
}

/* ---------- gamepad combinations ----------
   Reading a pad takes nothing away from the game, so only combinations count that a game does
   not expect: Back, Start or Guide held with another button (input_combo_ok). None is set at first. */

const wchar_t *hotkeys_pad_of(uint32_t mask, int act)
{
    for (int i = 0; i < NA; i++) {
        uint32_t m = pads[i];
        if (!m || i == act || off(i)) continue;
        /* one inside another would start on the way to it; the menu waits for the release instead */
        if ((mask & m) == m || (act >= 0 && (mask & m) == mask)) return acts[i].label;
    }
    return NULL;
}

int hotkeys_pad_set(int i, uint32_t mask)
{
    wchar_t nm[96], m[192];
    const wchar_t *own = hotkeys_pad_of(mask, i);
    if (i < 0 || i >= NA || i != waiting) return 0;
    if (!input_combo_ok(mask)) { ui_toast(L"Hold Back, Start or Guide with another button"); wait_end = ph_ms() + 8000; return -1; }
    combo_to_text(mask, nm, PH_ARRAY(nm));
    if (own || input_combo_has(mask)) {
        ph_swprintf(m, PH_ARRAY(m), L"Already used for: %s", own ? own : acts[MENU].label);
        ui_toast(m);
        wait_end = ph_ms() + 8000;
        return -1;
    }
    pads[i] = mask;
    stop_waiting();
    store(i);
    ph_swprintf(m, PH_ARRAY(m), L"%s: %s", acts[i].label, nm);
    ui_toast(m);
    return 0;
}

/* ---------- running them ---------- */

static int32_t sound;
static int set_sound(ph_ctl *c, int32_t v) { (void)c; sound = v; return 0; }

/* Over a game that has the screen to itself no toast can be seen: Windows' own sounds say it. */
static void run(int i)
{
    if (i < 0 || i >= NA || off(i)) return;
    int r = acts[i].run();
    if (sound && i != MENU) MessageBeep(r ? MB_ICONHAND : MB_OK);
}

void hotkeys_fire(int id)
{
    for (int i = 0; i < NA; i++) if (acts[i].id == id) { run(i); return; }
}

void hotkeys_pad(int i) { run(i); }

static void fmt_keys(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)v;
    if (waiting == c->arg) lstrcpynW(b, L"Press...", n);
    else key_name(keys[c->arg], b, n);
}

static int sub_keys(const ph_ctl *c, wchar_t *b, int n)
{
    int i = c->arg, own = owner_of(keys[i], i);
    b[0] = 0;
    if (taken[i]) {
        if (own >= 0) ph_swprintf(b, n, L"Also the key for: %s", acts[own].label);
        else lstrcpynW(b, L"Taken by another app", n);
        return TONE_BAD;
    }
    if (pads[i]) {
        wchar_t t[96];
        combo_to_text(pads[i], t, PH_ARRAY(t));
        ph_swprintf(b, n, L"%s on a gamepad, the game sees it too", t);
    }
    return TONE_DIM;
}

void hotkeys_steps(int on)
{
    steps_on = on != 0;
    for (int i = 0; i < NA; i++) {
        if (acts[i].id < 2 || acts[i].id > 5) continue;
        rows[1 + i].flags = (uint16_t)(steps_on ? rows[1 + i].flags & ~CF_HIDDEN : rows[1 + i].flags | CF_HIDDEN);
        set_keys(i, keys[i]);
    }
}

/* after cfg_load, once the main window is there */
void hotkeys_start(void)
{
    char k[24];
    wchar_t p[MAX_PATH];
    name_presets();
    for (int i = 0; i < NA; i++) {
        keys[i] = cfg_get_int("global", acts[i].key, acts[i].def);
        ph_snprintf(k, sizeof k, "pad%s", acts[i].key + 2);
        pads[i] = (uint32_t)cfg_get_int("global", k, 0);
        if (!input_combo_ok(pads[i])) pads[i] = 0;
    }
    for (int i = 0; i < NA; i++) if (g_main) UnregisterHotKey(g_main, acts[i].id);
    for (int i = 0; i < NA; i++) set_keys(i, keys[i]);
    for (int i = 0; i < NPROG; i++) prog[i].active = !prog_path(i, p, PH_ARRAY(p));
}

void hotkeys_stop(void)
{
    if (!g_main) return;
    KillTimer(g_main, TM_HOTKEY);
    KillTimer(g_main, TM_HWINFO);
    for (int i = 0; i < NA; i++) UnregisterHotKey(g_main, acts[i].id);
}

/* ---------- the screen follows the FPS target ----------
   40 FPS on a 60 Hz screen are shown for one refresh and for two in turn. On 40, 80 or 120 Hz
   every frame stays as long, and the lowest of them needs the least power. The Refresh rate row
   keeps the user's choice and is only lent (ph_ctl.lent): it is not put again meanwhile. */

static int fol_on, fol_fps;

static int hz_of(const wchar_t *s)
{
    int hz = 0;
    for (; *s >= L'0' && *s <= L'9'; s++) hz = hz * 10 + (*s - L'0');
    return hz;
}

/* the place in the row's list, -1 = no rate fits */
static int follow_pick(const ph_ctl *r, int fps)
{
    int best = -1, bd = 2, bhz = 0;
    for (int i = 0; r->choices && r->choices[i]; i++) {
        int hz = hz_of(r->choices[i]), k, d;
        if (!hz || (k = (hz + fps / 2) / fps) < 1) continue;
        d = hz > k * fps ? hz - k * fps : k * fps - hz;
        /* 59 and 119 are how Windows writes 59.94 and 119.88 */
        if (d < bd || (d == bd && d < 2 && hz < bhz)) { best = i; bd = d; bhz = hz; }
    }
    return best;
}

static ph_ctl fol_row;

static void give_back(ph_ctl *r)
{
    r->lent = 0;
    if (r->active) r->failed = r->set(r, r->val) != 0;
    else if (r->release) r->release(r);
}

static void follow(void)
{
    ph_ctl *r = ph_ctl_find("display.refresh"), *t = ph_ctl_find("auto.target");
    int32_t v = -1;
    int to = -1;
    if (!r || !r->set) return;
    fol_row.flags = (uint16_t)(r->flags & CF_HIDDEN ? fol_row.flags | CF_HIDDEN : fol_row.flags & ~CF_HIDDEN);
    /* a target that comes from the refresh rate cannot lead it, except the default one, which is the same at each of its multiples */
    if (fol_on && fol_fps > 0 && !(r->flags & CF_HIDDEN) && t && (target_of(t, t->val) || !(t->active || t->dc))) to = follow_pick(r, fol_fps);
    if (to < 0) {
        if (!r->lent) return;
        give_back(r);
        ui_refresh();
        return;
    }
    if (ui_mode_trial()) return;                            /* its answer comes first */
    if (r->get) r->get(r, &v);
    if (v != to) {
        int was = r->lent;
        ui_mode_note();
        r->lent = 1;
        if (r->set(r, to)) { r->lent = was != 0; return; }
        if (ui_mode_ask(&fol_row) < 0) { give_back(r); return; }
    }
    r->lent = 1;
    ui_refresh();
}

/* would a target in FPS that the user picked let the screen run slower than it does now? */
int display_follow_saves(void)
{
    const ph_ctl *r = ph_ctl_find("display.refresh"), *t = ph_ctl_find("auto.target"), *f = ph_ctl_find("auto.fps");
    int32_t now;
    int fps, to;
    if (!r || (r->flags & CF_HIDDEN) || !r->choices || !r->get || !t || !t->active || !(fps = target_of(t, t->val))) return 0;
    if (fps < 0) fps = f ? f->val : 0;
    if (fps <= 0 || (to = follow_pick(r, fps)) < 0 || r->get((ph_ctl *)r, &now) || now < 0 || now > last_choice(r)) return 0;
    return hz_of(r->choices[to]) < hz_of(r->choices[now]);
}

void display_follow(int fps) { fol_fps = fps; follow(); }
void display_follow_again(void) { follow(); }
void display_follow_back(void) { ph_ctl *r = ph_ctl_find("display.refresh"); if (r && r->lent) give_back(r); }

static int fol_set(ph_ctl *c, int32_t v) { (void)c; fol_on = v; follow(); return 0; }

/* in "Keep this mode?" the rate itself */
static void fol_fmt(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    ph_ctl *r = ph_ctl_find("display.refresh");
    int32_t x;
    if (v && r && r->lent && r->get && !r->get(r, &x)) lstrcpynW(b, r->choices[x], n);
    else fmt_onoff(c, v, b, n);
}

/* why the screen stays as it is, or what it runs at */
static int fol_sub(const ph_ctl *c, wchar_t *b, int n)
{
    ph_ctl *r = ph_ctl_find("display.refresh"), *t = ph_ctl_find("auto.target");
    int32_t v = 0, x;
    cfg_dc_get(c, ui_set(), &v);
    b[0] = 0;
    if (!v) lstrcpynW(b, L"For AutoTDP with a target in FPS", n);
    else if (!autotdp_running()) lstrcpynW(b, L"Waits: turn on AutoTDP", n);
    else if (t && (t->active || t->dc) && !target_of(t, t->val)) lstrcpynW(b, L"Waits: pick a target in FPS", n);
    else if (r && r->lent && r->get && !r->get(r, &x)) ph_swprintf(b, n, L"%s for %d FPS", r->choices[x], fol_fps);
    else if (fol_fps > 0 && r && follow_pick(r, fol_fps) < 0) ph_swprintf(b, n, L"No refresh rate fits %d FPS", fol_fps);
    else lstrcpynW(b, L"Waits for a game", n);
    return TONE_DIM;
}

static ph_ctl fol_row = { .key = "display.follow", .label = L"Screen follows the FPS target", .type = CT_TOGGLE, .page = PG_QUICK, .order = 61,
                          .flags = CF_PROFILE, .set = fol_set, .fmt = fol_fmt, .sub = fol_sub };

/* ---------- HWiNFO ----------
   HWiNFO shows what it finds under this key as sensors of its own. */

#define HWI_APP L"Software\\HWiNFO64"
#define HWI_CUSTOM HWI_APP L"\\Sensors\\Custom"
#define HWI_KEY HWI_CUSTOM L"\\Phawx ON"

static void sensor(const wchar_t *sub, const wchar_t *name, int milli)
{
    wchar_t p[128], v[24];
    ph_swprintf(p, PH_ARRAY(p), HWI_KEY L"\\%s", sub);
    if (milli < 0) { RegDeleteKeyW(HKEY_CURRENT_USER, p); return; }
    ph_swprintf(v, PH_ARRAY(v), L"%d.%d", milli / 1000, milli / 100 % 10);
    HKEY k;
    /* HWiNFO's own keys must stay the lasting kind, or it could keep nothing below them */
    if (RegOpenKeyExW(HKEY_CURRENT_USER, HWI_APP, 0, KEY_READ, &k)) return;
    RegCloseKey(k);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, HWI_CUSTOM, 0, NULL, 0, KEY_READ, NULL, &k, NULL)) return;
    RegCloseKey(k);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, p, 0, NULL, REG_OPTION_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL)) return;
    RegSetValueExW(k, L"Name", 0, REG_SZ, (const BYTE *)name, (DWORD)((size_t)(lstrlenW(name) + 1) * sizeof *name));
    RegSetValueExW(k, L"Value", 0, REG_SZ, (const BYTE *)v, (DWORD)((size_t)(lstrlenW(v) + 1) * sizeof *v));
    RegCloseKey(k);
}

static int hwi_on;

void hwinfo_tick(void)
{
    ph_auto_state s;
    int32_t t;
    if (!hwi_on) return;
    autotdp_state(&s);
    sensor(L"Power0", L"TDP limit", tdp_in(cfg_dc_in(), &t) ? -1 : t);
    sensor(L"Clock0", L"AutoTDP CPU limit", s.running && s.cpu_mhz > 0 ? s.cpu_mhz * 1000 : -1);
    sensor(L"Clock1", L"AutoTDP GPU limit", s.running && s.gpu_mhz > 0 ? s.gpu_mhz * 1000 : -1);
}

void hwinfo_off(void)
{
    if (hwi_on) RegDeleteTreeW(HKEY_CURRENT_USER, HWI_KEY);
    hwi_on = 0;
}

static int hwi_there(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, HWI_APP, 0, KEY_READ, &k)) return 0;
    RegCloseKey(k);
    return 1;
}

static int set_hwi(ph_ctl *c, int32_t on)
{
    (void)c;
    if (!on) { hwinfo_off(); if (g_main) KillTimer(g_main, TM_HWINFO); return 0; }
    if (!hwi_on && !hwi_there()) ui_toast(L"Start HWiNFO once, then it shows them");
    hwi_on = 1;
    if (g_main) SetTimer(g_main, TM_HWINFO, 2000, NULL);
    hwinfo_tick();
    return 0;
}

/* HWiNFO makes its key when it first runs; the values wait until then */
static int sub_hwi(const ph_ctl *c, wchar_t *b, int n)
{
    int none = c->val && !hwi_there();
    lstrcpynW(b, none ? L"Waits for HWiNFO: start it once" : L"As custom sensors, for its on-screen display too", n);
    return none ? TONE_BAD : TONE_DIM;
}

static ph_ctl hwi_row = { .key = "app.hwinfo", .label = L"Show limits in HWiNFO", .type = CT_TOGGLE, .page = PG_SETTINGS, .order = 17,
                          .set = set_hwi, .sub = sub_hwi };
static ph_ctl snd_row = { .key = "app.hksound", .label = L"Sound for hotkeys", .type = CT_TOGGLE, .page = PG_SETTINGS, .order = 19,
                          .set = set_sound };

/* ---------- the swipe that opens the menu (input.c) ---------- */

static int set_swipe(ph_ctl *c, int32_t v) { (void)c; input_set_swipe(v); return 0; }
static int sub_swipe(const ph_ctl *c, wchar_t *b, int n)
{
    static const wchar_t *const t[] = { L"Upper quarter, to the left", L"Upper quarter, to the right", L"Right half, downwards", L"" };
    lstrcpynW(b, t[PH_CLAMP(c->val, 0, 3)], n);
    return TONE_DIM;
}
static const wchar_t *const swipe_ch[] = { L"Right edge", L"Left edge", L"Top edge", L"Off", NULL };
static ph_ctl swipe_row = { .key = "app.swipe", .label = L"Swipe opens the menu", .type = CT_CHOICE, .page = PG_SETTINGS, .order = 5,
                            .choices = swipe_ch, .set = set_swipe, .sub = sub_swipe };

void hotkeys_register_ctls(void)
{
    ph_register_ctl(&swipe_row);
    presets_register();
    rows[0] = (ph_ctl){ .label = L"Hotkeys", .type = CT_HEADER, .page = PG_SETTINGS, .order = 18 };
    for (int i = 0; i < NA; i++) {
        keys[i] = acts[i].def;
        rows[1 + i] = (ph_ctl){ .key = acts[i].key, .label = acts[i].label, .type = CT_ACTION, .page = PG_SETTINGS, .order = 19,
                                .flags = CF_NOSAVE | CF_OPTIONAL | CF_NOPIN, .set = act_keys, .fmt = fmt_keys,
                                .release = rel_keys, .arg = i };
    }
    ph_register_ctls(rows, 1 + NA);
    for (int i = 0; i < NPROG; i++) {
        prog[i] = (ph_ctl){ .key = prog_key[i], .label = i ? L"Program 2" : L"Program 1", .type = CT_ACTION, .page = PG_SETTINGS, .order = 19,
                            .flags = CF_NOSAVE | CF_OPTIONAL | CF_NOPIN, .set = prog_pick, .fmt = prog_fmt, .release = prog_rel, .arg = i };
        ph_register_ctl(&prog[i]);
    }
    ph_register_ctl(&snd_row);
    ph_register_ctl(&hwi_row);
    ph_ctl *r = ph_ctl_find("display.refresh");
    if (r) ph_register_ctl(&fol_row);
    follow();
}
