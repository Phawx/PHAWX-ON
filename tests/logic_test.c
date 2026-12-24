/* Tests of the parts of Phawx ON that need no hardware, built with the native
   compiler against tests/native/windows.h (files live in memory).

   make test */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <wctype.h>
#include "phawx.h"

/* ---------- the code under test ---------- */
#include "../src/config.c"
#include "../src/registry.c"
#include "../src/sessionlog.c"
/* the TDP rows are the real ones, on a pretend register */
#define ctls intel_ctls
#include "../src/cpu/intel.c"
#undef ctls

static int bad, checks;
#define CHECK(c) do { checks++; if (!(c)) { bad++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------- what they need from the rest of Phawx ON ---------- */

ph_platform g_plat;
HWND g_main;
ph_backend bk_drv, bk_inteltune, bk_amd, bk_winpower, bk_nvidia, bk_amdgpu, bk_intelgpu, bk_display, bk_tweaks, bk_wake,
    bk_devices, bk_hwinfo, bk_plugins;
static int owned;
int autotdp_owns(const ph_ctl *c) { (void)c; return owned; }
void wp_commit(void) {}
int uv_is(const ph_ctl *c) { return c->key && !strcmp(c->key, "cpu.uv"); }
static int marked;
void cfg_mark_dirty(void) { marked++; }
void wp_sources(ph_ctl *c) { if (c->set) c->set(c, c->val); }
void ph_log(const char *fmt, ...) { (void)fmt; }
void *ph_alloc(size_t n) { return calloc(1, n); }
void ph_free(void *p) { free(p); }

/* the Windows %s (a wide string in a wide format) is %ls here */
int ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...)
{
    wchar_t f[256];
    int k = 0;
    for (const wchar_t *p = fmt; *p && k < 250; p++) {
        f[k++] = *p;
        if (p[0] == L'%' && p[1] == L's') f[k++] = L'l';
    }
    f[k] = 0;
    va_list ap;
    va_start(ap, fmt);
    int r = vswprintf(b, (size_t)n, f, ap);
    va_end(ap);
    if (n > 0) b[n - 1] = 0;
    return r;
}

int ph_snprintf(char *b, int n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(b, (size_t)n, fmt, ap);
    va_end(ap);
    return r;
}

DWORD GetModuleFileNameW(HANDLE m, wchar_t *b, DWORD n) { (void)m; lstrcpynW(b, L"C:\\Phawx\\PhawxON.exe", (int)n); return (DWORD)lstrlenW(b); }
/* files: phawx.ini and what lies beside it are kept as bytes, and can be locked or refused; the
   session log's files are recorded, with what was written to the last one */
