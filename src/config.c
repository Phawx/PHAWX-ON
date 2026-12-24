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

/* ---------- the settings file ----------
   phawx.ini is read at the first use and kept in memory as the text it is, with its comments.
   Every read is answered from there, and a change goes to disk as a whole new file that takes
   the old one's place (put_file). So a freeze never leaves half a file, a file that somebody
   holds open for a moment costs nothing but another try, and a profile switch in a game reads
   no file at all. What somebody else writes into it meanwhile is noticed by its time. */

static const wchar_t first_line[] = L"; Settings of Phawx ON. The last line, [end], shows that this file is whole.\r\n";
#define HEAD_IS 24                      /* so much of it tells whose file it is */

static wchar_t *txt;                    /* without the mark, the first line and [end] */
static int tlen, tcap;
static int changed;                     /* the file lacks something of it */
static int hold;                        /* cfg_hold: several changes, one write */
static int fails;                       /* writes that failed, one after the other */
static int blind;                       /* the file is there but could not be read: it is not written over */
static int start;                       /* CFG_*: what was found at the first use */
static const wchar_t *why;
static WIN32_FILE_ATTRIBUTE_DATA seen;  /* the file as txt has it */

static CRITICAL_SECTION ini_lk;
static INIT_ONCE ini_lk_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK ini_lk_init(PINIT_ONCE o, PVOID p, PVOID *ctx)
{
    (void)o; (void)p; (void)ctx;
    InitializeCriticalSection(&ini_lk);
    return TRUE;
}

static int blank(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; }
static int is_text(const wchar_t *a, int n, const wchar_t *s) { return CompareStringOrdinal(a, n, s, -1, TRUE) == CSTR_EQUAL; }

/* the start of the next line */
static int next_line(int p)
{
    while (p < tlen && txt[p] != L'\n') p++;
    return p < tlen ? p + 1 : tlen;
}

/* the line at p without the blanks around it */
static const wchar_t *line_at(int p, int *n)
{
    int e = next_line(p);
    while (p < e && blank(txt[p])) p++;
    while (e > p && blank(txt[e - 1])) e--;
    *n = e - p;
    return txt + p;
}

/* the name in a line like [name]; n = 0: it is no such line */
static const wchar_t *name_at(int p, int *n)
{
    const wchar_t *l = line_at(p, n);
    while (*n && l[0] == L'[' && l[*n - 1] != L']') --*n;
    *n = *n > 2 && l[0] == L'[' ? *n - 2 : 0;
    return l + 1;
}

/* the lines of a section are at *b up to *e; its own line is where it returns, -1 = there is none */
static int find_sec(const wchar_t *ws, int *b, int *e)
{
    int n, at = -1;
    for (int p = 0; p < tlen; p = next_line(p)) {
        const wchar_t *s = name_at(p, &n);
        if (!n) continue;
        if (at >= 0) { *e = p; return at; }
        if (is_text(s, n, ws)) { at = p; *b = next_line(p); }
    }
    *e = tlen;
    return at;
}

/* the value of the first line for this key from p on; -1 = there is none. *at: the line */
static int find_key(int p, int e, const wchar_t *key, int *at, int *n)
{
    for (; p < e; p = next_line(p)) {
        int len, k = 0;
        const wchar_t *l = line_at(p, &len);
        while (k < len && l[k] != L'=') k++;
        if (k == len || *l == L';') continue;
        int kn = k++;
        while (kn && blank(l[kn - 1])) kn--;
        if (!is_text(l, kn, key)) continue;
        while (k < len && blank(l[k])) k++;
        *at = p;
        *n = len - k;
        return (int)(l - txt) + k;
    }
    return -1;
}

static int filled(int b, int e) { while (b < e && blank(txt[b])) b++; return b < e; }

/* del characters at p make place for s */
static void splice(int p, int del, const wchar_t *s)
{
    int n = lstrlenW(s);
    if (tlen + n - del >= tcap) {
        int cap = (tlen + n) * 2 + 1024;
        wchar_t *t = ph_alloc((size_t)cap * sizeof *t);
        if (!t) return;
        if (txt) memcpy(t, txt, (size_t)tlen * sizeof *t);
        ph_free(txt);
        txt = t;
        tcap = cap;
    }
    memmove(txt + p + n, txt + p + del, (size_t)(tlen - p - del) * sizeof *txt);
    memcpy(txt + p, s, (size_t)n * sizeof *txt);
    tlen += n - del;
    txt[tlen] = 0;
    changed = 1;
}

static void drop_sec(const wchar_t *ws)
{
    int b, e, at;
    while ((at = find_sec(ws, &b, &e)) >= 0) splice(at, e - at, L"");
}

static int get_line(const wchar_t *ws, const wchar_t *key, wchar_t *out, int n)
{
    int b, e, at, len, v = find_sec(ws, &b, &e) < 0 ? -1 : find_key(b, e, key, &at, &len);
    if (n) out[0] = 0;
    if (v < 0) return 0;
    lstrcpynW(out, txt + v, len < n ? len + 1 : n);
    return 1;
}

