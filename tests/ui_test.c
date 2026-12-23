/* The overlay's own logic with the real drawing code and the real registry, settings,
   pins and fan curves, on made-up rows. Uses Windows' GDI, so off Windows it runs under
   wine (make sim); it shows no window. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "../src/ui.c"
#undef PIN_HIT
#include "../src/registry.c"
#undef MAX_CLK
#include "../src/config.c"
#include "../src/pins.c"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL ui_test.c:%d: %s\n", __LINE__, #c); } } while (0)
#define TEXT_IS(s, want) do { checks++; if (lstrcmpW(s, want)) { fails++; printf("  FAIL ui_test.c:%d: \"%ls\", should be \"%ls\"\n", __LINE__, s, want); } } while (0)

/* ---------- the rest of the app ---------- */
ph_platform g_plat = { .on_ac = 1 };
HWND g_main;
ph_backend bk_drv, bk_intel, bk_inteltune, bk_amd, bk_winpower, bk_nvidia, bk_amdgpu, bk_intelgpu, bk_display, bk_tweaks, bk_wake, bk_devices,
    bk_hwinfo, bk_plugins;
static int own, has_pad, key_ok = 1, followed, refuse, pm = 2, on;
static ph_auto_state as;
static ph_fps fr;
static const wchar_t *profile = L"";
int autotdp_owns(const ph_ctl *c) { return own && (c->flags & CF_AUTOTDP); }
int autotdp_live(const ph_ctl *c, int32_t *o) { (void)c; (void)o; return 0; }
int autotdp_running(void) { return on; }
int autotdp_start(void) { return 0; }
void autotdp_stop(void) {}
void autotdp_state(ph_auto_state *s) { *s = as; }
int fps_start(void) { return 0; }
void fps_stop(void) {}
int fps_status(void) { return pm; }
int fps_sample(ph_fps *f) { *f = fr; return fr.fps > 0; }
void input_menu_open(int o) { (void)o; }
int input_has_pad(void) { return has_pad; }
const wchar_t *hotkeys_menu(void) { return key_ok ? L"Ctrl+Alt+P" : NULL; }
void profiles_list(void) {}
void display_follow_again(void) { followed++; }
static int backs;
void display_follow_back(void) { backs++; }
const wchar_t *app_profile(void) { return profile; }
void app_tray_update(void) {}
int ph_advanced(void) { return 0; }
void plugins_page_opened(void) {}
void wp_commit(void) {}
void wp_sources(ph_ctl *c) { if (c->set) c->set(c, c->val); }
void cfg_mark_dirty(void) {}
int fan_point_temp(int i) { return 30 + 10 * i; }
void fan_curve_point(ph_fan *f, int i, int p, int s) { (void)s; f->pt[i] = (uint8_t)p; }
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

int jr_get(int b, const wchar_t *n, void *d, DWORD z) { (void)b; (void)n; (void)d; (void)z; return 0; }
void jr_put(int b, const wchar_t *n, const void *d, DWORD z) { (void)b; (void)n; (void)d; (void)z; }
void jr_flush(void) {}
void ph_lock(CRITICAL_SECTION *c) { EnterCriticalSection(c); }
int testclk_running(void) { return 0; }

