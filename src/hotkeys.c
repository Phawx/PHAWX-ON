#include "phawx.h"

/* TDP presets, hotkeys the user picks, and the TDP as a sensor for HWiNFO.

   A preset is a TDP value with a name: choosing one sets the TDP row, so the slider, the
   battery values and the game profiles know nothing of presets.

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

static int current_tdp(int32_t *v)
{
    ph_ctl *t = ph_tdp_ctl();
    if (!t) return -1;
    if (t->active) { *v = t->val; return 0; }
    return t->get ? t->get(t, v) : -1;
}

static int preset_get(ph_ctl *c, int32_t *o)
{
    int32_t v;
    (void)c;
    *o = NP;
    if (current_tdp(&v)) return 0;
    for (int i = 0; i < NP; i++) if ((v + 500) / 1000 == (value(i)->val + 500) / 1000) *o = i;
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
    if (ph_ctl_apply(t, v)) { ui_toast(L"Could not apply the TDP"); return -1; }
    cfg_mark_dirty();
    ui_refresh();
    return 0;
}

static int preset_set(ph_ctl *c, int32_t v) { (void)c; return preset_use(v); }
static int value_set(ph_ctl *c, int32_t v) { c->val = v; name_presets(); return 0; }

static void presets_register(void)
{
    static const wchar_t *const nm[NP] = { L"Low TDP preset", L"Medium TDP preset", L"High TDP preset" };
    static const char *const key[NP] = { "tdp.p1", "tdp.p2", "tdp.p3" };
    static const int32_t def[NP] = { 8000, 15000, 25000 };
    const ph_ctl *t = ph_tdp_ctl();
    if (!t) return;
    for (int i = 0; i < NP; i++) {
        pre_ch[i] = pre_txt[i];
        *value(i) = (ph_ctl){ .key = key[i], .label = nm[i], .type = CT_SLIDER, .page = PG_CPU, .order = (int16_t)(106 + i),
                              .min = t->min, .max = t->max, .step = 1000, .unit = L"W", .fmt = fmt_watts_mw, .set = value_set };
        value(i)->ask = t->ask;
        value(i)->def = value(i)->val = PH_CLAMP(t->ask > 0 && def[i] > t->ask ? t->ask : def[i], t->min, t->max);
    }
    pre_ch[NP] = L"Other";
    name_presets();
    pre[0] = (ph_ctl){ .key = "tdp.preset", .label = L"TDP preset", .type = CT_CHOICE, .page = PG_QUICK, .order = 22, .flags = CF_NOSAVE,
                       .def = NP, .val = NP, .choices = pre_ch, .get = preset_get, .set = preset_set };
    pre[1] = (ph_ctl){ .label = L"TDP presets", .type = CT_HEADER, .page = PG_CPU, .order = 105 };
    ph_register_ctls(pre, PH_ARRAY(pre));
}

/* ---------- what a hotkey can do ---------- */

static void toast_row(const ph_ctl *c)
{
    wchar_t v[48] = L"", m[128];
    if (c->type == CT_CHOICE && c->choices) {
        int n = 0;
        while (c->choices[n]) n++;
        if (c->val >= 0 && c->val < n) lstrcpynW(v, c->choices[c->val], PH_ARRAY(v));
    } else if (c->fmt) c->fmt(c, c->val, v, PH_ARRAY(v));
    else lstrcpynW(v, c->val ? L"On" : L"Off", PH_ARRAY(v));
    ph_swprintf(m, PH_ARRAY(m), L"%s: %s", c->label, v);
    ui_toast(m);
}

/* the next choice of a row, from what it holds now */
static void next_of(const char *key, const wchar_t *none)
{
    ph_ctl *c = ph_ctl_find(key);
    int n = 0;
    int32_t v;
    if (!c || (c->flags & CF_HIDDEN) || !c->set) { ui_toast(none); return; }
    if (autotdp_owns(c)) { ui_toast(L"AutoTDP is managing this"); return; }
    if (c->type == CT_TOGGLE) n = 2;
    else while (c->choices && c->choices[n]) n++;
    if (n < 2) { ui_toast(none); return; }
    if (c->active || !c->get || c->get(c, &v)) v = c->val;
    if (ph_ctl_apply(c, (v + 1) % n)) { ui_toast(L"Could not apply it"); return; }
    cfg_mark_dirty();
    ui_refresh();
    toast_row(c);
}