/* one line for this key, or none when v is NULL. A section without any is gone as well */
static void set_value(const wchar_t *ws, const wchar_t *key, const wchar_t *v)
{
    int b, e, at, n, p, sec = find_sec(ws, &b, &e);
    if (sec < 0) {
        if (!v) return;
        if (tlen && txt[tlen - 1] != L'\n') splice(tlen, 0, L"\r\n");
        splice(tlen, 0, L"[");
        splice(tlen, 0, ws);
        splice(tlen, 0, L"]\r\n");
        b = e = tlen;
    }
    if ((p = find_key(b, e, key, &at, &n)) >= 0) {
        if (v) {
            if (n != lstrlenW(v) || memcmp(txt + p, v, (size_t)n * sizeof *v)) splice(p, n, v);
            at = next_line(at);
        }
        /* and no second one */
        for (;;) {
            find_sec(ws, &b, &e);
            if (find_key(at, e, key, &at, &n) < 0) break;
            splice(at, next_line(at) - at, L"");
        }
        if (!v && !filled(b, e)) splice(sec, e - sec, L"");
        return;
    }
    if (!v) return;
    while (e > b && blank(txt[e - 1])) e--;             /* before the empty lines at its end */
    if (e == b) { if (b && txt[b - 1] != L'\n') { splice(b, 0, L"\r\n"); e = b += 2; } }
    else { splice(e, next_line(e) - e, L"\r\n"); e += 2; }
    splice(e, 0, L"\r\n");
    splice(e, 0, v);
    splice(e, 0, L"=");
    splice(e, 0, key);
}

/* the bytes of a file as text. Older ones, or one that an editor saved in another encoding,
   are in the PC's code page or UTF-8 or the other UTF-16 */
static wchar_t *to_text(const char *a, int n, int *len)
{
    int u8 = n >= 3 && !memcmp(a, "\xEF\xBB\xBF", 3), be = n >= 2 && !memcmp(a, "\xFE\xFF", 2);
    wchar_t *o = ph_alloc(((size_t)n + 1) * sizeof *o);
    *len = 0;
    if (!o) return NULL;
    if (n >= 2 && !memcmp(a, "\xFF\xFE", 2)) {
        *len = PH_CLAMP(n / (int)sizeof *o - 1, 0, n);
        memcpy(o, a + sizeof *o, (size_t)*len * sizeof *o);
    } else if (be) {
        for (int i = 2; i + 1 < n; i += 2) o[(*len)++] = (wchar_t)((uint8_t)a[i] << 8 | (uint8_t)a[i + 1]);
    } else if (n > 3 * u8 && !(*len = MultiByteToWideChar(u8 ? CP_UTF8 : CP_ACP, 0, a + 3 * u8, n - 3 * u8, o, n))) {
        ph_free(o);
        return NULL;
    }
    return o;
}

/* what is in txt now: ours and whole, one of an older version or written by hand, nothing, or
   damaged. Of a damaged one the last line goes if it was cut: a 2 that was 20000 is no value */
enum { T_BAD, T_EMPTY, T_PLAIN, T_WHOLE };
static int judge(void)
{
    int bad = 0, any = 0, b, e, at, r, ours = tlen >= HEAD_IS && !memcmp(txt, first_line, HEAD_IS * sizeof *txt);
    for (int i = 0; i < tlen; i++) {
        if (txt[i] < 32 && !blank(txt[i])) { bad = 1; txt[i] = L'\n'; }
        any |= txt[i] == L'[';
    }
    if (ours) splice(0, next_line(0), L"");
    int whole = find_sec(L"end", &b, &e) >= 0;
    r = bad ? T_BAD : ours ? whole ? T_WHOLE : T_BAD : any ? T_PLAIN : filled(0, tlen) ? T_BAD : T_EMPTY;
    /* an older version may have written sections after it */
    while ((at = find_sec(L"end", &b, &e)) >= 0 && !filled(b, e)) splice(at, e - at, L"");
    if (r == T_BAD && tlen && txt[tlen - 1] != L'\n') {
        for (at = tlen; at && txt[at - 1] != L'\n'; at--) {}
        splice(at, tlen - at, L"");
    }
    return r;
}

/* reads a file into txt when it is at least this good; else txt stays. Returns what it is, -1 = it
   could not be read, -2 = it is not there */
static int read_file(const wchar_t *path, int least)
{
    DWORD n, w = 0;
    int len = 0, r, was = changed, ol = tlen, oc = tcap;
    wchar_t *t = NULL, *o = txt;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? -2 : -1;
    n = GetFileSize(f, NULL);
    char *a = n < 4u << 20 ? ph_alloc(n + 1) : NULL;
    int ok = a && ReadFile(f, a, n, &w, NULL) && w == n;
    CloseHandle(f);
    if (ok) t = to_text(a, (int)n, &len);
    ph_free(a);
    if (!t) return -1;
    txt = t;
    tlen = len;
    tcap = (int)n + 1;
    r = judge();
    changed = was;
    if (r >= least) { ph_free(o); return r; }
    ph_free(txt);
    txt = o;
    tlen = ol;
    tcap = oc;
    return r;
}