typedef struct { wchar_t path[300]; char *d; DWORD n; uint64_t t; int ro, held, cant; } mfile;    /* held: no delete or replace; cant: no reading either */
static mfile fs[8];
static uint64_t fs_now = 1;
static int fs_nocreate, fs_full, ini_writes, bytes_out;     /* no new files here; no room for more than so many bytes; new files that took the place of phawx.ini */
static DWORD last_err;
static mfile *fs_find(const wchar_t *p)
{
    for (int i = 0; i < 8; i++) if (fs[i].path[0] && !wcscasecmp(fs[i].path, p)) return &fs[i];
    return NULL;
}
static wchar_t f_path[8][300];
static int f_n, f_open, f_closed, f_writes, f_dir_ok = 1;
static char f_data[65536];
static int f_len;
static HANDLE const F_LOG = (HANDLE)(intptr_t)0x10;
int ph_exe_dir(wchar_t *out, int n) { lstrcpynW(out, L"C:\\Phawx", n); return 0; }
HANDLE CreateFileW(const wchar_t *n, DWORD a, DWORD s, void *sa, DWORD c, DWORD f, HANDLE t)
{
    int l = lstrlenW(n);
    if (l > 10 && !wcscmp(n + l - 10, L"~write.tmp")) return f_dir_ok ? (HANDLE)(intptr_t)0x11 : INVALID_HANDLE_VALUE;
    if (l > 4 && !wcscmp(n + l - 4, L".csv")) {
        if (f_n < 8) lstrcpynW(f_path[f_n++], n, 300);
        f_open++;
        f_len = 0;
        return F_LOG;
    }
    mfile *m = fs_find(n);
    last_err = 0;
    if (m && c == CREATE_NEW) { last_err = ERROR_FILE_EXISTS; return INVALID_HANDLE_VALUE; }
    if (m && (m->cant || (a & GENERIC_WRITE && (m->held || m->ro)))) { last_err = ERROR_SHARING_VIOLATION; return INVALID_HANDLE_VALUE; }
    if (m) return m;
    if (c != CREATE_NEW || fs_nocreate) { last_err = c == CREATE_NEW ? 5 : ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    for (m = fs; m->path[0]; m++) {}
    memset(m, 0, sizeof *m);
    lstrcpynW(m->path, n, 300);
    m->t = ++fs_now;
    return m;
}
BOOL CloseHandle(HANDLE h) { if (h == F_LOG) f_closed++; return TRUE; }
DWORD GetFileSize(HANDLE h, DWORD *hi) { return ((mfile *)h)->n; }
BOOL ReadFile(HANDLE h, void *b, DWORD n, DWORD *r, void *ov) { mfile *m = h; *r = n < m->n ? n : m->n; memcpy(b, m->d, *r); return TRUE; }
BOOL FlushFileBuffers(HANDLE h) { return TRUE; }
BOOL DeleteFileW(const wchar_t *p)
{
    mfile *m = fs_find(p);
    if (!m || m->held || m->cant) return FALSE;
    free(m->d);
    memset(m, 0, sizeof *m);
    return TRUE;
}
BOOL MoveFileExW(const wchar_t *a, const wchar_t *b, DWORD f)
{
    mfile *m = fs_find(a), *o = fs_find(b);
    if (!m || (o && (o->held || o->cant || o->ro))) return FALSE;
    if (o) DeleteFileW(b);
    lstrcpynW(m->path, b, 300);
    if (wcsstr(b, L"phawx.ini") && !wcsstr(b, L"ini.")) ini_writes++;
    return TRUE;
}
DWORD GetFileAttributesW(const wchar_t *p) { mfile *m = fs_find(p); return m ? m->ro ? 1 : 0x20 : INVALID_FILE_ATTRIBUTES; }
BOOL GetFileAttributesExW(const wchar_t *p, int lv, void *d)
{
    WIN32_FILE_ATTRIBUTE_DATA *a = d;
    mfile *m = fs_find(p);
    memset(a, 0, sizeof *a);
    if (!m) return FALSE;
    a->dwFileAttributes = m->ro ? 1 : 0x20;
    a->ftLastWriteTime.dwLowDateTime = (DWORD)m->t;
    a->nFileSizeLow = m->n;
    return TRUE;
}
static void put_bytes(const wchar_t *p, const void *b, size_t n)
{
    mfile *m = fs_find(p);
    if (!m) m = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    free(m->d);
    m->d = malloc(n + 1);
    memcpy(m->d, b, n);
    m->n = (DWORD)n;
    m->t = ++fs_now;
}
int CompareStringOrdinal(const wchar_t *a, int na, const wchar_t *b, int nb, BOOL icase)
{
    if (na < 0) na = lstrlenW(a);
    if (nb < 0) nb = lstrlenW(b);
    int r = wcsncasecmp(a, b, (size_t)(na < nb ? na : nb));
    return r ? r < 0 ? 1 : 3 : na == nb ? CSTR_EQUAL : na < nb ? 1 : 3;
}
BOOL WriteFile(HANDLE h, const void *b, DWORD n, DWORD *w, void *ov)
{
    if (h != F_LOG) {
        mfile *m = h;
        if (fs_full && (int)n > fs_full) return FALSE;
        bytes_out += (int)n;
        put_bytes(m->path, b, n);
        *w = n;
        return TRUE;
    }
    if (f_len + (int)n > (int)sizeof f_data) return FALSE;
    memcpy(f_data + f_len, b, n);
    f_len += (int)n;
    f_data[f_len] = 0;
    f_writes++;
    *w = n;
    return TRUE;
}
void GetLocalTime(SYSTEMTIME *t) { memset(t, 0, sizeof *t); t->wYear = 2026; t->wMonth = 11; t->wDay = 24; t->wHour = 14; t->wMinute = 3; t->wSecond = 5; }
DWORD GetLastError(void) { return last_err; }
DWORD GetEnvironmentVariableW(const wchar_t *n, wchar_t *b, DWORD sz) { lstrcpynW(b, L"C:\\Users\\u\\AppData\\Local", (int)sz); return (DWORD)lstrlenW(b); }
BOOL CreateDirectoryW(const wchar_t *p, void *sa) { return TRUE; }

/* ASCII is all the tests use */
int WideCharToMultiByte(UINT cp, DWORD fl, const wchar_t *w, int nw, char *a, int na, const char *d, BOOL *u)
{
    int n = nw < 0 ? lstrlenW(w) + 1 : nw;
    if (n > na) return 0;
    for (int i = 0; i < n; i++) a[i] = (char)w[i];
    return n;
}

int MultiByteToWideChar(UINT cp, DWORD fl, const char *a, int na, wchar_t *w, int nw)
{
    int n = na < 0 ? (int)strlen(a) + 1 : na;
    if (n > nw) return 0;
    for (int i = 0; i < n; i++) w[i] = (unsigned char)a[i];
    return n;
}

/* ---------- phawx.ini as somebody else reads and writes it ---------- */

#define INI L"C:\\Phawx\\phawx.ini"
typedef struct { const wchar_t *b; int n; } span;
static wchar_t ini_txt[200000];

/* the file's text, with or without Phawx ON's marks */
static wchar_t *ini_all(void)
{
    mfile *m = fs_find(INI);
    int n = m ? (int)(m->n / sizeof(wchar_t)) : 0;
    if (n) memcpy(ini_txt, m->d, (size_t)n * sizeof(wchar_t));
    ini_txt[n] = 0;
    return n && ini_txt[0] == 0xFEFF ? ini_txt + 1 : ini_txt;
}

/* the lines below [sec], from the file as it is */
static span ini_sec(const wchar_t *sec)
{
    wchar_t h[200], *t = ini_all();
    swprintf(h, 200, L"[%ls]\r\n", sec);
    for (wchar_t *p = t; *p; p++)
        if ((p == t || p[-1] == '\n') && !wcsncasecmp(p, h, wcslen(h))) {
            const wchar_t *b = p + wcslen(h), *e = b;
            while (*e && *e != '[') { while (*e && *e != '\n') e++; if (*e) e++; }
            return (span){ b, (int)(e - b) };
        }
    return (span){ NULL, 0 };
}
/* the value in the line at p when it is this key's */
static const wchar_t *ini_val(const wchar_t *p, const wchar_t *key)
{
    size_t k = wcslen(key);
    if (wcsncasecmp(p, key, k)) return NULL;
    p += k + wcsspn(p + k, L" ");
    return *p == '=' ? p + 1 + wcsspn(p + 1, L" ") : NULL;
}
static const wchar_t *sec_find(const wchar_t *s, int add) { return ini_sec(s).b; }

static const wchar_t *ini_get(const wchar_t *sec, const wchar_t *key)
{
    static wchar_t b[512];
    span s = ini_sec(sec);
    for (const wchar_t *v, *p = s.b; p && p < s.b + s.n; p = wcschr(p, '\n') + 1)
        if ((v = ini_val(p, key))) { lstrcpynW(b, v, (int)wcscspn(v, L"\r\n") + 1); return b; }
    return L"<none>";
}

static void ini_text(const wchar_t *t)
{
    static wchar_t b[200000];
    b[0] = 0xFEFF;
    wcscpy(b + 1, t);
    put_bytes(INI, b, wcslen(b) * sizeof(wchar_t));
}

/* a line written by hand, or by an older version */
static void ini_put(const wchar_t *sec, const wchar_t *key, const wchar_t *v)
{
    static wchar_t n[200000];
    span s = ini_sec(sec);
    if (!s.b) { swprintf(n, 200000, L"%ls[%ls]\r\n%ls=%ls\r\n", ini_all(), sec, key, v); ini_text(n); return; }
    const wchar_t *p = s.b, *q;
    for (; p < s.b + s.n; p = wcschr(p, '\n') + 1) if (ini_val(p, key)) break;
    q = p < s.b + s.n ? wcschr(p, '\n') + 1 : p;
    const wchar_t *t = ini_txt[0] == 0xFEFF ? ini_txt + 1 : ini_txt;
    swprintf(n, 200000, L"%.*ls%ls=%ls\r\n%ls", (int)(p - t), t, key, v, q);
    ini_text(n);
}

/* no file: the next use is like the first one */
static void ini_forget(void)
{
    ini[0] = dir[0] = 0;
    free(txt); txt = NULL;
    tlen = tcap = changed = hold = fails = blind = start = odd = 0;
}
static void ini_reset(void)
{
    for (int i = 0; i < 8; i++) { free(fs[i].d); memset(&fs[i], 0, sizeof fs[i]); }
    fs_nocreate = fs_full = bytes_out = 0;
    ini_forget();
    cfg_file();
    ini_writes = 0;
}

/* ---------- controls with a fake piece of hardware behind them ---------- */

static int32_t hw_target = -1, hw_ui = -1;

/* MSR 0x610 of a machine with 15 W, 25 W in the short run, in 1/8 W */
#define FACTORY 0x00DD80C800DD8078ull
#define FACTORY_W 15000
static uint64_t msr = FACTORY;
static int msr_writes;
#define hw_tdp ((int32_t)((msr & 0x7FFF) * 125))
#define hw_boost ((int32_t)((msr >> 32 & 0x7FFF) * 125))

/* the temperature target: TjMax 110, 5 below it by the firmware, and bits of others around it */
#define TT0 0x056E1200ull
static uint64_t tt = TT0, reasons;
/* the second place for the power limits, in MCHBAR: PL1 and PL2 in 1/4 W here, 0 = not in force */
static uint32_t second[2];
int drv_pci_rd(uint32_t bdf, uint32_t off, uint32_t *v) { *v = off == 0x48 ? 0xFEDC0001u : 0; return off != 0x48 && off != 0x4C; }
int drv_mem_rd32(uint64_t pa, uint32_t *v)
{
    if (pa == 0xFEDC5938u) *v = 0xA0E02;
    else if (pa == 0xFEDC59A0u || pa == 0xFEDC59A4u) *v = second[pa >> 2 & 1];
    else return -1;
    return 0;
}
static int insist;
int ph_watch_insist(void) { return insist; }
void ph_watch_row(void) {}
int drv_ok(void) { return 1; }
int drv_rdmsr(uint32_t r, uint64_t *v)
{
    if (r == 0x610) *v = msr;
    else if (r == 0x606) *v = 0xA0E03;
    else if (r == 0x614) *v = 35ull * 8 << 32 | 3 * 8 << 16 | 15 * 8;
    else if (r == 0x1A2) *v = tt;
    else if (r == 0xCE) *v = 1ull << 30;
    else if (r == 0x64F) *v = reasons;
    else return -1;
    return 0;
}
static int msr_fail;                    /* so many writes are refused */
static int tt_locked;
int drv_wrmsr(uint32_t r, uint64_t v) { if (r == 0x1A2) { if (!tt_locked) tt = v; return 0; } if (r != 0x610 || (msr_fail && msr_fail--)) return -1; msr = v; msr_writes++; return 0; }
int drv_rdmsr_cpu(uint32_t r, int cpu, uint64_t *v) { return -1; }
void ph_set_cpu_temp_reader(int (*fn)(int *)) {}
void ph_set_core_reader(int (*fn)(int *, int *, int)) {}
void ph_set_power_reader(int k, int (*fn)(int *)) {}
int ph_core_cpu(int k) { return -1; }
int ph_core_aperf(int *m, int max) { return -1; }
double ph_qpc_ms(void) { return 0; }
static uint64_t now_ms = 1000000;
uint64_t ph_ms(void) { return now_ms; }
void ph_lock(CRITICAL_SECTION *c) {}
static int watched, toasts;
void ph_watch(void (*look)(void), int on) { watched = on; }
void ui_toast(const wchar_t *m) { toasts++; }
void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n) {}
static uint64_t tcc_note[2]; static int tcc_noted;
int jr_get(int boot, const wchar_t *name, void *d, DWORD n) { if (!tcc_noted || lstrcmpW(name, L"IntelTcc")) return 0; memcpy(d, tcc_note, n); return (int)n; }
void jr_put(int boot, const wchar_t *name, const void *d, DWORD n) { if (lstrcmpW(name, L"IntelTcc")) return; tcc_noted = n > 0; if (n) memcpy(tcc_note, d, n); }
static int set_target(ph_ctl *c, int32_t v) { (void)c; hw_target = v; return 0; }
static int set_ui(ph_ctl *c, int32_t v) { (void)c; hw_ui = v; return 0; }
static const wchar_t *const tch[] = { L"Refresh", L"Half", L"Custom", NULL };

