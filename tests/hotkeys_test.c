/* TDP presets, the user's hotkeys and gamepad combinations, and the refresh rate that follows
   the FPS target, with the real registry and settings, on made-up rows. Needs Windows, so off
   Windows it runs under wine (make uitest). */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "../src/config.c"
#include "../src/registry.c"
#undef L
static SHORT key_state(int vk);
#define GetAsyncKeyState key_state
#include "../src/hotkeys.c"

static int bad, checks;
#define CHECK(c) do { checks++; if (!(c)) { bad++; printf("  FAIL hotkeys_test.c:%d: %s\n", __LINE__, #c); } } while (0)
#define IS(a, want) do { long x_ = (long)(a), y_ = (long)(want); checks++; if (x_ != y_) { bad++; \
    printf("  FAIL hotkeys_test.c:%d: %s is %ld, should be %ld\n", __LINE__, #a, x_, y_); } } while (0)
#define SAID(want) do { checks++; if (lstrcmpW(said, want)) { bad++; printf("  FAIL hotkeys_test.c:%d: \"%ls\", should be \"%ls\"\n", __LINE__, said, want); } } while (0)

/* ---------- the rest of the app ---------- */
ph_platform g_plat = { .on_ac = 1 };
HWND g_main;
ph_backend bk_drv, bk_intel, bk_inteltune, bk_amd, bk_winpower, bk_nvidia, bk_amdgpu, bk_intelgpu, bk_display, bk_tweaks, bk_wake, bk_devices,
    bk_hwinfo, bk_plugins;
static wchar_t said[200], ran[MAX_PATH];
static int shown = -1, at_on, steps, trial, known = 1, asked_mode, can_ask = 1;
static uint32_t act_m[INPUT_ACTS];
int ui_set(void) { return shown >= 0 ? shown : cfg_dc_in(); }
int ui_change(ph_ctl *c, int32_t v) { return cfg_dc_edit(c, ui_set(), v); }
void ui_toast(const wchar_t *m) { lstrcpynW(said, m, PH_ARRAY(said)); }
void ui_refresh(void) {}
void ph_lock(CRITICAL_SECTION *c) { EnterCriticalSection(c); }
int uv_is(const ph_ctl *c) { (void)c; return 0; }
static int refusals;
void ui_refused(const ph_ctl *c) { (void)c; refusals++; }
static int swipe_now;
void input_set_swipe(int s) { swipe_now = s; }
static uint8_t keyd[256];                       /* the keys that are down */
static SHORT key_state(int vk) { return keyd[vk] ? (SHORT)0x8000 : 0; }
#undef GetAsyncKeyState
void ui_toggle(void) {}
int ui_visible(void) { return 1; }
int ui_mode_trial(void) { return trial; }
void ui_mode_note(void) {}
int ui_mode_ask(ph_ctl *c) { (void)c; asked_mode++; return known ? 0 : can_ask ? 1 : -1; }
int autotdp_owns(const ph_ctl *c) { (void)c; return 0; }
int autotdp_running(void) { return at_on; }
void autotdp_state(ph_auto_state *s) { ZeroMemory(s, sizeof *s); }
int app_step(int gpu, int dir) { steps += (gpu ? 10 : 1) * dir; return 0; }
int ph_run_user(const wchar_t *f) { lstrcpynW(ran, f, MAX_PATH); return 0; }
void ph_pick_file(int w, const wchar_t *t, const wchar_t *k) { (void)w; (void)t; (void)k; }
int input_has_pad(void) { return 1; }
void input_capture_combo(int a) { (void)a; }
void input_capture_end(void) {}
void input_set_action(int a, uint32_t m) { act_m[a] = m; }
int input_combo_has(uint32_t m) { return m == 0x30; }
int input_combo_ok(uint32_t m) { return (m & 0x430) && (m & (m - 1)); }
void combo_to_text(uint32_t m, wchar_t *b, int n) { ph_swprintf(b, n, L"%x", m); }
void cfg_mark_dirty(void) {}
void wp_commit(void) {}
void wp_sources(ph_ctl *c) { if (c->set) c->set(c, c->val); }
void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; lstrcpynW(b, v ? L"On" : L"Off", n); }
void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; ph_swprintf(b, n, L"%d W", v / 1000); }
void ph_log(const char *f, ...) { (void)f; }
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }
uint64_t ph_ms(void) { return GetTickCount64(); }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...)
{
    va_list a;
    va_start(a, f);
    int r = _vsnwprintf(b, (size_t)n, f, a);
    va_end(a);
    if (n > 0) b[n - 1] = 0;
    return r;
}
int ph_snprintf(char *b, int n, const char *f, ...)
{
    va_list a;
    va_start(a, f);
    int r = vsnprintf(b, (size_t)n, f, a);
    va_end(a);
    return r;
}