/* ---------- rows ---------- */
static int uv_mv;
static int put_uv(ph_uv *u, int v) { (void)u; uv_mv = v; return 0; }
static ph_uv k_uv = { .key = "t.uv", .label = L"CPU undervolt", .unit = L"mV", .deepest = -200, .step = 5, .stage = 25, .put = put_uv, .order = 9 };
static int32_t hw_tdp = 15;
static int get_tdp(ph_ctl *c, int32_t *o) { (void)c; *o = hw_tdp; return 0; }
static int set_tdp(ph_ctl *c, int32_t v) { (void)c; if (refuse) return -1; hw_tdp = v; return 0; }
static int32_t rate, state;
static int get_rate(ph_ctl *c, int32_t *o) { (void)c; *o = rate; return 0; }
static int set_rate(ph_ctl *c, int32_t v) { (void)c; rate = v; return 0; }
static int get_state(ph_ctl *c, int32_t *o) { (void)c; *o = state; return 0; }
static int set_state(ph_ctl *c, int32_t v) { (void)c; state = v; return 0; }
static const wchar_t *const fan_ch[] = { L"Auto", L"Manual", L"Full speed", L"Curve", NULL };
static const wchar_t *const cl_ch[] = { L"1 s", L"2 s", L"3 s", NULL };
static ph_ctl t[] = {
    { .key = "t.tdp", .label = L"TDP", .type = CT_SLIDER, .flags = CF_OPTIONAL | CF_PROFILE, .min = 5, .max = 35, .unit = L"W", .get = get_tdp, .set = set_tdp },
    { .key = "auto.cpumax", .label = L"CPU max clock", .type = CT_SLIDER, .order = 1, .min = 0, .max = 4700, .step = 100, .flags = CF_AUTOTDP },
    { .key = "x.fan.mode", .label = L"Fan mode", .type = CT_CHOICE, .order = 2, .choices = fan_ch, .flags = CF_OPTIONAL | CF_PROFILE },
    { .key = "x.fan.speed", .label = L"Manual fan speed", .type = CT_SLIDER, .order = 3, .min = 10, .max = 100, .step = 5, .flags = CF_PROFILE },
    { .key = "t.list", .label = L"List", .type = CT_CHOICE, .order = 4, .choices = cl_ch },
    { .key = "t.fps", .label = L"Target FPS", .type = CT_SLIDER, .order = 5, .min = 20, .max = 240 },
    { .key = "t.uv", .label = L"Undervolt", .type = CT_SLIDER, .order = 6, .min = 0, .max = 240, .ask = 10 },
    { .key = "t.rate", .label = L"Refresh rate", .type = CT_CHOICE, .order = 7, .choices = cl_ch, .flags = CF_OPTIONAL | CF_FLICKER, .get = get_rate, .set = set_rate, .by_text = 1 },
    { .key = "t.state", .label = L"Preset", .type = CT_CHOICE, .order = 8, .choices = cl_ch, .flags = CF_NOSAVE, .acts = 1, .get = get_state, .set = set_state },
};
static int cur_clk(ph_clk *d, int *mhz) { (void)d; *mhz = 3888; return 0; }
static ph_clk cpu = { .name = L"test", .min_mhz = 400, .max_mhz = 4700, .cur = cur_clk }, gpu = { .name = L"test", .max_mhz = 2800, .cur = cur_clk };

static int row(const ph_ctl *c) { for (int i = 0; i < nrows; i++) if (rows[i] == c) return i; return -1; }
static double lum(COLORREF c)
{
    double l = 0, w[3] = { 0.2126, 0.7152, 0.0722 };
    for (int i = 0; i < 3; i++) {
        double v = ((c >> (8 * i)) & 255) / 255.0;
        l += w[i] * (v <= 0.03928 ? v / 12.92 : __builtin_pow((v + 0.055) / 1.055, 2.4));
    }
    return l;
}

/* the widest of the texts a source file says with `call`, up to its next line */
static int widest(HDC dc, HFONT f, const char *path, const char *call, int max)
{
    static char src[200000];
    static wchar_t s[200];
    FILE *h = fopen(path, "rb");
    int n = 0;
    if (!h) return -1;
    src[fread(src, 1, sizeof src - 1, h)] = 0;
    fclose(h);
    for (char *p = src; (p = strstr(p, call)); ) {
        for (p += strlen(call); *p && *p != '\n'; p++) {
            if (p[0] != 'L' || p[1] != '"') continue;
            int k = 0;
            for (p += 2; *p != '"' && k < 199; p++) s[k++] = (unsigned char)*p;
            s[k] = 0;
            n++;
            if (text_w(dc, f, s) * 108 / 100 > max) { printf("  %s: \"%ls\" is too wide\n", path, s); return -1; }
        }
    }
    return n;
}

