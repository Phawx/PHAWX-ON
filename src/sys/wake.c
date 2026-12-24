#include "phawx.h"
#include "sleep.h"
#include <powrprof.h>
#include <setupapi.h>
#include <string.h>

/* What wakes a sleeping PC in a bag.
   - Devices: Windows' own per-device switch, the box "Allow this device to wake the computer" in the
     Device Manager. One row turns it off for all of them, and each has a row of its own that counts
     more. What Phawx ON changed is in the journal, by name, and goes back. The power button and the
     lid are no such devices, or are left out where they are.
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
#define F_ID        0x80000000u     /* DEVICEPOWER_HARDWAREID: the same walk tells the hardware id for the name */
#define F_ARMED     0x08000000u     /* DEVICEPOWER_FILTER_WAKEENABLED */
#define F_CAN       0x04000000u     /* DEVICEPOWER_FILTER_WAKEPROGRAMMABLE: the user may choose */
#define CAN_WAKE    0x00F000F0u     /* PDCAP_WAKE_FROM_D0 ... D3, S0 ... S3 */
#define ARM         1u              /* DEVICEPOWER_SET_WAKEENABLED */
#define DISARM      2u              /* DEVICEPOWER_CLEAR_WAKEENABLED */
#define NAMES       8192            /* characters, for the journal */
#define DEVS        96

/* Two locks: Windows takes its time to walk over the PC's devices. That goes on under wl, on the sleep
   page's thread; dl is held for moments only, since the window's own thread waits for it. */
static CRITICAL_SECTION wl, dl;
static int locks_ready;

/* A device goes by its hardware id: a dock with an equal one can change who is "HID Keyboard Device" and who
   "... (002)". hw: "?" = not told; dup: another one has the same, so only the name is left */
typedef struct { wchar_t name[RQ_NAME], hw[80]; uint8_t cls, armed, dup; } dev_id;
typedef struct { wchar_t name[RQ_NAME], hw[80]; int8_t may; } choice;
static dev_id known[DEVS];          /* the last look; dl; written under both */
static int nknown;
static choice pick[WK_DEVS];        /* dl */
static int npick;
static uint64_t off_at;             /* the last time that one lost the right; dl */

static const wchar_t *id_of(const dev_id *d) { return d->dup ? L"?" : d->hw; }      /* to write down */
static int is_it(const wchar_t *hw, const wchar_t *name, const dev_id *d)
{
    int id = hw[0] && hw[0] != L'?' && d->hw[0] != L'?';
    return id ? !lstrcmpiW(hw, d->hw) && (!d->dup || !lstrcmpiW(name, d->name)) : !lstrcmpiW(name, d->name);
}

/* The journal: id|name\0id|name\0\0, up to 1.8.0 only the names. [0] had the right to wake and lost it, [1] did
   not have it and got it */
typedef struct { wchar_t s[NAMES]; } names;
static const wchar_t *const jname[2] = { L"WakeDevices", L"WakeDevicesOn" };
static names mine[2];               /* dl; written under both */

#define EACH(p, l) for (wchar_t *p = (l)->s; *p; p += lstrlenW(p) + 1)
static const wchar_t *name_in(const wchar_t *e) { const wchar_t *b = wcschr(e, L'|'); return b ? b + 1 : e; }

static wchar_t *has(names *l, const dev_id *d)
{
    EACH(p, l) {
        wchar_t hw[80] = L"";
        const wchar_t *n = name_in(p);
        if (n > p) lstrcpynW(hw, p, n - p < PH_ARRAY(hw) ? (int)(n - p) : PH_ARRAY(hw));
        if (is_it(hw, n, d)) return p;
    }
    return NULL;
}

static void add(names *l, const dev_id *d)
{
    int at = 0;
    const wchar_t *hw = id_of(d);
    EACH(p, l) at += lstrlenW(p) + 1;
    if (has(l, d) || at + lstrlenW(hw) + lstrlenW(d->name) + 3 > NAMES) return;
    at += ph_swprintf(l->s + at, NAMES - at, L"%s|%s", hw, d->name);
    l->s[at + 1] = 0;
}