static ph_ctl t_ctls[] = {
    { .key = "auto.target", .label = L"Target", .type = CT_CHOICE, .page = PG_QUICK, .flags = CF_PROFILE,
      .choices = tch, .set = set_target, .order = 2 },
    { .key = "app.uiscale", .label = L"UI scale", .type = CT_SLIDER, .page = PG_SETTINGS, .min = 75, .max = 200,
      .step = 5, .def = 100, .set = set_ui, .order = 4 },
};
static ph_ctl *tdp = &intel_ctls[C_PL1], *boost = &intel_ctls[C_PL2], *tgt = &t_ctls[0], *uis = &t_ctls[1];

static void ctl_fresh(void)
{
    for (int i = 0; i < nctls; i++) {
        ph_ctl *c = ph_ctl_at(i);
        c->active = 0; c->val = c->def; c->dc = 0; c->ac_active = 0; c->ac_val = c->dc_val = 0;
    }
    hw_target = hw_ui = -1;
    bk_intel.shutdown();
    msr = FACTORY;
    dc_in = 0;
}

static void power(int ac)
{
    g_plat.on_ac = ac;
    cfg_dc_power(!ac);
    ph_apply_all(0);
}

/* ---------- on-battery values ---------- */

static void test_dc(void)
{
    int32_t v;
    printf("on-battery values\n");
    ini_reset();
    ph_register_ctls(t_ctls, PH_ARRAY(t_ctls));
    bk_intel.init();
    ctl_fresh();
    g_plat.on_ac = 1;

    /* a config from before: one value, whatever the power source */
    ini_put(L"global", L"cpu.tdp", L"12000");
    cfg_load();
    ph_apply_all(0);
    CHECK(hw_tdp == 12000 && !tdp->dc);
    power(0);
    CHECK(hw_tdp == 12000 && tdp->val == 12000 && cfg_dc_in());
    power(1);
    CHECK(hw_tdp == 12000 && !cfg_dc_in());
    cfg_save();
    CHECK(!wcscmp(ini_get(L"dc", L"cpu.tdp"), L"<none>"));
    CHECK(!sec_find(L"dc", 0));

    /* plugged in, editing the battery set: nothing changes now */
    CHECK(cfg_dc_edit(tdp, 1, 8000) == 0);
    CHECK(hw_tdp == 12000 && tdp->val == 12000 && tdp->dc);
    CHECK(cfg_dc_get(tdp, 1, &v) == 1 && v == 8000);
    CHECK(cfg_dc_get(tdp, 0, &v) == 1 && v == 12000);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"12000"));
    CHECK(!wcscmp(ini_get(L"dc", L"cpu.tdp"), L"8000"));

    /* unplugged: the battery value goes in, the plugged-in one waits */
    power(0);
    CHECK(hw_tdp == 8000 && tdp->val == 8000 && tdp->active);
    CHECK(cfg_dc_get(tdp, 0, &v) == 1 && v == 12000);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"12000"));
    CHECK(!wcscmp(ini_get(L"dc", L"cpu.tdp"), L"8000"));

    /* on battery: the battery set is in force, the plugged-in one is kept */
    CHECK(cfg_dc_edit(tdp, 1, 9000) == 0 && hw_tdp == 9000);
    CHECK(cfg_dc_edit(tdp, 0, 16000) == 0 && hw_tdp == 9000);
    CHECK(cfg_dc_get(tdp, 0, &v) == 1 && v == 16000);
    CHECK(cfg_dc_edit(tdp, 1, 99999) == 0 && hw_tdp == tdp->max && tdp->max < 99999);   /* clamped like any value */
    CHECK(cfg_dc_edit(tdp, 1, 9000) == 0);

    /* a control that is not saved per game has one value */
    CHECK(cfg_dc_edit(uis, 1, 150) == 0 && hw_ui == 150 && !uis->dc);
    CHECK(cfg_dc_get(uis, 0, &v) && v == 150);

    /* hold-to-reset on the battery set: the same as plugged in again */
    cfg_dc_clear(tdp, 1);
    CHECK(!tdp->dc && hw_tdp == 16000 && tdp->val == 16000);
    power(1);
    CHECK(hw_tdp == 16000);

    /* plugged-in Default, a battery value: the hardware goes back to Default on AC */
    cfg_dc_clear(tdp, 0);
    CHECK(!tdp->active && msr == FACTORY);
    CHECK(cfg_dc_edit(tdp, 1, 7000) == 0 && hw_tdp == FACTORY_W);
    power(0);
    CHECK(hw_tdp == 7000);
    power(1);
    CHECK(msr == FACTORY && !tdp->active && tdp->dc);
    CHECK(cfg_dc_get(tdp, 1, &v) && v == 7000);

    /* AutoTDP holding the row: the swap leaves the hardware to it */
    owned = 1;
    int w = msr_writes;
    power(0);
    power(1);
    CHECK(msr_writes == w);
    owned = 0;

    /* saved, then read back on battery */
    CHECK(cfg_dc_edit(tgt, 0, 2) == 0 && cfg_dc_edit(tgt, 1, 1) == 0 && hw_target == 2);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"d"));
    CHECK(!wcscmp(ini_get(L"dc", L"auto.target"), L"1"));
    ctl_fresh();
    g_plat.on_ac = 0;
    cfg_load();
    ph_apply_all(0);
    CHECK(cfg_dc_in() && hw_tdp == 7000 && hw_target == 1);
    CHECK(cfg_dc_get(tdp, 0, &v) == 0 && cfg_dc_get(tgt, 0, &v) == 1 && v == 2);
    power(1);
    CHECK(hw_target == 2 && hw_tdp == FACTORY_W);

    /* a hand-edited [dc] line with spaces, a Default, a stray key */
    ini_put(L"dc", L"cpu.tdp ", L" 5000");
    ini_put(L"dc", L"auto.target", L"d");
    ini_put(L"dc", L"nothing.here", L"3");
    ctl_fresh();
    g_plat.on_ac = 1;
    cfg_load();
    CHECK(tdp->dc && tdp->dc_val == 5000 && !tgt->dc);

    /* a game profile carries its own battery values, and loses them with it */
    ctl_fresh();
    g_plat.on_ac = 1;
    ini_reset();
    cfg_load();
    CHECK(cfg_dc_edit(tdp, 0, 20000) == 0 && cfg_dc_edit(tdp, 1, 10000) == 0);
    cfg_save_profile(L"game.exe");
    CHECK(!wcscmp(ini_get(L"game:game.exe", L"cpu.tdp"), L"20000"));
    CHECK(!wcscmp(ini_get(L"dc:game:game.exe", L"cpu.tdp"), L"10000"));
    CHECK(!sec_find(L"dc", 0));
    ctl_fresh();
    cfg_load_profile(NULL);
    CHECK(!tdp->dc);
    g_plat.on_ac = 0;
    cfg_dc_use(1);
    cfg_load_profile(L"game.exe");
    CHECK(cfg_dc_in() && tdp->val == 10000 && cfg_dc_get(tdp, 0, &v) && v == 20000);
    cfg_del_profile(L"game.exe");
    CHECK(!sec_find(L"game:game.exe", 0) && !sec_find(L"dc:game:game.exe", 0));

    /* nothing to keep: a save writes no [dc] at all */
    ctl_fresh();
    g_plat.on_ac = 1;
    ini_reset();
    cfg_load();
    cfg_save();
    CHECK(!sec_find(L"dc", 0));
}

