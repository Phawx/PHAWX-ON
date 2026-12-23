#include "phawx.h"
#include "sleep.h"
#include <powrprof.h>
#include <setupapi.h>
#include <string.h>

/* What wakes a sleeping PC in a bag.
   - Devices: Windows' own per-device switch, the box "Allow this device to wake the computer" in the
     Device Manager. One row turns it off for all of them, and each has a row of its own that counts
     more. What Phawx ON changed is in the journal, by name, and goes back. The power button and the
     lid are no such devices.
   - Awake, and nobody there: on battery it hibernates after a while without a button, a touch or a key. */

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
static ph_ctl ctls[2];
static notify_fn p_notify;
static unnotify_fn p_unnotify;
static sleep_fn p_sleep;

#define F_PRESENT   0x20000000u     /* DEVICEPOWER_FILTER_DEVICES_PRESENT */
#define F_ARMED     0x08000000u     /* DEVICEPOWER_FILTER_WAKEENABLED */
#define F_CAN       0x04000000u     /* DEVICEPOWER_FILTER_WAKEPROGRAMMABLE: the user may choose */
#define CAN_WAKE    0x00F000F0u     /* PDCAP_WAKE_FROM_D0 ... D3, S0 ... S3 */
#define ARM         1u              /* DEVICEPOWER_SET_WAKEENABLED */
#define DISARM      2u              /* DEVICEPOWER_CLEAR_WAKEENABLED */
#define NAMES       4096            /* characters, for the journal */

/* name\0name\0\0. The journal: [0] had the right to wake and lost it, [1] did not have it and got it */
typedef struct { wchar_t s[NAMES]; } names;
static const wchar_t *const jname[2] = { L"WakeDevices", L"WakeDevicesOn" };
static names mine[2];
static CRITICAL_SECTION dl;         /* them, and the choices */
static int dl_ready;

#define EACH(p, l) for (wchar_t *p = (l)->s; *p; p += lstrlenW(p) + 1)

static int has(const names *l, const wchar_t *n) { EACH(p, (names *)l) if (!lstrcmpiW(p, n)) return 1; return 0; }

static void add(names *l, const wchar_t *n)
{
    int at = 0, k = lstrlenW(n);
    EACH(p, l) at += lstrlenW(p) + 1;
    if (!k || has(l, n) || at + k + 2 > NAMES) return;
    lstrcpyW(l->s + at, n);
    l->s[at + k + 1] = 0;
}

static void drop(names *l, const wchar_t *n)
{
    int at = 0;
    wchar_t *hit = NULL;
    EACH(p, l) { if (!lstrcmpiW(p, n)) hit = p; at += lstrlenW(p) + 1; }
    if (!hit) return;
    int k = lstrlenW(hit) + 1, from = (int)(hit - l->s);
    MoveMemory(hit, hit + k, (size_t)(at + 1 - from - k) * sizeof *hit);
}

static int count(names *l) { int n = 0; EACH(p, l) n++; return n; }

static void journal(int i)
{
    int at = 0;
    EACH(p, &mine[i]) at += lstrlenW(p) + 1;
    jr_put(JR_ANY, jname[i], mine[i].s, at ? (DWORD)(at + 1) * sizeof(wchar_t) : 0);
}

/* the devices with this property that are there now, added to `to`; between p_open and p_close */
static void list(ULONG what, names *to)
{
    wchar_t b[256];
    for (int pass = 0; pass < 2; pass++) {
        int found = 0;
        for (ULONG i = 0; i < 512; i++) {
            ULONG n = sizeof b - sizeof b[0];
            ZeroMemory(b, sizeof b);
            if (!p_enum(i, what | F_PRESENT, pass ? 0 : CAN_WAKE, (PBYTE)b, &n)) {
                if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) continue;
                break;
            }
            found = 1;
            if (lstrlenW(b) < RQ_NAME) add(to, b);
        }
        if (found) break;
    }
}

/* ---------- the user's choice for single devices ----------
   [sleep] dev.N = 0 or 1, the hardware id, the name. The name is what Windows' calls take, but it
   changes with the driver or the language; then the hardware id says which one it was. */

static struct { wchar_t name[RQ_NAME], hw[80]; int8_t may; } pick[WK_DEVS];
static int npick;

