#include "phawx.h"
#include "sleep.h"
#ifndef SLEEP_TEST
#include <setupapi.h>
#include <tlhelp32.h>
#include <winsvc.h>
#endif
#include <stddef.h>
#include <string.h>

/* Who keeps the PC from falling asleep: Windows calls it a power request, "powercfg /requests" lists
   them, and "powercfg /requestsoverride" makes Windows ignore those of one driver, service or program.
   That lets the PC fall asleep. It has nothing to do with what wakes it (wake.c). */

/* ---------- reading the two lists (tests/sleep_test.c) ---------- */

/* NtPowerInformation(45), as System Informer's headers describe it from Windows 10 1607 on. Microsoft
   does not document it, so nothing in it is believed that does not fit. */
typedef struct {
    uint64_t size;
    uint32_t type, pad;
    uint64_t name;              /* offsets from here */
    uint32_t pid, tag;          /* of a program or service; a driver's path there */
    uint64_t reason;
} req_who;
typedef struct {
    uint32_t mask, count[6], pad;
    req_who  who;
} req_one;

static int asked(const uint32_t c[6]) { return (c[0] ? RQ_SCREEN : 0) | (c[1] ? RQ_SYSTEM : 0) | (c[2] ? RQ_AWAY : 0) | (c[3] ? RQ_RUN : 0); }

/* the same one twice is one row */
static int put(rq_ask *out, int n, int max, const rq_ask *a)
{
    for (int i = 0; i < n; i++)
        if (out[i].type == a->type && out[i].tag == a->tag && !lstrcmpiW(out[i].name, a->name)) { out[i].bits |= a->bits; return n; }
    if (n < max) out[n++] = *a;
    return n;
}

int rq_list(const uint8_t *b, size_t len, rq_ask *out, int max)
{
    uint64_t n, o;
    int k = 0;
    if (len < 8) return -1;
    memcpy(&n, b, 8);
    if (n > 512 || 8 + n * 8 > len) return -1;
    for (uint64_t i = 0; i < n; i++) {
        req_one r;
        memcpy(&o, b + 8 + i * 8, 8);
        if ((o & 7) || o < 8 + n * 8 || o > len || len - o < sizeof r) return -1;
        memcpy(&r, b + o, sizeof r);
        uint64_t at = o + offsetof(req_one, who);
        if (r.mask > 0x3F || r.who.type > 2 || r.who.size < sizeof r.who || r.who.size > len - at) return -1;
        for (int j = 0; j < 6; j++) if (r.count[j] > 100000 || (r.count[j] && !(r.mask >> j & 1))) return -1;
        rq_ask a = { .type = (uint8_t)r.who.type, .bits = (uint8_t)asked(r.count) };
        if (!a.bits) continue;
        int m = 0, end = 0;
        for (uint64_t p = r.who.name; r.who.name && !end; p += 2) {
            uint16_t c;
            if ((p & 1) || p < sizeof r.who || p + 2 > r.who.size) return -1;
            memcpy(&c, b + at + p, 2);
            end = !c;
            /* of a program only the file's name counts */
            if (c == L'\\' && a.type != RQ_DRIVER) m = 0;
            else if (c && m < RQ_NAME) a.name[m++] = c;
        }
        if (m >= RQ_NAME) continue;         /* cut, it would be another name */
        a.name[m] = 0;                      /* a longer folder was in it before */
        if (a.type != RQ_DRIVER) { a.pid = r.who.pid; a.tag = r.who.tag; }
        else if (!m) lstrcpyW(a.name, RQ_LEGACY);
        if (a.name[0]) k = put(out, k, max, &a);
    }
    return k;
}

/* "SYSTEM:", then "[DRIVER] Realtek Audio (HDAUDIO\...)" and a line why. The titles are translated,
   their order is not; the words in brackets are taken to be the same everywhere, else it is no use. */
