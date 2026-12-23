#include "phawx.h"
#include <string.h>

static wchar_t dir[MAX_PATH];
static wchar_t ini[MAX_PATH];

const wchar_t *cfg_dir(void)
{
    if (!dir[0]) {
        GetModuleFileNameW(NULL, dir, MAX_PATH);
        wchar_t *s = dir + lstrlenW(dir);
        while (s > dir && s[-1] != L'\\') s--;
        *s = 0;
        if (s > dir) s[-1] = 0;
    }
    return dir;
}

/* The profile functions write a file in the PC's code page unless it starts with a
   UTF-16 mark, and a game called ゲーム.exe would become [game:???.exe]. New files get
   the mark. An older one, or one an editor saved in another encoding, is converted once,
   into a new file that then takes its place, so whatever goes wrong the settings are
   still there. */
static void to_utf16(void)
{
    wchar_t tmp[MAX_PATH + 8];
    DWORD n, w = 0;
    HANDLE f = CreateFileW(ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    n = GetFileSize(f, NULL);
    char *a = n < 4u << 20 ? ph_alloc(n + 1) : NULL;
    int ok = a && ReadFile(f, a, n, &w, NULL) && w == n;
    CloseHandle(f);
    if (!ok || (n >= 2 && !memcmp(a, "\xFF\xFE", 2))) { ph_free(a); return; }
    int u8 = n >= 3 && !memcmp(a, "\xEF\xBB\xBF", 3), len = 0;
    int be = n >= 2 && !memcmp(a, "\xFE\xFF", 2);      /* UTF-16 the other way round */
    const char *t = u8 ? a + 3 : a;
    int tn = (int)n - (u8 ? 3 : 0);
    wchar_t *o = ph_alloc(((size_t)n + 1) * sizeof(wchar_t));
    if (o && be) {
        len = tn = (int)n / 2 - 1;
        for (int i = 0; i <= tn; i++) o[i] = (wchar_t)((uint8_t)a[2 * i] << 8 | (uint8_t)a[2 * i + 1]);
    } else if (o) {
        o[0] = 0xFEFF;
        len = tn ? MultiByteToWideChar(u8 ? CP_UTF8 : CP_ACP, 0, t, tn, o + 1, tn) : 0;
    }
    ph_free(a);
    if (o && (len || !tn)) {
        ph_swprintf(tmp, PH_ARRAY(tmp), L"%s.new", ini);
        f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            n = (DWORD)(len + 1) * sizeof(wchar_t);
            ok = WriteFile(f, o, n, &w, NULL) && w == n && FlushFileBuffers(f);
            CloseHandle(f);
            if (!ok || !MoveFileExW(tmp, ini, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) DeleteFileW(tmp);
        }
    }
    ph_free(o);
}

/* Resolved on first use, so backends and plugins can read settings before cfg_load. */
static void cfg_open(void)
{
    if (ini[0]) return;
    ph_swprintf(ini, MAX_PATH, L"%s\\phawx.ini", cfg_dir());
    HANDLE f = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    else if (GetLastError() != ERROR_FILE_EXISTS) {
        wchar_t app[MAX_PATH];
        if (GetEnvironmentVariableW(L"APPDATA", app, MAX_PATH)) {
            ph_swprintf(dir, MAX_PATH, L"%s\\PhawxON", app);
            CreateDirectoryW(dir, NULL);
            ph_swprintf(ini, MAX_PATH, L"%s\\phawx.ini", dir);
            f = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        }
    }
    to_utf16();
}

const wchar_t *cfg_file(void)
{
    cfg_open();
    return ini;
}

void cfg_load(void)
{
    cfg_open();
    cfg_load_profile(NULL);
    cfg_dc_use(!g_plat.on_ac);
}

/* a value that does not fit is cut after its last whole UTF-8 character */
static void w2a(const wchar_t *w, char *a, int n)
{
    char t[512 * 3 + 1];
    if (n <= 0) return;
    int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, t, sizeof t, NULL, NULL) - 1;
    if (k < 0) k = 0;
    if (k > n - 1) {
        k = n - 1;
        while (k > 0 && ((unsigned char)t[k] & 0xC0) == 0x80) k--;
    }
    for (int i = 0; i < k; i++) a[i] = t[i];
    a[k] = 0;
}