static const wchar_t *beside(const wchar_t *ext)
{
    static wchar_t p[MAX_PATH + 16];
    ph_swprintf(p, PH_ARRAY(p), L"%s%s", ini, ext);
    return p;
}

/* txt as a whole new file, on disk when it returns 0 */
static int put_file(const wchar_t *path)
{
    static const wchar_t mark = 0xFEFF, end[] = L"[end]\r\n";
    int hn = PH_ARRAY(first_line) - 1, en = PH_ARRAY(end) - 1, nl = tlen && txt[tlen - 1] != L'\n' ? 2 : 0;
    DWORD w = 0, n = (DWORD)(1 + hn + tlen + nl + en) * sizeof(wchar_t);
    wchar_t *o = ph_alloc(n), *p = o;
    if (!o) return -1;
    *p++ = mark;
    memcpy(p, first_line, (size_t)hn * sizeof *p); p += hn;
    if (tlen) memcpy(p, txt, (size_t)tlen * sizeof *p);
    p += tlen;
    if (nl) { *p++ = L'\r'; *p++ = L'\n'; }
    memcpy(p, end, (size_t)en * sizeof *p);
    DeleteFileW(path);      /* never through a link that somebody put there */
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    int ok = f != INVALID_HANDLE_VALUE;
    if (ok) {
        ok = WriteFile(f, o, n, &w, NULL) && w == n && FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) DeleteFileW(path);
    }
    ph_free(o);
    return ok ? 0 : -1;
}

static int attrs(const wchar_t *path, WIN32_FILE_ATTRIBUTE_DATA *a) { return GetFileAttributesExW(path, GetFileExInfoStandard, a) != 0; }
static int newer(const FILETIME *a, const FILETIME *b)
{
    return a->dwHighDateTime != b->dwHighDateTime ? a->dwHighDateTime > b->dwHighDateTime : a->dwLowDateTime > b->dwLowDateTime;
}

/* A new file that could not take the old one's place stays: the next start takes it from there */
static int write_ini(void)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    const wchar_t *tmp = beside(L".new");
    why = L"Not saved: phawx.ini cannot be read";
    if (blind) return -1;
    why = L"Not saved: phawx.ini is read-only";
    if (attrs(ini, &a) && a.dwFileAttributes & FILE_ATTRIBUTE_READONLY) return -1;
    why = L"Not saved: phawx.ini cannot be written";
    if (put_file(tmp) || !attrs(tmp, &a)) return -1;
    why = L"Not saved yet: phawx.ini is in use";
    for (int i = 0; !MoveFileExW(tmp, ini, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); i++) {
        if (i == 2) return -1;
        Sleep(20);
    }
    seen = a;
    return 0;
}

static void flush_ini(void)
{
    if (!changed || hold) return;
    if (!write_ini()) {
        if (fails) ph_log("settings: saved again");
        changed = fails = 0;
        return;
    }
    if (!fails++) {
        ph_log("settings: %ls", why);
        cfg_mark_dirty();       /* and try again */
    }
}

/* resolved on first use, so backends and plugins can read settings before cfg_load */
static void open_ini(void)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    int r;
    wchar_t app[MAX_PATH];
    ph_swprintf(ini, MAX_PATH, L"%s\\phawx.ini", cfg_dir());
    HANDLE f = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (f == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS && GetEnvironmentVariableW(L"APPDATA", app, MAX_PATH)) {
        ph_swprintf(dir, MAX_PATH, L"%s\\PhawxON", app);
        CreateDirectoryW(dir, NULL);
        ph_swprintf(ini, MAX_PATH, L"%s\\phawx.ini", dir);
        f = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    }
    int fresh = f != INVALID_HANDLE_VALUE;
    if (fresh) CloseHandle(f);
    splice(0, 0, L"");
    changed = 0;
    if (!attrs(ini, &seen)) ZeroMemory(&seen, sizeof seen);
    /* deleted by the user, who wants to start anew: what lies beside it does not count */
    if (fresh) { DeleteFileW(beside(L".new")); start = CFG_NEW; return; }
    /* saved, but it could not take the file's place before Phawx ON ended */
    if (attrs(beside(L".new"), &a)) {
        if (newer(&a.ftLastWriteTime, &seen.ftLastWriteTime) && read_file(beside(L".new"), T_WHOLE) == T_WHOLE) {
            ph_log("settings: taken from phawx.ini.new");
            changed = 1;
            flush_ini();
            return;
        }
        DeleteFileW(beside(L".new"));
    }
    for (int i = 0; (r = read_file(ini, T_BAD)) == -1 && i < 60; i++) Sleep(50);
    if (r > T_EMPTY || r == -2 || (r == T_EMPTY && !attrs(beside(L".bak"), &a))) return;
    if (r < 0) blind = 1;
    else MoveFileExW(ini, beside(L".damaged"), MOVEFILE_REPLACE_EXISTING);
    int back = read_file(beside(L".bak"), T_WHOLE) == T_WHOLE;
    ph_log("settings: phawx.ini is %s, %s", blind ? "in use" : "damaged", back ? "the copy is used" : "there is no copy");
    start = blind ? CFG_IN_USE : back ? CFG_COPY : CFG_DAMAGED;
    changed = !blind;
    flush_ini();
}

