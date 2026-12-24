/* fake powrprof.dll: two power plans (A active, B), values in C:\hw\state.txt; also patches GetSystemPowerStatus of
 * the exe: "onbat 1" = on battery */
#include "hw.h"
#include <winnt.h>
#include <sddl.h>
#include <accctrl.h>
#define X __declspec(dllexport)
static const GUID A = {0x381b4222, 0xf694, 0x41f0, {0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e}};
static struct {
    unsigned d1;
    unsigned char last;
    unsigned ac, dc;
} df[] = {{0x36687f9e, 0x63, 33, 50},   {0x36687f9e, 0x64, 33, 50}, {0xea062031, 0x28, 100, 100},
          {0xea062031, 0x29, 100, 100}, {0x0cc5b647, 0x83, 10, 10}, {0x0cc5b647, 0x84, 10, 10},
          {0x75b0ae3f, 0, 0, 0},        {0x75b0ae3f, 1, 0, 0},      {0xbc5038f7, 0xec, 100, 100},
          {0x893dee8e, 0x4c, 5, 5},     {0xbe337238, 0xc7, 2, 2},   {0x93b8b6dc, 0x5d, 5, 5},
          {0xbae08b81, 0x4b, 5, 5},     {0x9d7815a6, 0x64, 0, 10800}, {0xbd3b718a, 0x6d, 1, 0},
          {0x9fe527be, 0x90, 0, 5},     {0xf15576e8, 0xd9, 1, 1},   {0xee12f906, 0xf5, 1, 2},
          {0xd639518a, 0x09, 200, 100}, {0xfc95af4d, 0x0e, 15, 50},
          {0xd3d55efd, 0x10, 2000, 1000}, {0xdbc9e238, 0x72, 100, 100}, {0x51dea550, 0xc8, 100, 100}, {0x7bc4a2f9, 0xa0, 120, 120},
          {0x4faab71a, 0x19, 0, 1},     {0x06cadf0e, 0x5d, 30, 60}, {0x619b7505, 0x71, 99, 99}, {0x616cdaa5, 0x88, 100, 50},
          {0xd4e98f31, 0x09, 2, 2},   {0x68afb2d9, 0xb1, 0, 0}, {0x94ac6d29, 0x7e, 1, 1}};