static void picks_save(void)
{
    char k[12], v[511];
    cfg_hold(1);
    for (int i = 0; i < WK_DEVS; i++) {
        ph_snprintf(k, sizeof k, "dev.%d", i);
        int at = i < npick ? WideCharToMultiByte(CP_UTF8, 0, pick[i].hw, -1, v + 2, 240, NULL, NULL) : 0;
        if (at) {
            v[0] = pick[i].may ? '1' : '0';
            v[1] = v[1 + at] = '|';
            if (!WideCharToMultiByte(CP_UTF8, 0, pick[i].name, -1, v + 2 + at, (int)sizeof v - 2 - at, NULL, NULL)) at = 0;
        }
        cfg_set_str("sleep", k, at ? v : NULL);
    }
    cfg_hold(0);
}

static void picks_load(void)
{
    char k[12], v[512];
    npick = 0;
    for (int i = 0; i < WK_DEVS; i++) {
        ph_snprintf(k, sizeof k, "dev.%d", i);
        if (!cfg_get_str("sleep", k, v, sizeof v) || (v[0] != '0' && v[0] != '1') || v[1] != '|') continue;
        char *e = v + 2;
        while (*e && *e != '|') e++;
        if (!*e) continue;
        *e = 0;
        if (!MultiByteToWideChar(CP_UTF8, 0, v + 2, -1, pick[npick].hw, PH_ARRAY(pick[0].hw)) ||
            !MultiByteToWideChar(CP_UTF8, 0, e + 1, -1, pick[npick].name, RQ_NAME) || !pick[npick].name[0]) continue;
        pick[npick++].may = v[0] == '1';
    }
}

static int picked(const wchar_t *n) { for (int i = 0; i < npick; i++) if (!lstrcmpiW(pick[i].name, n)) return pick[i].may; return -1; }

/* The devices behind names: the hardware id and what kind it is. Of several with one name Windows calls
   the later ones "... (002)". Slow: all of them are looked up in one walk over the PC's devices. */
typedef struct { const wchar_t *name; wchar_t hw[80]; uint8_t cls; } dev_id;

static int same_name(const wchar_t *name, const wchar_t *dev)
{
    int l = lstrlenW(dev);
    return CompareStringOrdinal(name, l < lstrlenW(name) ? l : lstrlenW(name), dev, l, TRUE) == CSTR_EQUAL &&
           (!name[l] || (name[l] == L' ' && name[l + 1] == L'(' && name[l + 2] >= L'0' && name[l + 2] <= L'9' && lstrlenW(name + l) == 6));
}

static void look_up(dev_id *v, int nv)
{
    static const struct { const wchar_t *g; uint8_t c; } k[] = {
        { L"{4d36e96f", DC_POINTER }, { L"{4d36e96b", DC_KEYS }, { L"{d61ca365", DC_PAD }, { L"{36fc9e60", DC_USB },
        { L"{4d36e972", DC_NET }, { L"{e0cbf06c", DC_NET }, { L"{53d29ef7", DC_FINGER } };
    SP_DEVINFO_DATA d = { .cbSize = sizeof d };
    HDEVINFO h = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    for (int j = 0; j < nv; j++) { v[j].hw[0] = 0; v[j].cls = DC_OTHER; }
    if (h == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &d); i++) {
        wchar_t a[256] = L"", b[256] = L"", ids[512] = L"";
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_FRIENDLYNAME, NULL, (BYTE *)a, sizeof a - 2, NULL);
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_DEVICEDESC, NULL, (BYTE *)b, sizeof b - 2, NULL);
        for (int j = 0; j < nv; j++) {
            if (v[j].hw[0] || !((a[0] && same_name(v[j].name, a)) || (b[0] && same_name(v[j].name, b)))) continue;
            SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_HARDWAREID, NULL, (BYTE *)ids, sizeof ids - 4, NULL);
            lstrcpynW(v[j].hw, ids[0] ? ids : L"?", PH_ARRAY(v[j].hw));
            b[0] = 0;
            SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_CLASSGUID, NULL, (BYTE *)b, sizeof b - 2, NULL);
            CharLowerW(b);
            for (int c = 0; c < PH_ARRAY(k); c++) if (!wcsncmp(b, k[c].g, 9)) v[j].cls = k[c].c;
            /* game controllers are plain HID devices: usage page 1, usage 4 or 5 */
            for (wchar_t *p = ids; *p; p += lstrlenW(p) + 1)
                if (!lstrcmpiW(p, L"HID_DEVICE_SYSTEM_GAME") || !lstrcmpiW(p, L"HID_DEVICE_UP:0001_U:0005") || !lstrcmpiW(p, L"HID_DEVICE_UP:0001_U:0004")) v[j].cls = DC_PAD;
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(h);
}

