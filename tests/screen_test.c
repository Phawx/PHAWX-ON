/* The rows for modes that a screen does not list: the real src/sys/display.c on made-up
   screens and drivers. Is a mode added on the screen that Refresh rate and Resolution are
   about, by its own driver, and does a long list keep its largest sizes?

   make sim     (runs it under wine off Windows) */

#include "phawx.h"
#include <stdio.h>
#include <stdarg.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL screen_test.c:%d: %s\n", __LINE__, #c); } } while (0)

/* ---------- Windows: two screens, the first or the second is the primary one ---------- */

typedef struct { int w, h, hz; } md;
static struct { const wchar_t *card, *mon; md now, own, list[64]; int n; } S[2];
static int prim, both = 1, posted, switches;
static DWORD boot = 5;                                  /* part of the adapter's id, another one after a driver restart */
static int of(const wchar_t *dev) { return dev[11] - L'1'; }

static BOOL f_devices(const wchar_t *dev, DWORD i, DISPLAY_DEVICEW *d, DWORD fl)
{
    (void)fl;
    if (i > (dev ? 0u : 1u)) return FALSE;
    int k = dev ? of(dev) : (int)i;
    wsprintfW(d->DeviceName, L"\\\\.\\DISPLAY%d", k + 1);
    lstrcpyW(d->DeviceID, dev ? S[k].mon : S[k].card);
    d->StateFlags = (k == prim ? DISPLAY_DEVICE_PRIMARY_DEVICE : 0) | DISPLAY_DEVICE_ATTACHED_TO_DESKTOP;
    return TRUE;
}
static BOOL f_settings(const wchar_t *dev, DWORD i, DEVMODEW *m, DWORD fl)
{
    (void)fl;
    int k = of(dev);
    if (i < 0xFFFFFFF0u && i >= (DWORD)S[k].n) return FALSE;
    md x = i == ENUM_CURRENT_SETTINGS ? S[k].now : i == ENUM_REGISTRY_SETTINGS ? S[k].own : S[k].list[i];
    m->dmPelsWidth = (DWORD)x.w; m->dmPelsHeight = (DWORD)x.h; m->dmDisplayFrequency = (DWORD)x.hz; m->dmBitsPerPel = 32;
    return TRUE;
}
static LONG f_change(const wchar_t *dev, DEVMODEW *m, HWND h, DWORD fl, void *p)
{
    (void)h; (void)fl; (void)p;
    int k = of(dev);
    switches++;
    S[k].now = m ? (md){ (int)m->dmPelsWidth, (int)m->dmPelsHeight, (int)m->dmDisplayFrequency } : S[k].own;
    return 0;
}
static LONG f_paths(UINT32 fl, UINT32 *np, DISPLAYCONFIG_PATH_INFO *p, UINT32 *nm, DISPLAYCONFIG_MODE_INFO *m, void *t)
{
    (void)fl; (void)m; (void)t;
    UINT32 n = both ? 2 : 1;
    if (*np < n) return ERROR_INSUFFICIENT_BUFFER;
    for (UINT32 i = 0; i < n; i++) {
        int k = both ? (int)i : prim;
        ZeroMemory(&p[i], sizeof p[i]);
        p[i].sourceInfo.adapterId.LowPart = p[i].targetInfo.adapterId.LowPart = boot;
        p[i].sourceInfo.id = (UINT32)k;
        p[i].targetInfo.id = 100u + (UINT32)k;
    }
    *np = n;
    *nm = 0;
    return 0;
}
static LONG f_info(DISPLAYCONFIG_DEVICE_INFO_HEADER *h)
{
    if (h->adapterId.LowPart != boot) return ERROR_INVALID_PARAMETER;
    if (h->type == DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME) { wsprintfW(((DISPLAYCONFIG_SOURCE_DEVICE_NAME *)h)->viewGdiDeviceName, L"\\\\.\\DISPLAY%u", h->id + 1); return 0; }
    if (h->id < 100 || h->id > 101) return ERROR_INVALID_PARAMETER;
    wsprintfW(((DISPLAYCONFIG_TARGET_DEVICE_NAME *)h)->monitorDevicePath, L"\\\\?\\DISPLAY#X#UID%u", h->id);
    return 0;
}
static BOOL f_post(HWND h, UINT m, WPARAM w, LPARAM l) { (void)h; (void)w; (void)l; posted += m == WM_DISPLAYCHANGE; return TRUE; }