static void sec_for(const wchar_t *exe, wchar_t *out, int n)
{
    if (!exe || !exe[0]) lstrcpynW(out, L"global", n);
    else ph_swprintf(out, n, L"game:%s", exe);
}

int cfg_get_str(const char *sec, const char *key, char *out, int n)
{
    wchar_t ws[128], wk[128], wv[512];
    cfg_open();
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, 128) || !MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 128)) {
        if (n) out[0] = 0;
        return 0;
    }
    DWORD r = GetPrivateProfileStringW(ws, wk, L"\x01", wv, 512, ini);
    if (r == 1 && wv[0] == 1) { if (n) out[0] = 0; return 0; }
    w2a(wv, out, n);
    return 1;
}

/* a value longer than 511 characters is refused rather than written empty */
int cfg_set_str(const char *sec, const char *key, const char *v)
{
    wchar_t ws[128], wk[128], wv[512];
    cfg_open();
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, 128) || !MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 128))
        return -1;
    if (v && !MultiByteToWideChar(CP_UTF8, 0, v, -1, wv, 512)) return -1;
    return WritePrivateProfileStringW(ws, wk, v ? wv : NULL, ini) ? 0 : -1;
}

void cfg_clear(const char *sec)
{
    wchar_t ws[128];
    cfg_open();
    if (MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, 128)) WritePrivateProfileStringW(ws, NULL, NULL, ini);
}

int cfg_any(const char *sec)
{
    wchar_t ws[128], b[8];
    cfg_open();
    return MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, 128) && GetPrivateProfileSectionW(ws, b, 8, ini) > 0;
}

static int parse_int(const char *b, int def)
{
    int neg = b[0] == '-', v = 0;
    const char *p = b + neg;
    if (*p < '0' || *p > '9') return def;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        for (p += 2; *p; p++) {
            int d = (*p >= '0' && *p <= '9') ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
            if (d < 0) break;
            v = v * 16 + d;
        }
    } else {
        for (; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
    }
    return neg ? -v : v;
}

int cfg_get_int(const char *sec, const char *key, int def)
{
    char b[32];
    if (!cfg_get_str(sec, key, b, sizeof b) || !b[0]) return def;
    return parse_int(b, def);
}

void cfg_set_int(const char *sec, const char *key, int v)
{
    char b[32];
    ph_snprintf(b, sizeof b, "%d", v);
    cfg_set_str(sec, key, b);
}

int cfg_any_profile(void)
{
    DWORD n = 32768, r;
    int hit = 0;
    cfg_open();
    wchar_t *b = ph_alloc(n * sizeof(wchar_t));
    if (!b) return 0;
    r = GetPrivateProfileSectionNamesW(b, n, ini);
    for (wchar_t *s = b; r && s < b + r && *s; s += lstrlenW(s) + 1)
        if (!_wcsnicmp(s, L"game:", 5)) { hit = 1; break; }
    ph_free(b);
    return hit;
}

/* the programs with a profile, one after the other, each ended by a 0, the last by two; the caller frees it */
wchar_t *cfg_profiles(int *n)
{
    DWORD cch = 32768, r;
    cfg_open();
    *n = 0;
    wchar_t *b = ph_alloc(cch * sizeof(wchar_t)), *o = b;
    if (!b) return NULL;
    r = GetPrivateProfileSectionNamesW(b, cch, ini);
    for (wchar_t *s = b, *next; r && s < b + r && *s; s = next) {
        next = s + lstrlenW(s) + 1;
        if (_wcsnicmp(s, L"game:", 5) || !s[5]) continue;
        for (s += 5; (*o++ = *s++); ) {}
        ++*n;
    }
    *o = 0;
    return b;
}

int cfg_has_profile(const wchar_t *exe)
{
    wchar_t s[160], b[8];
    cfg_open();
    sec_for(exe, s, 160);
    return GetPrivateProfileSectionW(s, b, 8, ini) > 0;
}