int rq_words(const wchar_t *t, rq_ask *out, int max)
{
    static const wchar_t *const kind[] = { L"[DRIVER] ", L"[PROCESS] ", L"[SERVICE] " };
    int k = 0, part = -1, blank = 1;
    for (const wchar_t *e; *t; t = *e ? e + 1 : e) {
        for (e = t; *e && *e != L'\n'; e++) {}
        const wchar_t *z = e;
        while (z > t && (z[-1] == L'\r' || z[-1] == L' ')) z--;
        if (z == t) { blank = 1; continue; }
        if (blank && *t != L'[' && z[-1] == L':') { part++; blank = 0; continue; }
        blank = 0;
        if (*t != L'[') continue;
        rq_ask a = { .type = 9 };
        for (int i = 0; i < 3; i++) if (!wcsncmp(t, kind[i], (size_t)lstrlenW(kind[i]))) { a.type = (uint8_t)i; t += lstrlenW(kind[i]); }
        if (a.type > 2 || part < 0) return -1;
        if (part > 3) continue;             /* the titles after "execution" have nothing to do with sleep */
        a.bits = (uint8_t)(1u << part);
        /* a driver's path or a service's name, in brackets at the end */
        const wchar_t *o = z;
        if (z > t && z[-1] == L')' && a.type != RQ_PROCESS) {
            int deep = 0;
            while (o > t) { o--; deep += *o == L')' ? 1 : *o == L'(' ? -1 : 0; if (!deep) break; }
            if (a.type == RQ_SERVICE) { t = o + 1; z--; }
            else for (z = o; z > t && z[-1] == L' '; ) z--;
        }
        for (o = z; a.type != RQ_DRIVER && o > t; o--) if (o[-1] == L'\\') { t = o; break; }
        if (z <= t || z - t >= RQ_NAME) continue;
        lstrcpynW(a.name, t, (int)(z - t) + 1);
        k = put(out, k, max, &a);
    }
    return part < 0 ? -1 : k;
}

/* The scripts for handhelds enter every driver by its device path, which is never the name that counts,
   every service there is, and every program that runs at that moment, with the spaces that stood before it. */
int rq_junk(int type, const wchar_t *name, DWORD mask)
{
    if (type == RQ_DRIVER) return mask == RQ_SYSTEM && wcschr(name, L'\\') != NULL;
    return type == RQ_SERVICE ? mask == RQ_SYSTEM : mask == RQ_RUN;
}

/* An entry of the user's own can look the same. So it is a script's only where there are many of its kind, and a
   program without the spaces is not where many have them. of: counted by rq_tally. */
int rq_tally(void *of, int type, const wchar_t *name, DWORD mask)
{
    int *k = of;
    if (rq_junk(type, name, mask)) { k[type]++; if (type == RQ_PROCESS && name[0] == L' ') k[3]++; }
    return 0;
}

int rq_script(const int of[4], int type, const wchar_t *name, DWORD mask)
{
    return rq_junk(type, name, mask) && of[type] >= RQ_MANY && (type != RQ_PROCESS || of[3] < RQ_MANY || name[0] == L' ');
}

#ifndef SLEEP_TEST
/* ---------- who asks now ---------- */

typedef LONG (NTAPI *power_fn)(int, PVOID, ULONG, PVOID, ULONG);
static power_fn power_info(void)
{
    static power_fn fn;
    if (!fn) fn = (power_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtPowerInformation");
    return fn;
}

/* a service that shares its process is told by a tag; Windows' own tools look the name up here */
typedef struct { ULONG pid, tag, type; wchar_t *name; } tag_info;
typedef ULONG (WINAPI *tag_fn)(PVOID, int, tag_info *);
static int service_name(rq_ask *a)
{
    static tag_fn fn;
    tag_info t = { a->pid, a->tag, 0, NULL };
    if (!fn) fn = (tag_fn)(void *)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "I_QueryTagInformation");
    if (!fn || !a->tag || fn(NULL, 1, &t) || !t.name) return 0;
    int ok = lstrlenW(t.name) < RQ_NAME;
    if (ok) lstrcpyW(a->name, t.name);
    LocalFree(t.name);
    a->tag = 0;
    return ok;
}

int rq_now(rq_ask *out, int max, int slow)
{
    power_fn fn = power_info();
    int n = -1;
    for (ULONG sz = 16384; fn && sz <= 1u << 20; sz *= 4) {
        uint8_t *b = ph_alloc(sz);
        LONG r = b ? fn(45, NULL, 0, b, sz) : 0;
        if (b && r >= 0) n = rq_list(b, sz, out, max);
        ph_free(b);
        if (!b || r >= 0) break;            /* else it did not fit, or it is not to be had */
    }
    for (int i = 0; i < n; i++) if (out[i].type == RQ_SERVICE && !service_name(&out[i])) n = -1;
    if (n >= 0 || !slow) return n;
    char *t = ph_alloc(32768);
    wchar_t *w = ph_alloc(32768 * sizeof *w);
    if (t && w && !rq_run(L"/requests", t, 32768, 10000) && MultiByteToWideChar(CP_OEMCP, 0, t, -1, w, 32768)) n = rq_words(w, out, max);
    ph_free(t);
    ph_free(w);
    return n;
}