static int flag(const char *k)
{
    unsigned long long v = 0;
    st_get(k, &v);
    return v != 0;
}
static int bat(void)
{
    unsigned long long v = 0;
    st_get("onbat", &v);
    return v != 0;
}
static void key(char *k, const char *p, const GUID *s, const GUID *g)
{
    sprintf(k, "pw_%s_%08lx_%08lx%02x", p, s ? s->Data1 : 0, g->Data1, g->Data4[7]);
}
static DWORD rd(const char *p, const GUID *s, const GUID *g, DWORD *v)
{
    char k[96];
    unsigned long long x;
    key(k, p, s, g);
    if (st_get(k, &x)) {
        *v = (DWORD)x;
        return 0;
    }
    for (int i = 0; i < (int)(sizeof df / sizeof *df); i++)
        if (df[i].d1 == g->Data1 && df[i].last == g->Data4[7]) {
            *v = p[0] == 'a' ? df[i].ac : df[i].dc;
            return 0;
        }
    return 2;
}
static DWORD wr(const char *p, const GUID *s, const GUID *g, DWORD v)
{
    char k[96];
    DWORD o = 0;
    key(k, p, s, g);
    rd(p, s, g, &o);
    st_set(k, v);
    hlog("POWER %s plan %08lx set %08lx%02x: %lu -> %lu", p, s->Data1, g->Data1, g->Data4[7], o, v);
    return 0;
}
X DWORD WINAPI PowerReadACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v)
{
    return rd("ac", s, g, v);
}
X DWORD WINAPI PowerReadDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v)
{
    return rd("dc", s, g, v);
}
X DWORD WINAPI PowerWriteACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v)
{
    return wr("ac", s, g, v);
}
X DWORD WINAPI PowerWriteDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v)
{
    return wr("dc", s, g, v);
}
X DWORD WINAPI PowerGetActiveScheme(HKEY r, GUID **g)
{
    unsigned long long b = 0;
    *g = LocalAlloc(0, sizeof(GUID));
    **g = A;
    if (st_get("planB", &b) && b) (*g)->Data1 = 0xBBBBBBBB;
    return 0;
}
X DWORD WINAPI PowerSetActiveScheme(HKEY r, const GUID *g)
{
    unsigned long long b = 0;
    int to = g->Data1 == 0xBBBBBBBB;
    st_get("planB", &b);
    if (to != (int)b) { st_set("planB", to); hlog("PLAN %08lx", g->Data1); }
    return 0;
}
/* like most handhelds only Balanced; "plans 1" = B too, and "plans 2" = another program's before it */
X DWORD WINAPI PowerEnumerate(HKEY r, const GUID *s, const GUID *u, int what, ULONG i, UCHAR *b, DWORD *n)
{
    static const DWORD id[3][3] = {{0x381b4222}, {0x381b4222, 0xBBBBBBBB}, {0x381b4222, 0xCCCCCCCC, 0xBBBBBBBB}};
    unsigned long long k = 0;
    GUID g = A;
    st_get("plans", &k);
    if (what != 16 || i >= 3 || !id[k % 3][i]) return ERROR_NO_MORE_ITEMS;
    g.Data1 = id[k % 3][i];
    memcpy(b, &g, sizeof g);
    return 0;
}
X DWORD WINAPI PowerReadFriendlyName(HKEY r, const GUID *s, const GUID *u, const GUID *g, UCHAR *b, DWORD *n)
{
    const wchar_t *w = s->Data1 == A.Data1 ? L"Balanced" : s->Data1 == 0xBBBBBBBB ? L"dock \x7701\x96fb" : L"Vendor";
    lstrcpyW((wchar_t *)b, w);
    return 0;
}
X BOOLEAN WINAPI GetPwrCapabilities(void *p)
{
    memset(p, 0, 76);
    {
        SYSTEM_POWER_CAPABILITIES *q = p;
        q->spare2[2] = !flag("s3"); /* Modern Standby; "s3 1": the old kind of sleep in its place */
        q->SystemS3 = flag("s3");
        q->SystemS4 = 1;
        q->HiberFilePresent = !flag("nohiber");
        q->spare3[0] = flag("nohiber") ? 0 : flag("reduced") ? 1 : 2; /* HiberFileType */
        q->LidPresent = !flag("nolid");
        q->SystemBatteriesPresent = 1;
    }
    return TRUE;
}
/* four devices; "wake_<n> 1" = it may wake the PC, as the first two do at the start; 2 = and its driver does not
 * give that up. "plugged 1": a fifth one is there, a controller that may. "dock 1": a dock's keyboard, listed last, or 2,
 * first: then it has the name and the built-in one is the "(002)". "button 1": the power button is a device.
 * "wakeret 1": success is not 0, which is what Microsoft's page says */
#define NWK 7
static const wchar_t *const wk[NWK] = {L"HID Keyboard Device", L"Realtek 2.5GbE", L"USB Root Hub", L"Mouse", L"Xbox Controller", L"HID Keyboard Device", L"Intel(R) HID Event Filter"},
                     *const wkid[NWK] = {L"HID\\VID_0B05", L"PCI\\VEN_10EC", L"USB\\ROOT_HUB30", L"HID\\VID_046D", L"HID\\VID_045E&PID_0B13", L"HID\\VID_17EF&PID_6099", L"ACPI\\VEN_INT&DEV_33D5"};
