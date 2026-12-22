#include "phawx.h"
#include <string.h>

extern ph_backend bk_display;

#define MAX_RATES 16
#define MAX_RES   24

typedef struct { int w, h; } res_t;

/* the primary monitor and what it offers */
typedef struct lists {
    wchar_t dev[CCHDEVICENAME];
    char    mon[17];            /* its maker and model, "BOE0A1B" */
    int     nrates, nmodes, rates[MAX_RATES];
    res_t   modes[MAX_RES];
} lists;

static lists now, next;
static wchar_t rate_txt[MAX_RATES][12], res_txt[MAX_RES][16];
static const wchar_t *rate_ch[MAX_RATES + 1];
static const wchar_t *res_ch[MAX_RES + 1];
static int applied_rate, applied_res;

static int row_rate(void);      /* the Refresh rate row's choice in Hz, 0 = Default */

static int cur_mode(DEVMODEW *dm)
{
    ZeroMemory(dm, sizeof *dm);
    dm->dmSize = sizeof *dm;
    return EnumDisplaySettingsExW(now.dev, ENUM_CURRENT_SETTINGS, dm, 0) ? 0 : -1;
}

static int has_mode(int w, int h, int hz)
{
    DEVMODEW dm = { .dmSize = sizeof dm };
    for (DWORD i = 0; EnumDisplaySettingsExW(now.dev, i, &dm, 0); i++)
        if ((int)dm.dmPelsWidth == w && (int)dm.dmPelsHeight == h && (int)dm.dmDisplayFrequency == hz &&
            dm.dmBitsPerPel >= 24)
            return 1;
    return 0;
}

static int best_rate(int w, int h, int want)
{
    DEVMODEW dm = { .dmSize = sizeof dm };
    int best = 0, bd = 1 << 30, top = 0;
    for (DWORD i = 0; EnumDisplaySettingsExW(now.dev, i, &dm, 0); i++) {
        if ((int)dm.dmPelsWidth != w || (int)dm.dmPelsHeight != h || dm.dmBitsPerPel < 24) continue;
        int f = (int)dm.dmDisplayFrequency;
        if (f <= 1) continue;
        if (f > top) top = f;
        int d = f > want ? f - want : want - f;
        if (d < bd) { bd = d; best = f; }
    }
    return want > 0 ? best : top;
}

static void forget(void)
{
    applied_rate = applied_res = 0;
    jr_put(JR_BOOT, L"Screen", NULL, 0);
}

static int change(int w, int h, int hz)
{
    DEVMODEW cur;
    if (cur_mode(&cur)) return -1;
    if ((int)cur.dmPelsWidth == w && (int)cur.dmPelsHeight == h && (int)cur.dmDisplayFrequency == hz) return 0;
    DEVMODEW dm = { .dmSize = sizeof dm };
    dm.dmPelsWidth = w;
    dm.dmPelsHeight = h;
    dm.dmDisplayFrequency = hz;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    /* the mode outlives a run that is ended: the next one takes it back (d_init) */
    jr_put(JR_BOOT, L"Screen", now.dev, sizeof now.dev);
    LONG r = ChangeDisplaySettingsExW(now.dev, &dm, NULL, 0, NULL);
    if (r != DISP_CHANGE_SUCCESSFUL) {
        ph_log("display: change %dx%d@%d failed %ld", w, h, hz, r);
        if (!applied_rate && !applied_res) forget();
        return -1;
    }
    return 0;
}

static void restore(void)
{
    ChangeDisplaySettingsExW(now.dev, NULL, NULL, 0, NULL);
    forget();
}

static int set_rate(ph_ctl *c, int32_t v)
{
    (void)c;
    if (v < 0 || v >= now.nrates) return -1;
    DEVMODEW cur;
    if (cur_mode(&cur)) return -1;
    int w = (int)cur.dmPelsWidth, h = (int)cur.dmPelsHeight;
    int hz = has_mode(w, h, now.rates[v]) ? now.rates[v] : best_rate(w, h, now.rates[v]);
    if (!hz || change(w, h, hz)) return -1;
    applied_rate = 1;
    return 0;
}

static int get_rate(ph_ctl *c, int32_t *out)
{
    (void)c;
    DEVMODEW cur;
    if (cur_mode(&cur) || !now.nrates) return -1;
    int f = (int)cur.dmDisplayFrequency, bi = 0, bd = 1 << 30;
    for (int i = 0; i < now.nrates; i++) {
        int d = now.rates[i] > f ? now.rates[i] - f : f - now.rates[i];
        if (d < bd) { bd = d; bi = i; }
    }
    *out = bi;
    return 0;
}

static int set_res(ph_ctl *c, int32_t v)
{
    (void)c;
    if (v < 0 || v >= now.nmodes) return -1;
    int w = now.modes[v].w, h = now.modes[v].h;
    /* not the rate of the mode it leaves, which may have been the best of a small mode */
    DEVMODEW reg = { .dmSize = sizeof reg };
    int f = row_rate();
    if (!f && EnumDisplaySettingsExW(now.dev, ENUM_REGISTRY_SETTINGS, &reg, 0)) f = (int)reg.dmDisplayFrequency;
    int hz = has_mode(w, h, f) ? f : best_rate(w, h, 0);
    if (!hz || change(w, h, hz)) return -1;
    applied_res = 1;
    return 0;
}

