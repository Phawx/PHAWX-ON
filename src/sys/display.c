#include "phawx.h"
#include <string.h>

extern ph_backend bk_display;

#define MAX_RATES 24
#define MAX_RES   40
#define MAX_NEW   16

typedef struct { int w, h; } res_t;

/* the primary monitor and what it offers */
typedef struct lists {
    wchar_t dev[CCHDEVICENAME];
    char    mon[17];            /* its maker and model, "BOE0A1B" */
    int     ven;                /* PCI vendor of the graphics card it is on */
    int     w, h;               /* its own size */
    int     nrates, nmodes, rates[MAX_RATES];
    res_t   modes[MAX_RES];
} lists;

static lists now, next;
static wchar_t rate_txt[MAX_RATES][12], res_txt[MAX_RES][16];
static const wchar_t *rate_ch[MAX_RATES + 1];
static const wchar_t *res_ch[MAX_RES + 1];
static res_t new_res[MAX_NEW];
static wchar_t new_txt[MAX_NEW][16];
static const wchar_t *new_ch[MAX_NEW + 1];
static int applied_rate, applied_res;

static int row_rate(void);      /* the rate in Hz that the Refresh rate row holds, 0 = Default */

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

/* ---------- modes that the screen does not list ----------
   A smaller picture or a slower screen needs less power. The graphics driver of the screen
   that the rows above are about adds them; Windows then lists them like any other, and
   choosing one asks whether to keep it. No data of the screen itself is changed. */

static int gpu_modes(int op, const ph_screen *s, int w, int h, int hz)
{
    return now.ven == 0x1002 ? radeon_modes(op, s, w, h, hz) : now.ven == 0x8086 ? intel_modes(op, s, w, h, hz) : op == MD_CAN ? 0 : MD_REFUSED;
}

/* the first target of the primary screen; all of its fields may be missing but the mode */
#define PATHS 16
static int paths(DISPLAYCONFIG_PATH_INFO p[PATHS])
{
    DISPLAYCONFIG_MODE_INFO m[2 * PATHS];
    UINT32 np = PATHS, nm = PH_ARRAY(m);
    return QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, NULL) ? 0 : (int)np;
}

static void screen(ph_screen *s)
{
    DISPLAYCONFIG_PATH_INFO p[PATHS];
    DEVMODEW cur;
    ZeroMemory(s, sizeof *s);
    lstrcpyA(s->mon, now.mon);
    if (!cur_mode(&cur)) { s->w = (int)cur.dmPelsWidth; s->h = (int)cur.dmPelsHeight; s->hz = (int)cur.dmDisplayFrequency; }
    int n = paths(p);
    s->only = n == 1;
    for (int i = 0; i < n; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME d = { .header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof d, p[i].sourceInfo.adapterId, p[i].sourceInfo.id } };
        if (DisplayConfigGetDeviceInfo(&d.header) || lstrcmpiW(d.viewGdiDeviceName, now.dev)) continue;
        s->adapter = p[i].targetInfo.adapterId;
        s->target = p[i].targetInfo.id;
        return;
    }
}

uint64_t display_uid(const LUID *a, uint32_t target)
{
    DISPLAYCONFIG_TARGET_DEVICE_NAME d = { .header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof d, *a, target } };
    if (DisplayConfigGetDeviceInfo(&d.header) || !d.monitorDevicePath[0]) return 0;
    uint64_t h = 14695981039346656037ull;           /* the path names the model, the socket and the instance */
    for (const wchar_t *c = d.monitorDevicePath; *c; c++) h = (h ^ (*c >= L'A' && *c <= L'Z' ? *c | 32 : *c)) * 1099511628211ull;
    return h;
}

int display_plugged(void)
{
    static uint32_t last;
    DISPLAYCONFIG_PATH_INFO p[PATHS];
    uint32_t h = 2166136261u, was = last;
    int n = paths(p);
    if (!n) return 0;
    for (int i = 0; i < n; i++) {
        uint32_t k[] = { p[i].targetInfo.adapterId.LowPart, (uint32_t)p[i].targetInfo.adapterId.HighPart, p[i].targetInfo.id };
        for (int j = 0; j < PH_ARRAY(k); j++) h = (h ^ k[j]) * 16777619u;
    }
    last = h;
    return was && was != h;
}

static int add_mode(ph_ctl *c, int32_t v);
static int del_modes(ph_ctl *c, int32_t v);
static void rel_modes(ph_ctl *c) { del_modes(c, 0); }
static int store(ph_ctl *c, int32_t v) { (void)c; (void)v; return 0; }
static int sub_new(const ph_ctl *c, wchar_t *b, int n);