static unsigned long long num(const char *k) { unsigned long long v = 0; st_get(k, &v); return v; }
static int wk_here(int i) { return i < 4 || flag(i == 4 ? "plugged" : i == 5 ? "dock" : "button"); }
static const wchar_t *wk_name(int i) { return num("dock") && i == (num("dock") == 2 ? 0 : 5) ? L"HID Keyboard Device (002)" : wk[i]; }
static unsigned long long wk_on(int i)
{
    char k[16];
    unsigned long long v = i < 2 || i > 3;
    sprintf(k, "wake_%d", i);
    st_get(k, &v);
    return v;
}
X BOOLEAN WINAPI DevicePowerOpen(ULONG d) { Sleep((DWORD)num("slowdev")); return TRUE; }
X BOOLEAN WINAPI DevicePowerClose(void) { return TRUE; }
X BOOLEAN WINAPI DevicePowerEnumDevices(ULONG n, ULONG interp, ULONG q, PBYTE b, PULONG sz)
{
    for (int j = 0; j < NWK; j++) {
        int i = num("dock") == 2 ? (j + 5) % NWK : j;
        if (!wk_here(i) || ((interp & 0x08000000) && !wk_on(i))) continue;
        if (n--) continue;
        lstrcpyW((wchar_t *)b, interp & 0x80000000 ? wkid[i] : wk_name(i));
        return TRUE;
    }
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}
X DWORD WINAPI DevicePowerSetDeviceState(LPCWSTR name, ULONG f, void *d)
{
    int good = flag("wakeret");
    for (int i = 0; i < NWK; i++)
        if (wk_here(i) && !lstrcmpW(name, wk_name(i))) {
            char k[16];
            sprintf(k, "wake_%d", i);
            if (wk_on(i) == 2) { hlog("WAKE %s stays", k); return good; }
            st_set(k, f == 1);
            hlog("WAKE %s = %d", k, f == 1);
            return good;
        }
    return good ? 0 : 2;
}
/* Windows calls when a setting changes: here a thread looks at state.txt for the active plan, the lid ("lidshut 1") and
 * the screen ("dark 1") */
typedef struct { ULONG(CALLBACK *fn)(PVOID, ULONG, PVOID); PVOID ctx; } sub_t;
static struct { GUID g; sub_t s; int last; } nt[8];
static int nnt;
static DWORD WINAPI notifier(void *p)
{
    for (;; Sleep(200))
        for (int i = 0; i < nnt; i++) {
            int v = nt[i].g.Data1 == 0x31f9f286 ? flag("planB") : nt[i].g.Data1 == 0xba3e0f4d ? !flag("lidshut") : !flag("dark");
            if (v == nt[i].last) continue;
            nt[i].last = v;
            struct { GUID g; DWORD n; DWORD v; } d = {nt[i].g, 4, (DWORD)v};
            nt[i].s.fn(nt[i].s.ctx, PBT_POWERSETTINGCHANGE, &d);
        }
}
X DWORD WINAPI PowerSettingRegisterNotification(const GUID *g, DWORD fl, HANDLE h, void **o)
{
    if (nnt >= 8) return 8;
    nt[nnt].g = *g;
    nt[nnt].s = *(sub_t *)h;
    nt[nnt].last = -1;
    if (!nnt++) CloseHandle(CreateThread(NULL, 0, notifier, NULL, 0, NULL));
    *o = (void *)1;
    return 0;
}
X DWORD WINAPI PowerSettingUnregisterNotification(void *h) { return 0; }
/* with Modern Standby only hibernation can be asked for */
X BOOLEAN WINAPI SetSuspendState(BOOLEAN a, BOOLEAN b, BOOLEAN c)
{
    int ok = a ? !flag("nohiber") : flag("s3");
    hlog(ok ? "SLEEP %d" : "SLEEP %d refused", a);
    if (!ok) SetLastError(ERROR_NOT_SUPPORTED);
    return ok;
}
/* a battery of 50 Wh; "mwh" = what is left */
X LONG WINAPI CallNtPowerInformation(int l, void *a, ULONG an, void *b, ULONG bn)
{
    SYSTEM_BATTERY_STATE *s = b;
    unsigned long long v = 40000;
    if (l != 5) return 0xC0000002;
    memset(b, 0, bn);
    st_get("mwh", &v);
    s->BatteryPresent = 1;
    s->AcOnLine = !bat();
    s->MaxCapacity = 50000;
    s->RemainingCapacity = v;
    return 0;
}
/* who asks to stay awake: C:\\hw\\req.txt, a line each: D, P or S, the bits (1 screen, 2 system, 8 run), the name.
 * "noreq 1": the kernel's list has another layout; "deaf 1": overrides do nothing */