static void do_auto(void)
{
    ph_ctl *c = ph_ctl_find("auto.on");
    if (!c) return;
    if (ph_ctl_apply(c, !autotdp_running())) return;        /* it has said why */
    cfg_mark_dirty();
    ui_refresh();
    ui_toast(autotdp_running() ? L"AutoTDP: On" : L"AutoTDP: Off");
}

static void do_preset(void)
{
    int32_t i;
    if (!ph_tdp_ctl()) { ui_toast(L"No TDP control on this device"); return; }
    preset_get(NULL, &i);
    /* from a value of its own: to the next higher one */
    if (i == NP) {
        int32_t v = 0;
        current_tdp(&v);
        for (i = 0; i < NP - 1 && value(i)->val <= v; i++) { }
        if (value(i)->val <= v) i = 0;
    } else i = (i + 1) % NP;
    if (preset_use(i)) return;
    wchar_t m[64];
    ph_swprintf(m, PH_ARRAY(m), L"TDP: %s", pre_txt[i]);
    ui_toast(m);
}

static void use_preset(int i)
{
    wchar_t m[64];
    if (preset_use(i)) return;
    ph_swprintf(m, PH_ARRAY(m), L"TDP: %s", pre_txt[i]);
    ui_toast(m);
}
static void do_p1(void) { use_preset(0); }
static void do_p2(void) { use_preset(1); }
static void do_p3(void) { use_preset(2); }

/* 30, 40, 60, then the refresh rate */
static void do_target(void)
{
    static const int fps[] = { 30, 40, 60 };
    ph_ctl *t = ph_ctl_find("auto.target"), *f = ph_ctl_find("auto.fps");
    if (!t || !f) return;
    int i = 0, last = 0;
    while (t->choices[last + 1]) last++;                    /* the last target is "Custom" */
    if (t->val == last) {
        while (i < PH_ARRAY(fps) && fps[i] <= f->val) i++;
        if (i == PH_ARRAY(fps)) {
            ph_ctl_apply(t, 0);
            cfg_mark_dirty();
            ui_refresh();
            ui_toast(L"AutoTDP target: refresh rate");
            return;
        }
    }
    wchar_t m[64];
    ph_ctl_apply(t, last);
    ph_ctl_apply(f, fps[i]);
    cfg_mark_dirty();
    ui_refresh();
    ph_swprintf(m, PH_ARRAY(m), L"AutoTDP target: %d FPS", fps[i]);
    ui_toast(m);
}

/* through the menu, which asks "Keep this mode?" and goes back by itself without an answer */
static void do_rate(void)
{
    ph_ctl *c = ph_ctl_find("display.refresh");
    int n = 0;
    int32_t v;
    while (c && c->choices && c->choices[n]) n++;
    if (n < 2 || (c->flags & CF_HIDDEN)) { ui_toast(L"Only one refresh rate here"); return; }
    if (c->active || !c->get || c->get(c, &v)) v = c->val;
    ui_change(c, (v + 1) % n);
}
static void do_mode(void) { next_of("power.mode", L"No power modes here"); }
static void do_fan(void) { next_of("dev.fanmode", L"No fan control here"); }
static void do_profiles(void) { next_of("app.profiles", L""); }

/* ---------- the rows ---------- */

typedef struct { const char *key; const wchar_t *label; void (*run)(void); } act;
static const act acts[] = {
    { "hk.auto", L"AutoTDP on or off", do_auto },          { "hk.target", L"Next FPS target", do_target },
    { "hk.preset", L"Next TDP preset", do_preset },        { "hk.p1", L"Low TDP preset", do_p1 },
    { "hk.p2", L"Medium TDP preset", do_p2 },              { "hk.p3", L"High TDP preset", do_p3 },
    { "hk.rate", L"Next refresh rate", do_rate },          { "hk.mode", L"Next power mode", do_mode },
    { "hk.fan", L"Next fan mode", do_fan },                { "hk.profiles", L"Per-game profiles", do_profiles },
};
#define NA PH_ARRAY(acts)