int rq_state(void)
{
    ULONG v = 0;
    power_fn fn = power_info();
    /* SystemExecutionState: ES_SYSTEM_REQUIRED, ES_DISPLAY_REQUIRED, ES_AWAYMODE_REQUIRED */
    if (!fn || fn(16, NULL, 0, &v, sizeof v) < 0) return -1;
    return (v & 1 ? RQ_SYSTEM : 0) | (v & 2 ? RQ_SCREEN : 0) | (v & 0x40 ? RQ_AWAY : 0);
}

volatile LONG rq_quit;
int rq_run(const wchar_t *args, char *out, int n, DWORD ms)
{
    wchar_t exe[MAX_PATH], cmd[512];
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    STARTUPINFOW si = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES };
    PROCESS_INFORMATION pi;
    HANDLE rd = NULL, wr = NULL;
    DWORD got, code = (DWORD)-1;
    int at = 0;
    UINT l = GetSystemDirectoryW(exe, MAX_PATH);
    if (!l || l > MAX_PATH - 16) return -1;
    lstrcpyW(exe + l, L"\\powercfg.exe");
    ph_swprintf(cmd, PH_ARRAY(cmd), L"powercfg.exe %s", args);
    if (out && !CreatePipe(&rd, &wr, &sa, 0)) return -1;
    if (rd) SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    si.hStdOutput = si.hStdError = wr;
    if (!CreateProcessW(exe, cmd, NULL, NULL, out != NULL, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (rd) { CloseHandle(rd); CloseHandle(wr); }
        return -1;
    }
    CloseHandle(pi.hThread);
    if (wr) CloseHandle(wr);
    uint64_t end = ph_ms() + ms;
    for (;;) {
        DWORD w = WaitForSingleObject(pi.hProcess, 20), more = 0;
        while (rd && PeekNamedPipe(rd, NULL, 0, NULL, &more, NULL) && more) {
            char junk[512];
            int room = n - 1 - at;
            if (!ReadFile(rd, room > 0 ? out + at : junk, room > 0 ? (DWORD)room : sizeof junk, &got, NULL) || !got) break;
            if (room > 0) at += (int)got;
        }
        if (w == WAIT_OBJECT_0) { GetExitCodeProcess(pi.hProcess, &code); break; }
        if (rq_quit) break;             /* Phawx ON closes: it may go on by itself */
        if (ph_ms() > end) { TerminateProcess(pi.hProcess, 1); break; }
    }
    if (out) out[at] = 0;
    if (rd) CloseHandle(rd);
    CloseHandle(pi.hProcess);
    return (int)code;
}

/* ---------- overrides ---------- */

#define OVR L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerRequestOverride\\"
static const wchar_t *const ovr[] = { OVR L"Driver", OVR L"Process", OVR L"Service" };
static const wchar_t *const word[] = { L"driver", L"process", L"service" };

DWORD rq_mask(int type, const wchar_t *name)
{
    DWORD v;
    return reg_get_dword(HKEY_LOCAL_MACHINE, ovr[type], name, &v) ? 0 : v;
}

int rq_each(int (*got)(void *, int, const wchar_t *, DWORD), void *ctx)
{
    int k = 0;
    for (int t = 0; t < 3; t++) {
        HKEY h;
        wchar_t nm[400];
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, ovr[t], 0, KEY_QUERY_VALUE, &h)) continue;
        for (DWORD i = 0; ; i++, k++) {
            DWORD n = PH_ARRAY(nm), ty, v = 0, sz = sizeof v;
            LONG e = RegEnumValueW(h, i, nm, &n, NULL, &ty, (BYTE *)&v, &sz);
            if (e == ERROR_MORE_DATA) continue;
            if (e || (ty == REG_DWORD && got(ctx, t, nm, v))) break;
        }
        RegCloseKey(h);
    }
    return k;
}

static ph_rv rv_of(int type, const wchar_t *name) { return (ph_rv){ HKEY_LOCAL_MACHINE, ovr[type], name, 0, 0, NULL }; }

int rq_ours(int type, const wchar_t *name)
{
    ph_rv r = rv_of(type, name);
    return rv_held(&r);
}