/* ---------- the power limits as a set ---------- */

static void test_limits(void)
{
    int32_t v;
    ph_ctl *t1 = &intel_ctls[C_TW1];
    printf("power limits\n");
    ctl_fresh();
    g_plat.on_ac = 1;
    /* the TDP is a cap: the boost TDP is the same, and goes back with it */
    CHECK(!watched);
    ph_ctl_apply(tdp, 30000);
    CHECK(hw_tdp == 30000 && hw_boost == 30000 && watched);
    ph_ctl_apply(tdp, 8000);
    CHECK(hw_tdp == 8000 && hw_boost == 8000);
    /* bursts only where the user asks for them, and never less than the TDP */
    ph_ctl_apply(boost, 25000);
    CHECK(hw_tdp == 8000 && hw_boost == 25000);
    ph_ctl_apply(boost, 6000);
    CHECK(hw_tdp == 8000 && hw_boost == 8000);
    ph_ctl_reset(boost);
    ph_ctl_apply(tdp, 20000);
    CHECK(hw_tdp == 20000 && hw_boost == 20000);
    /* one row reset leaves the others */
    ph_ctl_apply(boost, 28000);
    ph_ctl_apply(t1, 0);
    uint64_t all = msr;
    ph_ctl_reset(boost);
    CHECK(hw_tdp == 20000 && hw_boost == 20000 && get_tw(t1, &v) == 0 && v == 0);
    ph_ctl_apply(boost, 28000);
    CHECK(msr == all);
    ph_ctl_reset(tdp);
    CHECK(hw_tdp == FACTORY_W && hw_boost == 28000);
    ph_ctl_reset(t1);
    ph_ctl_reset(boost);
    CHECK(msr == FACTORY);
    int w = msr_writes;
    bk_intel.shutdown();
    CHECK(msr_writes == w);                 /* nothing left to put back */
    /* firmware brings its own limits with another power source: ours go back in, its are the originals */
    ph_ctl_apply(tdp, 9000);
    msr = 0x00DD80A000DD8050ull;            /* 10 W, 20 W */
    bk_intel.tick();
    CHECK(hw_tdp == 9000 && hw_boost == 9000);
    ph_ctl_reset(tdp);
    CHECK(msr == 0x00DD80A000DD8050ull && !watched);
    /* something that never gives in is not fought for ever, and the user is told once */
    ph_ctl_apply(tdp, 9000);
    toasts = 0;
    for (int i = 0; i < 10; i++) { msr = 0x00DD80A000DD8050ull; now_ms += 1000; bk_intel.tick(); }
    CHECK(hw_tdp == 10000 && toasts == 1);
    /* also where it takes a while each time: ours held for a moment is no peace */
    for (int i = 0; i < 40; i++) { now_ms += 5000; bk_intel.tick(); now_ms += 5000; msr = 0x00DD80A000DD8050ull; bk_intel.tick(); }
    CHECK(hw_tdp == 10000 && toasts == 1);
    /* a while later it is tried again, without another word */
    now_ms += 700000;
    bk_intel.tick();
    CHECK(hw_tdp == 9000 && toasts == 1);
    ctl_fresh();
    msr = FACTORY;
    /* now and then, for hours: always set again */
    ph_ctl_apply(tdp, 9000);
    for (int i = 0; i < 20; i++) {
        for (int k = 0; k < 20; k++) { now_ms += 5000; bk_intel.tick(); }
        msr = 0x00DD80A000DD8050ull;
        now_ms += 5000;
        bk_intel.tick();
        CHECK(hw_tdp == 9000);
    }
    ctl_fresh();
    /* a TDP that equals what the chip had is kept as well */
    ph_ctl_apply(tdp, 14000);
    ph_ctl_apply(tdp, FACTORY_W);
    msr = 0x00DD80F000DD80E0ull;            /* 28 W, 30 W */
    bk_intel.tick();
    CHECK(hw_tdp == FACTORY_W && hw_boost == FACTORY_W);
    ph_ctl_reset(tdp);
    CHECK(msr == 0x00DD80F000DD80E0ull);
    ctl_fresh();
}