static int get_res(ph_ctl *c, int32_t *out)
{
    (void)c;
    DEVMODEW cur;
    if (cur_mode(&cur)) return -1;
    for (int i = 0; i < now.nmodes; i++)
        if (now.modes[i].w == (int)cur.dmPelsWidth && now.modes[i].h == (int)cur.dmPelsHeight) { *out = i; return 0; }
    return -1;
}

static void fmt_cur(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    DEVMODEW cur;
    if (cur_mode(&cur)) { lstrcpynW(b, L"Unknown", n); return; }
    ph_swprintf(b, n, L"%lux%lu @ %lu Hz", cur.dmPelsWidth, cur.dmPelsHeight, cur.dmDisplayFrequency);
}

static void rel_rate(ph_ctl *c);
static void rel_res(ph_ctl *c);

enum { K_RATE, K_HDR, K_RES, K_CUR, K_N };

static ph_ctl ctls[K_N] = {
    [K_RATE] = { .key = "display.refresh", .label = L"Refresh rate", .type = CT_CHOICE, .page = PG_QUICK, .order = 60,
                 .flags = CF_OPTIONAL | CF_PROFILE | CF_REAPPLY | CF_FLICKER, .choices = rate_ch, .get = get_rate, .set = set_rate,
                 .release = rel_rate, .by_text = 1 },
    [K_HDR] = { .key = NULL, .label = L"Display", .type = CT_HEADER, .page = PG_DISPLAY, .order = 0 },
    [K_RES] = { .key = "display.res", .label = L"Resolution", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 10,
                .flags = CF_OPTIONAL | CF_PROFILE | CF_REAPPLY | CF_FLICKER, .choices = res_ch, .get = get_res, .set = set_res,
                .release = rel_res, .by_text = 1 },
    [K_CUR] = { .key = NULL, .label = L"Current mode", .type = CT_INFO, .page = PG_DISPLAY, .order = 20, .fmt = fmt_cur },
};

static int row_rate(void) { const ph_ctl *r = &ctls[K_RATE]; return r->active ? now.rates[r->val] : 0; }

/* back at Default: the monitor's own mode, then the other choice again */
static void rel_rate(ph_ctl *c)
{
    (void)c;
    if (!applied_rate) return;
    restore();
    if (ctls[K_RES].active) set_res(&ctls[K_RES], ctls[K_RES].val);
}

static void rel_res(ph_ctl *c)
{
    (void)c;
    if (!applied_res) return;
    restore();
    if (ctls[K_RATE].active) set_rate(&ctls[K_RATE], ctls[K_RATE].val);
}

static int find_primary(lists *l)
{
    DISPLAY_DEVICEW dd = { .cb = sizeof dd };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &dd, 0); i++) {
        if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) && (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) {
            lstrcpynW(l->dev, dd.DeviceName, PH_ARRAY(l->dev));
            /* DeviceID: MONITOR\BOE0A1B\{4d36e96e-...}\0001 */
            const wchar_t *s = EnumDisplayDevicesW(l->dev, 0, &dd, 0) ? wcschr(dd.DeviceID, L'\\') : NULL;
            int k = 0;
            while (s && *++s && *s != L'\\' && k < PH_ARRAY(l->mon) - 1)
                l->mon[k++] = (*s >= L'0' && *s <= L'9') || (*s >= L'A' && *s <= L'Z') || (*s >= L'a' && *s <= L'z') ? (char)*s : '_';
            if (!k) lstrcpyA(l->mon, "monitor");
            return 0;
        }
        dd.cb = sizeof dd;
    }
    return -1;
}

static void collect(lists *l)
{
    DEVMODEW base = { .dmSize = sizeof base };
    if (!EnumDisplaySettingsExW(l->dev, ENUM_REGISTRY_SETTINGS, &base, 0) || base.dmPelsWidth == 0)
        EnumDisplaySettingsExW(l->dev, ENUM_CURRENT_SETTINGS, &base, 0);
    int bw = (int)base.dmPelsWidth, bh = (int)base.dmPelsHeight;
    int land = bw >= bh, nr = 0, nm = 0;
    DEVMODEW dm = { .dmSize = sizeof dm };
    for (DWORD i = 0; EnumDisplaySettingsExW(l->dev, i, &dm, 0); i++) {
        if (dm.dmBitsPerPel < 24) continue;
        int w = (int)dm.dmPelsWidth, h = (int)dm.dmPelsHeight, f = (int)dm.dmDisplayFrequency, k = 0;
        if (w == bw && h == bh && f > 1) {
            while (k < nr && l->rates[k] != f) k++;
            if (k == nr && nr < MAX_RATES) l->rates[nr++] = f;
        }
        if (w < 640 || h < 480 || (w >= h) != land) continue;
        for (k = 0; k < nm && (l->modes[k].w != w || l->modes[k].h != h); k++) {}
        if (k == nm && nm < MAX_RES) l->modes[nm++] = (res_t){ w, h };
    }
    for (int i = 1; i < nr; i++)
        for (int j = i; j > 0 && l->rates[j - 1] > l->rates[j]; j--) {
            int t = l->rates[j]; l->rates[j] = l->rates[j - 1]; l->rates[j - 1] = t;
        }
    for (int i = 1; i < nm; i++)
        for (int j = i; j > 0 && (int64_t)l->modes[j - 1].w * l->modes[j - 1].h < (int64_t)l->modes[j].w * l->modes[j].h; j--) {
            res_t t = l->modes[j]; l->modes[j] = l->modes[j - 1]; l->modes[j - 1] = t;
        }
    l->nrates = nr;
    l->nmodes = nm;
}