static void drop(names *l, const dev_id *d)
{
    wchar_t *hit = has(l, d);
    int end = 0;
    if (!hit) return;
    EACH(p, l) end += lstrlenW(p) + 1;
    int k = lstrlenW(hit) + 1, from = (int)(hit - l->s);
    MoveMemory(hit, hit + k, (size_t)(end + 1 - from - k) * sizeof *hit);
}

static int count(names *l) { int n = 0; EACH(p, l) n++; return n; }

static void journal(const names j[2])
{
    for (int i = 0; i < 2; i++) {
        int at = 0;
        if (!memcmp(&mine[i], &j[i], sizeof j[i])) continue;
        EACH(p, (names *)&j[i]) at += lstrlenW(p) + 1;
        jr_put(JR_ANY, jname[i], j[i].s, at ? (DWORD)(at + 1) * sizeof(wchar_t) : 0);
        ph_lock(&dl);
        mine[i] = j[i];
        LeaveCriticalSection(&dl);
    }
}

/* ---------- which devices there are ---------- */

static dev_id *dev_of(dev_id *v, int n, const wchar_t *name)
{
    for (int i = 0; i < n; i++) if (!lstrcmpiW(v[i].name, name)) return &v[i];
    return NULL;
}

/* Between p_open and p_close: all that are plugged in and may wake the PC, or could. Of equal devices
   Windows calls the later ones "... (002)", in the order of its own list, so the id is asked for by the
   place in that list. */
static int walk(dev_id *v)
{
    static const ULONG what[] = { F_ARMED | F_PRESENT, F_CAN | F_PRESENT };
    int n = 0;
    for (int k = 0; k < 2; k++)
        for (int pass = 0, found = 0; pass < 2 && !found; pass++)
            for (ULONG i = 0; i < 512 && n < DEVS; i++) {
                wchar_t b[256] = L"", id[1024] = L"";      /* may be all of its ids: only the first counts */
                ULONG q = pass ? 0 : CAN_WAKE, z = sizeof b - sizeof b[0];
                if (!p_enum(i, what[k], q, (PBYTE)b, &z)) {
                    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) continue;
                    break;
                }
                found = 1;
                if (!b[0] || lstrlenW(b) >= RQ_NAME || dev_of(v, n, b)) continue;
                dev_id *d = &v[n++];
                ZeroMemory(d, sizeof *d);
                lstrcpyW(d->name, b);
                d->armed = !k;
                z = sizeof id - sizeof id[0];
                lstrcpynW(d->hw, p_enum(i, what[k] | F_ID, q, (PBYTE)id, &z) && id[0] ? id : L"?", PH_ARRAY(d->hw));
            }
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) v[i].dup |= i != j && !lstrcmpiW(v[i].hw, v[j].hw);
    return n;
}

/* Must stay as it is: on some PCs the power button is a device like a keyboard. ACPI's buttons and lid,
   Microsoft's button array, Intel's HID event filter, and what a HID device calls "system control" */
static int is_button(const wchar_t *id)
{
    static const wchar_t *const b[] = { L"PNP0C0C", L"PNP0C0D", L"PNP0C0E", L"PNP0C40", L"PNP&DEV_0C0C", L"PNP&DEV_0C0D", L"PNP&DEV_0C0E", L"PNP&DEV_0C40",
                                        L"FIXEDBUTTON", L"INT33D5", L"INT&DEV_33D5", L"INTC10", L"INTC&DEV_10", L"UP:0001_U:008" };
    wchar_t t[256];
    CharUpperW(lstrcpynW(t, id, PH_ARRAY(t)));
    for (int i = 0; i < PH_ARRAY(b); i++) if (wcsstr(t, b[i])) return 1;
    return 0;
}

static int same_name(const wchar_t *name, const wchar_t *dev)
{
    int l = lstrlenW(dev);
    return CompareStringOrdinal(name, l < lstrlenW(name) ? l : lstrlenW(name), dev, l, TRUE) == CSTR_EQUAL &&
           (!name[l] || (name[l] == L' ' && name[l + 1] == L'(' && name[l + 2] >= L'0' && name[l + 2] <= L'9' && lstrlenW(name + l) == 6));
}