static void tell(int type, const wchar_t *name, DWORD mask)
{
    wchar_t a[300];
    ph_swprintf(a, PH_ARRAY(a), L"/requestsoverride %s \"%s\"%s%s%s", word[type], name, mask & 1 ? L" display" : L"", mask & 2 ? L" system" : L"",
                mask & 4 ? L" awaymode" : L"");
    rq_run(a, NULL, 0, 5000);
}

/* The journal first, by way of the value itself; then Windows' own tool, which is the documented way, so
   that Windows takes note at once if it can; then a look at what is there. The tool has no word for the
   "execution" request, only the value has a bit for it: once the tool took the rest, that is written again. */
int rq_block(int type, const wchar_t *name, int block)
{
    ph_rv r = rv_of(type, name);
    int l = lstrlenW(name);
    /* a name that cannot go on a command line, or is too long for the journal */
    if (!l || l >= RQ_NAME || wcschr(name, L'"') || name[l - 1] == L'\\') return -1;
    DWORD was = rq_mask(type, name);
    if (block > 0) {
        DWORD want = was | (DWORD)block, has;
        if (want == was) return 0;
        if (rv_set(&r, want)) return -1;
        tell(type, name, want);
        has = rq_mask(type, name);
        if (has != want && (has & 7) == (want & 7)) reg_set_dword(r.root, r.path, name, want);
        return (rq_mask(type, name) & want) == want ? 0 : -1;
    }
    int back = rv_back(&r, NULL);
    if (back < 0) return -1;
    /* still blocked: it was before Phawx ON came */
    if (!block && rq_mask(type, name) & RQ_ANY && rv_set(&r, RV_NONE)) return -1;
    if (block < -1 || (block < 0 && !back)) return 0;
    DWORD now = rq_mask(type, name);
    tell(type, name, now);
    /* the tool may have put an empty entry there */
    if (rq_mask(type, name) != now) { if (now) reg_set_dword(r.root, r.path, name, now); else reg_del_value(r.root, r.path, name); }
    return !block && rq_mask(type, name) & RQ_ANY ? -1 : 0;
}

/* Registry only, which always works: this runs on exit and on the crash path. Windows' tool is not waited
   for long. */
typedef struct { int n; uint8_t type[64]; wchar_t name[64][RQ_NAME]; } held;
static int mine(void *ctx, int type, const wchar_t *name, DWORD mask)
{
    held *h = ctx;
    (void)mask;
    if (lstrlenW(name) >= RQ_NAME || !rq_ours(type, name)) return 0;
    h->type[h->n] = (uint8_t)type;
    lstrcpyW(h->name[h->n++], name);
    return h->n == PH_ARRAY(h->type);
}

void rq_end(int crashed)
{
    static held h;
    h.n = 0;
    rq_each(mine, &h);
    uint64_t t0 = ph_ms();
    for (int i = 0; i < h.n; i++) {
        ph_rv r = rv_of(h.type[i], h.name[i]);
        rv_back(&r, NULL);
        DWORD now = rq_mask(h.type[i], h.name[i]);
        if (crashed || ph_ms() - t0 > 2500) continue;
        tell(h.type[i], h.name[i], now);
        if (rq_mask(h.type[i], h.name[i]) != now) { if (now) reg_set_dword(r.root, r.path, r.name, now); else reg_del_value(r.root, r.path, r.name); }
    }
}

/* ---------- what a script left there ---------- */

#define JCLEAN L"RequestOverrides"      /* type, mask, name and a zero, one after the other */
#define JMAX   (256 * 1024)
typedef struct { BYTE *b; DWORD at; int n, of[4]; } bag;

static int pack(void *ctx, int type, const wchar_t *name, DWORD mask)
{
    bag *g = ctx;
    DWORD sz = 2 + ((DWORD)lstrlenW(name) + 1) * sizeof *name;
    if (!rq_script(g->of, type, name, mask) || rq_ours(type, name)) return 0;
    if (g->at + sz > JMAX) return 1;
    g->b[g->at] = (BYTE)type;
    g->b[g->at + 1] = (BYTE)mask;
    memcpy(g->b + g->at + 2, name, sz - 2);
    g->at += sz;
    g->n++;
    return 0;
}