#undef EnumDisplayDevicesW
#define EnumDisplayDevicesW f_devices
#define EnumDisplaySettingsExW f_settings
#define ChangeDisplaySettingsExW f_change
#define QueryDisplayConfig f_paths
#define DisplayConfigGetDeviceInfo f_info
#define PostMessageW f_post
#include "../src/sys/display.c"

/* ---------- what the program lends ---------- */

char cfg_monitor[17];
HWND g_main;
static wchar_t toast[128];
static struct { int op, w, h, hz, n; ph_screen s; } rad, intl;
static int have_r, have_i, answer, regs;
void ph_register_ctls(ph_ctl *c, int n) { (void)c; regs += n; }
void ph_log(const char *f, ...) { (void)f; }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...) { va_list a; va_start(a, f); int r = _vsnwprintf(b, (size_t)n, f, a); va_end(a); return r; }
int jr_get(int s, const wchar_t *n, void *d, DWORD cap) { (void)s; (void)n; (void)d; (void)cap; return 0; }
void jr_put(int s, const wchar_t *n, const void *d, DWORD len) { (void)s; (void)n; (void)d; (void)len; }
void cfg_load_row(ph_ctl *c, const wchar_t *e) { (void)e; c->active = 0; }
void cfg_front_sync(int a) { (void)a; }
void cfg_mark_dirty(void) { }
int cfg_any(const char *s) { return *s == 'r' ? have_r : have_i; }
void ui_toast(const wchar_t *t) { lstrcpynW(toast, t, 128); }
int radeon_modes(int op, const ph_screen *s, int w, int h, int hz)
{
    if (op == MD_CAN) return MD_SIZES | MD_RATES;
    rad.op = op; rad.w = w; rad.h = h; rad.hz = hz; rad.n++; rad.s = *s;
    if (!answer) have_r = op == MD_ADD;
    return answer;
}
int intel_modes(int op, const ph_screen *s, int w, int h, int hz)
{
    if (op == MD_CAN) return MD_SIZES;
    intl.op = op; intl.w = w; intl.h = h; intl.hz = hz; intl.n++; intl.s = *s;
    if (!answer) have_i = op == MD_ADD;
    return answer;
}

static int pick(const wchar_t *t) { ph_ctl *c = &ctls[K_NEWRES]; for (int i = 0; i <= c->max; i++) if (c->choices[i] && !wcscmp(c->choices[i], t)) { c->val = i; return 1; } return 0; }
static int hidden(int k) { return ctls[k].flags & CF_HIDDEN; }
static void moved(void) { if (display_changed()) display_use(NULL); }