/* ---------- on-battery values ----------
   val/active always hold the value in force, so the backends, AutoTDP and the
   reapply read them as before. While plugged in a battery value waits in dc_val;
   on battery the plugged-in one waits in ac_val/ac_active. Only rows saved per game
   profile take one, so a profile carries its own; nothing is read or done unless
   one exists or the power source changes. */

static int dc_in;

int cfg_dc_able(const ph_ctl *c)
{
    return c && c->key && (c->flags & CF_PROFILE) && !(c->flags & CF_NOSAVE) &&
           (c->type == CT_SLIDER || c->type == CT_TOGGLE || c->type == CT_CHOICE);
}

int cfg_dc_in(void) { return dc_in; }

void cfg_dc_use(int on)
{
    on = on != 0;
    if (on == dc_in) return;
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!c->dc) continue;
        if (on) {
            c->ac_val = c->val;
            c->ac_active = c->active;
            c->val = c->dc_val;
            c->active = 1;
        } else {
            /* a battery value something reset to Default is gone */
            if (c->active) c->dc_val = c->val;
            else c->dc = 0;
            c->val = c->ac_val;
            c->active = c->ac_active;
        }
    }
    dc_in = on;
}

void cfg_dc_power(int dc)
{
    if ((dc != 0) == dc_in) return;
    cfg_dc_use(dc);
    if (dc) return;     /* ph_apply_all puts the battery values in */
    /* back on the plugged-in set: what it has at Default goes back to Default */
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (c->dc && !c->active && !c->lent && !autotdp_owns(c)) ph_ctl_reset(c);
    }
}

int cfg_dc_get(const ph_ctl *c, int set, int32_t *v)
{
    set = set != 0;
    if (cfg_dc_able(c) && c->dc && set != dc_in) {
        if (set) { *v = c->dc_val; return 1; }
        *v = c->ac_val;
        return c->ac_active;
    }
    *v = c->val;
    return c->active;
}

int cfg_dc_edit(ph_ctl *c, int set, int32_t v)
{
    set = set != 0;
    if (!cfg_dc_able(c)) return ph_ctl_apply(c, v);
    v = PH_CLAMP(v, c->min, c->max);
    if (set == dc_in) {
        /* the set in force: the hardware takes it */
        int fresh = set && !c->dc;
        if (fresh) { c->ac_val = c->val; c->ac_active = c->active; }
        int r = ph_ctl_apply(c, v);
        if (!r && fresh) c->dc = 1;
        if (c->two_src) wp_sources(c);
        return r;
    }
    if (set) { c->dc_val = v; c->dc = 1; }                  /* plugged in: kept for battery */
    else if (c->dc) { c->ac_val = v; c->ac_active = 1; }    /* on battery, which has its own */
    else return ph_ctl_apply(c, v);                         /* on battery, the same value */
    c->dirty = 1;
    if (c->two_src) wp_sources(c);
    return 0;
}

void cfg_dc_clear(ph_ctl *c, int set)
{
    if (!cfg_dc_able(c)) { ph_ctl_reset(c); return; }
    if (set) {
        if (!c->dc) return;
        c->dc = 0;
        c->dirty = 1;
        if (c->two_src && !dc_in) wp_sources(c);
        if (!dc_in) return;
        /* on battery: back to the plugged-in value */
        if (!c->ac_active) ph_ctl_reset(c);
        else if (ph_ctl_apply(c, c->ac_val)) c->val = c->ac_val;
        return;
    }
    if (dc_in && c->dc) c->ac_active = 0, c->ac_val = c->def, c->dirty = 1;
    else ph_ctl_reset(c);
    if (c->two_src) wp_sources(c);
}

static void dc_sec_for(const wchar_t *exe, wchar_t *out, int n)
{
    if (!exe || !exe[0]) lstrcpynW(out, L"dc", n);
    else ph_swprintf(out, n, L"dc:game:%s", exe);
}

/* ---------- whole sections ----------
   A section is read and written in one call each. A save only writes when a value
   differs from the file, and keeps the lines of rows that are not here now (a plugin
   that is off, another monitor). */