typedef struct { char kind; int bits; char name[200]; } rq;
static int reqs(rq *r)
{
    FILE *f = fopen("C:\\hw\\req.txt", "r");
    int n = 0;
    while (f && n < 16 && fscanf(f, " %c %d %199[^\r\n]", &r[n].kind, &r[n].bits, r[n].name) == 3) n++;
    if (f) fclose(f);
    return n;
}
static DWORD over(const rq *r)
{
    char k[300];
    const char *b = strrchr(r->name, '\\');
    DWORD v = 0, n = 4;
    sprintf(k, "SYSTEM\\CurrentControlSet\\Control\\Power\\PowerRequestOverride\\%s", r->kind == 'D' ? "Driver" : r->kind == 'P' ? "Process" : "Service");
    RegGetValueA(HKEY_LOCAL_MACHINE, k, r->kind != 'D' && b ? b + 1 : r->name, 0x10, NULL, &v, &n);
    return flag("deaf") ? 0 : v;
}
static LONG NTAPI my_ntpower(int l, void *a, ULONG an, void *b, ULONG bn)
{
    static rq r[16];
    int n = reqs(r);
    BYTE *o = b;
    if (l == 16) {
        DWORD s = 0;
        for (int i = 0; i < n; i++) { DWORD m = r[i].bits & ~over(&r[i]); s |= (m & 2 ? 1 : 0) | (m & 1 ? 2 : 0); }
        memcpy(b, &s, 4);
        return 0;
    }
    if (l != 45) return 0xC0000003;
    if (bn < 16384 || !n) { memset(b, 0, bn < 8 ? bn : 8); return bn < 16384 ? 0xC0000023 : 0; }
    memset(b, 0, bn);
    *(ULONGLONG *)o = n;
    ULONGLONG at = 8 + n * 8;
    for (int i = 0; i < n; i++) {
        int w = lstrlenA(r[i].name) + 1;
        ((ULONGLONG *)o)[1 + i] = flag("noreq") ? at + 4 : at;
        DWORD *q = (DWORD *)(o + at);
        q[0] = 0x3F;
        for (int k = 0; k < 4; k++) q[1 + k] = r[i].bits >> k & 1;
        ULONGLONG *d = (ULONGLONG *)(o + at + 32);
        d[0] = 40 + w * 2;
        *(DWORD *)&d[1] = r[i].kind == 'D' ? 0 : r[i].kind == 'P' ? 1 : 2;
        d[2] = lstrcmpA(r[i].name, "?") ? 40 : 0;
        ((DWORD *)&d[3])[1] = i + 1;
        MultiByteToWideChar(CP_ACP, 0, r[i].kind == 'S' ? "\\Device\\HarddiskVolume3\\Windows\\System32\\svchost.exe" : r[i].name, -1, (wchar_t *)&d[5], 200);
        if (r[i].kind == 'S') d[0] = 40 + 120;
        at += (32 + 40 + (r[i].kind == 'S' ? 120 : w * 2) + 15) & ~7ull;
    }
    return 0;
}
/* the name of a service by its tag, the line in req.txt */
static ULONG WINAPI my_tag(void *x, int l, void *p)
{
    static rq r[16];
    struct { ULONG pid, tag, type; wchar_t *name; } *t = p;
    int n = reqs(r);
    if (l != 1 || !t->tag || (int)t->tag > n) return 87;
    t->name = LocalAlloc(0, 400);
    MultiByteToWideChar(CP_ACP, 0, r[t->tag - 1].name, -1, t->name, 200);
    return 0;
}
/* Windows sends word of sleep only to a window that asked: ctl looks at this */
static void *WINAPI my_rsrn(HANDLE h, DWORD f) { st_set("notify", f == 0); hlog("NOTIFY on"); return (void *)1; }
static BOOL WINAPI my_ursrn(void *h) { st_set("notify", 0); hlog("NOTIFY off"); return TRUE; }
/* the last key or touch: "touched" is the tick count of it; without one Wine's own answer */
static BOOL WINAPI my_glii(LASTINPUTINFO *l)
{
    unsigned long long v = 0;
    st_get("touched", &v);
    if (!v) return GetLastInputInfo(l);
    l->dwTime = (DWORD)v;
    return TRUE;
}
/* power mode ("overlay"), one per power source as Microsoft's page describes; 0 balanced 1 best efficiency 2 best
 * performance */