/* What kind each is: by its id, else by its name. Slow: one walk over everything there is in the PC. */
static void kinds(dev_id *v, int nv)
{
    static const struct { const wchar_t *g; uint8_t c; } k[] = {
        { L"{4d36e96f", DC_POINTER }, { L"{4d36e96b", DC_KEYS }, { L"{d61ca365", DC_PAD }, { L"{36fc9e60", DC_USB },
        { L"{4d36e972", DC_NET }, { L"{e0cbf06c", DC_NET }, { L"{53d29ef7", DC_FINGER } };
    uint8_t by[DEVS] = { 0 };       /* how sure: 1 = the name fits, 2 = the id */
    SP_DEVINFO_DATA d = { .cbSize = sizeof d };
    HDEVINFO h = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    for (int j = 0; j < nv; j++) v[j].cls = is_button(v[j].hw) ? DC_BUTTON : DC_OTHER;
    if (h == INVALID_HANDLE_VALUE) return;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &d); i++) {
        wchar_t a[256] = L"", b[256] = L"", g[48] = L"", ids[512] = L"";
        int c = DC_OTHER;
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_FRIENDLYNAME, NULL, (BYTE *)a, sizeof a - 2, NULL);
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_DEVICEDESC, NULL, (BYTE *)b, sizeof b - 2, NULL);
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_HARDWAREID, NULL, (BYTE *)ids, sizeof ids - 4, NULL);
        SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_CLASSGUID, NULL, (BYTE *)g, sizeof g - 2, NULL);
        CharLowerW(g);
        for (int j = 0; j < PH_ARRAY(k); j++) if (!wcsncmp(g, k[j].g, 9)) c = k[j].c;
        /* game controllers are plain HID devices: usage page 1, usage 4 or 5 */
        for (wchar_t *p = ids; *p; p += lstrlenW(p) + 1) {
            if (!lstrcmpiW(p, L"HID_DEVICE_SYSTEM_GAME") || !lstrcmpiW(p, L"HID_DEVICE_UP:0001_U:0005") || !lstrcmpiW(p, L"HID_DEVICE_UP:0001_U:0004")) c = DC_PAD;
            if (is_button(p)) { c = DC_BUTTON; break; }
        }
        for (int j = 0; j < nv; j++) {
            int fit = v[j].cls != DC_BUTTON && ((a[0] && same_name(v[j].name, a)) || (b[0] && same_name(v[j].name, b)));
            for (wchar_t *p = ids; fit == 1 && *p; p += lstrlenW(p) + 1) if (!lstrcmpiW(p, v[j].hw)) fit = 2;
            /* not told apart by an id: one of them being a button is enough */
            if (fit > by[j] || (fit == 1 && by[j] == 1 && c == DC_BUTTON)) { by[j] = (uint8_t)fit; v[j].cls = (uint8_t)c; }
        }
    }
    SetupDiDestroyDeviceInfoList(h);
}

static int look(dev_id *v)
{
    int n = walk(v), new = 0;
    for (int i = 0; i < n; i++) {
        const dev_id *o = dev_of(known, nknown, v[i].name);
        if (o && !lstrcmpiW(o->hw, v[i].hw)) v[i].cls = o->cls;
        else new = 1;
    }
    if (new) kinds(v, n);
    return n;
}

static void publish(const dev_id *v, int n)
{
    ph_lock(&dl);
    memcpy(known, v, (size_t)n * sizeof *v);
    nknown = n;
    LeaveCriticalSection(&dl);
}

/* ---------- the user's choice for single devices ----------
   [sleep] dev.N = 0 or 1, the hardware id, the name. The name is what Windows' calls take, but it
   changes with the driver, the language or a dock; the hardware id says which one it was. */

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