enum { K_RATE, K_HDR, K_RES, K_CUR, K_NEWHDR, K_NEWRES, K_NEWHZ, K_ADD, K_DEL, K_N };

static ph_ctl ctls[K_N] = {
    [K_RATE] = { .key = "display.refresh", .label = L"Refresh rate", .type = CT_CHOICE, .page = PG_QUICK, .order = 60,
                 .flags = CF_OPTIONAL | CF_PROFILE | CF_REAPPLY | CF_FLICKER, .choices = rate_ch, .get = get_rate, .set = set_rate,
                 .release = rel_rate, .by_text = 1 },
    [K_HDR] = { .key = NULL, .label = L"Display", .type = CT_HEADER, .page = PG_DISPLAY, .order = 0 },
    [K_RES] = { .key = "display.res", .label = L"Resolution", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 10,
                .flags = CF_OPTIONAL | CF_PROFILE | CF_REAPPLY | CF_FLICKER, .choices = res_ch, .get = get_res, .set = set_res,
                .release = rel_res, .by_text = 1 },
    [K_CUR] = { .key = NULL, .label = L"Current mode", .type = CT_INFO, .page = PG_DISPLAY, .order = 20, .fmt = fmt_cur },
    [K_NEWHDR] = { .label = L"More modes", .type = CT_HEADER, .page = PG_DISPLAY, .order = 21, .flags = CF_HIDDEN },
    [K_NEWRES] = { .key = "display.newres", .label = L"New resolution", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 22,
                   .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .choices = new_ch, .set = store, .sub = sub_new },
    [K_NEWHZ] = { .key = "display.newrate", .label = L"New refresh rate", .type = CT_SLIDER, .page = PG_DISPLAY, .order = 23, .min = 30, .max = 200,
                  .step = 1, .def = 40, .unit = L"Hz", .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .set = store },
    [K_ADD] = { .key = "display.addmode", .label = L"Add it", .type = CT_ACTION, .page = PG_DISPLAY, .order = 24, .set = add_mode, .release = rel_modes,
                .flags = CF_OPTIONAL | CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN,
                .desc = L"The graphics driver then offers this mode too. It stays after Phawx ON exits, until you remove it here. "
                        L"Not every screen can show it: when you choose it, the old one comes back by itself unless you keep it." },
    [K_DEL] = { .key = "display.delmodes", .label = L"Remove the added ones", .type = CT_ACTION, .page = PG_DISPLAY, .order = 25,
                .set = del_modes, .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN },
};

static int row_rate(void)
{
    const ph_ctl *r = &ctls[K_RATE];
    DEVMODEW cur;
    if (r->lent && !cur_mode(&cur)) return (int)cur.dmDisplayFrequency;     /* the FPS target's */
    return r->active ? now.rates[r->val] : 0;
}

static int added(void) { return cfg_any("radeon.rates") || cfg_any("intel.modes"); }

static int sub_new(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, ctls[K_NEWHZ].flags & CF_HIDDEN ? L"This driver takes no new refresh rates" : L"The GPU fits it to the screen", n);
    return TONE_DIM;
}

static void show_del(int have) { ctls[K_DEL].flags = (uint16_t)(have ? ctls[K_DEL].flags & ~CF_HIDDEN : ctls[K_DEL].flags | CF_HIDDEN); }

/* The list of new sizes: those of the screen's shape that Windows does not list. The
   screen's own is there where a refresh rate can be added to it. */
static void new_modes(void)
{
    static const uint16_t side[] = { 1440, 1200, 1080, 1050, 1000, 900, 864, 800, 720, 648, 640, 600, 576, 540, 480 };
    ph_screen s;
    screen(&s);
    int can = now.nmodes && now.w && now.h ? gpu_modes(MD_CAN, &s, 0, 0, 0) : 0, n = 0;
    int lo = now.w < now.h ? now.w : now.h, hi = now.w + now.h - lo;
    if (can & MD_RATES) new_res[n++] = (res_t){ now.w, now.h };
    for (int i = 0; can && i < PH_ARRAY(side) && n < MAX_NEW; i++) {
        int a = side[i], b = a * hi / lo, k = 0;
        if (a >= lo || a * hi % lo || b % 8 || b < 640) continue;
        res_t m = now.w < now.h ? (res_t){ a, b } : (res_t){ b, a };
        while (k < now.nmodes && (now.modes[k].w != m.w || now.modes[k].h != m.h)) k++;
        if (k == now.nmodes || can & MD_RATES) new_res[n++] = m;
    }
    for (int i = 0; i < n; i++) ph_swprintf(new_txt[i], PH_ARRAY(new_txt[i]), L"%dx%d", new_res[i].w, new_res[i].h), new_ch[i] = new_txt[i];
    new_ch[n] = NULL;
    ctls[K_NEWRES].max = n ? n - 1 : 0;
    if (ctls[K_NEWRES].val >= n) ctls[K_NEWRES].val = 0;
    int have = added();
    for (int k = K_NEWHDR; k < K_DEL; k++) {
        int there = k == K_NEWHZ ? n && can & MD_RATES : k == K_NEWHDR ? n || have : n;
        ctls[k].flags = (uint16_t)(there ? ctls[k].flags & ~CF_HIDDEN : ctls[k].flags | CF_HIDDEN);
    }
    show_del(have);
    ctls[K_ADD].active = have != 0;                 /* "Revert everything" removes them */
}