static const wchar_t *sub_of(const ph_ctl *c) { static wchar_t b[96]; b[0] = 0; c->sub(c, b, 96); return b; }

/* one highest TDP on battery, a boost that follows the TDP, a limit in the other place, and insisting */
static void test_how(void)
{
    ph_ctl *cap = &intel_ctls[C_DCMAX], *plus = &intel_ctls[C_PLUS];
    printf("what the limits are made of\n");
    ctl_fresh();
    g_plat.on_ac = 1;
    ph_ctl_apply(tdp, 20000); ph_ctl_apply(boost, 12000);
    CHECK(hw_boost == 20000 && wcsstr(sub_of(boost), L"20 W is used"));
    ph_ctl_reset(boost);
    /* the boost goes along, whatever sets the TDP */
    ph_ctl_apply(plus, 6000);
    CHECK(hw_tdp == 20000 && hw_boost == 26000);
    ph_ctl_apply(tdp, 8000);
    CHECK(hw_tdp == 8000 && hw_boost == 14000);
    ph_ctl_reset(tdp);
    CHECK(hw_tdp == FACTORY_W && hw_boost == FACTORY_W + 6000);
    /* on battery both stay under the cap, in a game that brings 20 W of its own as well */
    CHECK(ph_ctl_apply(cap, 12000) == 0 && hw_boost == FACTORY_W + 6000 && !cfg_dc_able(cap));
    ph_ctl_apply(tdp, 20000);
    power(0);
    CHECK(hw_tdp == 12000 && hw_boost == 12000 && wcsstr(sub_of(tdp), L"12 W at most") && ph_tdp_clk()->max_mhz == 12000);
    ph_ctl_apply(tdp, 10000);
    CHECK(hw_tdp == 10000 && hw_boost == 12000);
    ph_ctl_reset(tdp);
    CHECK(hw_tdp == 12000 && hw_boost == 12000 && watched);         /* the firmware's own 15 W too */
    power(1);
    CHECK(hw_tdp == FACTORY_W && hw_boost == FACTORY_W + 6000);
    ph_ctl_reset(plus);
    CHECK(msr == FACTORY && !watched);
    power(0);
    CHECK(hw_tdp == 12000 && hw_boost == 12000 && watched);
    ph_ctl_reset(cap);
    CHECK(msr == FACTORY && !watched);
    power(1);
    /* a lower limit in the other place, which moves while it runs */
    ph_ctl_apply(tdp, 25000);
    CHECK(!wcsstr(sub_of(tdp), L"firmware"));
    second[0] = 0x8000 | 10 * 4; second[1] = 0x8000 | 60 * 4;
    now_ms += 5000;
    bk_intel.tick();
    CHECK(wcsstr(sub_of(tdp), L"holds it at 10 W") && ph_tdp_clk()->max_mhz == 10000 && hw_tdp == 25000);
    second[0] = 0x8000 | 17 * 4;
    now_ms += 5000;
    bk_intel.tick();
    CHECK(wcsstr(sub_of(tdp), L"holds it at 17 W") && ph_tdp_clk()->max_mhz == 17000);
    second[0] = 10 * 4;                     /* there, but not in force */
    bk_intel.tick();
    CHECK(!wcsstr(sub_of(tdp), L"firmware") && ph_tdp_clk()->max_mhz == 25000);
    second[0] = second[1] = 0;
    /* insisted on: set again each time where ours is the lower one, and looked at more often */
    ph_ctl_apply(tdp, 8000);
    toasts = 0;
    insist = 1;
    bk_intel.tick(); CHECK(watched == 1);
    for (int i = 0; i < 40; i++) { msr = 0x00DD80A000DD8050ull; now_ms += 1000; bk_intel.tick(); CHECK(hw_tdp == 8000 && watched == 2); }
    CHECK(!toasts);
    now_ms += 70000;
    bk_intel.tick(); bk_intel.tick();
    CHECK(watched == 1);
    /* somebody's lower TDP is not raised by force, also where the bursts beside it are higher */
    ph_ctl_apply(tdp, 15000);
    for (int i = 0; i < 40; i++) { msr = 0x00DD80A000DD8050ull; now_ms += 1000; bk_intel.tick(); CHECK(watched == 1); }
    CHECK(hw_tdp == 10000 && toasts == 1);
    /* then it goes above ours: that is held off, without waiting for the rest to end */
    for (int i = 0; i < 40; i++) { msr = 0x00DD80F000DD80E0ull; now_ms += 1000; bk_intel.tick(); CHECK(hw_tdp == 15000); }
    insist = 0;
    ctl_fresh();
}