X DWORD WINAPI PowerSetActiveOverlayScheme(GUID g)
{
    int v = g.Data1 == 0x961cc777 ? 1 : g.Data1 == 0xded574b5 ? 2 : 0;
    st_set(bat() ? "ov_dc" : "ov_ac", v);
    hlog("POWER MODE %s = %d", bat() ? "dc" : "ac", v);
    return 0;
}
X DWORD WINAPI PowerGetEffectiveOverlayScheme(GUID *g)
{
    static const GUID E = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}},
                      P = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};
    unsigned long long v = 0;
    st_get(bat() ? "ov_dc" : "ov_ac", &v);
    memset(g, 0, 16);
    if (v == 1) *g = E;
    if (v == 2) *g = P;
    return 0;
}
/* Windows 11 has a call for each power source; "win10 1" = they fail */
static DWORD src_set(const char *k, const GUID *g)
{
    unsigned long long old = 0;
    if (st_get("win10", &old) && old) return 50;
    st_set(k, g->Data1 == 0x961cc777 ? 1 : g->Data1 == 0xded574b5 ? 2 : 0);
    hlog("POWER MODE %s = %08lx", k, g->Data1);
    return 0;
}
static DWORD src_get(const char *k, GUID *g)
{
    static const DWORD id[] = {0, 0x961cc777, 0xded574b5};
    unsigned long long v = 0;
    if (st_get("win10", &v) && v) return 50;
    GUID e = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}},
         p = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};
    v = 0;
    st_get(k, &v);
    memset(g, 0, 16);
    if (id[v % 3]) *g = v == 1 ? e : p;
    return 0;
}
X DWORD WINAPI PowerSetUserConfiguredACPowerMode(const GUID *g) { return src_set("ov_ac", g); }
X DWORD WINAPI PowerSetUserConfiguredDCPowerMode(const GUID *g) { return src_set("ov_dc", g); }
X DWORD WINAPI PowerGetUserConfiguredACPowerMode(GUID *g) { return src_get("ov_ac", g); }
X DWORD WINAPI PowerGetUserConfiguredDCPowerMode(GUID *g) { return src_get("ov_dc", g); }
static BOOL WINAPI my_gsps(SYSTEM_POWER_STATUS *s)
{
    memset(s, 0, sizeof *s);
    int b = bat();
    s->ACLineStatus = b ? 0 : 1;
    s->BatteryFlag = 1;
    s->BatteryLifePercent = 80;
    s->BatteryLifeTime = (DWORD)-1;
    s->BatteryFullLifeTime = (DWORD)-1;
    return TRUE;
}

#include <string.h>
static const int M[][3] = {{1920, 1080, 60}, {1920, 1080, 120}, {1920, 1080, 144}, {1680, 1050, 60},
                           {1600, 900, 60},  {1366, 768, 60},   {1280, 720, 60}, {1280, 720, 120}};
/* "tv 1": another monitor, with its own list, is the only one */
static const int TV[][3] = {{3840, 2160, 30}, {3840, 2160, 60}, {1920, 1080, 30}, {1920, 1080, 60}, {1280, 720, 60}, {1280, 720, 30}};
static int tv(void)
{
    unsigned long long v = 0;
    st_get("tv", &v);
    return v != 0;
}
static BOOL WINAPI my_edd(LPCWSTR d, DWORD i, DISPLAY_DEVICEW *o, DWORD f)
{
    if (i) return FALSE;
    lstrcpyW(o->DeviceName, d ? L"\\\\.\\DISPLAY1\\Monitor0" : L"\\\\.\\DISPLAY1");
    lstrcpyW(o->DeviceID, !d ? L"PCI\\VEN_8086" : tv() ? L"MONITOR\\TVX0002\\{x}\\0001" : L"MONITOR\\PNL0001\\{x}\\0001");
    o->StateFlags = DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_ATTACHED_TO_DESKTOP;
    return TRUE;
}
static LONG WINAPI my_qdc(UINT32 fl, UINT32 *np, DISPLAYCONFIG_PATH_INFO *p, UINT32 *nm, DISPLAYCONFIG_MODE_INFO *m, void *t)
{
    unsigned long long two = 0;
    st_get("two", &two); /* a second screen beside it */
    if (*np < 1 + (two != 0)) return ERROR_INSUFFICIENT_BUFFER;
    *np = 1 + (two != 0);
    *nm = 0;
    memset(p, 0, *np * sizeof *p);
    p->targetInfo.id = tv() ? 2 : 1;
    p->targetInfo.outputTechnology = tv() ? 5 : 0x80000000; /* HDMI, internal */
    if (two) p[1].targetInfo.id = 3;
    return 0;
}
static void curm(int *w, int *h, int *z)
{
    unsigned long long v;
    *w = 1920;
    *h = 1080;
    *z = 120;
    if (st_get("disp_w", &v)) *w = v;
    if (st_get("disp_h", &v)) *h = v;
    if (st_get("disp_hz", &v)) *z = v;
}
static BOOL WINAPI my_eds(LPCWSTR d, DWORD i, DEVMODEW *m, DWORD f)
{
    int w, h, z;
    const int(*M2)[3] = tv() ? TV : M;
    if (i == (DWORD)-1)
        curm(&w, &h, &z);
    else if (i == (DWORD)-2) {
        w = 1920;
        h = 1080;
        z = 120;
    } else if (i < (tv() ? 6 : 8)) {
        w = M2[i][0];
        h = M2[i][1];
        z = M2[i][2];
    } else
        return FALSE;
    m->dmPelsWidth = w;
    m->dmPelsHeight = h;
    m->dmDisplayFrequency = z;
    m->dmBitsPerPel = 32;
    return TRUE;
}
static LONG WINAPI my_cds(LPCWSTR d, DEVMODEW *m, HWND x, DWORD f, void *p)
{
    int w = 1920, h = 1080, z = 120;
    if (m) {
        w = m->dmPelsWidth;
        h = m->dmPelsHeight;
        z = m->dmDisplayFrequency;
    }
    st_set("disp_w", w);
    st_set("disp_h", h);
    st_set("disp_hz", z);
    hlog("DISPLAY %s %dx%d @ %d flags %lx", m ? "set" : "restore", w, h, z, f);
    return 0;
}
/* Wine keeps no owner or DACL for files, so the exe is told: what Windows has under Program Files, or, for a path
 * that ends in the first word of a line of C:\hw\sd.txt, the SDDL after it */