/* the choice for this device; under dl */
static choice *pick_of(const dev_id *d) { for (int i = 0; i < npick; i++) if (is_it(pick[i].hw, pick[i].name, d)) return &pick[i]; return NULL; }

/* ---------- making it so ---------- */

enum { C_NOWAKE, C_RESLEEP };
static volatile LONG fixing;        /* Fix standby drain is on */
static volatile LONG none_may;      /* what sync makes so */
static int nowake(void) { return ctls[C_NOWAKE].active ? ctls[C_NOWAKE].val : fixing; }

/* what may wake it although nothing else may: a finger on the reader is somebody there, and it is often
   in the power button */
static int stays(const dev_id *d) { return d->cls == DC_BUTTON || d->cls == DC_FINGER; }

/* Every device as it should be. A driver may give itself the right again at any time, and new devices
   come with it: one that is in the journal already is taken it again without a second entry. Whether a
   call did anything is looked up afterwards; Microsoft's page and its example differ on what it returns.
   end: everything goes back. */
static void sync(int end)
{
    static dev_id v[DEVS];
    static uint8_t want[DEVS], chosen[DEVS], was[DEVS];
    static names j[2];
    int off = none_may, renamed = 0, did = 0, sure = 1;
    ph_lock(&wl);
    if (!p_open(0)) { LeaveCriticalSection(&wl); return; }
    int n = look(v);
    ph_lock(&dl);
    memcpy(j, mine, sizeof j);
    for (int i = 0; i < n; i++) {
        choice *c = end ? NULL : pick_of(&v[i]);
        chosen[i] = c && c->may;
        was[i] = has(&j[0], &v[i]) != NULL;
        want[i] = end || (c ? c->may : !off || stays(&v[i]));
        if (c && lstrcmpiW(c->name, v[i].name)) { lstrcpyW(c->name, v[i].name); renamed = 1; }
    }
    if (renamed) picks_save();
    LeaveCriticalSection(&dl);
    for (int i = 0; i < n; i++) {
        if (v[i].armed && !want[i] && !has(&j[1], &v[i])) add(&j[0], &v[i]);
        if (!v[i].armed && chosen[i] && !was[i]) add(&j[1], &v[i]);
    }
    journal(j);
    for (int i = 0; i < n; i++) if (!was[i] && has(&j[0], &v[i])) { ph_lock(&dl); off_at = ph_ms(); LeaveCriticalSection(&dl); break; }
    /* one there was no room for in the journal is left alone */
    for (int i = 0; i < n; i++) {
        int to = want[i] && was[i] ? ARM : !want[i] && has(&j[0], &v[i]) ? DISARM :
                 has(&j[1], &v[i]) ? chosen[i] ? ARM : DISARM : 0;
        if (to && v[i].armed != (to == ARM)) { p_state(v[i].name, (ULONG)to, NULL); did = 1; }
    }
    /* one that is unplugged: tried, but nothing tells whether Windows took it. It stays in the journal, for a later run */
    if (end) for (int i = 0; i < 2; i++) EACH(p, &j[i]) if (!dev_of(v, n, name_in(p))) p_state(name_in(p), i ? DISARM : ARM, NULL);
    p_close();
    if (did && (sure = p_open(0)) != 0) {
        static dev_id now[DEVS];
        int m = walk(now);
        p_close();
        for (int i = 0; i < n; i++) { const dev_id *d = dev_of(now, m, v[i].name); v[i].armed = d && d->armed; }
    }
    for (int i = 0; sure && i < n; i++) {
        if (want[i] && v[i].armed) drop(&j[0], &v[i]);
        if (!v[i].armed) drop(&j[1], &v[i]);
        if (!want[i] && v[i].armed) ph_log("wake: %ls did not give up waking the PC", v[i].name);
    }
    journal(j);
    publish(v, n);
    LeaveCriticalSection(&wl);
}

void wake_sync(void)
{
    if (p_open && (none_may || npick || mine[0].s[0] || mine[1].s[0])) sync(0);
}

