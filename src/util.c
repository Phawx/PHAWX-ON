#include "phawx.h"
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <winver.h>
#include <objbase.h>
#include <shlobj.h>
#include <powrprof.h>
#include <aclapi.h>

/* ---------- system DLLs loaded at run time ----------
   Windows resolves the import table before any of our code runs and looks in the
   exe's own folder first, except for its "known DLLs". powrprof and version are not
   among those, so a stray file next to the exe would run as administrator. These
   stand in for the imports (the link leaves both libraries out) and load from
   System32 only. A function added to the list needs a line here. */
static void *sys_fn(const wchar_t *dll, const char *name)
{
    HMODULE m = LoadLibraryExW(dll, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m ? (void *)GetProcAddress(m, name) : NULL;
}

#define SYSFN(dll, ret, fail, name, params, args)               \
    ret WINAPI name params                                      \
    {                                                           \
        static ret (WINAPI *f) params;                          \
        if (!f) f = (ret (WINAPI *) params)sys_fn(dll, #name);  \
        return f ? f args : fail;                               \
    }
#define PW L"powrprof.dll"
#define NOFN ERROR_PROC_NOT_FOUND
typedef const GUID *cguid;
SYSFN(PW, BOOLEAN, FALSE, GetPwrCapabilities, (PSYSTEM_POWER_CAPABILITIES c), (c))
SYSFN(PW, NTSTATUS, -1, CallNtPowerInformation, (POWER_INFORMATION_LEVEL i, PVOID a, ULONG an, PVOID b, ULONG bn), (i, a, an, b, bn))
SYSFN(PW, DWORD, NOFN, PowerEnumerate, (HKEY r, cguid s, cguid u, POWER_DATA_ACCESSOR a, ULONG i, UCHAR *b, DWORD *n), (r, s, u, a, i, b, n))
SYSFN(PW, DWORD, NOFN, PowerReadFriendlyName, (HKEY r, cguid s, cguid u, cguid g, UCHAR *b, LPDWORD n), (r, s, u, g, b, n))
SYSFN(PW, DWORD, NOFN, PowerGetActiveScheme, (HKEY r, GUID **s), (r, s))
SYSFN(PW, DWORD, NOFN, PowerSetActiveScheme, (HKEY r, cguid s), (r, s))
SYSFN(PW, DWORD, NOFN, PowerReadACValueIndex, (HKEY r, cguid s, cguid u, cguid g, LPDWORD v), (r, s, u, g, v))
SYSFN(PW, DWORD, NOFN, PowerReadDCValueIndex, (HKEY r, cguid s, cguid u, cguid g, LPDWORD v), (r, s, u, g, v))
SYSFN(PW, DWORD, NOFN, PowerWriteACValueIndex, (HKEY r, cguid s, cguid u, cguid g, DWORD v), (r, s, u, g, v))
SYSFN(PW, DWORD, NOFN, PowerWriteDCValueIndex, (HKEY r, cguid s, cguid u, cguid g, DWORD v), (r, s, u, g, v))
SYSFN(L"version.dll", DWORD, 0, GetFileVersionInfoSizeW, (LPCWSTR p, LPDWORD h), (p, h))
SYSFN(L"version.dll", WINBOOL, FALSE, GetFileVersionInfoW, (LPCWSTR p, DWORD h, DWORD n, LPVOID d), (p, h, n, d))
SYSFN(L"version.dll", WINBOOL, FALSE, VerQueryValueW, (LPCVOID b, LPCWSTR q, LPVOID *v, PUINT n), (b, q, v, n))

static HANDLE heap;

void *ph_alloc(size_t n)
{
    if (!heap) heap = GetProcessHeap();
    return HeapAlloc(heap, HEAP_ZERO_MEMORY, n);
}

void ph_free(void *p)
{
    if (p) HeapFree(heap ? heap : GetProcessHeap(), 0, p);
}

int ph_snprintf(char *b, int n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnprintf(b, n, fmt, ap);
    va_end(ap);
    if (n > 0) b[n - 1] = 0;
    return r;
}

int ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnwprintf(b, n, fmt, ap);
    va_end(ap);
    if (n > 0) b[n - 1] = 0;
    return r;
}

static int log_on = -1;

void ph_log(const char *fmt, ...)
{
    if (log_on < 0) log_on = GetEnvironmentVariableA("PHAWX_LOG", NULL, 0) > 0;
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    int k = _vsnprintf(b, sizeof b - 3, fmt, ap);
    va_end(ap);
    if (k < 0 || k > (int)sizeof b - 3) k = sizeof b - 3;
    b[k++] = '\r';
    b[k++] = '\n';
    b[k] = 0;
    OutputDebugStringA(b);
    if (log_on) {
        wchar_t p[MAX_PATH];
        ph_swprintf(p, MAX_PATH, L"%s\\phawx.log", cfg_dir());
        HANDLE f = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD w;
            WriteFile(f, b, k, &w, NULL);
            CloseHandle(f);
        }
    }
}