static ph_ctl rows[NA + 1];
static int keys[NA];                                        /* MOD_* << 8 | virtual key; 0 = none */
static uint8_t taken[NA];
static int waiting = -1;                                    /* the row that waits for keys */
static uint64_t wait_end;

/* a key without Ctrl, Alt or Win would be gone for every other program, except the ones that
   no program expects: handhelds put them on their back buttons */
static int alone_ok(int vk) { return vk >= VK_F13 && vk <= VK_F24; }

static int valid(int k)
{
    int vk = k & 0xFF, mod = k >> 8;
    if (vk < 8 || (mod & ~(MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN))) return 0;
    return alone_ok(vk) || (mod & (MOD_ALT | MOD_CONTROL | MOD_WIN));
}

static int sub_keys(const ph_ctl *c, wchar_t *b, int n);

static void set_keys(int i, int k)
{
    if (!g_main) return;
    UnregisterHotKey(g_main, HK_USER + i);
    taken[i] = 0;
    keys[i] = valid(k) ? k : 0;
    if (keys[i]) taken[i] = !RegisterHotKey(g_main, HK_USER + i, (UINT)(k >> 8) | MOD_NOREPEAT, (UINT)(k & 0xFF));
    rows[1 + i].active = keys[i] != 0;
    rows[1 + i].sub = taken[i] ? sub_keys : NULL;
}

static void key_name(int k, wchar_t *b, int n)
{
    int vk = k & 0xFF, mod = k >> 8;
    wchar_t v[32] = L"";
    if (!k) { lstrcpynW(b, L"None", n); return; }
    if (vk >= VK_F1 && vk <= VK_F24) ph_swprintf(v, PH_ARRAY(v), L"F%d", vk - VK_F1 + 1);
    else {
        UINT sc = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
        LONG ext = (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE ? 1 << 24 : 0;
        if (!sc || !GetKeyNameTextW((LONG)(sc << 16) | ext, v, PH_ARRAY(v))) ph_swprintf(v, PH_ARRAY(v), L"key %d", vk);
    }
    ph_swprintf(b, n, L"%s%s%s%s%s", mod & MOD_CONTROL ? L"Ctrl+" : L"", mod & MOD_ALT ? L"Alt+" : L"", mod & MOD_SHIFT ? L"Shift+" : L"",
                mod & MOD_WIN ? L"Win+" : L"", v);
}

static int down(int vk) { return GetAsyncKeyState(vk) < 0; }

static int act_keys(ph_ctl *c, int32_t v)
{
    (void)v;
    waiting = c->arg;
    wait_end = ph_ms() + 8000;
    for (int i = 0; i < NA; i++) if (keys[i]) UnregisterHotKey(g_main, HK_USER + i);     /* so that they can be moved */
    SetTimer(g_main, TM_HOTKEY, 30, NULL);
    ui_toast(L"Press the new keys, like Ctrl+Alt+1");
    return 0;
}

static void rel_keys(ph_ctl *c)
{
    set_keys(c->arg, 0);
    cfg_set_int("global", acts[c->arg].key, 0);
    cfg_mark_dirty();
}

static void stop_waiting(void)
{
    waiting = -1;
    KillTimer(g_main, TM_HOTKEY);
    for (int i = 0; i < NA; i++) if (keys[i]) set_keys(i, keys[i]);
    ui_refresh();
}

void hotkeys_tick(void)
{
    if (waiting < 0) return;
    if (ph_ms() > wait_end || down(VK_ESCAPE) || !ui_visible()) { stop_waiting(); return; }
    int mod = (down(VK_CONTROL) ? MOD_CONTROL : 0) | (down(VK_MENU) ? MOD_ALT : 0) | (down(VK_SHIFT) ? MOD_SHIFT : 0) |
              (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0);
    for (int vk = VK_BACK; vk < 0xFF; vk++) {
        if ((vk >= VK_SHIFT && vk <= VK_MENU) || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN || vk == VK_RWIN ||
            vk == VK_CAPITAL || !down(vk)) continue;
        int k = mod << 8 | vk, i = waiting;
        if (!valid(k)) continue;
        /* two actions on one key: the new one has it */
        for (int j = 0; j < NA; j++)
            if (j != i && keys[j] == k) { keys[j] = 0; rows[1 + j].active = 0; cfg_set_int("global", acts[j].key, 0); }
        keys[i] = k;
        cfg_set_int("global", acts[i].key, k);
        cfg_mark_dirty();
        stop_waiting();
        if (taken[i]) { ui_toast(L"Another program has these keys"); return; }
        wchar_t nm[64], m[128];
        key_name(k, nm, PH_ARRAY(nm));
        ph_swprintf(m, PH_ARRAY(m), L"%s: %s", acts[i].label, nm);
        ui_toast(m);
        return;
    }
}

void hotkeys_fire(int id)
{
    int i = id - HK_USER;
    if (i >= 0 && i < NA) acts[i].run();
}

static void fmt_keys(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)v;
    if (waiting == c->arg) lstrcpynW(b, L"Press keys...", n);
    else key_name(keys[c->arg], b, n);
}

