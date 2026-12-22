#include "phawx.h"
#include <powrprof.h>

/* What wakes a sleeping PC in a bag. Both rows are off until the user wants them:
   - no device may wake it: Windows' own per-device switch, the box "Allow this device to wake
     the computer" in the Device Manager. The devices that had it are in the journal, by name,
     and get it back. The power button and the lid are no such devices.
   - asleep again: after a wake-up that nobody made, with no picture on any screen, the lid
     closed where there is one, and on battery, it hibernates. */

typedef BOOLEAN (WINAPI *open_fn)(ULONG);
typedef BOOLEAN (WINAPI *close_fn)(void);
typedef BOOLEAN (WINAPI *enum_fn)(ULONG, ULONG, ULONG, PBYTE, PULONG);
typedef DWORD (WINAPI *state_fn)(LPCWSTR, ULONG, PVOID);
typedef DWORD (WINAPI *notify_fn)(LPCGUID, DWORD, HANDLE, PHPOWERNOTIFY);
typedef DWORD (WINAPI *unnotify_fn)(HPOWERNOTIFY);
typedef BOOLEAN (WINAPI *sleep_fn)(BOOLEAN, BOOLEAN, BOOLEAN);

static open_fn p_open;
static close_fn p_close;
static enum_fn p_enum;
static state_fn p_state;
static notify_fn p_notify;
static unnotify_fn p_unnotify;
static sleep_fn p_sleep;

#define F_PRESENT   0x20000000u     /* DEVICEPOWER_FILTER_DEVICES_PRESENT */
#define F_ARMED     0x08000000u     /* DEVICEPOWER_FILTER_WAKEENABLED */
#define CAN_WAKE    0x00F000F0u     /* PDCAP_WAKE_FROM_D0 ... D3, S0 ... S3 */
#define ARM         1u              /* DEVICEPOWER_SET_WAKEENABLED */
#define DISARM      2u              /* DEVICEPOWER_CLEAR_WAKEENABLED */
#define NAMES       4096            /* characters, for the journal */
#define JNAME L"WakeDevices"

static wchar_t names[NAMES];        /* name\0name\0\0 */

/* the devices that may wake the PC now, added to `to` from `at` on; the new end */
static int armed(wchar_t *to, int at)
{
    wchar_t b[256];
    if (!p_open(0)) return at;
    for (int pass = 0; pass < 2; pass++) {
        int found = 0;
        for (ULONG i = 0; i < 512; i++) {
            ULONG n = sizeof b - sizeof b[0];
            ZeroMemory(b, sizeof b);
            if (!p_enum(i, F_ARMED | F_PRESENT, pass ? 0 : CAN_WAKE, (PBYTE)b, &n)) {
                if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) continue;
                break;
            }
            found = 1;
            int len = lstrlenW(b), dup = 0;
            for (wchar_t *p = to; *p; p += lstrlenW(p) + 1) dup |= !lstrcmpW(p, b);
            if (!len || dup || at + len + 2 > NAMES) continue;
            lstrcpyW(to + at, b);
            at += len + 1;
            to[at] = 0;
        }
        if (found) break;
    }
    p_close();
    return at;
}

static void journal(int n) { jr_put(JR_ANY, JNAME, names, n ? (DWORD)((size_t)(n + 1) * sizeof *names) : 0); }

static int count(void)
{
    int n = 0;
    for (wchar_t *p = names; *p; p += lstrlenW(p) + 1) n++;
    return n;
}

/* one that is unplugged now stays in the journal: a later run gives it back */
static void give_back(void)
{
    if (!names[0] || !p_open(0)) return;
    int at = 0;
    for (wchar_t *p = names; *p; ) {
        int n = lstrlenW(p) + 1;
        if (p_state(p, ARM, NULL) != ERROR_SUCCESS) { memmove(names + at, p, (size_t)n * sizeof *p); at += n; }
        p += n;
    }
    names[at] = 0;
    p_close();
    journal(at);
}