int wake_devices(wk_dev *out, int max)
{
    static dev_id v[DEVS];
    int n = 0;
    if (!p_open) return 0;
    ph_lock(&wl);
    if (p_open(0)) {
        int m = look(v);
        p_close();
        publish(v, m);
        ph_lock(&dl);
        for (int i = 0; i < m && n < max; i++) {
            wk_dev *d = &out[n++];
            ZeroMemory(d, sizeof *d);
            lstrcpyW(d->name, v[i].name);
            d->armed = v[i].armed;
            d->cls = v[i].cls;
            d->ours = has(&mine[0], &v[i]) || has(&mine[1], &v[i]);
            d->off_at = off_at;
            d->stuck = d->armed && has(&mine[0], &v[i]);
        }
        LeaveCriticalSection(&dl);
    }
    LeaveCriticalSection(&wl);
    return n;
}

/* A choice that is the same as without one is none: so turning the row for all of them off gives back
   what it took. */
void wake_pick(const wchar_t *name, int may)
{
    ph_lock(&dl);
    dev_id one = { .hw = L"?" }, *d = dev_of(known, nknown, name);
    if (!d) { d = &one; lstrcpynW(one.name, name, RQ_NAME); }
    choice *c = pick_of(d);
    if (nowake() ? !may == !stays(d) : may && has(&mine[0], d)) {
        if (c) *c = pick[--npick];
    } else if (c || npick < WK_DEVS) {
        if (!c) c = &pick[npick++];
        lstrcpyW(c->name, d->name);
        lstrcpyW(c->hw, id_of(d));
        c->may = may != 0;
    } else ui_toast(L"Too many devices chosen");
    picks_save();
    LeaveCriticalSection(&dl);
    sleep_work(SJ_SYNC);
}

int wake_picks(void) { return npick; }

void wake_forget(void)
{
    if (!p_open) return;
    ph_lock(&dl);
    npick = 0;
    picks_save();
    LeaveCriticalSection(&dl);
    sleep_work(SJ_SYNC);
}

int wake_left(wchar_t *b, int n)
{
    int k = 0;
    b[0] = 0;
    for (int i = 0; i < 2; i++) EACH(p, &mine[i]) if (k + lstrlenW(p) + 3 < n) k += ph_swprintf(b + k, n - k, L"%s%s", k ? L", " : L"", name_in(p));
    return k;
}

static int set_nowake(ph_ctl *c, int32_t on)
{
    (void)c;
    InterlockedExchange(&none_may, on != 0);
    sleep_work(SJ_SYNC | SJ_DEVS);
    return 0;
}

static void rel_nowake(ph_ctl *c) { set_nowake(c, fixing); }
static int get_nowake(ph_ctl *c, int32_t *o) { (void)c; *o = nowake(); return 0; }