/* The built-in panel is the only screen. 1.5 and before saved a place in the list,
   which then still means what it meant; with another screen nobody can tell. */
static int panel_only(void)
{
    DISPLAYCONFIG_PATH_INFO p[1];
    DISPLAYCONFIG_MODE_INFO m[4];
    UINT32 np = PH_ARRAY(p), nm = PH_ARRAY(m);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, NULL) || np != 1) return 0;
    switch ((UINT32)p[0].targetInfo.outputTechnology) {
    case 0x80000000u:   /* internal */
    case 6:             /* LVDS */
    case 11:            /* DisplayPort embedded */
    case 13: return 1;  /* UDI embedded */
    default: return 0;
    }
}

/* put `next` in force: the rows' texts, and the monitor their values are saved for */
static void use_lists(void)
{
    int old = panel_only();
    now = next;
    for (int i = 0; i < now.nrates; i++)
        ph_swprintf(rate_txt[i], PH_ARRAY(rate_txt[i]), L"%d Hz", now.rates[i]), rate_ch[i] = rate_txt[i];
    for (int i = 0; i < now.nmodes; i++)
        ph_swprintf(res_txt[i], PH_ARRAY(res_txt[i]), L"%dx%d", now.modes[i].w, now.modes[i].h), res_ch[i] = res_txt[i];
    rate_ch[now.nrates] = res_ch[now.nmodes] = NULL;
    lstrcpyA(cfg_monitor, now.mon);
    static const uint8_t k[] = { K_RATE, K_RES };
    for (int i = 0; i < PH_ARRAY(k); i++) {
        ph_ctl *c = &ctls[k[i]];
        int n = i ? now.nmodes : now.nrates;
        c->old_index = old != 0;
        c->max = n - 1;
        c->flags = (uint16_t)(n < 2 ? c->flags | CF_HIDDEN : c->flags & ~CF_HIDDEN);
    }
}

int display_changed(void)
{
    if (!bk_display.alive) return 0;
    ZeroMemory(&next, sizeof next);
    if (find_primary(&next)) return 0;
    collect(&next);
    return memcmp(&next, &now, sizeof now) != 0;
}

void display_use(const wchar_t *exe)
{
    int moved = lstrcmpW(next.dev, now.dev) != 0;
    /* a mode set on a monitor that is still there but no longer the primary one */
    if (moved && (applied_rate || applied_res)) restore();
    if (moved || lstrcmpA(next.mon, now.mon)) forget();
    use_lists();
    ph_ctl *c[] = { &ctls[K_RES], &ctls[K_RATE] };
    for (int i = 0; i < PH_ARRAY(c); i++) cfg_load_row(c[i], NULL);
    cfg_front_sync(0);      /* the global values, before a profile's */
    for (int i = 0; i < PH_ARRAY(c); i++) cfg_load_row(c[i], exe);
    for (int i = 0; i < PH_ARRAY(c); i++) {
        if (!c[i]->active) c[i]->release(c[i]);
        else if (!(c[i]->flags & CF_HIDDEN)) c[i]->failed = c[i]->set(c[i], c[i]->val) != 0;
    }
}

int display_refresh(void)
{
    HMONITOR m = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi = { 0 };
    mi.cbSize = sizeof mi;
    if (!m || !GetMonitorInfoW(m, (MONITORINFO *)&mi)) return 0;
    DEVMODEW dm = { .dmSize = sizeof dm };
    if (!EnumDisplaySettingsExW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm, 0)) return 0;
    return dm.dmDisplayFrequency > 1 ? (int)dm.dmDisplayFrequency : 0;
}

static int d_probe(void)
{
    return find_primary(&next) == 0;
}

static int d_init(void)
{
    wchar_t dev[CCHDEVICENAME];
    if (jr_get(JR_BOOT, L"Screen", dev, sizeof dev) == sizeof dev) {
        ph_log("display: back to the mode from before an unclean exit");
        ChangeDisplaySettingsExW(dev, NULL, NULL, 0, NULL);
        forget();
    }
    collect(&next);
    use_lists();
    ph_register_ctls(ctls, K_N);
    return 0;
}

static void d_shutdown(void)
{
    if (applied_rate || applied_res) restore();
}

ph_backend bk_display = {
    "display",
    L"Display",
    BK_SYS,
    d_probe,
    d_init,
    d_shutdown,
    NULL,
    NULL,
    0
};