/* ---------- making it so ---------- */

enum { C_NOWAKE, C_RESLEEP };
static volatile LONG fixing;        /* Fix standby drain is on */
static int nowake(void) { return ctls[C_NOWAKE].active ? ctls[C_NOWAKE].val : fixing; }

static names now_armed, stuck;      /* the last look, under the lock */

/* Every device as it should be. A driver may give itself the right again at any time, and new devices
   come with it: one that is in the journal already is taken it again without a second entry. */
static int wanted(const wchar_t *p, int none, int off)
{
    int c = none ? -1 : picked(p);
    return c >= 0 ? c : !off;
}

static void sync(int none, int off)
{
    static names a, back;
    ZeroMemory(&a, sizeof a);
    if (!p_open(0)) return;
    list(F_ARMED, &a);
    back = mine[0];
    int j0 = 0, j1 = 0;
    EACH(p, &a) {
        if (wanted(p, none, off) || has(&mine[1], p) || has(&mine[0], p)) continue;
        add(&mine[0], p);
        j0 = 1;
    }
    if (j0) journal(0);
    /* one there was no room for in the journal is left alone */
    EACH(p, &a) if (has(&mine[0], p) && !wanted(p, none, off)) p_state(p, DISARM, NULL);
    /* back: everything of ours that may again. One that is unplugged now stays in the journal, a later run gives it back */
    EACH(p, &back) {
        if (wanted(p, none, off) && p_state(p, ARM, NULL) == ERROR_SUCCESS) { drop(&mine[0], p); j0 = 1; }
    }
    if (j0) journal(0);
    for (int i = 0; !none && i < npick; i++) {
        if (!pick[i].may || has(&a, pick[i].name) || has(&back, pick[i].name)) continue;
        if (!has(&mine[1], pick[i].name)) { add(&mine[1], pick[i].name); journal(1); }
        if (p_state(pick[i].name, ARM, NULL) != ERROR_SUCCESS) { drop(&mine[1], pick[i].name); journal(1); }
    }
    back = mine[1];
    EACH(p, &back) if ((none || picked(p) != 1) && p_state(p, DISARM, NULL) == ERROR_SUCCESS) { drop(&mine[1], p); j1 = 1; }
    if (j1) journal(1);
    ZeroMemory(&now_armed, sizeof now_armed);
    list(F_ARMED, &now_armed);
    p_close();
    ZeroMemory(&stuck, sizeof stuck);
    EACH(p, &mine[0]) if (has(&now_armed, p)) add(&stuck, p);
    if (stuck.s[0]) ph_log("wake: %ls did not give up waking the PC", stuck.s);
}

/* a device that is here under another name than when it was chosen */
static void renamed(void)
{
    int any = 0;
    if (!npick) return;
    static names can;
    ZeroMemory(&can, sizeof can);
    if (!p_open(0)) return;
    list(F_CAN, &can);
    p_close();
    for (int i = 0; i < npick; i++) {
        if (has(&can, pick[i].name) || !pick[i].hw[0] || pick[i].hw[0] == L'?') continue;
        EACH(p, &can) {
            dev_id id = { .name = p };
            if (picked(p) >= 0) continue;
            look_up(&id, 1);
            if (lstrcmpiW(id.hw, pick[i].hw)) continue;
            lstrcpyW(pick[i].name, p);
            any = 1;
            break;
        }
    }
    if (any) picks_save();
}

void wake_sync(void)
{
    if (!p_open) return;
    ph_lock(&dl);
    if (nowake() || npick || mine[0].s[0] || mine[1].s[0]) { renamed(); sync(0, nowake()); }
    LeaveCriticalSection(&dl);
}

int wake_devices(wk_dev *out, int max)
{
    static names all;
    int n = 0;
    if (!p_open) return 0;
    ph_lock(&dl);
    ZeroMemory(&now_armed, sizeof now_armed);
    if (p_open(0)) {
        list(F_ARMED, &now_armed);
        all = now_armed;
        EACH(p, &mine[0]) add(&all, p);
        list(F_CAN, &all);
        p_close();
        EACH(p, &all) {
            if (n >= max) break;
            wk_dev *d = &out[n++];
            ZeroMemory(d, sizeof *d);
            lstrcpynW(d->name, p, RQ_NAME);
            d->armed = (uint8_t)has(&now_armed, p);
            d->ours = has(&mine[0], p) || has(&mine[1], p);
            d->stuck = d->armed && has(&mine[0], p);
            d->picked = picked(p) >= 0;
        }
    }
    LeaveCriticalSection(&dl);
    dev_id *id = ph_alloc((size_t)(n + 1) * sizeof *id);
    for (int i = 0; id && i < n; i++) id[i].name = out[i].name;
    if (id) look_up(id, n);
    for (int i = 0; id && i < n; i++) out[i].cls = id[i].cls;
    ph_free(id);
    return n;
}