/* every use begins here: what somebody else wrote into the file counts */
static void enter(void)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    InitOnceExecuteOnce(&ini_lk_once, ini_lk_init, NULL, NULL);
    ph_lock(&ini_lk);
    if (!ini[0]) { open_ini(); return; }
    if (changed || hold || blind || !attrs(ini, &a) ||
        (!memcmp(&a.ftLastWriteTime, &seen.ftLastWriteTime, sizeof a.ftLastWriteTime) && a.nFileSizeLow == seen.nFileSizeLow)) return;
    if (read_file(ini, T_PLAIN) >= T_PLAIN) seen = a;       /* else it is being written: at the next use */
}

static void leave(void) { LeaveCriticalSection(&ini_lk); }

/* on: changes stay in memory until off. For several that belong together */
void cfg_hold(int on)
{
    enter();
    if (on) hold++;
    else if (!--hold) flush_ini();
    leave();
}

/* writes what an earlier try could not. 0 = the file has everything, else how often it failed */
int cfg_flush(void)
{
    enter();
    flush_ini();
    int n = changed ? fails : 0;
    leave();
    return n;
}

int cfg_unsaved(void) { return changed ? fails : 0; }
const wchar_t *cfg_why(void) { return why ? why : L""; }
int cfg_found(void) { return start; }

/* after a start that went well: a copy, written only when it differs, for the day the file is damaged */
void cfg_backup(void)
{
    enter();
    const wchar_t *p = beside(L".bak");
    if (start != CFG_NEW && !changed && !blind) {
        wchar_t *t = txt;
        int n = tlen, c = tcap;
        txt = NULL;
        tlen = tcap = 0;
        int as_is = read_file(p, T_WHOLE) == T_WHOLE && tlen == n && !memcmp(txt, t, (size_t)n * sizeof *t);
        ph_free(txt);
        txt = t;
        tlen = n;
        tcap = c;
        if (!as_is) put_file(p);
    }
    leave();
}

const wchar_t *cfg_file(void)
{
    enter();
    leave();
    return ini;
}

void cfg_load(void)
{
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

#define SEC_LEN 192     /* "dc:game:" and a program's name in UTF-8 or a plugin's key */

static void sec_for(const wchar_t *exe, wchar_t *out, int n)
{
    if (!exe || !exe[0]) lstrcpynW(out, L"global", n);
    else ph_swprintf(out, n, L"game:%s", exe);
}

int cfg_get_str(const char *sec, const char *key, char *out, int n)
{
    wchar_t ws[SEC_LEN], wk[128], wv[512], *v = wv;
    if (n) out[0] = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, SEC_LEN) || !MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 128)) return 0;
    enter();
    int hit = get_line(ws, wk, wv, 512);
    leave();
    if (!hit) return 0;
    int k = lstrlenW(v);
    if (k > 1 && (v[0] == L'"' || v[0] == L'\'') && v[k - 1] == v[0]) { v[k - 1] = 0; v++; }    /* as Windows' own functions do */
    w2a(v, out, n);
    return 1;
}

/* a value longer than 511 characters is refused rather than written empty */
int cfg_set_str(const char *sec, const char *key, const char *v)
{
    wchar_t ws[SEC_LEN], wk[128], wv[512];
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, SEC_LEN) || !MultiByteToWideChar(CP_UTF8, 0, key, -1, wk, 128))
        return -1;
    if (v && !MultiByteToWideChar(CP_UTF8, 0, v, -1, wv, 512)) return -1;
    for (wchar_t *p = wv; v && *p; p++) if (*p == L'\r' || *p == L'\n') { *p = 0; break; }      /* it is one line */
    enter();
    set_value(ws, wk, v ? wv : NULL);
    flush_ini();
    leave();
    return 0;
}

static void clear_sec(const wchar_t *ws)
{
    enter();
    drop_sec(ws);
    flush_ini();
    leave();
}

/* the lines of a section, each ended by a 0, the last by two, r characters in all; the caller frees it */
static wchar_t *read_sec(const wchar_t *ws, DWORD *r)
{
    int b, e, n, k = 0;
    enter();
    if (find_sec(ws, &b, &e) < 0) b = e = 0;
    wchar_t *o = ph_alloc((size_t)(e - b + 2) * sizeof *o);
    for (; o && b < e; b = next_line(b)) {
        const wchar_t *l = line_at(b, &n);
        if (!n) continue;
        memcpy(o + k, l, (size_t)n * sizeof *o);
        k += n + 1;
    }
    leave();
    *r = (DWORD)k;
    return o;
}