int main(void)
{
    wchar_t b[128], tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    ph_swprintf(ini, MAX_PATH, L"%sphawx_ui_test_%lu.ini", tmp, GetCurrentProcessId());
    ui_tid = GetCurrentThreadId();
    ph_register_cpu_clk(&cpu);
    ph_register_gpu_clk(&gpu);
    ph_register_ctls(t, PH_ARRAY(t));
    clock_limits();
    hw = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 1, 1, HWND_MESSAGE, NULL, NULL, NULL);     /* works without a screen too */
    vis = 1;
    pw = UI_W;
    ph_h = 1080;
    make_fonts();
    rebuild();

    printf("a value the hardware refused\n");
    t[0].val = 9; t[0].active = 1;
    refuse = 1; ph_apply_all(0); rebuild();
    value_text(row(&t[0]), b, 128); TEXT_IS(b, L"9 W, not applied (15 W)");
    refuse = 0; ph_apply_all(0); rebuild();
    value_text(row(&t[0]), b, 128); TEXT_IS(b, L"9 W");

    printf("the end of a clock limit is no limit\n");
    sel = row(&t[1]);
    value_text(sel, b, 128); TEXT_IS(b, L"No limit");
    int a0, a1; track_x(&a0, &a1);
    CHECK(knob_x(&t[1], 0, a0, a1) == a1 && knob_x(&t[1], 400, a0, a1) == a0 && knob_x(&t[1], 4700, a0, a1) < a1);
    adjust(1, 0); CHECK(!pend || pend_v == 0);
    adjust(-1, 0); CHECK(pend == &t[1] && pend_v == 4700); adjust(-1, 0); CHECK(pend_v == 4600);
    adjust(1, 0); adjust(1, 0); CHECK(pend_v == 0);
    set_pending(&t[1], 500, 0); adjust(-1, 0); adjust(-1, 0); CHECK(pend_v == 400);
    slider_to(sel, a1); CHECK(pend_v == 0); slider_to(sel, a0); CHECK(pend_v == 400);
    pend = NULL;

    printf("the manual speed shows in Manual only\n");
    CHECK(row(&t[2]) >= 0 && row(&t[3]) < 0);
    t[2].active = 1; t[2].val = 1; rebuild(); CHECK(row(&t[3]) >= 0);
    t[2].val = 3; rebuild(); CHECK(row(&t[3]) < 0);

    printf("a list stops at its ends\n");
    sel = row(&t[4]); t[4].val = 2; t[4].active = 1;
    activate(); CHECK(t[4].val == 2); adjust(-1, 0); CHECK(t[4].val == 1);

    printf("an undervolt goes down one stage at a time, and only stays if it is kept\n");
    uv_register(&k_uv); rebuild();
    ph_ctl *u = &k_uv.row;
    sel = row(u); CHECK(sel >= 0);
    set_pending(u, -200, 1); commit_pending();                          /* a drag to the far end */
    CHECK(conf == u && conf_v == -25 && !uv_mv && !u->active);          /* asks, and for one stage */
    confirm_close(0); CHECK(!uv_mv && !conf);
    set_pending(u, -200, 1); commit_pending(); confirm_close(1);
    CHECK(uv_mv == -25 && trial.c == u && conf_kind == CK_MODE && ui_mode_trial());
    trial.end = 0; wndproc(hw, WM_TIMER, TM_TRIAL, 0);                  /* no answer */
    CHECK(!uv_mv && !u->active && !trial.c);
    set_pending(u, -10, 0); commit_pending(); CHECK(uv_mv == -10 && trial.c); confirm_close(1);
    CHECK(uv_mv == -10 && u->val == -10 && !trial.c && !conf);          /* the first question is answered */
    set_pending(u, -15, 0); commit_pending(); CHECK(uv_mv == -15 && trial.c); trial_end(0); CHECK(uv_mv == -10 && u->val == -10);
    set_pending(u, -120, 1); commit_pending(); CHECK(conf == u && conf_v == -35 && uv_mv == -10); confirm_close(0);
    set_pending(u, -5, 0); commit_pending(); CHECK(uv_mv == -5 && !trial.c && !conf);                   /* the other way needs nothing */
    ph_ctl_reset(u); uv_forget(); set_pending(u, -5, 0); commit_pending(); CHECK(conf == u && !uv_mv);  /* Revert everything: asked again */
    confirm_close(0);

    printf("whose settings they are\n");
    set_line(b, 128); TEXT_IS(b, L"Settings for all games");
    for_on = 1; profile = L"game.exe"; set_line(b, 128); TEXT_IS(b, L"Plugged-in settings for game.exe");
    for_row.val = 1; set_line(b, 128); TEXT_IS(b, L"Battery settings for game.exe");
    for_row.val = 0;

    /* Segoe UI is as wide as its stand-in here within a few percent: 8 % to spare */
    printf("the footer fits and can be read\n");
    HDC dc = CreateCompatibleDC(NULL);
    for (int i = 0; i < 32; i++) {
        has_pad = i & 1; key_ok = !(i & 2); own = (i & 4) != 0;
        sel = i & 8 ? row(&t[1]) : row(&t[0]);
        conf = i & 16 ? &t[0] : NULL;
        foot_hint(b, 128);
        if (text_w(dc, f_small, b) * 108 / 100 > pw - S(2 * PAD)) { printf("  \"%ls\"\n", b); CHECK(!"fits"); }
        CHECK(has_pad || conf || locked(cur()) || wcsstr(b, L"Close"));
    }
    conf = NULL;
    CHECK((lum(C_DIM) + 0.05) / (lum(C_HDR) + 0.05) >= 4.5);

    printf("the live line and the toasts fit\n");
    int room = pw - S(56) - S(PAD);
    fr.fps = 118; fr.low1 = 104;
    for (on = 0; on < 2; on++) {
        as = (ph_auto_state){ .target = 120, .power_mw = 128800, .cpu_mhz = 3850, .gpu_mhz = 2800 };
        update_live(); TEXT_IS(live, on ? L"118/120 FPS \x00B7 128.8 W \x00B7 CPU \x2264" L"3.8 \x00B7 GPU \x2264" L"2.8 GHz" :
                                          L"118 FPS (1% 104) \x00B7 CPU 3.8 GHz \x00B7 GPU 3.8 GHz");
        CHECK(text_w(dc, f_small, live) * 108 / 100 <= room);
    }
    on = 1; as.gpu_mhz = 0; as.power_mw = -1; as.target = 0;
    update_live(); TEXT_IS(live, L"118 FPS (1% 104) \x00B7 CPU \x2264" L"3.8 GHz");
    fr.fps = 0; as.cpu_mhz = 0; as.target = 60; update_live(); TEXT_IS(live, L"AutoTDP waiting for a game");
    on = 0;
    CHECK(widest(dc, f_body, "src/main.c", "ui_toast(", pw - S(24) - S(28)) > 5);
    /* beside "Default (Auto)" and its arrows */
    CHECK(widest(dc, f_small, "src/sys/devices.c", "lstrcpynW(b, ", pw - 2 * S(PAD) - S(IND) - S(8) - text_w(dc, f_body, L"\x2039 Default (Auto)\x2039 ")) > 0);

    printf("a question does not outlive the settings it was asked about\n");
    ask(&t[0], 30, CK_HIGH); set_pending(&t[0], 31, 1); ui_drop();
    CHECK(!conf && !pend);
    trial.c = &t[4]; ask(&t[4], 1, CK_MODE); ui_drop(); CHECK(conf);     /* a mode on trial needs its answer */
    trial.c = NULL; conf = NULL;
    printf("a held direction gets on quickly on a long slider\n");
    int n = 0;
    sel = row(&t[5]); t[5].val = 20; t[5].active = 1; rebuild();
    ui_nav(IN_RIGHT); CHECK(pend == &t[5] && pend_v == 21);
    for (int r = 1; pend_v < 240 && n < 100; r++, n++) ui_nav(IN_RIGHT | r << 8);
    CHECK(pend_v == 240 && n < 40);                                     /* 90 ms each: under 4 s, 20 with single steps */
    for (int r = 1; r <= 6; r++) ui_nav(IN_LEFT | r << 8);
    CHECK(pend_v == 230); ui_nav(IN_LEFT); CHECK(pend_v == 229);        /* let go: single steps again */
    pend = NULL;
    sel = row(&t[6]); t[6].val = 5; t[6].active = 1; rebuild();
    ui_nav(IN_RIGHT | 50 << 8); CHECK(pend_v == 6);                     /* a value that needs care never jumps */
    pend = NULL;

    printf("a row that shows what holds now\n");
    sel = row(&t[8]); apply_val(&t[8], 2, 0); CHECK(!t[8].active && state == 2);
    state = 0; refresh_hw(1); value_text(row(&t[8]), b, 128); TEXT_IS(b, L"1 s"); CHECK(!holdable(&t[8]));

    printf("a screen mode is asked about once\n");
    char mk[64];
    if (mode_key(mk, sizeof mk) && hw) {
        cfg_set_str("modes", mk, NULL); t[7].val = t[7].active = 0; rate = 0;
        CHECK(!mode_known()); ui_mode_note(); CHECK(mode_known());
        apply_val(&t[7], 1, 0); CHECK(!conf && !trial.c && rate == 1);  /* seen before: no question */
        vis = 0; CHECK(ui_change(&t[7], 2) == 0 && rate == 2 && !vis); vis = 1;     /* and the key opens no menu */
        lstrcpyA(cfg_monitor, "OTHER"); ui_mode_note(); cfg_set_str("modes", "OTHER", NULL);
        mode_key(mk, sizeof mk); cfg_set_str("modes", mk, NULL);
        CHECK(ui_mode_ask(&t[7]) == 1 && conf == &t[7] && trial.c);     /* another monitor: asked */
        CHECK(ui_mode_ask(&t[7]) == -1);
        followed = 0; trial_end(1); CHECK(mode_known() && followed == 1); CHECK(ui_mode_ask(&t[7]) == 0);
        /* how the picture is fitted is no size or rate: always asked, and back without an answer */
        t[7].by_text = 0; rate = 0; t[7].active = 0;
        apply_val(&t[7], 1, 0); CHECK(conf == &t[7] && trial.c && rate == 1);
        trial.end = 0; wndproc(hw, WM_TIMER, TM_TRIAL, 0); CHECK(!trial.c && !t[7].active);
        t[7].by_text = 1;
        /* the screen or the program goes before the answer: the rate goes back, the row that follows stays on */
        cfg_set_str("modes", mk, NULL); t[8].active = 0; state = 1; followed = 0;
        CHECK(ui_mode_ask(&t[8]) == 1); ui_mode_revert();
        CHECK(!trial.c && !conf && backs == 1 && !followed && state == 1);
        CHECK(ui_mode_ask(&t[8]) == 1); trial_end(0); CHECK(backs == 1 && state == 0);      /* a "no" turns it off */
    } else printf("  (no screen here)\n");

    printf("the refresh rate while it follows the FPS target\n");
    t[7].active = 1; t[7].val = 2; rate = 0; t[7].lent = 1; rebuild();
    CHECK(locked(&t[7])); value_text(row(&t[7]), b, 128); TEXT_IS(b, L"AutoTDP \x00B7 1 s");
    rate = 0; ph_apply_all(0); CHECK(rate == 0);
    t[7].lent = 0; ph_apply_all(0); CHECK(rate == 2);
    CHECK(widest(dc, f_body, "src/hotkeys.c", "ui_toast(", pw - S(24) - S(28)) > 5);
    DeleteDC(dc);
    DeleteFileW(ini);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