/* every row; the per-game ones; the others; and the battery values of each */
enum { SV_ALL, SV_GAME, SV_REST, SV_DC = 4, SV_DC_GAME, SV_DC_REST };

static int per_game(const ph_ctl *c) { return (c->flags & CF_PROFILE) && !c->all_games; }

static int saves(const ph_ctl *c, int what)
{
    if (!c->key || (c->flags & CF_NOSAVE) || c->type == CT_ACTION || c->type == CT_INFO || c->type == CT_HEADER) return 0;
    if (what & SV_DC && !cfg_dc_able(c)) return 0;
    what &= ~SV_DC;
    return what == SV_ALL || (what == SV_GAME) == per_game(c);
}

static wchar_t *trim(wchar_t *s)
{
    while (*s == L' ' || *s == L'\t') s++;
    wchar_t *e = s + lstrlenW(s);
    while (e > s && (e[-1] == L' ' || e[-1] == L'\t')) *--e = 0;
    return s;
}

/* keys are plain ASCII, and the ini ignores case */
static int key_eq(const char *a, const wchar_t *b)
{
    for (; *a && *b; a++, b++)
        if ((wchar_t)*a != *b && (*b > 127 || (*a | 32) != (*b | 32))) return 0;
    return !*a && !*b;
}

char cfg_monitor[17];

/* the key a row is saved under */
static const char *save_key(const ph_ctl *c)
{
    static char k[64];
    if (c->by_text != 1) return c->key;
    ph_snprintf(k, sizeof k, "%s@%s", c->key, cfg_monitor);
    return k;
}

/* the row a line belongs to; *old: it is a list position saved by 1.5 or before */
static int row_of(const wchar_t *k, int what, int *old)
{
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        const ph_ctl *c = ph_ctl_at(i);
        if (!saves(c, what)) continue;
        *old = c->by_text == 1 && key_eq(c->key, k);
        if (*old || key_eq(save_key(c), k)) return i;
    }
    return -1;
}

/* the section as "key=value" strings; the caller frees it */
static wchar_t *read_sec(const wchar_t *ws, DWORD *len)
{
    for (DWORD n = 8192;; n *= 4) {
        wchar_t *b = ph_alloc(n * sizeof(wchar_t));
        if (!b) return NULL;
        *len = GetPrivateProfileSectionW(ws, b, n, ini);
        if (*len < n - 2 || n > 1u << 20) return b;
        ph_free(b);
    }
}

void cfg_del_like(const char *sec, const char *head)
{
    wchar_t ws[128], h[64], *b;
    DWORD r;
    cfg_open();
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, 128) || !MultiByteToWideChar(CP_UTF8, 0, head, -1, h, 64)) return;
    int n = lstrlenW(h);
    b = read_sec(ws, &r);
    for (wchar_t *l = b, *next; b && l < b + r && *l; l = next) {
        wchar_t *e = wcschr(l, L'=');
        next = l + lstrlenW(l) + 1;
        if (!e || _wcsnicmp(l, h, n)) continue;
        *e = 0;
        WritePrivateProfileStringW(ws, l, NULL, ini);
    }
    ph_free(b);
}

/* splits a line in place; its value, or NULL when there is none */
static wchar_t *split(wchar_t *l, wchar_t **eq)
{
    for (*eq = l; **eq && **eq != L'='; ++*eq) {}
    if (!**eq || *l == L';') return NULL;
    **eq = 0;
    return *eq + 1;
}