/* the temperature at which an Intel chip slows down, and what slows it */
static void test_heat(void)
{
    ph_ctl *t = &intel_ctls[C_TCC], *w = &intel_ctls[C_WHY];
    int32_t v;
    wchar_t b[64];
    printf("Intel temperature limit\n");
    CHECK(!(t->flags & CF_HIDDEN) && t->max == 110 && t->min == 47 && t->def == 105 && t->ask == 105 && !t->get(t, &v) && v == 105);
    CHECK(!ph_ctl_apply(t, 80) && tt == ((TT0 & ~0x3F000000ull) | 30u << 24) && watched && tcc_noted);
    /* the firmware puts its own back */
    tt = (tt & ~0x3F000000ull) | 8u << 24;
    now_ms += 5000;
    bk_intel.tick();
    CHECK((tt >> 24 & 0x3F) == 30);
    /* insisted on where that one is hotter, left alone where it is cooler */
    now_ms += 70000;
    bk_intel.tick();
    insist = 1;
    for (int i = 0; i < 20; i++) { tt = (tt & ~0x3F000000ull) | 8u << 24; now_ms += 1000; bk_intel.tick(); CHECK((tt >> 24 & 0x3F) == 30 && watched == 2); }
    for (int i = 0; i < 20; i++) { tt = (tt & ~0x3F000000ull) | 40u << 24; now_ms += 1000; bk_intel.tick(); }
    CHECK((tt >> 24 & 0x3F) == 40 && watched == 1);
    insist = 0;
    tt = (tt & ~0x3F000000ull) | 8u << 24;
    ph_ctl_reset(t);
    CHECK((tt >> 24 & 0x3F) == 8 && !watched && !tcc_noted);
    tt = TT0;
    /* taken but not kept: refused, and nothing is left behind */
    tt_locked = 1;
    CHECK(ph_ctl_apply(t, 70) != 0 && tt == TT0 && !tcc_noted && !watched);
    tt_locked = 0;
    ph_ctl_apply(t, 60);
    bk_intel.shutdown();
    CHECK(tt == TT0 && !tcc_noted);
    /* ended while it was set */
    t->active = 0;
    ph_ctl_apply(t, 60);
    memset(&tcc, 0, sizeof tcc);
    t->active = 0;
    tcc_init();
    CHECK(tt == TT0 && !tcc_noted);
    /* locked by the firmware, or older than Skylake: no row */
    tt = TT0 | 1ull << 31;
    tcc_init();
    CHECK(t->flags & CF_HIDDEN);
    tt = TT0;
    g_plat.model = 0x3C;
    tcc_init();
    CHECK(t->flags & CF_HIDDEN);
    g_plat.model = 0xAA;
    tcc_init();
    CHECK(!(t->flags & CF_HIDDEN));
    static const struct { uint32_t r; const wchar_t *t; } why_is[] = {
        { 0, L"Nothing" }, { 0x1000, L"Nothing" }, { 0x0400, L"power" }, { 0x0C002, L"--" }, { 0x0402, L"Heat" }, { 0x0100, L"current" }, { 0x04000800, L"power" },
    };
    for (int i = 0; i < PH_ARRAY(why_is); i++) {
        reasons = why_is[i].r;
        bk_intel.tick();
        w->fmt(w, 0, b, 64);
        CHECK(wcsstr(b, why_is[i].t));
    }
    reasons = 0;
    ctl_fresh();
}