int main(void)
{
    static const md panel[] = { { 1920, 1080, 60 }, { 1920, 1080, 120 }, { 1280, 720, 60 } };
    static const md tv[] = { { 3840, 2160, 60 }, { 1920, 1080, 60 }, { 1600, 900, 60 } };
    S[0].card = L"PCI\\VEN_8086&DEV_7D55"; S[0].mon = L"MONITOR\\BOE0A1B\\{x}\\0001"; S[0].now = S[0].own = panel[1];
    S[1].card = L"PCI\\VEN_1002&DEV_744C"; S[1].mon = L"MONITOR\\GSM5BBF\\{x}\\0001"; S[1].now = S[1].own = tv[0];
    memcpy(S[0].list, panel, sizeof panel); memcpy(S[1].list, tv, sizeof tv);
    S[0].n = S[1].n = 3;
    CHECK(d_probe() && !d_init() && regs == K_N);
    bk_display.alive = 1;

    /* on the panel, which Intel drives: sizes alone, of its shape, and none that is there already */
    CHECK(!hidden(K_NEWRES) && !hidden(K_ADD) && hidden(K_NEWHZ) && hidden(K_DEL));      /* nothing to remove yet */
    CHECK(pick(L"1600x900") && pick(L"1024x576") && !pick(L"1280x720") && !pick(L"1920x1080") && !pick(L"1440x900"));
    pick(L"1600x900");
    CHECK(!add_mode(NULL, 0) && intl.n == 1 && !rad.n && intl.w == 1600 && intl.h == 900 && !intl.hz && posted == 1);
    CHECK(!strcmp(intl.s.mon, "BOE0A1B") && intl.s.target == 100 && intl.s.adapter.LowPart == boot && !intl.s.only && intl.s.w == 1920 && intl.s.hz == 120);
    CHECK(ctls[K_ADD].active && !hidden(K_DEL) && wcsstr(toast, L"Resolution"));
    S[0].list[S[0].n++] = (md){ 1600, 900, 60 };
    moved();
    CHECK(!pick(L"1600x900"));
    int r = -1;
    for (int i = 0; res_ch[i]; i++) if (!wcscmp(res_ch[i], L"1600x900")) r = i;
    CHECK(r >= 0 && !set_res(&ctls[K_RES], r) && S[0].now.w == 1600);
    d_shutdown();
    CHECK(S[0].now.w == 1920 && S[0].now.hz == 120);

    /* the rate is lent to the FPS target, 60 Hz: putting the resolution again leaves it alone */
    S[0].list[S[0].n++] = (md){ 1280, 720, 120 };
    ph_ctl *res = &ctls[K_RES], *hz = &ctls[K_RATE];
    for (int i = 0; res_ch[i]; i++) if (!wcscmp(res_ch[i], L"1280x720")) res->val = i;
    CHECK(!set_res(res, res->val) && !set_rate(hz, 0));
    res->active = 1;
    hz->lent = 1;
    switches = 0;
    CHECK(S[0].now.w == 1280 && S[0].now.hz == 60 && !set_res(res, res->val) && !switches);
    hz->active = 1; hz->val = 1;                        /* also with a rate of the user's own, 120 Hz */
    CHECK(!set_res(res, res->val) && !switches);
    res->active = 0;
    rel_res(res);
    CHECK(S[0].now.w == 1920 && S[0].now.hz == 60);
    hz->active = hz->lent = 0;
    rel_rate(hz);
    CHECK(S[0].now.hz == 120);

    /* the television is the primary one: now the rows are about it, and Radeon has it */
    prim = 1;
    moved();
    CHECK(!hidden(K_NEWHZ) && pick(L"3840x2160") && pick(L"1920x1080"));
    ctls[K_NEWHZ].val = 60;
    CHECK(add_mode(NULL, 0) && !rad.n && wcsstr(toast, L"already"));
    ctls[K_NEWHZ].val = 40;
    pick(L"3840x2160");
    CHECK(!add_mode(NULL, 0) && rad.n == 1 && intl.n == 1 && rad.w == 3840 && rad.hz == 40 && !strcmp(rad.s.mon, "GSM5BBF") && rad.s.target == 101 && wcsstr(toast, L"Refresh rate"));
    /* a slower and smaller mode: the rate has to be in the Refresh rate row too */
    pick(L"1920x1080");
    CHECK(!add_mode(NULL, 0) && rad.n == 3 && rad.w == 3840 && rad.hz == 40);
    ctls[K_NEWHZ].val = 60;
    pick(L"1280x720");
    CHECK(!add_mode(NULL, 0) && rad.n == 4 && rad.w == 1280 && rad.h == 720 && rad.hz == 60);
    answer = MD_WHICH;
    CHECK(add_mode(NULL, 0) && wcsstr(toast, L"which screen"));
    answer = MD_IN_USE;
    del_modes(NULL, 0);
    CHECK(wcsstr(toast, L"In use") && ctls[K_ADD].active);
    answer = 0;
    ctls[K_ADD].release(&ctls[K_ADD]);                  /* "Revert everything" */
    CHECK(!have_r && !have_i && !ctls[K_ADD].active && hidden(K_DEL) && !wcscmp(toast, L"Removed"));

    /* which screens are on: a mode change is none, a screen or a driver restart is */
    CHECK(!display_plugged());
    S[1].now.hz = 30;
    CHECK(!display_plugged());
    both = 0;
    CHECK(display_plugged() && !display_plugged());
    boot = 6;
    CHECK(display_plugged());
    LUID a = { 6, 0 };
    CHECK(display_uid(&a, 100) && display_uid(&a, 100) != display_uid(&a, 101) && !display_uid(&a, 102));

    /* a list longer than the rows can hold loses its smallest sizes, not the screen's own */
    S[1].n = 0;
    for (int i = 0; i < 50; i++) S[1].list[S[1].n++] = (md){ 640 + 8 * i, 480, 60 };
    S[1].list[S[1].n++] = tv[0];
    moved();
    CHECK(now.nmodes == MAX_RES && now.modes[0].w == 3840 && now.modes[MAX_RES - 1].w > 640);
    printf("screen_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