static void load_sec(const wchar_t *ws, int what, const ph_ctl *only)
{
    DWORD r;
    wchar_t *b = read_sec(ws, &r), *eq, *v;
    uint8_t *seen = ph_alloc((size_t)ph_ctl_count() + 1);
    for (wchar_t *l = b; b && seen && l < b + r && *l; l = eq + lstrlenW(eq) + 1) {
        int old, i;
        if (!(v = split(l, &eq))) { eq = l; continue; }
        eq = v;
        if ((i = row_of(trim(l), what, &old)) < 0) continue;
        ph_ctl *c = ph_ctl_at(i);
        /* a line under the row's own key counts before an old one, in any order */
        if ((only && c != only) || (old && (seen[i] || !c->old_index))) continue;
        if (!old) seen[i] = 1;
        char a[32];
        int32_t x = c->def;
        w2a(trim(v), a, sizeof a);
        int on = a[0] && a[0] != 'd';
        if (c->by_name) on = *v && lstrcmpW(trim(v), L"d");
        if (on && (c->by_text || c->by_name) && !old) {
            for (x = c->max; x >= 0 && lstrcmpiW(c->choices[x], trim(v)); x--) {}
            if (x < 0 && c->by_text == 2 && a[0] >= '0' && a[0] <= '9' && (x = parse_int(a, -1)) > c->max) x = -1;
            on = x >= 0;        /* a mode this monitor (or a plan this PC) does not offer changes nothing, and stays saved */
            if (!on) c->held = 1;
        } else if (on) {
            x = parse_int(a, c->def);
            if (old && x > c->max) on = 0;
            x = PH_CLAMP(x, c->min, c->max);
        }
        if (what & SV_DC) {
            c->dc = on != 0;
            if (on) c->dc_val = x;
        } else {
            c->active = on != 0;
            c->val = on ? x : c->def;
        }
    }
    ph_free(seen);
    ph_free(b);
}

/* what a row's line should hold: 1 = b, -1 = no line, 0 = leave the file as it is */
static int line_for(const ph_ctl *c, int what, wchar_t *b, int n)
{
    int32_t v;
    int on = (!(what & SV_DC) || c->dc) && cfg_dc_get(c, what & SV_DC, &v);
    if (!on && c->held && !c->dirty) return 0;
    if (!on && what & SV_DC) return -1;
    if (!on) lstrcpynW(b, L"d", n);
    else if (c->by_text || c->by_name) lstrcpynW(b, c->choices[v], n);
    else ph_swprintf(b, n, L"%d", (int)v);
    return 1;
}

static int app(wchar_t *o, int k, const wchar_t *s)
{
    lstrcpyW(o + k, s);
    return k + lstrlenW(s);
}

static int forget;      /* cfg_save_fresh: the choices kept for other monitors go too */

static void save_sec(const wchar_t *ws, int what)
{
    DWORD r = 0;
    int n = ph_ctl_count(), changed = 0, k = 0, old, i;
    wchar_t *b = read_sec(ws, &r), *eq, *v, t[64], key[96], one[64];
    if (!b) return;
    wchar_t *o = ph_alloc((r + 2 + (size_t)n * (PH_ARRAY(key) + PH_ARRAY(t))) * sizeof(wchar_t));
    uint8_t *done = ph_alloc((size_t)n + 1);
    int one_set = 0;
    if (!o || !done) goto out;
    for (wchar_t *l = b; l < b + r && *l; l = eq + lstrlenW(eq) + 1) {
        int w = 0;
        if (!(v = split(l, &eq))) { k = app(o, k, l) + 1; eq = l; continue; }
        eq = v;
        i = row_of(trim(l), what, &old);
        if (forget && i < 0 && wcschr(l, L'@')) { changed += 2; continue; }
        if (i >= 0 && !(old && !ph_ctl_at(i)->old_index)) {
            w = line_for(ph_ctl_at(i), what, t, PH_ARRAY(t));
            if (old && w) { changed += 2; continue; }       /* written again below, by value */
            if (done[i]) { changed += 2; continue; }        /* a second line for the same key */
            done[i] = !old;
            if (w > 0 && !lstrcmpW(t, trim(v))) w = 0;
        }
        if (w) {
            changed++;
            lstrcpynW(key, trim(l), PH_ARRAY(key));
            if ((one_set = w > 0)) lstrcpyW(one, t);
        }
        if (w < 0) continue;
        k = app(o, k, l);
        k = app(o, k, L"=");
        k = app(o, k, w ? t : v) + 1;
    }
    for (i = 0; i < n; i++) {
        const ph_ctl *c = ph_ctl_at(i);
        if (done[i] || !saves(c, what) || line_for(c, what, t, PH_ARRAY(t)) <= 0) continue;
        if (what != SV_GAME && !lstrcmpW(t, L"d")) continue;      /* no line means Default, except in a profile */
        if (!MultiByteToWideChar(CP_UTF8, 0, save_key(c), -1, key, PH_ARRAY(key))) continue;
        changed++;
        one_set = 1;
        lstrcpyW(one, t);
        k = app(o, k, key);
        k = app(o, k, L"=");
        k = app(o, k, t) + 1;
    }
    o[k] = 0;
    /* one value alone keeps the comments of a hand-edited file */
    if (changed && !k) WritePrivateProfileStringW(ws, NULL, NULL, ini);
    else if (changed == 1) WritePrivateProfileStringW(ws, key, one_set ? one : NULL, ini);
    else if (changed) WritePrivateProfileSectionW(ws, o, ini);
out:
    ph_free(done);
    ph_free(o);
    ph_free(b);
}