uint64_t ph_ms(void) { return GetTickCount64(); }

double ph_qpc_ms(void)
{
    static double inv;
    LARGE_INTEGER t;
    if (!inv) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        inv = 1000.0 / (double)f.QuadPart;
    }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * inv;
}

int reg_get_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD *v)
{
    DWORD sz = sizeof *v, t;
    return RegGetValueW(root, path, name, RRF_RT_REG_DWORD, &t, v, &sz) == ERROR_SUCCESS ? 0 : -1;
}

int reg_set_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD v)
{
    HKEY k;
    if (RegCreateKeyExW(root, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return -1;
    LONG r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    RegCloseKey(k);
    return r ? -1 : 0;
}

int reg_del_value(HKEY root, const wchar_t *path, const wchar_t *name)
{
    HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_SET_VALUE, &k)) return -1;
    LONG r = RegDeleteValueW(k, name);
    RegCloseKey(k);
    return r ? -1 : 0;
}

int reg_get_str(HKEY root, const wchar_t *path, const wchar_t *name, wchar_t *out, DWORD cch)
{
    DWORD sz = cch * sizeof(wchar_t);
    out[0] = 0;
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, NULL, out, &sz) == ERROR_SUCCESS)
        return 0;
    out[0] = 0;
    return -1;
}

int reg_set_str(HKEY root, const wchar_t *path, const wchar_t *name, const wchar_t *v)
{
    HKEY k;
    if (RegCreateKeyExW(root, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return -1;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v, (lstrlenW(v) + 1) * sizeof(wchar_t));
    RegCloseKey(k);
    return r ? -1 : 0;
}

int reg_set_bin(HKEY root, const wchar_t *path, const wchar_t *name, const void *d, DWORD n)
{
    HKEY k;
    if (RegCreateKeyExW(root, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return -1;
    LONG r = RegSetValueExW(k, name, 0, REG_BINARY, (const BYTE *)d, n);
    RegCloseKey(k);
    return r ? -1 : 0;
}

#define CLASS_DISPLAY L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}"

int gpu_class_keys(const wchar_t *ven, wchar_t keys[][128], int max)
{
    HKEY cls;
    int n = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CLASS_DISPLAY, 0, KEY_READ, &cls)) return 0;
    for (DWORD i = 0; n < max; i++) {
        wchar_t sub[16], path[128], id[256];
        DWORD cch = PH_ARRAY(sub);
        LONG e = RegEnumKeyExW(cls, i, sub, &cch, NULL, NULL, NULL, NULL);
        if (e == ERROR_MORE_DATA) continue;
        if (e) break;
        if (sub[0] < L'0' || sub[0] > L'9') continue;
        ph_swprintf(path, PH_ARRAY(path), CLASS_DISPLAY L"\\%s", sub);
        if (reg_get_str(HKEY_LOCAL_MACHINE, path, L"MatchingDeviceId", id, PH_ARRAY(id))) continue;
        CharUpperW(id);
        if (wcsstr(id, ven)) lstrcpynW(keys[n++], path, 128);
    }
    RegCloseKey(cls);
    return n;
}

int ph_exe_dir(wchar_t *out, int n)
{
    wchar_t p[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, p, MAX_PATH);
    if (!len || len >= MAX_PATH) return -1;
    while (len && p[len - 1] != L'\\' && p[len - 1] != L'/') len--;
    if (len) len--;
    p[len] = 0;
    if ((int)len >= n) return -1;
    lstrcpynW(out, p, n);
    return 0;
}

/* known folders come from HKLM; %ProgramFiles% can be overridden per user */
static const GUID folder_ids[] = {
    { 0x905e63b6, 0xc1bf, 0x494e, { 0xb2, 0x9c, 0x65, 0xb7, 0x32, 0xd3, 0xd2, 0x1a } },  /* ProgramFiles */
    { 0x7c5a40ef, 0xa0fb, 0x4bfc, { 0x87, 0x4a, 0xc0, 0xf2, 0xe0, 0xb9, 0xfa, 0x8e } },  /* ProgramFilesX86 */
};

int ph_program_files(wchar_t *out, int n)
{
    PWSTR pf = NULL;
    out[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(&folder_ids[0], 0, NULL, &pf)) && pf && lstrlenW(pf) < n) lstrcpynW(out, pf, n);
    CoTaskMemFree(pf);
    return out[0] ? 0 : -1;
}