static int sub_keys(const ph_ctl *c, wchar_t *b, int n)
{
    if (!taken[c->arg]) { b[0] = 0; return TONE_DIM; }
    lstrcpynW(b, L"Taken by another app", n);
    return TONE_BAD;
}

/* after cfg_load, once the main window is there */
void hotkeys_start(void)
{
    name_presets();
    for (int i = 0; i < NA; i++) set_keys(i, cfg_get_int("global", acts[i].key, 0));
}

void hotkeys_stop(void)
{
    if (!g_main) return;
    KillTimer(g_main, TM_HOTKEY);
    KillTimer(g_main, TM_HWINFO);
    for (int i = 0; i < NA; i++) UnregisterHotKey(g_main, HK_USER + i);
}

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
    sensor(L"Power0", L"TDP limit", current_tdp(&t) ? -1 : t);
    sensor(L"Clock0", L"AutoTDP CPU limit", s.running && s.cpu_mhz > 0 ? s.cpu_mhz * 1000 : -1);
    sensor(L"Clock1", L"AutoTDP GPU limit", s.running && s.gpu_mhz > 0 ? s.gpu_mhz * 1000 : -1);
}

void hwinfo_off(void)
{
    if (hwi_on) RegDeleteTreeW(HKEY_CURRENT_USER, HWI_KEY);
    hwi_on = 0;
}

static int set_hwi(ph_ctl *c, int32_t on)
{
    (void)c;
    if (!on) { hwinfo_off(); if (g_main) KillTimer(g_main, TM_HWINFO); return 0; }
    hwi_on = 1;
    if (g_main) SetTimer(g_main, TM_HWINFO, 2000, NULL);
    hwinfo_tick();
    return 0;
}

static ph_ctl hwi_row = { .key = "app.hwinfo", .label = L"Show limits in HWiNFO", .type = CT_TOGGLE, .page = PG_SETTINGS, .order = 17,
                          .set = set_hwi };

void hotkeys_register_ctls(void)
{
    presets_register();
    rows[0] = (ph_ctl){ .label = L"Hotkeys", .type = CT_HEADER, .page = PG_SETTINGS, .order = 18 };
    for (int i = 0; i < NA; i++)
        rows[1 + i] = (ph_ctl){ .key = acts[i].key, .label = acts[i].label, .type = CT_ACTION, .page = PG_SETTINGS, .order = 19,
                                .flags = CF_NOSAVE | CF_OPTIONAL | CF_NOPIN, .set = act_keys, .fmt = fmt_keys,
                                .release = rel_keys, .arg = i };
    ph_register_ctls(rows, 1 + NA);
    ph_register_ctl(&hwi_row);
}