static int set_nowake(ph_ctl *c, int32_t on)
{
    (void)c;
    if (!on) { give_back(); return 0; }
    int at = 0;
    while (names[at]) at += lstrlenW(names + at) + 1;
    int from = at;
    at = armed(names, at);
    if (at == from) return 0;
    journal(at);
    int bad = 0;
    if (!p_open(0)) return -1;
    for (wchar_t *p = names + from; *p; p += lstrlenW(p) + 1) bad |= p_state(p, DISARM, NULL) != ERROR_SUCCESS;
    p_close();
    if (bad) ph_log("wake: a device did not give up waking the PC");
    return 0;
}

static int sub_nowake(const ph_ctl *c, wchar_t *b, int n)
{
    int k = c->active && c->val ? count() : 0;
    if (k) ph_swprintf(b, n, k == 1 ? L"1 device had it turned on" : L"%d devices had it turned on", k);
    else lstrcpynW(b, L"The power button still does", n);
    return TONE_DIM;
}

/* ---------- awake, and nobody there ---------- */

static const GUID g_lid = { 0xba3e0f4d, 0xb817, 0x4094, { 0xa2, 0xd1, 0xd5, 0x63, 0x79, 0xe6, 0xa0, 0xf3 } };
static const GUID g_screen = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
static int has_lid;
static volatile LONG lid_open = 1, screen_on = 1, resleep;
static volatile LONG alone;         /* awake, and nobody has shown up since */
static HPOWERNOTIFY h_lid, h_screen;
static PTP_TIMER timer;

static ULONG CALLBACK on_change(PVOID ctx, ULONG type, PVOID set)
{
    const POWERBROADCAST_SETTING *s = set;
    (void)ctx;
    if (type != PBT_POWERSETTINGCHANGE || !s || s->DataLength < sizeof(DWORD)) return 0;
    DWORD v;
    memcpy(&v, s->Data, sizeof v);
    if (IsEqualGUID(&s->PowerSetting, &g_lid)) { InterlockedExchange(&lid_open, v != 0); if (v) InterlockedExchange(&alone, 0); }
    if (IsEqualGUID(&s->PowerSetting, &g_screen)) { InterlockedExchange(&screen_on, v != 0); if (v) InterlockedExchange(&alone, 0); }
    return 0;
}

static int in_a_bag(void) { return resleep && alone && !(has_lid && lid_open) && !screen_on && !platform_on_ac(); }

static VOID CALLBACK look(PTP_CALLBACK_INSTANCE i, PVOID ctx, PTP_TIMER t)
{
    (void)i; (void)ctx; (void)t;
    if (!in_a_bag()) return;
    ph_log("wake: screen off, nobody there: hibernating");
    HANDLE tok;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp = { .PrivilegeCount = 1, .Privileges[0].Attributes = SE_PRIVILEGE_ENABLED };
        if (LookupPrivilegeValueW(NULL, L"SeShutdownPrivilege", &tp.Privileges[0].Luid)) AdjustTokenPrivileges(tok, FALSE, &tp, 0, NULL, NULL);
        CloseHandle(tok);
    }
    if (!p_sleep(TRUE, FALSE, FALSE)) p_sleep(FALSE, FALSE, FALSE);     /* no hibernation here: sleep */
}

typedef struct { ULONG (CALLBACK *fn)(PVOID, ULONG, PVOID); PVOID ctx; } subscriber;       /* DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS */
#define BY_CALLBACK 2       /* DEVICE_NOTIFY_CALLBACK */

static int set_resleep(ph_ctl *c, int32_t on)
{
    (void)c;
    if (on && !h_screen) {
        static subscriber p = { on_change, NULL };
        if ((has_lid && !h_lid && p_notify(&g_lid, BY_CALLBACK, &p, &h_lid) != ERROR_SUCCESS) ||
            p_notify(&g_screen, BY_CALLBACK, &p, &h_screen) != ERROR_SUCCESS) return -1;
    }
    InterlockedExchange(&resleep, on != 0);
    return 0;
}