static DWORD WINAPI my_gnsi(LPWSTR path, SE_OBJECT_TYPE t, SECURITY_INFORMATION si, PSID *own, PSID *grp, PACL *dacl,
                            PACL *sacl, PSECURITY_DESCRIPTOR *sd)
{
    char sddl[1024] = "O:BAD:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)(A;ID;0x1200a9;;;BU)(A;ID;0x1200a9;;;AC)", l[1024], p[260];
    BOOL b;
    FILE *f = fopen("C:\\hw\\sd.txt", "r");
    sprintf(p, "%ls", path);
    while (f && fgets(l, sizeof l, f)) {
        char *s = strchr(l, ' ');
        l[strcspn(l, "\r\n")] = 0;
        if (!s) continue;
        *s++ = 0;
        if (strlen(l) <= strlen(p) && !_stricmp(p + strlen(p) - strlen(l), l)) strcpy(sddl, s);
    }
    if (f) fclose(f);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl, SDDL_REVISION_1, sd, NULL)) return GetLastError();
    GetSecurityDescriptorOwner(*sd, own, &b);
    if (!GetSecurityDescriptorDacl(*sd, &b, dacl, &b)) *dacl = NULL;
    return 0;
}

/* owner and rights set: the line about this path goes */
static DWORD WINAPI my_snsi(LPWSTR path, SE_OBJECT_TYPE t, SECURITY_INFORMATION si, PSID own, PSID grp, PACL dacl, PACL sacl)
{
    static char keep[8192];
    char l[1024], c[1024], p[260];
    FILE *f = fopen("C:\\hw\\sd.txt", "r");
    sprintf(p, "%ls", path);
    hlog("SECURE %s si=%x aces=%d", p, (unsigned)si, dacl ? dacl->AceCount : -1);
    if (!f) return 0;
    for (keep[0] = 0; fgets(l, sizeof l, f);) {
        strcpy(c, l);
        c[strcspn(c, " \r\n")] = 0;
        if (strlen(c) > strlen(p) || _stricmp(p + strlen(p) - strlen(c), c)) strcat(keep, l);
    }
    fclose(f);
    if ((f = fopen("C:\\hw\\sd.txt", "w"))) { fputs(keep, f); fclose(f); }
    return 0;
}