/* splits a line in place; its value, or NULL when there is none */
static wchar_t *split(wchar_t *l, wchar_t **eq)
{
    for (*eq = l; **eq && **eq != L'='; ++*eq) {}
    if (!**eq || *l == L';') return NULL;
    **eq = 0;
    return *eq + 1;
}

static int any_line(const wchar_t *ws)
{
    DWORD r;
    int hit = 0;
    wchar_t *b = read_sec(ws, &r), *eq;
    for (wchar_t *l = b; b && !hit && l < b + r; l = eq + lstrlenW(eq) + 1) hit = split(l, &eq) != NULL;
    ph_free(b);
    return hit;
}

/* the names of all sections, in the same form */
static wchar_t *read_names(DWORD *r)
{
    int n, k = 0;
    enter();
    wchar_t *o = ph_alloc((size_t)(tlen + 2) * sizeof *o);
    for (int p = 0; o && p < tlen; p = next_line(p)) {
        const wchar_t *s = name_at(p, &n);
        if (!n) continue;
        memcpy(o + k, s, (size_t)n * sizeof *o);
        k += n + 1;
    }
    leave();
    *r = (DWORD)k;
    return o;
}

void cfg_clear(const char *sec)
{
    wchar_t ws[SEC_LEN];
    if (MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, SEC_LEN)) clear_sec(ws);
}