/* PBT_APM*: Windows says "suspend" when somebody pressed a key or opened the lid, after "automatic" */
void wake_event(int what)
{
    if (what != PBT_APMRESUMEAUTOMATIC) {
        InterlockedExchange(&alone, 0);
        if (timer) SetThreadpoolTimer(timer, NULL, 0, 0);
        return;
    }
    if (!resleep) return;
    InterlockedExchange(&alone, 1);
    if (!timer) timer = CreateThreadpoolTimer(look, NULL, NULL);
    /* long enough to open the lid, plug in, or let Windows finish what it woke for */
    ULARGE_INTEGER u = { .QuadPart = (ULONGLONG)-(30ll * 10000000) };
    FILETIME ft = { u.LowPart, u.HighPart };
    if (timer) SetThreadpoolTimer(timer, &ft, 0, 0);
}

static int sub_resleep(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, has_lid ? L"On battery, after 30 s with the lid closed" : L"On battery, after 30 s with the screen off", n);
    return TONE_DIM;
}

/* ---------- backend ---------- */

static ph_ctl ctls[] = {
    { .key = "power.nowake", .label = L"No device may wake the PC", .type = CT_TOGGLE, .page = PG_SYSTEM, .order = 17, .set = set_nowake,
      .sub = sub_nowake },
    { .key = "power.resleep", .label = L"Hibernate if it wakes by itself", .type = CT_TOGGLE, .page = PG_SYSTEM, .order = 17,
      .set = set_resleep, .sub = sub_resleep },
};

static int wk_init(void)
{
    HMODULE m = LoadLibraryExW(L"powrprof.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    SYSTEM_POWER_CAPABILITIES pc = { 0 };
    if (!m) return -1;
    p_open = (open_fn)(void *)GetProcAddress(m, "DevicePowerOpen");
    p_close = (close_fn)(void *)GetProcAddress(m, "DevicePowerClose");
    p_enum = (enum_fn)(void *)GetProcAddress(m, "DevicePowerEnumDevices");
    p_state = (state_fn)(void *)GetProcAddress(m, "DevicePowerSetDeviceState");
    p_notify = (notify_fn)(void *)GetProcAddress(m, "PowerSettingRegisterNotification");
    p_unnotify = (unnotify_fn)(void *)GetProcAddress(m, "PowerSettingUnregisterNotification");
    p_sleep = (sleep_fn)(void *)GetProcAddress(m, "SetSuspendState");
    if (p_open && p_close && p_enum && p_state) {
        if (jr_get(JR_ANY, JNAME, names, sizeof names - 2 * sizeof *names)) {
            ph_log("wake: devices given back after an unclean exit");
            give_back();
        }
        ph_register_ctl(&ctls[0]);
    }
    /* a desktop PC has no bag to wake in */
    if (p_notify && p_unnotify && p_sleep && GetPwrCapabilities(&pc) && (pc.LidPresent || pc.SystemBatteriesPresent)) {
        has_lid = pc.LidPresent;
        ph_register_ctl(&ctls[1]);
    }
    return 0;
}

static void wk_shutdown(void)
{
    InterlockedExchange(&resleep, 0);
    if (h_lid) { p_unnotify(h_lid); h_lid = NULL; }
    if (h_screen) { p_unnotify(h_screen); h_screen = NULL; }
    if (timer && !ph_restoring()) {
        SetThreadpoolTimer(timer, NULL, 0, 0);
        WaitForThreadpoolTimerCallbacks(timer, TRUE);
        CloseThreadpoolTimer(timer);
        timer = NULL;
    }
    if (p_open) give_back();
}

ph_backend bk_wake = { .id = "wake", .name = L"Waking from sleep", .kind = BK_SYS, .init = wk_init, .shutdown = wk_shutdown };