/* A choice that is the same as without one is none: so turning the row for all of them off gives back
   what it took. */
void wake_pick(const wchar_t *name, int may)
{
    dev_id id = { .name = name };
    look_up(&id, 1);
    ph_lock(&dl);
    int i = 0, plain = nowake() ? !may : may && has(&mine[0], name);
    while (i < npick && lstrcmpiW(pick[i].name, name)) i++;
    if (plain) {
        if (i < npick) { MoveMemory(&pick[i], &pick[i + 1], (size_t)(npick - 1 - i) * sizeof pick[0]); npick--; }
    } else if (i < WK_DEVS) {
        lstrcpynW(pick[i].name, name, RQ_NAME);
        lstrcpyW(pick[i].hw, id.hw);
        pick[i].may = may != 0;
        if (i == npick) npick++;
    } else ui_toast(L"Too many devices chosen");
    picks_save();
    sync(0, nowake());
    LeaveCriticalSection(&dl);
}

void wake_forget(void)
{
    if (!p_open) return;
    ph_lock(&dl);
    npick = 0;
    picks_save();
    sync(0, nowake());
    LeaveCriticalSection(&dl);
}

static int set_nowake(ph_ctl *c, int32_t on)
{
    (void)c;
    ph_lock(&dl);
    sync(0, on);
    LeaveCriticalSection(&dl);
    sleep_work(SJ_DEVS);
    return 0;
}

static void rel_nowake(ph_ctl *c) { set_nowake(c, fixing); }
static int get_nowake(ph_ctl *c, int32_t *o) { (void)c; *o = nowake(); return 0; }

static int sub_nowake(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    int k = nowake() ? count(&mine[0]) : 0, may = 0;
    for (int i = 0; i < npick; i++) may += pick[i].may;
    if (k && may) ph_swprintf(b, n, L"%d blocked, %d allowed by you", k, may);
    else if (k) ph_swprintf(b, n, k == 1 ? L"1 device had it turned on" : L"%d devices had it turned on", k);
    else lstrcpynW(b, L"The power button still does", n);
    return TONE_DIM;
}

/* ---------- awake, and nobody there ----------
   While a PC is in Modern Standby no program runs, so this only starts once it woke. Then the screen is
   on, whoever or whatever pressed the button: that nobody does anything afterwards is what tells. What
   works in the bag itself is Windows' own timer, "Hibernate after sleeping". */

static const GUID g_lid = { 0xba3e0f4d, 0xb817, 0x4094, { 0xa2, 0xd1, 0xd5, 0x63, 0x79, 0xe6, 0xa0, 0xf3 } };
static const GUID g_screen = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
typedef struct { ULONG (CALLBACK *fn)(PVOID, ULONG, PVOID); PVOID ctx; } subscriber;       /* DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS */
#define BY_CALLBACK 2       /* DEVICE_NOTIFY_CALLBACK */
#define LATE_MS  20000      /* the screen was off for this long: it may have been asleep */
#define TOUCH_MS 2000       /* the press that woke it is not somebody using it */
#define SHUT_MS  15000      /* the lid is closed */
#define NOTE_MS  20000      /* how long it says so before it hibernates */

static int has_lid;
static volatile LONG lid_open = 1, screen_on = 1;
static uint64_t off_at;             /* the screen went off */
static volatile LONG64 last_off;    /* ... for a while, and is on again */
static uint64_t woke_at, note_at;
static HPOWERNOTIFY h_lid, h_screen;

static ULONG CALLBACK on_change(PVOID ctx, ULONG type, PVOID set)
{
    const POWERBROADCAST_SETTING *s = set;
    (void)ctx;
    if (type != PBT_POWERSETTINGCHANGE || !s || s->DataLength < sizeof(DWORD)) return 0;
    DWORD v;
    memcpy(&v, s->Data, sizeof v);
    if (IsEqualGUID(&s->PowerSetting, &g_lid)) InterlockedExchange(&lid_open, v != 0);
    if (!IsEqualGUID(&s->PowerSetting, &g_screen)) return 0;
    LONG was = InterlockedExchange(&screen_on, v != 0);
    if (was && !v) off_at = ph_ms();
    if (!was && v && ph_ms() - off_at >= LATE_MS) {
        InterlockedExchange64(&last_off, (LONG64)off_at);
        sleep_news(SN_SCREEN);
    }
    return 0;
}