static int sub_nowake(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    ph_lock(&dl);
    int k = nowake() ? count(&mine[0]) : 0, may = 0;
    for (int i = 0; i < npick; i++) may += pick[i].may;
    LeaveCriticalSection(&dl);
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
#define SHUT_MS  15000      /* the lid is closed */
#define FILM_MS  300000     /* a program holds the screen on: a film without a touch, or a game in the bag. So longer, not for ever */

static int has_lid;
static volatile LONG lid_open = 1, screen_on = 1;
static uint64_t off_at;             /* the screen went off */
static volatile LONG64 last_off;    /* ... for a while, and is on again */
static sf_bag bag;
static uint64_t last_woke;
static int unsure, unlocked;        /* the screen came on, Windows' log is asked whether it slept; somebody signed in */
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

/* the last key, touch or button; 0 = Windows does not say */
static uint64_t last_input(void)
{
    LASTINPUTINFO li = { sizeof li };
    uint64_t now = ph_ms(), pad = input_pressed(), at = 0;
    if (GetLastInputInfo(&li)) at = now - (DWORD)((DWORD)now - li.dwTime);
    return at > pad && at <= now ? at : pad;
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

/* Signing in is what only the user does. From the first waking on: with a finger on the reader it takes a second */
static void hear_sign_in(void)
{
    static int asked;
    if (asked || !g_main) return;
    asked = 1;
    HMODULE m = LoadLibraryExW(L"wtsapi32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    BOOL (WINAPI *reg)(HWND, DWORD) = m ? (BOOL (WINAPI *)(HWND, DWORD))(void *)GetProcAddress(m, "WTSRegisterSessionNotification") : NULL;
    if (reg) reg(g_main, 0 /* NOTIFY_FOR_THIS_SESSION */);
}

static void bag_stop(void)
{
    if (g_main && (bag.woke || unsure)) KillTimer(g_main, TM_BAG);
    bag.woke = 0;
    unsure = 0;
}

/* since: when it woke */
static void bag_start(uint64_t since)
{
    bag_stop();
    if (!bag_minutes() || platform_on_ac() || !g_main) return;
    input_played();
    bag = (sf_bag){ .woke = since, .from = since };
    SetTimer(g_main, TM_BAG, 5000, NULL);
}

void wake_user(void) { unlocked = 1; }

/* it did sleep: said by Windows, or by its log */
void wake_slept(void) { if (!bag.woke) bag_start(last_woke); }

void wake_tick(void)
{
    if (unsure) { bag_stop(); sleep_work(SJ_SLEPT); return; }
    if (!bag.woke) { KillTimer(g_main, TM_BAG); return; }
    uint64_t now = ph_ms(), wait = (uint64_t)bag_minutes() * 60000;
    int was = bag.note != 0, st = rq_state();
    if (!wait || !screen_on || platform_on_ac()) { bag_stop(); return; }       /* asleep again by itself, or on the charger */
    if (has_lid && !lid_open && !other_screen()) wait = SHUT_MS;
    else if (st > 0 && st & RQ_SCREEN && wait < FILM_MS) wait = FILM_MS;
    /* a test of the clocks is started by hand, and then the PC is to be left alone */
    int r = sf_bag_tick(&bag, now, last_input(), unlocked || input_played() || testclk_running(), wait);
    if (was && r != SB_NOTE && r != SB_GO) ui_toast(L"Staying awake");
    if (r == SB_USER) { bag_stop(); return; }
    if (r == SB_GO) { bag_stop(); hibernate(); return; }
    if (was != (r == SB_NOTE)) SetTimer(g_main, TM_BAG, r == SB_NOTE ? 1000 : 5000, NULL);
    if (r != SB_NOTE || (now - bag.note) / 1000 % 3) return;
    wchar_t m[96];
    int caps = ph_sleep_caps();
    ph_swprintf(m, PH_ARRAY(m), caps >= 0 && !(caps & PC_HIBER) ? L"Nobody there? Screen off in %d s. Press any button." :
                L"Nobody there? Hibernating in %d s. Press any button.", (int)((SF_NOTE_MS - (now - bag.note) + 999) / 1000));
    ui_toast(m);
}

int wake_late(void) { return last_off && (uint64_t)last_off > last_woke; }

/* PBT_APM*, main thread; 0 = only the screen came on. That may have been a look at a download that ran on
   with the screen dark, so whether it slept is asked of Windows' log, which has it a moment later */
void wake_event(int what)
{
    sleep_event(what);
    if (what == PBT_APMSUSPEND) { bag_stop(); return; }
    last_woke = ph_ms();
    unlocked = 0;
    if (bag_minutes()) hear_sign_in();
    if (what == PBT_APMRESUMEAUTOMATIC) bag_start(last_woke);
    else if (!what && bag_minutes() && !platform_on_ac()) { bag_stop(); unsure = 1; SetTimer(g_main, TM_BAG, 5000, NULL); }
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
    if (!locks_ready) { InitializeCriticalSection(&wl); InitializeCriticalSection(&dl); locks_ready = 1; }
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
            sync(1);
        }
        picks_load();
        ph_register_ctl(&ctls[C_NOWAKE]);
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
    if (mine[0].s[0] || mine[1].s[0]) sync(1);
}

ph_backend bk_wake = { .id = "wake", .name = L"Sleep and waking", .kind = BK_SYS, .init = wk_init, .shutdown = wk_shutdown };