/* phawx.ini is a new file each time: how often ("INI write"), and "inilock 1": another program holds the old one */
static BOOL WINAPI my_move(LPCWSTR a, LPCWSTR b, DWORD f)
{
    unsigned long long v = 0;
    int n = lstrlenW(b), its = n > 9 && !lstrcmpiW(b + n - 9, L"phawx.ini");
    st_get("inilock", &v);
    if (its && v) { hlog("INI refused"); SetLastError(ERROR_SHARING_VIOLATION); return FALSE; }
    if (its) hlog("INI write");
    return MoveFileExW(a, b, f);
}
/* UEFI firmware that can open its setup with "uefi 1"; a restart ends the program as Windows would */
static DWORD WINAPI my_getfw(LPCWSTR n, LPCWSTR g, PVOID d, DWORD sz)
{
    unsigned long long v = 0;
    st_get("uefi", &v);
    if (!v || lstrcmpiW(g, L"{8BE4DF61-93CA-11D2-AA0D-00E098032B8C}")) { SetLastError(ERROR_INVALID_FUNCTION); return 0; }
    if (!lstrcmpW(n, L"OsIndicationsSupported")) v = 0x43;
    else if (!st_get("fw_ind", &v)) { SetLastError(ERROR_ENVVAR_NOT_FOUND); return 0; }
    memcpy(d, &v, 8);
    return 8;
}
static BOOL WINAPI my_setfw(LPCWSTR n, LPCWSTR g, PVOID d, DWORD sz) { st_set("fw_ind", *(unsigned long long *)d); return !lstrcmpW(n, L"OsIndications") && sz == 8; }
static BOOL WINAPI my_exit(UINT f, DWORD why)
{
    unsigned long long no = 0;
    st_get("noexit", &no);
    hlog("RESTART %x %x", f, (unsigned)why);
    if (!no) PostMessageW(FindWindowW(L"PhawxON.main", NULL), WM_ENDSESSION, 1, 0);
    return !no;
}
/* "fullscreen 1": a game has the screen to itself; 2: it says so, but Windows still draws it, as with most games now */
static BOOLEAN WINAPI my_owns(void) { unsigned long long v = 0; st_get("fullscreen", &v); return v == 1; }
static FARPROC WINAPI my_gpa(HMODULE m, const char *n)
{
    if ((ULONG_PTR)n <= 0xFFFF) return GetProcAddress(m, n);
    return !strcmp(n, "D3DKMTCheckExclusiveOwnership") ? (FARPROC)my_owns : !strcmp(n, "NtPowerInformation") ? (FARPROC)my_ntpower
         : !strcmp(n, "I_QueryTagInformation") ? (FARPROC)my_tag : GetProcAddress(m, n);
}
static HRESULT WINAPI my_quns(int *q)
{
    unsigned long long v = 0;
    st_get("fullscreen", &v);
    *q = v ? 3 : 5;
    return 0;
}
/* what the menu shows, for ctl (row, at, menu): the texts of its last frame, "*" in front of those in the selected row, "-" before
 * the others and "=" for a slider's track, then left, top, right, bottom, the text */