static int bag_minutes(void)
{
    static const uint8_t m[] = { 0, 1, 2, 5, 10 };
    const ph_ctl *c = &ctls[C_RESLEEP];
    if (c->flags & CF_HIDDEN) return 0;
    return c->active ? m[PH_CLAMP(c->val, 0, 4)] : fixing ? 2 : 0;
}

/* a television or a dock's screen is on: a closed lid says nothing then */
static int other_screen(void)
{
    static DISPLAYCONFIG_PATH_INFO p[16];
    static DISPLAYCONFIG_MODE_INFO m[48];
    UINT32 np = PH_ARRAY(p), nm = PH_ARRAY(m);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p, &nm, m, NULL)) return 0;
    for (UINT32 i = 0; i < np; i++) if (p[i].targetInfo.outputTechnology != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL) return 1;
    return 0;
}

static int somebody(void)
{
    LASTINPUTINFO li = { sizeof li };
    uint64_t now = ph_ms(), pad = input_pressed();
    if (pad > woke_at + TOUCH_MS) return 1;
    if (!GetLastInputInfo(&li)) return 0;
    uint64_t at = now - (DWORD)((DWORD)now - li.dwTime);
    return at > woke_at + TOUCH_MS && at <= now;
}

static void hibernate(void)
{
    HANDLE tok;
    ph_log("wake: nobody there: hibernating");
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp = { .PrivilegeCount = 1, .Privileges[0].Attributes = SE_PRIVILEGE_ENABLED };
        if (LookupPrivilegeValueW(NULL, L"SeShutdownPrivilege", &tp.Privileges[0].Luid)) AdjustTokenPrivileges(tok, FALSE, &tp, 0, NULL, NULL);
        CloseHandle(tok);
    }
    if (p_sleep(TRUE, FALSE, FALSE)) return;
    /* No hibernation. The old kind of sleep can be asked for; Modern Standby cannot, there it begins
       with the screen going off */
    if (ph_sleep_caps() & PC_MODERN) PostMessageW(g_main, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
    else p_sleep(FALSE, FALSE, FALSE);
}

static void bag_stop(void)
{
    if (woke_at && g_main) KillTimer(g_main, TM_BAG);
    woke_at = note_at = 0;
}

static void bag_start(void)
{
    bag_stop();
    if (!bag_minutes() || platform_on_ac() || !g_main) return;
    woke_at = ph_ms();
    SetTimer(g_main, TM_BAG, 5000, NULL);
}

void wake_tick(void)
{
    if (!woke_at) { KillTimer(g_main, TM_BAG); return; }
    uint64_t now = ph_ms();
    int min = bag_minutes(), shut = has_lid && !lid_open && !other_screen();
    if (somebody()) {
        if (note_at) ui_toast(L"Staying awake");
        bag_stop();
        return;
    }
    if (!min || !screen_on || platform_on_ac()) { bag_stop(); return; }        /* asleep again by itself, or on the charger */
    if (!note_at) {
        if (now - woke_at < (shut ? (uint64_t)SHUT_MS : (uint64_t)min * 60000)) return;
        note_at = now;
        SetTimer(g_main, TM_BAG, 1000, NULL);
    }
    if (now - note_at >= NOTE_MS) { bag_stop(); hibernate(); return; }
    if ((now - note_at) / 1000 % 3) return;
    wchar_t m[96];
    ph_swprintf(m, PH_ARRAY(m), L"Nobody there? Hibernating in %d s. Press any button.", (int)((NOTE_MS - (now - note_at) + 999) / 1000));
    ui_toast(m);
}

static uint64_t last_woke;
int wake_late(void) { return last_off && (uint64_t)last_off > last_woke; }

/* PBT_APM*, main thread */
void wake_event(int what)
{
    sleep_event(what);
    if (what == PBT_APMSUSPEND) { bag_stop(); return; }
    last_woke = ph_ms();
    if (what == PBT_APMRESUMEAUTOMATIC) bag_start();
    if (p_open) sleep_work(SJ_SYNC);
}