/* loads into the plugged-in set and its battery values, then puts back whichever
   set was in force */
static void load_from(const wchar_t *exe, const ph_ctl *only)
{
    wchar_t ws[168];
    int was = dc_in;
    cfg_open();
    cfg_dc_use(0);
    if (!exe) for (int i = 0, n = ph_ctl_count(); i < n; i++) if (!only || ph_ctl_at(i) == only) ph_ctl_at(i)->held = 0;
    sec_for(exe, ws, PH_ARRAY(ws));
    load_sec(ws, exe ? SV_GAME : SV_ALL, only);
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if ((only && c != only) || (exe && !per_game(c))) continue;
        c->dc = 0;
        c->dirty = 0;
    }
    dc_sec_for(exe, ws, PH_ARRAY(ws));
    load_sec(ws, exe ? SV_DC_GAME : SV_DC, only);
    cfg_dc_use(was);
}

void cfg_load_profile(const wchar_t *exe) { load_from(exe, NULL); }

void cfg_load_row(ph_ctl *c, const wchar_t *exe)
{
    c->active = c->dc = 0;
    c->val = c->def;
    load_from(NULL, c);
    if (exe && exe[0]) load_from(exe, c);
}

static void save_to(const wchar_t *exe, int what)
{
    wchar_t ws[168];
    cfg_open();
    sec_for(exe, ws, PH_ARRAY(ws));
    save_sec(ws, what);
    dc_sec_for(exe, ws, PH_ARRAY(ws));
    save_sec(ws, what | SV_DC);
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!saves(c, what)) continue;
        if (c->dirty || c->active) c->held = 0;     /* its line was written over */
        c->dirty = 0;
    }
}

void cfg_save_profile(const wchar_t *exe) { save_to(exe, exe && exe[0] ? SV_GAME : SV_ALL); }

/* with a game's profile in force its rows go into the profile and only the others
   into the global section, so a game profile never leaks into global */
void cfg_save_all(const wchar_t *exe)
{
    cfg_save_profile(exe);
    if (exe && exe[0]) save_to(NULL, SV_REST);
}

void cfg_save_fresh(void)
{
    for (int i = 0, n = ph_ctl_count(); i < n; i++) ph_ctl_at(i)->held = 0;
    forget = 1;
    cfg_save();
    forget = 0;
}

/* ---------- whose change it was ----------
   A game without a profile runs on the global set, so what is changed while it is in front
   lands there. Once its profile is saved those changes are the game's alone: the global set
   gets back what it had without them. What was changed in front of any other program, or
   the desktop, stays global. Known by the exe's name, so a restart of the game changes nothing. */

#define MAX_APART 4
typedef struct { int32_t val, dc_val; uint16_t active, dc; } ph_was;     /* no padding: compared as bytes */

static wchar_t front[64];               /* what is in front, "" = the desktop */
static int front_on;                    /* ... and the global set is in force */
static ph_was *since;                   /* the per-game rows when it came to the front */
static wchar_t apart[MAX_APART][64];    /* programs with changes of their own; the rows without them */
static ph_was *rows_of(int k) { return since + (k + 1) * ph_ctl_count(); }     /* -1 = since */