/* length of the Program Files folder that path is in, 0 = in neither */
static int in_program_files(const wchar_t *path)
{
    for (int i = 0; i < PH_ARRAY(folder_ids); i++) {
        PWSTR pf = NULL;
        int hit = 0;
        if (SUCCEEDED(SHGetKnownFolderPath(&folder_ids[i], 0, NULL, &pf)) && pf) {
            int n = lstrlenW(pf);
            hit = n > 2 && !_wcsnicmp(path, pf, (size_t)n) && path[n] == L'\\' ? n : 0;
        }
        CoTaskMemFree(pf);
        if (hit) return hit;
    }
    return 0;
}

/* Administrators, SYSTEM or TrustedInstaller; with placeholders also CREATOR OWNER and
   OWNER RIGHTS, which give a right to nobody but the (checked) owner */
static int sid_trusted(PSID sid, int placeholders)
{
    static const struct { BYTE auth, n; DWORD sub[6]; } ok[] = {
        { 5, 2, { 32, 544 } },
        { 5, 1, { 18 } },
        { 5, 6, { 80, 956008885, 3418522649u, 1831038044, 1853292631, 2271478464u } },
        { 3, 1, { 0 } },
        { 3, 1, { 4 } },
    };
    if (!sid || !IsValidSid(sid)) return 0;
    const SID *s = sid;
    for (int i = 0; i < (placeholders ? PH_ARRAY(ok) : 3); i++)
        if (s->IdentifierAuthority.Value[5] == ok[i].auth && !memcmp(s->IdentifierAuthority.Value, "\0\0\0\0", 5) &&
            s->SubAuthorityCount == ok[i].n && !memcmp(s->SubAuthority, ok[i].sub, ok[i].n * sizeof(DWORD)))
            return 1;
    return 0;
}

#define CAN_CHANGE (FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD | \
                    DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL)

/* Nobody but administrators and Windows can change what this owner and DACL protect.
   An owner can always rewrite the DACL, so a user who owns the file fails however
   strict the DACL looks: that is what a folder moved out of Downloads is like. */
static int acl_safe(PSID owner, PACL acl)
{
    if (!sid_trusted(owner, 0) || !acl) return 0;     /* no DACL: everyone may do everything */
    for (DWORD i = 0; i < acl->AceCount; i++) {
        ACE_HEADER *h;
        if (!GetAce(acl, i, (void **)&h)) return 0;
        if (h->AceFlags & INHERIT_ONLY_ACE) continue;  /* only for files made in it later */
        if (h->AceType == ACCESS_DENIED_ACE_TYPE) continue;
        ACCESS_ALLOWED_ACE *a = (ACCESS_ALLOWED_ACE *)h;
        if (h->AceType != ACCESS_ALLOWED_ACE_TYPE && h->AceType != ACCESS_ALLOWED_CALLBACK_ACE_TYPE) return 0;
        if ((a->Mask & CAN_CHANGE) && !sid_trusted(&a->SidStart, 1)) return 0;
    }
    return 1;
}

static int node_safe(wchar_t *path)
{
    PSID owner = NULL;
    PACL acl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    /* a link, whose target may be anywhere */
    DWORD a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    if (GetNamedSecurityInfoW(path, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                              &owner, NULL, &acl, NULL, &sd))
        return 0;
    int ok = acl_safe(owner, acl);
    LocalFree(sd);
    return ok;
}

/* Under Program Files, and it and every folder on the way can be changed by
   administrators only. Anything that runs elevated without a prompt must pass
   (autostart task, plugins). From the top down: a folder that passed keeps the names
   in it from being swapped afterwards. */
int ph_path_safe(const wchar_t *path)
{
    wchar_t p[MAX_PATH];
    int n = in_program_files(path);
    if (!n || lstrlenW(path) >= MAX_PATH) return 0;
    lstrcpynW(p, path, MAX_PATH);
    for (int i = n + 1;; i++) {
        wchar_t c = p[i];
        if (c && c != L'\\') continue;
        p[i] = 0;
        if (!node_safe(p)) { ph_log("not safe, others can change it: %ls", p); return 0; }
        if (!c) return 1;
        p[i] = c;
    }
}

/* the exe, and the plugins folder beside it if there is one */
static int install_safe(void)
{
    wchar_t p[MAX_PATH + 8];
    DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH);
    if (!n || n >= MAX_PATH || !ph_path_safe(p)) return 0;
    lstrcpyW(wcsrchr(p, L'\\') + 1, L"plugins");
    return GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES || ph_path_safe(p);
}

int ph_exe_safe(void)
{
    static int safe = -1;
    if (safe < 0) safe = install_safe();
    return safe;
}

/* The folder the exe is in, if it is one below Program Files. */
int ph_exe_fixable(void)
{
    wchar_t p[MAX_PATH];
    if (ph_exe_dir(p, MAX_PATH)) return 0;
    return in_program_files(p) != 0;
}

/* p, a buffer of MAX_PATH, and everything in it: owned by Administrators, no rights but
   the inherited ones. Links are left alone, and what they point at. */