/* the TDP as a clock domain, which AutoTDP lowers where there is no GPU clock */
static void test_tdp_clk(void)
{
    printf("TDP domain\n");
    ctl_fresh();
    g_plat.on_ac = 1;
    bk_intel.tick();
    ph_clk *d = ph_tdp_clk();
    CHECK(d && d->min_mhz == 3000 && d->max_mhz == FACTORY_W && d->step_mhz == 500 && d->fine_mhz == 250);
    /* both limits, and the rows stay as they are */
    CHECK(d->set_max(d, 9250) == 0 && hw_tdp == 9250 && hw_boost == 9250 && !tdp->active && !boost->active && watched);
    CHECK(d->set_max(d, 40000) == 0 && hw_tdp == FACTORY_W);     /* never above the TDP in force */
    /* somebody else changes it: AutoTDP's value again, and what they set is the original */
    d->set_max(d, 8000);
    msr = 0x00DD80A000DD8060ull;            /* 12 W, 20 W */
    now_ms += 5000;
    bk_intel.tick();
    CHECK(hw_tdp == 8000 && hw_boost == 8000 && d->max_mhz == 12000);
    CHECK(d->reset(d) == 0 && msr == 0x00DD80A000DD8060ull && !watched);
    /* a second limit that is lower stays as it is */
    ctl_fresh();
    msr = 0x00DD805000DD8078ull;            /* 15 W, 10 W */
    now_ms += 5000;
    bk_intel.tick();
    CHECK(d->set_max(d, 14000) == 0 && hw_tdp == 14000 && hw_boost == 10000);
    CHECK(d->set_max(d, 8000) == 0 && hw_tdp == 8000 && hw_boost == 8000);
    CHECK(d->reset(d) == 0 && msr == 0x00DD805000DD8078ull);
    msr = FACTORY;
    now_ms += 5000;
    bk_intel.tick();
    /* the user's TDP is the most, also when it changes meanwhile */
    ctl_fresh();
    ph_ctl_apply(tdp, 20000);
    ph_ctl_apply(boost, 30000);
    CHECK(d->max_mhz == 20000);
    d->set_max(d, 11000);
    CHECK(hw_tdp == 11000 && hw_boost == 11000);
    CHECK(ph_ctl_apply(tdp, 10000) == 0 && d->max_mhz == 10000 && hw_tdp == 10000 && hw_boost == 10000);
    d->set_max(d, 7000);
    CHECK(d->reset(d) == 0 && hw_tdp == 10000 && hw_boost == 30000);
    ph_ctl_reset(tdp); ph_ctl_reset(boost);
    CHECK(msr == FACTORY);
    d->set_max(d, 5000);
    bk_intel.shutdown();
    CHECK(msr == FACTORY && !watched);
    /* the rows say what the user or the firmware has: "TDP up" never starts from what AutoTDP holds */
    int32_t v, w;
    ctl_fresh();
    d->set_max(d, 5000);
    CHECK(hw_boost == 5000 && !tdp->get(tdp, &v) && v == 15000 && !boost->get(boost, &w) && w == 25000);
    ph_ctl_apply(tdp, 12000);
    CHECK(hw_tdp == 5000 && !tdp->get(tdp, &v) && v == 12000 && !boost->get(boost, &w) && w == 12000);
    ph_ctl_reset(tdp);
    /* all of the TDP: the firmware's PL2 above it does not count, the user's own does */
    CHECK(d->set_max(d, d->max_mhz) == 0 && hw_tdp == FACTORY_W && hw_boost == FACTORY_W);
    ph_ctl_apply(boost, 25000);
    CHECK(d->set_max(d, d->max_mhz) == 0 && hw_tdp == FACTORY_W && hw_boost == 25000);
    ph_ctl_reset(boost);
    d->set_max(d, 5000);
    /* the write that lets go is refused: said so, and tried again by the watch */
    msr_fail = 1;
    CHECK(d->reset(d) != 0 && hw_tdp == 5000 && !tdp->get(tdp, &v) && v == 15000);
    msr_fail = 1;
    CHECK(d->reset(d) != 0 && hw_tdp == 5000 && watched);
    msr_fail = 1;
    now_ms += 5000;
    bk_intel.tick();
    CHECK(hw_tdp == 5000 && watched);
    now_ms += 5000;
    bk_intel.tick();
    CHECK(msr == FACTORY && !watched && d->reset(d) == 0);
    /* a row's too, which then no longer says that the change stays */
    ph_ctl_apply(tdp, 8000);
    msr_fail = 1;
    ph_ctl_reset(tdp);
    CHECK(hw_tdp == 8000 && (tdp->flags & CF_KEPT));
    now_ms += 5000;
    bk_intel.tick();
    CHECK(msr == FACTORY && !watched && !(tdp->flags & CF_KEPT));
    /* refused at the first try: nothing of ours is in there, nothing to make up for */
    msr_fail = 1;
    CHECK(ph_ctl_apply(tdp, 8000) != 0 && !tdp->active && msr == FACTORY && !watched && !owed);
}

