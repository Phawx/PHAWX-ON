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
ph_backend bk_drv, bk_intel, bk_amd, bk_winpower, bk_nvidia, bk_amdgpu, bk_intelgpu, bk_display, bk_tweaks, bk_devices,
    bk_hwinfo, bk_plugins;
static int own, has_pad, key_ok = 1, refuse, pm = 2, on;
static const wchar_t *profile = L"";
int autotdp_owns(const ph_ctl *c) { return own && (c->flags & CF_AUTOTDP); }
int autotdp_live(const ph_ctl *c, int32_t *o) { (void)c; (void)o; return 0; }
int autotdp_running(void) { return on; }
int autotdp_start(void) { return 0; }
void autotdp_stop(void) {}
void autotdp_state(ph_auto_state *s) { memset(s, 0, sizeof *s); }
int fps_start(void) { return 0; }
void fps_stop(void) {}
int fps_status(void) { return pm; }
int fps_sample(ph_fps *f) { (void)f; return 0; }
void input_menu_open(int o) { (void)o; }
int input_has_pad(void) { return has_pad; }
int app_menu_key(void) { return key_ok; }
const wchar_t *app_profile(void) { return profile; }
void app_tray_update(void) {}
int ph_advanced(void) { return 0; }
void plugins_page_opened(void) {}
void wp_commit(void) {}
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

/* ---------- rows ---------- */
static int32_t hw_tdp = 15;
static int get_tdp(ph_ctl *c, int32_t *o) { (void)c; *o = hw_tdp; return 0; }
static int set_tdp(ph_ctl *c, int32_t v) { (void)c; if (refuse) return -1; hw_tdp = v; return 0; }
static const wchar_t *const fan_ch[] = { L"Auto", L"Manual", L"Full speed", L"Curve", NULL };
static const wchar_t *const cl_ch[] = { L"1 s", L"2 s", L"3 s", NULL };
static ph_ctl t[] = {
    { .key = "t.tdp", .label = L"TDP", .type = CT_SLIDER, .flags = CF_OPTIONAL | CF_PROFILE, .min = 5, .max = 35, .unit = L"W", .get = get_tdp, .set = set_tdp },
    { .key = "auto.cpumax", .label = L"CPU max clock", .type = CT_SLIDER, .order = 1, .min = 0, .max = 4700, .step = 100, .flags = CF_AUTOTDP },
    { .key = "x.fan.mode", .label = L"Fan mode", .type = CT_CHOICE, .order = 2, .choices = fan_ch, .flags = CF_OPTIONAL | CF_PROFILE },
    { .key = "x.fan.speed", .label = L"Manual fan speed", .type = CT_SLIDER, .order = 3, .min = 10, .max = 100, .step = 5, .flags = CF_PROFILE },
    { .key = "t.list", .label = L"List", .type = CT_CHOICE, .order = 4, .choices = cl_ch },
};
static ph_clk cpu = { .name = L"test", .min_mhz = 400, .max_mhz = 4700 };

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

int main(void)
{
    wchar_t b[128], tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    ph_swprintf(ini, MAX_PATH, L"%sphawx_ui_test_%lu.ini", tmp, GetCurrentProcessId());
    ui_tid = GetCurrentThreadId();
    ph_register_cpu_clk(&cpu);
    ph_register_ctls(t, PH_ARRAY(t));
    clock_limits();
    hw = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, NULL, NULL);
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
    adjust(1); CHECK(!pend || pend_v == 0);
    adjust(-1); CHECK(pend == &t[1] && pend_v == 4700); adjust(-1); CHECK(pend_v == 4600);
    adjust(1); adjust(1); CHECK(pend_v == 0);
    set_pending(&t[1], 500, 0); adjust(-1); adjust(-1); CHECK(pend_v == 400);
    slider_to(sel, a1); CHECK(pend_v == 0); slider_to(sel, a0); CHECK(pend_v == 400);
    pend = NULL;

    printf("the manual speed shows in Manual only\n");
    CHECK(row(&t[2]) >= 0 && row(&t[3]) < 0);
    t[2].active = 1; t[2].val = 1; rebuild(); CHECK(row(&t[3]) >= 0);
    t[2].val = 3; rebuild(); CHECK(row(&t[3]) < 0);

    printf("a list stops at its ends\n");
    sel = row(&t[4]); t[4].val = 2; t[4].active = 1;
    activate(); CHECK(t[4].val == 2); adjust(-1); CHECK(t[4].val == 1);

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
    DeleteDC(dc);
    DeleteFileW(ini);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