static ph_was was_of(int i)
{
    const ph_ctl *c = ph_ctl_at(i);
    ph_was w = { 0 };
    int32_t v;
    if (!cfg_dc_able(c) || !per_game(c)) return w;
    if (cfg_dc_get(c, 0, &v)) { w.active = 1; w.val = v; }
    if (c->dc && cfg_dc_get(c, 1, &v)) { w.dc = 1; w.dc_val = v; }
    return w;
}

static int same(const ph_was *a, const ph_was *b) { return !memcmp(a, b, sizeof *a); }

static int apart_of(const wchar_t *exe)
{
    int k = MAX_APART - 1;
    while (k >= 0 && lstrcmpiW(apart[k], exe)) k--;
    return k;
}

/* exe is in front now, NULL = a game's profile is in force */
void cfg_front(const wchar_t *exe)
{
    static int next;
    int n = ph_ctl_count();
    if (front_on && exe && !lstrcmpiW(exe, front)) return;
    int own = front_on && front[0] ? apart_of(front) : -1;
    for (int i = 0; front_on && i < n; i++) {
        ph_was w = was_of(i);
        if (same(&w, &since[i])) continue;
        if (own < 0 && front[0]) {
            if ((own = apart_of(L"")) < 0) own = next++ % MAX_APART;
            memcpy(rows_of(own), since, (size_t)n * sizeof *since);
            lstrcpyW(apart[own], front);
        }
        for (int k = 0; k < MAX_APART; k++) if (k != own) rows_of(k)[i] = w;
    }
    front_on = exe && (since || (since = ph_alloc((size_t)n * (MAX_APART + 1) * sizeof *since)));
    if (!front_on) return;
    lstrcpynW(front, exe, PH_ARRAY(front));
    for (int i = 0; i < n; i++) since[i] = was_of(i);
}

/* what is in force now is everyone's: after Revert everything, or for the rows
   whose list came with another monitor */
void cfg_front_sync(int all)
{
    for (int i = 0, n = ph_ctl_count(); since && i < n; i++)
        for (int k = -1; k < MAX_APART; k++)
            if (all || ph_ctl_at(i)->by_text) rows_of(k)[i] = was_of(i);
}

static void swap_rows(ph_was *k)
{
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!cfg_dc_able(c) || !per_game(c)) continue;
        ph_was w = { c->val, c->dc_val, c->active, c->dc };
        c->val = k[i].val; c->dc_val = k[i].dc_val;
        c->active = (uint8_t)k[i].active; c->dc = (uint8_t)k[i].dc;
        c->dirty = 0;
        k[i] = w;
    }
}

/* the profile of the program in front was saved: writes the global set without that
   program's changes. The rows themselves stay as they are. */
void cfg_front_saved(void)
{
    if (!front_on) { cfg_save(); return; }
    int was = dc_in, own = front[0] ? apart_of(front) : -1;
    ph_was *w = rows_of(own);
    /* other programs took its earlier changes for global ones */
    for (int i = 0, n = ph_ctl_count(); i < n; i++)
        for (int k = 0; k < MAX_APART; k++)
            if (k != own && same(&rows_of(k)[i], &since[i])) rows_of(k)[i] = w[i];
    cfg_dc_use(0);
    swap_rows(w);
    save_to(NULL, SV_ALL);
    swap_rows(w);
    cfg_dc_use(was);
    if (own >= 0) apart[own][0] = 0;
    front_on = 0;
}

/* ---------- one value where there were several ----------
   A row that an earlier version kept per game and on battery, and that is the same everywhere
   now. Of all its values the one that goes the least way to that side (-1 or 1) becomes the only
   one, and Default is one of them: a set must not get more than it had. The lines of the others
   go, but only once the new value is in the file. *most: the one that went the furthest. */