/* ---------- hotkey steps ---------- */

static void test_step(void)
{
    printf("hotkey steps\n");
    ph_ctl c = { .min = 3000, .max = 30000, .step = 1000 };
    CHECK(ph_ctl_step(&c, 15000, 1, 3000, 30000) == 16000);
    CHECK(ph_ctl_step(&c, 15000, -1, 3000, 30000) == 14000);
    CHECK(ph_ctl_step(&c, 15400, 1, 3000, 30000) == 16000);    /* a reading between steps */
    CHECK(ph_ctl_step(&c, 15400, -1, 3000, 30000) == 15000);
    CHECK(ph_ctl_step(&c, 30000, 1, 3000, 30000) == 30000);
    CHECK(ph_ctl_step(&c, 3000, -1, 3000, 30000) == 3000);
    CHECK(ph_ctl_step(&c, 2500, -1, 3000, 30000) == 3000);
    ph_ctl g = { .min = 0, .max = 2000, .step = 50 };
    CHECK(ph_ctl_step(&g, 2000, -1, 300, 2000) == 1950);       /* no cap: from full speed */
    CHECK(ph_ctl_step(&g, 300, -1, 300, 2000) == 300);
    CHECK(ph_ctl_step(&g, 1975, 1, 300, 2000) == 2000);
}

/* ---------- session log ---------- */

static int count(const char *s, char ch) { int n = 0; for (; *s; s++) n += *s == ch; return n; }

static void test_slog(void)
{
    char b[320], h[256];
    wchar_t w[128];
    printf("session log\n");
    ph_slog_row r = { .exe = L"Elden,Ring.exe", .fps = 59.94f, .low1 = 48.2f, .target = 60, .cpu_mhz = 2400,
                      .gpu_mhz = 1600, .cores_on = 6, .cores_max = 8, .epp = 20, .power_mw = 9840,
                      .power_src = PSRC_SYSTEM, .tdp_mw = 15000, .trying = "cores", .bottleneck = 2 };
    int k = slog_text(b, sizeof b, &r, "14:03:05", 12);
    CHECK(k > 0 && !strcmp(b, "14:03:05,12,Elden_Ring.exe,59.9,48.2,60,2400,1600,6,8,20,9.8,system,15.0,cores,gpu\r\n"));
    slog_head(h, sizeof h);
    CHECK(strstr(h, ",cpu_max_mhz,gpu_max_mhz,") != NULL);     /* limits, and named so */
    CHECK(count(h, ',') == count(b, ','));   /* every row has the header's columns */
    ph_slog_row u = { .exe = L"g.exe", .cores_on = -1, .epp = -1, .power_mw = -1, .tdp_mw = -1, .trying = "" };
    k = slog_text(b, sizeof b, &u, "00:00:00", 0);
    CHECK(k > 0 && !strcmp(b, "00:00:00,0,g.exe,,,,,,,,,,,,,\r\n"));
    CHECK(count(b, ',') == count(h, ','));
    CHECK(slog_text(b, 20, &r, "14:03:05", 12) == 0);   /* cut short: no line at all */

    slog_name(w, PH_ARRAY(w), 2026, 11, 24, 14, 3, 5, L"eldenring.exe");
    CHECK(!wcscmp(w, L"2026-11-24 14.03.05 eldenring.csv"));
    slog_name(w, PH_ARRAY(w), 2026, 1, 2, 3, 4, 5, L"a:b?.EXE");
    CHECK(!wcscmp(w, L"2026-01-02 03.04.05 a_b_.csv"));

    /* rows wait in memory, go out every few seconds and when the game changes */
    f_n = f_open = f_closed = f_writes = f_len = 0;
    ph_slog_row g = r;
    g.exe = L"one.exe";
    uint64_t t = 1000;
    for (int i = 0; i < 5; i++, t += 1000) slog_row(t, &g);
    CHECK(f_open == 1 && f_writes == 0 && buf);
    CHECK(!wcscmp(f_path[0], L"C:\\Phawx\\logs\\2026-11-24 14.03.05 one.csv"));
    slog_row(t, &g);                                      /* 5 s after the first */
    t += 1000;
    CHECK(f_writes == 1 && count(f_data, '\n') == 7);    /* the header and six rows */
    CHECK(!strncmp(f_data, "time,", 5));
    g.exe = L"two.exe";
    slog_row(t, &g);
    CHECK(f_closed == 1 && f_open == 2 && f_len == 0);   /* the new file has its header waiting */
    slog_close();
    CHECK(f_closed == 2 && !buf && count(f_data, '\n') == 2);
    slog_close();                                         /* twice is harmless */
    CHECK(f_closed == 2);

    /* the exe folder cannot be written: %LOCALAPPDATA% */
    f_dir_ok = 0;
    CHECK(slog_dir(w, PH_ARRAY(w)) == -1);
    slog_row(t, &g);
    slog_row(t + 1000, &g);
    CHECK(f_open == 2 && !buf);                           /* tried once for this game, nothing held */
    slog_close();
    f_dir_ok = 1;
}

int main(void)
{
    g_plat.vendor = VENDOR_INTEL;
    g_plat.family = 6;
    g_plat.model = 0xAA;
    test_dc();
    test_limits();
    test_how();
    test_heat();
    test_tdp_clk();
    test_step();
    test_slog();
    printf("%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