static struct seen { volatile LONG n; char t[SEEN_MAX]; } *seen;
static char fr[SEEN_MAX];
static int frn;
static RECT fsel;
static void frame_line(char c, const RECT *r, const char *t)
{
    if (frn < (int)sizeof fr - 900) frn += sprintf(fr + frn, "%c %ld %ld %ld %ld\t%s\n", c, r->left, r->top, r->right, r->bottom, t);
}
static int WINAPI my_text(HDC m, LPCWSTR s, int n, RECT *r, UINT f)
{
    char b[800] = "";
    if (!(f & DT_CALCRECT) && WideCharToMultiByte(CP_UTF8, 0, s, n, b, sizeof b, NULL, NULL)) {
        for (char *m; (m = strstr(b, "\xE2\x88\x92"));) { *m = '-'; memmove(m + 1, m + 3, strlen(m + 2)); }      /* a minus that can be typed */
        for (char *m = b; *m; m++) if (*m == '\n' || *m == '\t') *m = ' ';
        frame_line(r->top >= fsel.top && r->bottom <= fsel.bottom ? '*' : '-', r, b);
    }
    return DrawTextW(m, s, n, r, f);
}
static BOOL WINAPI my_round(HDC m, int l, int t, int r, int b, int w, int h)
{
    RECT q = {l, t, r, b};
    if (GetDCBrushColor(m) == RGB(38, 40, 48)) SetRect(&fsel, l, t - 6, r, b + 6);      /* C_SEL and C_TRACK in src/ui.c; the frame is inside the row */
    if (GetDCBrushColor(m) == RGB(74, 74, 86)) frame_line('=', &q, "");
    return RoundRect(m, l, t, r, b, w, h);
}
static BOOL WINAPI my_blt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD op)
{
    BOOL ok = BitBlt(d, x, y, w, h, s, sx, sy, op);
    if (!seen) {
        HANDLE f = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof *seen, "hw_menu");
        seen = MapViewOfFile(f, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    }
    if (seen) { InterlockedIncrement(&seen->n); memcpy(seen->t, fr, sizeof fr); InterlockedIncrement(&seen->n); }      /* odd while it is written */
    memset(fr, 0, sizeof fr);
    frn = 0;
    SetRectEmpty(&fsel);
    return ok;
}
static BOOL WINAPI my_beep(UINT t)
{
    hlog("BEEP");
    return TRUE;
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID p)
{
    if (why == 1) {
        char *b = (char *)GetModuleHandleA(NULL);
        IMAGE_NT_HEADERS *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
        IMAGE_IMPORT_DESCRIPTOR *d = (void *)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
        for (; d->Name; d++)
            if (!_stricmp(b + d->Name, "KERNEL32.dll") || !_stricmp(b + d->Name, "USER32.dll") ||
                !_stricmp(b + d->Name, "ADVAPI32.dll") || !_stricmp(b + d->Name, "SHELL32.dll") || !_stricmp(b + d->Name, "GDI32.dll")) {
                IMAGE_THUNK_DATA *o = (void *)(b + d->OriginalFirstThunk), *t = (void *)(b + d->FirstThunk);
                for (; o->u1.AddressOfData; o++, t++) {
                    if (o->u1.Ordinal >> 63) continue;
                    IMAGE_IMPORT_BY_NAME *n = (void *)(b + o->u1.AddressOfData);
                    void *rep = !strcmp((char *)n->Name, "GetSystemPowerStatus")         ? (void *)my_gsps
                                : !strcmp((char *)n->Name, "EnumDisplaySettingsExW")     ? (void *)my_eds
                                : !strcmp((char *)n->Name, "ChangeDisplaySettingsExW")   ? (void *)my_cds
                                : !strcmp((char *)n->Name, "MoveFileExW") ? (void *)my_move
                                : !strcmp((char *)n->Name, "GetNamedSecurityInfoW")      ? (void *)my_gnsi
                                : !strcmp((char *)n->Name, "SetNamedSecurityInfoW")      ? (void *)my_snsi
                                : !strcmp((char *)n->Name, "GetFirmwareEnvironmentVariableW") ? (void *)my_getfw
                                : !strcmp((char *)n->Name, "SetFirmwareEnvironmentVariableW") ? (void *)my_setfw
                                : !strcmp((char *)n->Name, "ExitWindowsEx") ? (void *)my_exit
                                : !strcmp((char *)n->Name, "EnumDisplayDevicesW") ? (void *)my_edd
                                : !strcmp((char *)n->Name, "QueryDisplayConfig") ? (void *)my_qdc
                                : !strcmp((char *)n->Name, "SHQueryUserNotificationState") ? (void *)my_quns
                                : !strcmp((char *)n->Name, "MessageBeep") ? (void *)my_beep
                                : !strcmp((char *)n->Name, "RegisterSuspendResumeNotification") ? (void *)my_rsrn
                                : !strcmp((char *)n->Name, "UnregisterSuspendResumeNotification") ? (void *)my_ursrn
                                : !strcmp((char *)n->Name, "GetLastInputInfo") ? (void *)my_glii
                                : !strcmp((char *)n->Name, "DrawTextW") ? (void *)my_text
                                : !strcmp((char *)n->Name, "RoundRect") ? (void *)my_round
                                : !strcmp((char *)n->Name, "BitBlt") ? (void *)my_blt
                                : !strcmp((char *)n->Name, "GetProcAddress") ? (void *)my_gpa
                                                                                         : NULL;
                    if (rep) {
                        DWORD old;
                        VirtualProtect(t, 8, PAGE_READWRITE, &old);
                        t->u1.Function = (ULONG_PTR)rep;
                        VirtualProtect(t, 8, old, &old);
                    }
                }
            }
    }
    return TRUE;
}