/* each entry of the journal: put back, or taken out of Windows; how many */
static int walk(const BYTE *b, DWORD n, int back)
{
    int k = 0;
    for (DWORD at = 0; at + 4 <= n; k++) {
        wchar_t nm[400];
        int type = b[at], mask = b[at + 1], l = 0;
        for (at += 2; at + 2 <= n; at += 2) {
            wchar_t c;
            memcpy(&c, b + at, 2);
            if (l < PH_ARRAY(nm)) nm[l++] = c;
            if (!c) break;
        }
        at += 2;
        if (type > 2 || !l || nm[l - 1]) break;
        if (back > 0) { if (!rq_mask(type, nm)) reg_set_dword(HKEY_LOCAL_MACHINE, ovr[type], nm, (DWORD)mask); }
        else if (!back) reg_del_value(HKEY_LOCAL_MACHINE, ovr[type], nm);
    }
    return k;
}

static int with_journal(int back)
{
    BYTE *b = ph_alloc(JMAX);
    int n = b ? jr_get(JR_ANY, JCLEAN, b, JMAX) : 0, k = n > 0 ? walk(b, (DWORD)n, back) : 0;
    ph_free(b);
    return k;
}

int rq_cleaned(void) { return with_journal(-1); }

int rq_clean(void)
{
    bag g = { .b = ph_alloc(JMAX) };
    if (!g.b) return 0;
    g.at = (DWORD)jr_get(JR_ANY, JCLEAN, g.b, JMAX);        /* cleaned once before, and the script ran again */
    DWORD had = g.at;
    rq_each(rq_tally, g.of);
    rq_each(pack, &g);
    if (g.n) {
        jr_put(JR_ANY, JCLEAN, g.b, g.at);
        jr_flush();
        g.n = walk(g.b + had, g.at - had, 0);
    }
    ph_free(g.b);
    return g.n;
}

int rq_clean_back(void)
{
    int k = with_journal(1);
    jr_put(JR_ANY, JCLEAN, NULL, 0);
    return k;
}

/* ---------- everything else there is on this PC ---------- */

static int in(const wchar_t *g, const wchar_t *const *list, int n)
{
    for (int i = 0; i < n; i++) if (!wcsncmp(g, list[i], 9)) return 1;      /* "{4d36e96c": the first eight digits tell them apart */
    return 0;
}

static int group_of(wchar_t *g, const wchar_t *id)
{
    static const wchar_t *const input[] = { L"{36fc9e60", L"{745a17a0", L"{4d36e96f", L"{4d36e96b", L"{d61ca365" };
    /* parts of Windows and of the board that never ask, or that are no devices */
    static const wchar_t *const none[] = { L"{4d36e97d", L"{50127dc3", L"{71a27cdd", L"{4d36e966", L"{62f9c741", L"{5c4c3332", L"{e2f84ce7", L"{1ed2bbf9",
                                           L"{533c5b84", L"{c166523c", L"{8ecc055d", L"{4d36e967", L"{4d36e97b" };
    CharLowerW(g);
    if (in(g, none, PH_ARRAY(none))) return RG_NONE;
    if (in(g, input, PH_ARRAY(input))) return RG_INPUT;
    if (!wcsncmp(g, L"{4d36e96c", 9)) return RG_AUDIO;
    if (!wcsncmp(g, L"{e0cbf06c", 9)) return RG_BLUETOOTH;
    /* a network card, not one of Windows' made-up ones */
    if (!wcsncmp(g, L"{4d36e972", 9)) return wcsncmp(id, L"SWD\\", 4) && wcsncmp(id, L"ROOT\\", 5) ? RG_NET : RG_NONE;
    return g[0] ? RG_OTHER : RG_NONE;
}

typedef struct { rq_ask *out; int n, max; } find;

static void found(find *f, int type, const wchar_t *name)
{
    if (!name[0] || lstrlenW(name) >= RQ_NAME) return;
    int i = 0, k;
    int have = f->n < f->max ? f->n : f->max;
    while (i < have && (k = lstrcmpiW(f->out[i].name, name)) <= 0) { if (!k) return; i++; }
    f->n++;
    if (i >= f->max) return;
    memmove(&f->out[i + 1], &f->out[i], (size_t)((have < f->max ? have : f->max - 1) - i) * sizeof *f->out);
    f->out[i] = (rq_ask){ .type = (uint8_t)type };
    lstrcpyW(f->out[i].name, name);
}