/* Windows may not say that the list has changed */
static void look_again(void) { show_del(ctls[K_ADD].active = added() != 0); PostMessageW(g_main, WM_DISPLAYCHANGE, 0, 0); }

static int add_mode(ph_ctl *c, int32_t v)
{
    ph_screen s;
    (void)c; (void)v;
    int i = ctls[K_NEWRES].val, hz = ctls[K_NEWHZ].flags & CF_HIDDEN ? 0 : ctls[K_NEWHZ].val;
    if (!new_ch[0] || i < 0 || !new_res[i].w) return -1;
    res_t m = new_res[i];
    if (hz && has_mode(m.w, m.h, hz)) { ui_toast(L"The screen has this mode already"); return -1; }
    screen(&s);
    int r = gpu_modes(MD_ADD, &s, m.w, m.h, hz);
    int own = m.w == now.w && m.h == now.h, k = 0;
    /* the Refresh rate row lists the rates of the screen's own size: there it is needed too, to be picked for another */
    while (k < now.nrates && now.rates[k] != hz) k++;
    if (!r && hz && !own && k == now.nrates) gpu_modes(MD_ADD, &s, now.w, now.h, hz);
    ui_toast(r == MD_WHICH ? L"Cannot tell which screen this is. Unplug the other one first" : r ? L"The driver does not take this mode" :
             own ? L"Added. Pick it under Refresh rate" : hz ? L"Added. Pick the resolution, then the refresh rate" : L"Added. Pick it under Resolution");
    if (r) return -1;
    cfg_mark_dirty();
    look_again();
    return 0;
}

static int del_modes(ph_ctl *c, int32_t v)
{
    ph_screen s;
    (void)c; (void)v;
    if (!added()) { ui_toast(L"There is none"); return 0; }
    screen(&s);
    int r = radeon_modes(MD_DEL, &s, 0, 0, 0), q = intel_modes(MD_DEL, &s, 0, 0, 0);
    ui_toast(r == MD_IN_USE || q == MD_IN_USE ? L"In use now. Choose another mode first" : added() ? L"The others go when their screen is connected" : L"Removed");
    cfg_mark_dirty();
    look_again();
    return 0;
}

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
    int32_t v = ctls[K_RATE].val;
    if (!applied_res) return;
    int on = ctls[K_RATE].lent ? !get_rate(c, &v) : ctls[K_RATE].active;
    restore();
    if (on) set_rate(&ctls[K_RATE], v);
}

static int find_primary(lists *l)
{
    DISPLAY_DEVICEW dd = { .cb = sizeof dd };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &dd, 0); i++) {
        if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) && (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) {
            lstrcpynW(l->dev, dd.DeviceName, PH_ARRAY(l->dev));
            const wchar_t *ven = wcsstr(dd.DeviceID, L"VEN_");      /* PCI\VEN_1002&DEV_... */
            for (int i = 4; ven && i < 8 && ven[i]; i++)
                l->ven = l->ven << 4 | (ven[i] <= L'9' ? ven[i] - L'0' : (ven[i] | 32) - L'a' + 10);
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
    l->w = bw;
    l->h = bh;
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
        if (k < nm) continue;
        if (nm < MAX_RES) nm++;
        else for (int i2 = k = 0; i2 < nm; i2++)    /* full: the smallest gives way */
            if ((int64_t)l->modes[i2].w * l->modes[i2].h < (int64_t)l->modes[k].w * l->modes[k].h) k = i2;
        if (l->modes[k].w * l->modes[k].h < w * h) l->modes[k] = (res_t){ w, h };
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
    new_modes();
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
        if (c[i]->lent) continue;                       /* display_follow_again comes next */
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
    display_plugged();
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