static int secure_tree(wchar_t *p, PSID adm)
{
    ACL none;
    WIN32_FIND_DATAW fd;
    int n = lstrlenW(p), bad = 0;
    DWORD a = GetFileAttributesW(p);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_REPARSE_POINT)) return -1;
    InitializeAcl(&none, sizeof none, ACL_REVISION);
    if (SetNamedSecurityInfoW(p, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
                              UNPROTECTED_DACL_SECURITY_INFORMATION, adm, NULL, &none, NULL)) return -1;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    if (n + 2 >= MAX_PATH) return -1;
    lstrcpyW(p + n, L"\\*");
    HANDLE h = FindFirstFileW(p, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!lstrcmpW(fd.cFileName, L".") || !lstrcmpW(fd.cFileName, L"..")) continue;
            if (n + 1 + lstrlenW(fd.cFileName) >= MAX_PATH) { bad = -1; continue; }
            lstrcpyW(p + n + 1, fd.cFileName);
            if (secure_tree(p, adm)) bad = -1;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    p[n] = 0;
    return bad;
}

/* 0 when only administrators can change this exe and its folder afterwards */
int ph_exe_secure(void)
{
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    wchar_t p[MAX_PATH];
    PSID adm;
    if (!ph_exe_fixable() || ph_exe_dir(p, MAX_PATH)) return -1;
    if (!AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adm)) return -1;
    if (secure_tree(p, adm)) ph_log("secure folder: not everything could be changed");
    FreeSid(adm);
    return install_safe() ? 0 : -1;
}

int ph_path_protected(const wchar_t *path) { return in_program_files(path) != 0; }

/* Reads the version resource without running any code from the file. */
static BYTE *ver_load(const wchar_t *path)
{
    DWORD h = 0, sz = GetFileVersionInfoSizeW(path, &h);
    if (!sz || sz > (1u << 20)) return NULL;
    BYTE *b = ph_alloc(sz);
    if (b && !GetFileVersionInfoW(path, 0, sz, b)) { ph_free(b); b = NULL; }
    return b;
}

/* a StringFileInfo value, in the file's first translation */
static void ver_string(BYTE *b, const wchar_t *name, wchar_t *out, int n)
{
    WORD *tr = NULL;
    wchar_t q[96], *s = NULL;
    UINT tn = 0, sl = 0;
    out[0] = 0;
    if (!VerQueryValueW(b, L"\\VarFileInfo\\Translation", (void **)&tr, &tn) || !tr || tn < 4) return;
    ph_swprintf(q, PH_ARRAY(q), L"\\StringFileInfo\\%04x%04x\\%s", tr[0], tr[1], name);
    if (VerQueryValueW(b, q, (void **)&s, &sl) && s && sl > 1) lstrcpynW(out, s, n);
}

int ph_file_version(const wchar_t *path, int ver[3], wchar_t *desc, int ndesc)
{
    int rc = -1;
    if (desc && ndesc > 0) desc[0] = 0;
    BYTE *b = ver_load(path);
    if (!b) return -1;
    VS_FIXEDFILEINFO *fi = NULL;
    UINT n = 0;
    if (ver && VerQueryValueW(b, L"\\", (void **)&fi, &n) && fi && n >= sizeof *fi && fi->dwSignature == 0xFEEF04BD) {
        ver[0] = HIWORD(fi->dwProductVersionMS);
        ver[1] = LOWORD(fi->dwProductVersionMS);
        ver[2] = HIWORD(fi->dwProductVersionLS);
        rc = 0;
    }
    if (desc && ndesc > 0) ver_string(b, L"FileDescription", desc, ndesc);
    ph_free(b);
    return rc;
}

int ph_file_string(const wchar_t *path, const wchar_t *name, wchar_t *out, int n)
{
    if (n <= 0) return -1;
    out[0] = 0;
    BYTE *b = ver_load(path);
    if (!b) return -1;
    ver_string(b, name, out, n);
    ph_free(b);
    return out[0] ? 0 : -1;
}

void ph_fmt_version(wchar_t *out, int n, const int ver[3])
{
    if (ver[2]) ph_swprintf(out, n, L"%d.%d.%d", ver[0], ver[1], ver[2]);
    else ph_swprintf(out, n, L"%d.%d", ver[0], ver[1]);
}

void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    if (v % 1000) ph_swprintf(b, n, L"%d.%d W", v / 1000, (v % 1000) / 100);
    else ph_swprintf(b, n, L"%d W", v / 1000);
}

void fmt_mhz(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    if (v <= 0) lstrcpynW(b, L"Auto", n);
    else ph_swprintf(b, n, L"%d MHz", v);
}

void fmt_mv(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, v > 0 ? L"+%d mV" : L"%d mV", v);
}

void fmt_pct(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"%d%%", v);
}

void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, v ? L"On" : L"Off", n);
}