static void devices(find *f, int group)
{
    SP_DEVINFO_DATA d = { .cbSize = sizeof d };
    HDEVINFO h = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (h == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &d); i++) {
        wchar_t g[48] = L"", id[256] = L"", nm[256] = L"";
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_CLASSGUID, NULL, (BYTE *)g, sizeof g - 2, NULL);
        SetupDiGetDeviceInstanceIdW(h, &d, id, PH_ARRAY(id), NULL);
        if (group_of(g, id) != group) continue;
        /* the description, which is what Windows shows for a request, not the friendly name */
        if (SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_DEVICEDESC, NULL, (BYTE *)nm, sizeof nm - 2, NULL)) found(f, RQ_DRIVER, nm);
    }
    SetupDiDestroyDeviceInfoList(h);
}

/* part of Windows: below its folder, or signed as such by its maker's name */
static int of_windows(const wchar_t *path)
{
    wchar_t w[MAX_PATH], who[80] = L"";
    UINT n = GetSystemWindowsDirectoryW(w, MAX_PATH);
    ph_file_string(path, L"CompanyName", who, PH_ARRAY(who));
    if (who[0]) return !wcsncmp(who, L"Microsoft", 9);
    return n && CompareStringOrdinal(path, (int)n, w, (int)n, TRUE) == CSTR_EQUAL;
}

/* the program out of a service's command line */
static void image_of(const wchar_t *cmd, wchar_t *b, int n)
{
    wchar_t t[512];
    int q = cmd[0] == L'"', k = 0;
    for (cmd += q; *cmd && k < PH_ARRAY(t) - 1 && !(q && *cmd == L'"'); cmd++) {
        t[k++] = *cmd;
        if (!q && k > 4 && CompareStringOrdinal(t + k - 4, 4, L".exe", 4, TRUE) == CSTR_EQUAL) break;
    }
    t[k] = 0;
    if (!ExpandEnvironmentStringsW(t, b, (DWORD)n)) b[0] = 0;
}

static void services(find *f)
{
    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
    DWORD need = 0, n = 0, at = 0;
    if (!m) return;
    BYTE *b = ph_alloc(256 * 1024);
    union { QUERY_SERVICE_CONFIGW c; BYTE raw[8192]; } q;
    if (b && EnumServicesStatusExW(m, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, b, 256 * 1024, &need, &n, &at, NULL))
        for (DWORD i = 0; i < n; i++) {
            const ENUM_SERVICE_STATUS_PROCESSW *s = (ENUM_SERVICE_STATUS_PROCESSW *)b + i;
            wchar_t p[600];
            SC_HANDLE h = OpenServiceW(m, s->lpServiceName, SERVICE_QUERY_CONFIG);
            if (h && QueryServiceConfigW(h, &q.c, sizeof q, &need) && q.c.lpBinaryPathName) {
                image_of(q.c.lpBinaryPathName, p, PH_ARRAY(p));
                if (!of_windows(p)) found(f, RQ_SERVICE, s->lpServiceName);
            }
            if (h) CloseServiceHandle(h);
        }
    ph_free(b);
    CloseServiceHandle(m);
}

static void programs(find *f)
{
    PROCESSENTRY32W e = { .dwSize = sizeof e };
    DWORD ours = 0, s;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    ProcessIdToSessionId(GetCurrentProcessId(), &ours);
    for (BOOL ok = Process32FirstW(h, &e); ok; ok = Process32NextW(h, &e)) {
        wchar_t p[512];
        if (e.th32ProcessID == GetCurrentProcessId() || !ProcessIdToSessionId(e.th32ProcessID, &s) || s != ours) continue;
        ph_proc_path(e.th32ProcessID, p, PH_ARRAY(p));
        /* not Windows' own small ones, but Edge or Teams count */
        UINT n = GetSystemWindowsDirectoryW(NULL, 0);
        wchar_t w[MAX_PATH];
        if (!p[0] || !n || n > MAX_PATH || !GetSystemWindowsDirectoryW(w, MAX_PATH) ||
            CompareStringOrdinal(p, (int)n - 1, w, (int)n - 1, TRUE) == CSTR_EQUAL) continue;
        found(f, RQ_PROCESS, e.szExeFile);
    }
    CloseHandle(h);
}

int rq_group(int group, rq_ask *out, int max)
{
    find f = { out, 0, max };
    if (group == RG_SERVICES) services(&f);
    else if (group == RG_PROGRAMS) programs(&f);
    else if (group != RG_NONE) devices(&f, group);
    return f.n;
}
#endif