/* 1.8 had a switch for the closed lid and the dark screen: on is 2 minutes now */
static const wchar_t *const bag_ch[] = { L"Off", L"1 min", L"2 min", L"5 min", L"10 min", NULL };
static int set_resleep(ph_ctl *c, int32_t v) { (void)c; if (!v) bag_stop(); return 0; }
static void rel_resleep(ph_ctl *c) { (void)c; if (!fixing) bag_stop(); }
static int get_resleep(ph_ctl *c, int32_t *o) { (void)c; *o = fixing ? 2 : 0; return 0; }
static int sub_resleep(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, L"On battery, without a button or touch", n);
    return TONE_DIM;
}

void wake_fix(int on)
{
    fixing = on;
    if (!ctls[C_NOWAKE].active && p_open) set_nowake(NULL, on);
    if (!on && !ctls[C_RESLEEP].active) bag_stop();
}

/* ---------- backend ---------- */

static ph_ctl ctls[2] = {
    { .key = "power.nowake", .label = L"No device may wake the PC", .type = CT_TOGGLE, .page = PG_SLEEP, .order = SO_WAKE + 1, .flags = CF_OPTIONAL,
      .set = set_nowake, .get = get_nowake, .release = rel_nowake, .sub = sub_nowake },
    { .key = "power.resleep", .label = L"Hibernate if nobody is there", .type = CT_CHOICE, .page = PG_SLEEP, .order = SO_BAG + 1, .flags = CF_OPTIONAL,
      .choices = bag_ch, .set = set_resleep, .get = get_resleep, .release = rel_resleep, .sub = sub_resleep },
};

static int wk_init(void)
{
    HMODULE m = LoadLibraryExW(L"powrprof.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return -1;
    if (!dl_ready) { InitializeCriticalSection(&dl); dl_ready = 1; }
    p_open = (open_fn)(void *)GetProcAddress(m, "DevicePowerOpen");
    p_close = (close_fn)(void *)GetProcAddress(m, "DevicePowerClose");
    p_enum = (enum_fn)(void *)GetProcAddress(m, "DevicePowerEnumDevices");
    p_state = (state_fn)(void *)GetProcAddress(m, "DevicePowerSetDeviceState");
    p_notify = (notify_fn)(void *)GetProcAddress(m, "PowerSettingRegisterNotification");
    p_unnotify = (unnotify_fn)(void *)GetProcAddress(m, "PowerSettingUnregisterNotification");
    p_sleep = (sleep_fn)(void *)GetProcAddress(m, "SetSuspendState");
    if (!cfg_get_int("sleep", "seen", 0)) {
        if (cfg_get_int("global", "power.resleep", 0) == 1) cfg_set_int("global", "power.resleep", 2);
        cfg_set_int("sleep", "seen", 1);
    }
    if (p_open && p_close && p_enum && p_state) {
        int left = 0;
        for (int i = 0; i < 2; i++) left += jr_get(JR_ANY, jname[i], mine[i].s, sizeof mine[i] - 2 * sizeof(wchar_t)) > 0;
        if (left) {
            ph_log("wake: devices given back after an unclean exit");
            sync(1, 0);
        }
        picks_load();
        ph_register_ctl(&ctls[C_NOWAKE]);
        if (npick) sync(0, 0);
    } else p_open = NULL;
    int caps = ph_sleep_caps();
    if (p_notify && p_unnotify) {
        static subscriber p = { on_change, NULL };
        has_lid = (caps & PC_LID) != 0;
        if (has_lid && p_notify(&g_lid, BY_CALLBACK, &p, &h_lid) != ERROR_SUCCESS) { h_lid = NULL; has_lid = 0; }
        if (p_notify(&g_screen, BY_CALLBACK, &p, &h_screen) != ERROR_SUCCESS) h_screen = NULL;
    }
    /* a desktop PC has no bag to wake in */
    if (p_sleep && (caps & (PC_LID | PC_BATTERY))) ph_register_ctl(&ctls[C_RESLEEP]);
    else ctls[C_RESLEEP].flags |= CF_HIDDEN;
    sleep_init();
    return 0;
}

static void wk_shutdown(void)
{
    sleep_stop();
    if (h_lid) { p_unnotify(h_lid); h_lid = NULL; }
    if (h_screen) { p_unnotify(h_screen); h_screen = NULL; }
    if (!p_open) return;
    ph_lock(&dl);
    if (mine[0].s[0] || mine[1].s[0]) sync(1, 0);
    LeaveCriticalSection(&dl);
}

ph_backend bk_wake = { .id = "wake", .name = L"Sleep and waking", .kind = BK_SYS, .init = wk_init, .shutdown = wk_shutdown };