int cfg_any(const char *sec)
{
    wchar_t ws[SEC_LEN];
    return MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, SEC_LEN) && any_line(ws);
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
            v = v > 0x7FFFFFF ? 0x7FFFFFFF : v * 16 + d;
        }
    } else {
        for (; *p >= '0' && *p <= '9'; p++) v = v > 214748363 ? 0x7FFFFFFF : v * 10 + (*p - '0');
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

/* ---------- which profile a program has ----------
   A profile is named after the program's file, and [game:x.exe] has all of it. It also keeps the
   file's folder (app.path), as there is more than one Game.exe: the second one gets a profile called
   "Game.exe (its folder)". A profile without a path, from 1.8.0 or older, is for every program of
   that name, and so is one whose file is gone: that game was moved, or is on a card that is out. */

/* is s the profile of a program called exe */
static int named(const wchar_t *s, const wchar_t *exe)
{
    int n = lstrlenW(exe);
    return CompareStringOrdinal(s, PH_CLAMP(lstrlenW(s), 0, n), exe, n, TRUE) == CSTR_EQUAL && (!s[n] || (s[n] == L' ' && s[n + 1] == L'('));
}

/* the programs with a profile, one after the other, each ended by a 0, the last by two; the caller frees it */
wchar_t *cfg_profiles(int *n)
{
    DWORD r;
    wchar_t *b = read_names(&r), *o = b;
    *n = 0;
    if (!b) return NULL;
    for (wchar_t *s = b, *next; s < b + r; s = next) {
        next = s + lstrlenW(s) + 1;
        if (_wcsnicmp(s, L"game:", 5) || !s[5] || !any_line(s)) continue;
        for (s += 5; (*o++ = *s++); ) {}
        ++*n;
    }
    *o = 0;
    return b;
}

int cfg_any_profile(void)
{
    int n;
    ph_free(cfg_profiles(&n));
    return n > 0;
}

/* the name of the profile that counts for this file, "" = none; path NULL: any of that name. Returns 1 when there is one */
int cfg_profile_of(const wchar_t *exe, const wchar_t *path, wchar_t *name)
{
    wchar_t p[512];
    int got = 0;
    DWORD r;
    wchar_t *l = read_names(&r);
    name[0] = 0;
    for (const wchar_t *s = l; l && s < l + r && got < 3; s += lstrlenW(s) + 1) {
        if (_wcsnicmp(s, L"game:", 5) || !named(s + 5, exe) || !any_line(s)) continue;
        enter();
        get_line(s, L"app.path", p, PH_ARRAY(p));
        leave();
        s += 5;
        int fit = path && path[0] && p[0] ? !lstrcmpiW(p, path) ? 3 : GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES : 1;
        if (fit == 1 && !s[lstrlenW(exe)]) fit = 2;         /* the plain name comes first */
        if (fit > got) { got = fit; lstrcpynW(name, s, PROF_LEN); }
    }
    ph_free(l);
    return got > 0;
}

/* the name its profile is saved under: the one it has, or a new one */
void cfg_profile_name(const wchar_t *exe, const wchar_t *path, wchar_t *name)
{
    if (cfg_profile_of(exe, path, name)) return;
    lstrcpynW(name, exe, PROF_LEN);
    if (!cfg_profile_of(exe, NULL, name)) { lstrcpynW(name, exe, PROF_LEN); return; }
    int e = lstrlenW(path), b;
    while (e > 0 && path[e] != L'\\') e--;
    for (b = e; b > 0 && path[b - 1] != L'\\'; b--) {}
    for (int i = 1; i < 10; i++) {
        wchar_t f[48], ws[SEC_LEN];
        lstrcpynW(f, path + b, PH_CLAMP(e - b + 1, 1, PH_ARRAY(f)));
        if (i == 1) ph_swprintf(name, PROF_LEN, L"%s (%s)", exe, f);
        else ph_swprintf(name, PROF_LEN, L"%s (%s %d)", exe, f, i);
        sec_for(name, ws, PH_ARRAY(ws));
        if (!any_line(ws)) return;
    }
}

/* whose it is, noted when the user saves it */
void cfg_profile_path(const wchar_t *name, const wchar_t *path)
{
    wchar_t ws[SEC_LEN];
    if (!path[0] || lstrlenW(path) > 511) return;
    sec_for(name, ws, PH_ARRAY(ws));
    enter();
    set_value(ws, L"app.path", path);
    flush_ini();
    leave();
}

int cfg_has_profile(const wchar_t *exe)
{
    wchar_t name[PROF_LEN];
    return cfg_profile_of(exe, NULL, name);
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

void cfg_del_like(const char *sec, const char *head)
{
    wchar_t ws[SEC_LEN], h[64], *b, *eq;
    DWORD r;
    if (!MultiByteToWideChar(CP_UTF8, 0, sec, -1, ws, SEC_LEN) || !MultiByteToWideChar(CP_UTF8, 0, head, -1, h, 64)) return;
    int n = lstrlenW(h);
    enter();
    b = read_sec(ws, &r);
    for (wchar_t *l = b; b && l < b + r; l = eq + lstrlenW(eq) + 1)
        if (split(l, &eq)) { eq++; if (!_wcsnicmp(l, h, n)) set_value(ws, trim(l), NULL); }
    flush_ini();
    leave();
    ph_free(b);
}

/* the lines of the rows in this section: val[i] is what the i-th row has there, NULL = no line. The
   caller frees what it returns */
static wchar_t *row_lines(const wchar_t *ws, int what, const wchar_t **val)
{
    DWORD r;
    wchar_t *b = read_sec(ws, &r), *eq, *v;
    for (wchar_t *l = b; b && l < b + r; l = eq + lstrlenW(eq) + 1) {
        int old, i;
        if (!(v = split(l, &eq))) continue;
        eq = v;
        if ((i = row_of(trim(l), what, &old)) >= 0 && !(old && (val[i] || !ph_ctl_at(i)->old_index))) val[i] = trim(v);
    }
    return b;
}

static int odd;         /* an undervolt in the file made no sense and was left out */
int cfg_odd(void) { return odd; }

static void load_sec(const wchar_t *ws, int what, const ph_ctl *only)
{
    DWORD r;
    wchar_t *b = read_sec(ws, &r), *eq, *v;
    uint8_t *seen = ph_alloc((size_t)ph_ctl_count() + 1);
    for (wchar_t *l = b; b && seen && l < b + r; l = eq + lstrlenW(eq) + 1) {
        int old, i;
        if (!(v = split(l, &eq))) continue;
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
        } else if (on && c->type == CT_SLIDER && c->max <= c->min) {    /* the chip or driver offers no range just now: the line stays */
            on = 0;
            c->held = 1;
        } else if (on) {
            x = parse_int(a, c->def);
            if (old && x > c->max) on = 0;
            /* what up to 1.8 was left of the value in a run without a range; the lowest there is would be used */
            if (!x && c->type == CT_SLIDER && c->min > 0) on = 0;
            /* no undervolt is better than the deepest one there is */
            if (uv_is(c) && (x < c->min || x > c->max)) { ph_log("settings: %s=%s is out of range", c->key, a); on = 0; odd = 1; }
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

static int forget;      /* cfg_save_fresh: the choices kept for other monitors go too */

/* own: rows it may get a new line for, NULL = every one */
static void save_sec(const wchar_t *ws, int what, const uint8_t *own)
{
    DWORD r = 0;
    int n = ph_ctl_count(), old, i, w;
    wchar_t *b = read_sec(ws, &r), *eq, *v, *k, t[64], key[96];
    uint8_t *done = ph_alloc((size_t)n + 1);
    for (wchar_t *l = b; b && done && l < b + r; l = eq + lstrlenW(eq) + 1) {
        if (!(v = split(l, &eq))) continue;
        eq = v;
        i = row_of(k = trim(l), what, &old);
        if (forget && i < 0 && wcschr(k, L'@')) set_value(ws, k, NULL);
        if (i < 0 || done[i] > 1 || (old && !ph_ctl_at(i)->old_index)) continue;
        w = line_for(ph_ctl_at(i), what, t, PH_ARRAY(t));
        v = trim(v);
        if (old) { if (w) set_value(ws, k, NULL); continue; }     /* written again below, by value */
        /* only what differs is looked up in the text again, and a second line for the same key */
        if (done[i]++ && !w) w = get_line(ws, k, t, PH_ARRAY(t));
        if (done[i] > 1 || (w && (w < 0 || lstrcmpW(t, v)))) set_value(ws, k, w > 0 ? t : NULL);
    }
    for (i = 0; b && done && i < n; i++) {
        const ph_ctl *c = ph_ctl_at(i);
        if (done[i] || (own && !own[i]) || !saves(c, what) || line_for(c, what, t, PH_ARRAY(t)) <= 0) continue;
        if (what != SV_GAME && !lstrcmpW(t, L"d")) continue;      /* no line means Default, except in a profile */
        if (MultiByteToWideChar(CP_UTF8, 0, save_key(c), -1, key, PH_ARRAY(key))) set_value(ws, key, t);
    }
    ph_free(done);
    ph_free(b);
}

/* does a line say the same as this one; none is Default, or on battery the same as plugged in */
static int says(const wchar_t *l, const wchar_t *t)
{
    return !lstrcmpW(l && *l ? l : L"d", t);
}

/* The rows that a program's profile has a word on: it has a line for them, plugged in or on battery.
   now: or their values are others than the global ones. A row that came with a later version of
   Phawx ON, or with PawnIO, is none of them until it is changed in the game or the profile is saved
   anew: it follows the global set, battery value and all. */
static uint8_t *own_rows(const wchar_t *exe, int now)
{
    wchar_t ws[SEC_LEN], t[64], *b[4];
    int n = ph_ctl_count();
    uint8_t *own = ph_alloc((size_t)n + 1);
    const wchar_t **v = ph_alloc(4 * ((size_t)n + 1) * sizeof *v);
    if (!own || !v) { ph_free(own); ph_free(v); return NULL; }
    for (int k = 0; k < (now ? 4 : 2); k++) {
        const wchar_t *g = k & 2 ? NULL : exe;
        if (k & 1) dc_sec_for(g, ws, PH_ARRAY(ws)); else sec_for(g, ws, PH_ARRAY(ws));
        b[k] = row_lines(ws, SV_GAME | (k & 1 ? SV_DC : 0), v + k * n);
    }
    for (int i = 0; i < n; i++) {
        const ph_ctl *c = ph_ctl_at(i);
        own[i] = v[i] || v[n + i];
        for (int k = 0; now && !own[i] && k < 2; k++) {
            int w = saves(c, SV_GAME | (k ? SV_DC : 0)) ? line_for(c, SV_GAME | (k ? SV_DC : 0), t, PH_ARRAY(t)) : 0;
            own[i] = w && !says(v[(2 + k) * n + i], w > 0 ? t : L"d");
        }
    }
    for (int k = 0; k < (now ? 4 : 2); k++) ph_free(b[k]);
    ph_free((void *)v);
    return own;
}

/* loads into the plugged-in set and its battery values, then puts back whichever
   set was in force */
static void load_from(const wchar_t *exe, const ph_ctl *only)
{
    wchar_t ws[SEC_LEN];
    int was = dc_in;
    uint8_t *own = exe ? own_rows(exe, 0) : NULL;
    cfg_dc_use(0);
    if (!exe) for (int i = 0, n = ph_ctl_count(); i < n; i++) if (!only || ph_ctl_at(i) == only) ph_ctl_at(i)->held = 0;
    sec_for(exe, ws, PH_ARRAY(ws));
    load_sec(ws, exe ? SV_GAME : SV_ALL, only);
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if ((only && c != only) || (exe && !per_game(c))) continue;
        /* the global battery value stays where the profile says nothing at all */
        if (!own || own[i]) c->dc = 0;
        c->dirty = 0;
    }
    ph_free(own);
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

/* all: a program's profile gets a line for every row, else only for its own_rows */
static void save_to(const wchar_t *exe, int what, int all)
{
    wchar_t ws[SEC_LEN];
    cfg_hold(1);
    uint8_t *own = all ? NULL : own_rows(exe, 1);
    sec_for(exe, ws, PH_ARRAY(ws));
    save_sec(ws, what, own);
    dc_sec_for(exe, ws, PH_ARRAY(ws));
    save_sec(ws, what | SV_DC, own);
    ph_free(own);
    for (int i = 0, n = ph_ctl_count(); i < n; i++) {
        ph_ctl *c = ph_ctl_at(i);
        if (!saves(c, what)) continue;
        if (c->dirty || c->active) c->held = 0;     /* its line was written over */
        c->dirty = 0;
    }
    cfg_hold(0);
}

/* a program's profile then has every row, also those at Default */
void cfg_save_profile(const wchar_t *exe) { save_to(exe, exe && exe[0] ? SV_GAME : SV_ALL, 1); }

/* with a game's profile in force its rows go into the profile and only the others
   into the global section, so a game profile never leaks into global */
void cfg_save_all(const wchar_t *exe)
{
    if (!exe || !exe[0]) { cfg_save(); return; }
    cfg_hold(1);
    save_to(exe, SV_GAME, 0);
    save_to(NULL, SV_REST, 1);
    cfg_hold(0);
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
typedef struct { int32_t val, dc_val; uint16_t active, dc; } ph_was;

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

/* takes over what changed since then, the plugged-in value and the battery one each for itself. Returns whether any did */
static int took(ph_was *to, const ph_was *now, const ph_was *then)
{
    int ac = now->val != then->val || now->active != then->active, dc = now->dc_val != then->dc_val || now->dc != then->dc;
    if (to && ac) { to->val = now->val; to->active = now->active; }
    if (to && dc) { to->dc_val = now->dc_val; to->dc = now->dc; }
    return ac || dc;
}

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
        if (!took(NULL, &w, &since[i])) continue;
        if (own < 0 && front[0]) {
            if ((own = apart_of(L"")) < 0) own = next++ % MAX_APART;
            memcpy(rows_of(own), since, (size_t)n * sizeof *since);
            lstrcpyW(apart[own], front);
        }
        for (int k = 0; k < MAX_APART; k++) if (k != own) took(&rows_of(k)[i], &w, &since[i]);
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
        for (int k = 0; k < MAX_APART; k++) {
            ph_was *o = &rows_of(k)[i];
            if (k == own) continue;
            if (o->val == since[i].val && o->active == since[i].active) { o->val = w[i].val; o->active = w[i].active; }
            if (o->dc_val == since[i].dc_val && o->dc == since[i].dc) { o->dc_val = w[i].dc_val; o->dc = w[i].dc; }
        }
    cfg_dc_use(0);
    swap_rows(w);
    save_to(NULL, SV_ALL, 1);
    swap_rows(w);
    cfg_dc_use(was);
    if (own >= 0) apart[own][0] = 0;
    front_on = 0;
}

/* ---------- one value where there were several ----------
   A row that an earlier version kept per game and on battery, and that is the same everywhere
   now. Of all its values the one that goes the least way to that side (-1 or 1) becomes the only
   one, and Default is one of them: a set must not get more than it had. The lines of the others
   go in the same write. *most: the one that went the furthest. */
int cfg_one_set(ph_ctl *c, int side, int *most)
{
    char sec[400], a[32];
    int lines = 0, differ = 0, on;
    DWORD r;
    wchar_t *b = read_names(&r);
    if (!b) return 0;
    cfg_hold(1);
    on = cfg_get_str("global", c->key, a, sizeof a) && a[0] && a[0] != 'd';
    int32_t v = on ? parse_int(a, c->def) : c->def;
    *most = v;
    for (int go = 0; go < 2; go++) {
        for (wchar_t *s = b; s < b + r; s += lstrlenW(s) + 1) {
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
            cfg_set_str("global", c->key, on ? a : NULL);
        }
    }
    ph_free(b);
    cfg_hold(0);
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
    char sec[400], a[32], g[32];
    int k = 0;
    DWORD r;
    wchar_t *b = read_names(&r);
    if (!b) return 0;
    if (!cfg_get_str("global", key, g, sizeof g)) lstrcpyA(g, "d");
    cfg_hold(1);
    for (wchar_t *s = b; s < b + r; s += lstrlenW(s) + 1) {
        if (_wcsnicmp(s, L"dc:game:", 8) && lstrcmpiW(s, L"dc") && _wcsnicmp(s, L"game:", 5)) continue;
        w2a(s, sec, sizeof sec);
        if (!cfg_get_str(sec, key, a, sizeof a)) continue;
        k += a[0] && a[0] != 'd' && strcmp(a, g);
        cfg_set_str(sec, key, NULL);
    }
    cfg_hold(0);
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
    wchar_t s[SEC_LEN];
    if (!exe || !exe[0]) return;
    cfg_hold(1);
    sec_for(exe, s, PH_ARRAY(s));
    clear_sec(s);
    dc_sec_for(exe, s, PH_ARRAY(s));
    clear_sec(s);
    cfg_hold(0);
}

/* the same settings for another program, which has no profile yet; whose file it is stays out */
void cfg_copy_profile(const wchar_t *from, const wchar_t *to)
{
    wchar_t a[SEC_LEN], z[SEC_LEN], *eq, *v;
    DWORD r;
    cfg_del_profile(to);
    enter();
    for (int dc = 0; dc < 2; dc++) {
        if (dc) { dc_sec_for(from, a, PH_ARRAY(a)); dc_sec_for(to, z, PH_ARRAY(z)); }
        else { sec_for(from, a, PH_ARRAY(a)); sec_for(to, z, PH_ARRAY(z)); }
        wchar_t *b = read_sec(a, &r);
        for (wchar_t *l = b; b && l < b + r; l = eq + lstrlenW(eq) + 1) {
            if (!(v = split(l, &eq))) continue;
            eq = v;
            if (lstrcmpiW(trim(l), L"app.path")) set_value(z, trim(l), v + wcsspn(v, L" \t"));
        }
        ph_free(b);
    }
    flush_ini();
    leave();
}

void cfg_save(void)
{
    cfg_save_profile(NULL);
}