/* ---------- rows ---------- */
static int32_t hw_tdp = 15000, hw_hz = 3;       /* 120 Hz */
static int sets, hz_sets, auto_sets, state_sets, state;
static int get_tdp(ph_ctl *c, int32_t *o) { (void)c; *o = hw_tdp; return 0; }
static int set_tdp(ph_ctl *c, int32_t v) { (void)c; hw_tdp = v; sets++; return 0; }
static void rel_tdp(ph_ctl *c) { (void)c; hw_tdp = 15000; }
static int set_auto(ph_ctl *c, int32_t v) { (void)c; at_on = v; auto_sets++; return 0; }
static int keep(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
static int get_hz(ph_ctl *c, int32_t *o) { (void)c; *o = hw_hz; return 0; }
static int set_hz(ph_ctl *c, int32_t v) { (void)c; hw_hz = v; hz_sets++; return 0; }
static void rel_hz(ph_ctl *c) { (void)c; hw_hz = 3; hz_sets++; }
static int get_state(ph_ctl *c, int32_t *o) { (void)c; *o = state; return 0; }
static int set_state(ph_ctl *c, int32_t v) { (void)c; state = v; state_sets++; return 0; }
static const wchar_t *const rates[] = { L"40 Hz", L"60 Hz", L"96 Hz", L"120 Hz", L"144 Hz", NULL };
static const wchar_t *const tgt[] = { L"Refresh rate", L"Half refresh", L"Custom", NULL };
static ph_ctl t[] = {
    { .key = "cpu.tdp", .label = L"TDP", .type = CT_SLIDER, .flags = CF_OPTIONAL | CF_PROFILE, .min = 5000, .max = 30000, .step = 1000,
      .get = get_tdp, .set = set_tdp, .release = rel_tdp },
    { .key = "auto.on", .label = L"AutoTDP", .type = CT_TOGGLE, .flags = CF_PROFILE, .set = set_auto },
    { .key = "auto.target", .label = L"Target", .type = CT_CHOICE, .flags = CF_PROFILE, .choices = tgt, .set = keep },
    { .key = "auto.fps", .label = L"Target FPS", .type = CT_SLIDER, .flags = CF_PROFILE, .min = 20, .max = 240, .def = 60, .set = keep },
    { .key = "display.refresh", .label = L"Refresh rate", .type = CT_CHOICE, .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER, .choices = rates,
      .get = get_hz, .set = set_hz, .release = rel_hz },
    { .key = "cpu.dcmax", .label = L"Highest TDP on battery", .type = CT_SLIDER, .min = 5000, .max = 30000, .def = 10000, .val = 10000, .set = keep },
    { .key = "t.state", .label = L"Start with Windows", .type = CT_TOGGLE, .flags = CF_NOSAVE, .acts = 1, .get = get_state, .set = set_state },
};
#define TDP t[0]
#define HZ t[4]
#define CAP t[5]
#define STATE t[6]

/* what main.c does when the charger comes or goes */
static void power(int ac) { g_plat.on_ac = ac; cfg_dc_power(!ac); ph_apply_all(0); }
static int preset_now(void) { int32_t v; pre[0].get(&pre[0], &v); return v; }

int main(void)
{
    wchar_t tmp[MAX_PATH], b[128];
    int32_t v;
    GetTempPathW(MAX_PATH, tmp);
    ph_swprintf(ini, MAX_PATH, L"%sphawx_hk_test_%lu.ini", tmp, GetCurrentProcessId());
    ph_register_ctls(t, PH_ARRAY(t));
    hotkeys_register_ctls();
    ph_ctl *p = ph_ctl_find("tdp.preset");

    printf("a preset is an action, not a setting in force\n");
    cfg_dc_edit(&TDP, 0, 12000); cfg_dc_edit(&TDP, 1, 9000);
    shown = 0; ph_ctl_apply(p, 2); shown = -1;                          /* the high one, picked in the menu */
    IS(hw_tdp, 17000); IS(preset_now(), 2); CHECK(!p->active);
    power(0); IS(hw_tdp, 9000); IS(preset_now(), 3); cfg_dc_get(&TDP, 1, &v); IS(v, 9000);
    power(1); IS(hw_tdp, 17000);
    cfg_dc_edit(&TDP, 0, 8000); ph_apply_all(0); IS(hw_tdp, 8000); IS(preset_now(), 0);     /* the slider, then sleep */
    printf("the same for another row that only shows what is so\n");
    ph_ctl_apply(&STATE, 1); state = 0; state_sets = 0; ph_apply_all(0);     /* turned off elsewhere since */
    IS(state_sets, 0); IS(state, 0); CHECK(!STATE.active);

    printf("the set of values that the menu shows\n");
    shown = 1; sets = 0; IS(preset_now(), 3); hotkeys_fire(14);         /* the battery view while plugged in */
    cfg_dc_get(&TDP, 1, &v); IS(v, 12000); cfg_dc_get(&TDP, 0, &v); IS(v, 8000); IS(sets, 0); IS(preset_now(), 1); SAID(L"TDP: 12 W on battery");
    shown = 0; IS(preset_now(), 0); shown = -1;
    printf("on battery a changed setting becomes its battery value\n");
    cfg_dc_clear(&TDP, 1); power(0); IS(hw_tdp, 8000);
    hotkeys_fire(15); IS(hw_tdp, 17000); cfg_dc_get(&TDP, 0, &v); IS(v, 8000); SAID(L"TDP: 17 W");
    printf("... and says so where the highest TDP on battery holds it lower\n");
    CAP.active = 1; hotkeys_fire(15); SAID(L"TDP: 17 W, held at 10 W on battery"); hotkeys_fire(13); SAID(L"TDP: 8 W");
    power(1); hotkeys_fire(15); SAID(L"TDP: 17 W"); shown = 1; hotkeys_fire(15); SAID(L"TDP: 17 W on battery, held at 10 W"); shown = -1;
    cfg_dc_edit(&TDP, 0, 8000); power(0); CAP.active = 0;
    hotkeys_fire(10); IS(at_on, 1); IS(cfg_dc_get(&t[1], 0, &v), 0); IS(cfg_dc_get(&t[1], 1, &v), 1); IS(v, 1);
    hotkeys_fire(11); cfg_dc_get(&t[3], 0, &v); IS(v, 60); cfg_dc_get(&t[3], 1, &v); IS(v, 30);
    power(1); IS(hw_tdp, 8000);

    printf("keys\n");
    g_main = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    if (!g_main) { printf("  no window\n"); return 1; }
    cfg_set_int("global", "hk.preset", HK(CA, VK_UP));                  /* 1.7.0 stored it, dead */
    hotkeys_start();
    CHECK(!lstrcmpW(hotkeys_menu() ? hotkeys_menu() : L"", L"Ctrl+Alt+P"));
    sub_keys(&rows[1 + 7], b, 128); CHECK(taken[7] && !lstrcmpW(b, L"Also the key for: TDP up"));
    rel_keys(&rows[1 + 7]); CHECK(!taken[7] && !keys[7]);
    waiting = 7; take_keys(7, HK(CA, 'P')); IS(keys[7], 0); SAID(L"Already used for: Open the menu");
    IS(cfg_get_int("global", "hk.preset", -1), -1);
    waiting = 7; take_keys(7, HK(CA, '1')); IS(keys[7], HK(CA, '1')); IS(cfg_get_int("global", "hk.preset", -1), HK(CA, '1'));
    CHECK(RegisterHotKey(NULL, 99, CA, '2'));                           /* another program */
    waiting = 7; take_keys(7, HK(CA, '2')); IS(keys[7], HK(CA, '1')); IS(cfg_get_int("global", "hk.preset", -1), HK(CA, '1')); CHECK(!taken[7]);
    SAID(L"Another program uses Ctrl+Alt+2");
    printf("the menu and step keys can be changed, and go back to their own\n");
    waiting = 1; take_keys(1, HK(CA, '3')); IS(cfg_get_int("global", "hk.tdpup", 0), HK(CA, '3'));
    waiting = 7; take_keys(7, HK(CA, VK_UP)); IS(keys[7], HK(CA, VK_UP));
    rel_keys(&rows[2]); IS(keys[1], 0);                                 /* its own keys are in use */
    rel_keys(&rows[1 + 7]); IS(keys[1], HK(CA, VK_UP)); IS(cfg_get_int("global", "hk.tdpup", -1), -1);
    hotkeys_fire(2); hotkeys_fire(5); IS(steps, 1 - 10);
    hotkeys_steps(0); steps = 0; hotkeys_fire(2); IS(steps, 0); CHECK(rows[2].flags & CF_HIDDEN); IS(owner_of(HK(CA, VK_UP), 7), -1);
    hotkeys_steps(1); CHECK(!(rows[2].flags & CF_HIDDEN));

    printf("the device's own keys, alone, once the user was told what that means\n");
    waiting = 7; wait_end = ph_ms() + 8000; warned = 0;
    keyd[VK_VOLUME_UP] = 1; hotkeys_tick(); IS(waiting, 7); IS(keys[7], 0); SAID(L"Volume up then does nothing else. Press it again to use it");
    hotkeys_tick(); IS(waiting, 7);                                     /* still the same press */
    keyd[VK_VOLUME_UP] = 0; hotkeys_tick(); keyd[VK_VOLUME_UP] = 1; hotkeys_tick(); keyd[VK_VOLUME_UP] = 0;
    IS(waiting, -1); IS(keys[7], VK_VOLUME_UP); SAID(L"Next TDP preset: Volume up"); IS(cfg_get_int("global", "hk.preset", 0), VK_VOLUME_UP);
    waiting = 7; warned = 0; keyd[VK_CONTROL] = keyd[VK_INSERT] = 1; hotkeys_tick(); keyd[VK_CONTROL] = keyd[VK_INSERT] = 0;
    IS(keys[7], HK(MOD_CONTROL, VK_INSERT));                            /* with Ctrl it needs no warning */
    waiting = 7; warned = 0; keyd['X'] = 1; hotkeys_tick(); IS(waiting, 7); SAID(L"Add Ctrl, Alt or Win to it"); keyd['X'] = 0; stop_waiting();
    rel_keys(&rows[1 + 7]);
    static const wchar_t *const tgt2[] = { L"Refresh rate", L"Half refresh", L"30 FPS", L"40 FPS", L"60 FPS", L"Custom", NULL };
    printf("the FPS target, also where the row has numbers of its own\n");
    t[2].choices = tgt2; t[2].max = 5; cfg_dc_edit(&t[2], 0, 0); hotkeys_fire(11); IS(t[2].val, 2); hotkeys_fire(11); IS(t[2].val, 3); hotkeys_fire(11); IS(t[2].val, 4);
    hotkeys_fire(11); IS(t[2].val, 0); t[2].choices = tgt; t[2].max = 2;
    t[2].val = 0; hotkeys_fire(11); IS(t[2].val, 2); IS(t[3].val, 30); hotkeys_fire(11); IS(t[3].val, 40); hotkeys_fire(11); IS(t[3].val, 60); hotkeys_fire(11); IS(t[2].val, 0);

    printf("gamepad combinations\n");
    waiting = 7; IS(hotkeys_pad_set(7, 0x1001), -1); SAID(L"Hold Back, Start or Guide with another button");
    IS(hotkeys_pad_set(7, 0x30), -1);                                   /* Back+Start opens the menu */
    IS(hotkeys_pad_set(7, 0x21), 0); IS(act_m[7], 0x21); IS(cfg_get_int("global", "pad.preset", 0), 0x21);
    waiting = 5; IS(hotkeys_pad_set(5, 0x21), -1); IS(hotkeys_pad_set(5, 0x121), -1); IS(hotkeys_pad_set(5, 0x22), 0);
    rel_keys(&rows[1 + 7]); IS(act_m[7], 0); IS(cfg_get_int("global", "pad.preset", 0), 0);
    pads[5] = 0; hotkeys_start(); IS(act_m[5], 0x22);

    printf("a program of the user's\n");
    hotkeys_fire(20); SAID(L"Pick program 1 in Settings first");
    hotkeys_picked(0, L"C:\\nowhere\\x.bat"); hotkeys_fire(20); SAID(L"Not found: x.bat"); CHECK(!ran[0]);
    GetModuleFileNameW(NULL, tmp, MAX_PATH); hotkeys_picked(0, tmp); hotkeys_fire(20); CHECK(!lstrcmpW(ran, tmp));
    hotkeys_picked(0, L"C:\\x\\dock.PS1"); SAID(L"PowerShell needs a .bat or a shortcut");
    ran[0] = 0; hotkeys_fire(20); CHECK(!lstrcmpW(ran, tmp));
    prog_rel(&prog[0]); hotkeys_fire(20); SAID(L"Pick program 1 in Settings first");

    printf("the screen follows the target\n");
    cfg_dc_clear(&t[2], 1); cfg_dc_edit(&t[2], 0, 2);
    IS(follow_pick(&HZ, 60), 1); IS(follow_pick(&HZ, 40), 0); IS(follow_pick(&HZ, 48), 2); IS(follow_pick(&HZ, 30), 1); IS(follow_pick(&HZ, 72), 4);
    IS(follow_pick(&HZ, 50), -1); IS(follow_pick(&HZ, 240), -1);
    static const wchar_t *const ntsc[] = { L"59 Hz", L"119 Hz", NULL };
    ph_ctl n = { .choices = ntsc }; IS(follow_pick(&n, 60), 0); IS(follow_pick(&n, 30), 0); IS(follow_pick(&n, 45), -1);
    hz_sets = 0; display_follow(60); IS(hz_sets, 0);                    /* off at first */
    ph_ctl_apply(&fol_row, 1); IS(hw_hz, 1); CHECK(HZ.lent && !HZ.active);
    display_follow(48); IS(hw_hz, 2); hz_sets = 0; display_follow(48); IS(hz_sets, 0);
    ph_apply_all(0); IS(hz_sets, 0);                                    /* no flash after sleep */
    display_follow(0); IS(hw_hz, 3); CHECK(!HZ.lent);
    ph_ctl_apply(&HZ, 4); display_follow(40); IS(hw_hz, 0); IS(HZ.val, 4); ph_apply_all(0); IS(hw_hz, 0);
    hotkeys_fire(16); SAID(L"The screen follows the FPS target"); IS(hw_hz, 0);
    display_follow(50); IS(hw_hz, 4);                                   /* none fits: the user's own */
    display_follow(40); ph_ctl_apply(&t[2], 0); display_follow_again(); IS(hw_hz, 4);    /* the target is the refresh rate */
    t[2].active = 0; display_follow(40); IS(hw_hz, 0);                  /* nobody picked one: the default is a number at any rate */
    ph_ctl_apply(&t[2], 2); display_follow(40); ph_ctl_apply(&fol_row, 0); IS(hw_hz, 4);
    printf("Get started proposes it where the screen could run slower\n");
    fol_on = 0; ph_ctl_reset(&HZ); hw_hz = 3; ph_ctl_apply(&t[3], 40); CHECK(display_follow_saves()); ph_ctl_apply(&t[3], 60); CHECK(display_follow_saves());
    ph_ctl_apply(&t[3], 120); CHECK(!display_follow_saves()); ph_ctl_apply(&t[3], 50); CHECK(!display_follow_saves());
    ph_ctl_apply(&t[3], 60); hw_hz = 1; CHECK(!display_follow_saves()); hw_hz = 3; ph_ctl_apply(&t[2], 0); CHECK(!display_follow_saves());     /* at 60 Hz already; the rate is the target */
    ph_ctl_apply(&t[2], 2); ph_ctl_apply(&t[3], 60); ph_ctl_apply(&HZ, 4);
    printf("... and says why when it does not\n");
#define WHY(want) do { fol_sub(&fol_row, b, 128); lstrcpynW(said, b, 200); SAID(want); } while (0)
    WHY(L"For AutoTDP with a target in FPS"); ph_ctl_apply(&fol_row, 1); at_on = 0; WHY(L"Waits: turn on AutoTDP");
    at_on = 1; ph_ctl_apply(&t[2], 0); WHY(L"Waits: pick a target in FPS"); ph_ctl_apply(&t[2], 2); display_follow(50); WHY(L"No refresh rate fits 50 FPS");
    display_follow(40); WHY(L"40 Hz for 40 FPS"); ph_ctl_apply(&fol_row, 0); IS(hw_hz, 4);
    printf("... into a mode nobody has seen only with its question\n");
    known = 0; can_ask = 0; ph_ctl_apply(&fol_row, 1); IS(hw_hz, 4); CHECK(!HZ.lent);
    can_ask = 1; display_follow_again(); IS(hw_hz, 0); CHECK(HZ.lent);
    display_follow_back(); IS(hw_hz, 4); CHECK(!HZ.lent && fol_on);      /* nobody can answer: the row stays on */
    display_follow_again(); IS(hw_hz, 0);
    ph_ctl_apply(&fol_row, 0); IS(hw_hz, 4);                            /* what "Go back" does */

    if (!hwi_there()) {     /* never on a PC that has it: the key holds its settings */
        printf("HWiNFO is not there\n");
        said[0] = 0; ph_ctl_apply(&hwi_row, 1); SAID(L"Start HWiNFO once, then it shows them"); IS(sub_hwi(&hwi_row, b, 128), TONE_BAD);
        HKEY k; RegCreateKeyExW(HKEY_CURRENT_USER, HWI_APP, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL); RegCloseKey(k);
        IS(sub_hwi(&hwi_row, b, 128), TONE_DIM); ph_ctl_apply(&hwi_row, 0); RegDeleteTreeW(HKEY_CURRENT_USER, HWI_APP);
    }

    hotkeys_stop();
    DeleteFileW(ini);
    printf("%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