int cfg_one_set(ph_ctl *c, int side, int *most)
{
    const DWORD cch = 32768;
    char sec[400], a[32];
    int lines = 0, differ = 0, on, ok = 1;
    cfg_open();
    wchar_t *b = ph_alloc(cch * sizeof(wchar_t));
    if (!b) return 0;
    DWORD r = GetPrivateProfileSectionNamesW(b, cch, ini);
    on = cfg_get_str("global", c->key, a, sizeof a) && a[0] && a[0] != 'd';
    int32_t v = on ? parse_int(a, c->def) : c->def;
    *most = v;
    for (int go = 0; go < 2 && ok; go++) {
        for (wchar_t *s = b; r && s < b + r && *s; s += lstrlenW(s) + 1) {
            int dc = !_wcsnicmp(s, L"dc:game:", 8) || !lstrcmpiW(s, L"dc");
            if (!dc && _wcsnicmp(s, L"game:", 5)) continue;
            w2a(s, sec, sizeof sec);
            if (!cfg_get_str(sec, c->key, a, sizeof a)) continue;
            lines++;
            if (go) { cfg_set_str(sec, c->key, NULL); continue; }
            int is = a[0] && a[0] != 'd';
            if (dc && !is) continue;            /* as plugged in */
            int32_t x = is ? parse_int(a, c->def) : c->def;
            differ |= x != v;
            if ((x - *most) * side > 0) *most = x;
            if ((x - v) * side < 0) { v = x; on = is; }
        }
        if (!lines) break;
        if (!go && differ) {
            ph_snprintf(a, sizeof a, "%d", (int)v);
            ok = !cfg_set_str("global", c->key, on ? a : NULL);
        }
    }
    ph_free(b);
    if (!differ) return 0;
    c->active = on != 0;
    c->val = on ? PH_CLAMP(v, c->min, c->max) : c->def;
    c->dirty = 1;
    return 1;
}

/* A row that is the same everywhere now: the lines of its own that games and the battery had go.
   Returns how many of them held another value. */
int cfg_drop_sets(const char *key)
{
    const DWORD cch = 32768;
    char sec[400], a[32], g[32];
    int k = 0;
    cfg_open();
    wchar_t *b = ph_alloc(cch * sizeof(wchar_t));
    if (!b) return 0;
    if (!cfg_get_str("global", key, g, sizeof g)) lstrcpyA(g, "d");
    DWORD r = GetPrivateProfileSectionNamesW(b, cch, ini);
    for (wchar_t *s = b; r && s < b + r && *s; s += lstrlenW(s) + 1) {
        if (_wcsnicmp(s, L"dc:game:", 8) && lstrcmpiW(s, L"dc") && _wcsnicmp(s, L"game:", 5)) continue;
        w2a(s, sec, sizeof sec);
        if (!cfg_get_str(sec, key, a, sizeof a)) continue;
        k += a[0] && a[0] != 'd' && strcmp(a, g);
        cfg_set_str(sec, key, NULL);
    }
    ph_free(b);
    return k;
}

/* ---------- high limits ask once ---------- */

int32_t ph_ask_above(int32_t start, int32_t rated)
{
    int32_t p = start + (start / 4 > 5000 ? start / 4 : 5000);
    if (p < rated) p = rated;
    return (p + 999) / 1000 * 1000;
}

static int past(const ph_ctl *c, int32_t v) { return c->ask < 0 ? v < c->ask : v > c->ask; }

/* A value already past the point was the user's choice before. The answer is kept,
   and read only when it matters. */
int cfg_ask(ph_ctl *c, int32_t v)
{
    char k[96];
    if (!c->ask || !past(c, v) || (c->active && past(c, c->val))) return 0;
    ph_snprintf(k, sizeof k, "ask.%s", c->key);
    if (!cfg_get_int("global", k, 0)) return 1;
    c->ask = 0;
    return 0;
}

void cfg_ask_yes(ph_ctl *c)
{
    char k[96];
    if (!c->ask) return;
    ph_snprintf(k, sizeof k, "ask.%s", c->key);
    cfg_set_int("global", k, 1);
    c->ask = 0;
}

/* a game profile and its battery values */
void cfg_del_profile(const wchar_t *exe)
{
    wchar_t s[168];
    if (!exe || !exe[0]) return;
    cfg_open();
    sec_for(exe, s, PH_ARRAY(s));
    WritePrivateProfileStringW(s, NULL, NULL, ini);
    dc_sec_for(exe, s, PH_ARRAY(s));
    WritePrivateProfileStringW(s, NULL, NULL, ini);
}

void cfg_save(void)
{
    cfg_save_profile(NULL);
}
