#include "phawx.h"
#include "sleep.h"
#include <powrprof.h>
#include <setupapi.h>
#include <string.h>

/* The Sleep page: what the last sleep cost and what ended it, one switch against drain, what may wake
   the PC and who keeps it from falling asleep.
   Most handhelds have Modern Standby. In it Windows runs no program of the user's, so nothing here
   watches over a sleeping PC: everything has to be set before, in the power plan and in Windows.
   What is slow (the log, powercfg, the device list) runs on one thread, which reads only while the
   page is open. The rows belong to the main thread, which copies what that thread found. */

#define NASK  24
#define NMORE 96
#define NMEM  16
#define KEEP_DAYS 28            /* how long a name is remembered */

typedef struct { rq_ask a; uint8_t mask, ours; } seen;
static struct found {
    int      read;              /* 0 = not yet, 1 = the log is read, -1 = it cannot be */
    sf_facts f;
    int      ndev, nnow, nover, nmore, group, state, junk, task, wifi, asks;   /* asks: the list of requests, as read */
    wk_dev   dev[WK_DEVS];
    seen     now[NASK], over[NASK], more[NMORE];
} d, u;                         /* the thread's, under the lock; the main thread's copy */
static CRITICAL_SECTION sl;
static HANDLE wake_up, worker;
static volatile LONG jobs, stopping, page_on, group;
static int caps;

/* ---------- the user's choices and who is remembered ----------
   [sleep] req.N = type, 0 blocked, 1 allowed or 2 blocked with its execution requests, name; ask.N = type|bits|day|asleep then|name */

typedef struct { uint8_t type, may, run; wchar_t name[RQ_NAME]; } choice;
typedef struct { uint8_t type, bits, slept; int day; wchar_t name[RQ_NAME]; } memory;
#define NCHOICE 64
static choice ch[NCHOICE];
static memory mem[NMEM];
static int nch, nmem;

static int64_t clock_now(void)
{
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (int64_t)(((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime) / 10000000) - 11644473600;
}
static int today(void) { return (int)(clock_now() / 86400); }

static void lists_save(int choices)
{
    char k[12], v[511];
    cfg_hold(1);
    for (int i = 0; i < (choices ? NCHOICE : NMEM); i++) {
        ph_snprintf(k, sizeof k, choices ? "req.%d" : "ask.%d", i);
        int at = 0, on = i < (choices ? nch : nmem);
        if (on && choices) at = ph_snprintf(v, sizeof v, "%d%d", ch[i].type, ch[i].may ? 1 : ch[i].run * 2);
        else if (on) at = ph_snprintf(v, sizeof v, "%d|%d|%d|%d|", mem[i].type, mem[i].bits, mem[i].day, mem[i].slept);
        on = at > 0 && WideCharToMultiByte(CP_UTF8, 0, choices ? ch[i].name : mem[i].name, -1, v + at, (int)sizeof v - at, NULL, NULL);
        cfg_set_str("sleep", k, on ? v : NULL);
    }
    cfg_hold(0);
}

static int part(const char **p)
{
    int n = 0;
    while (**p >= '0' && **p <= '9' && n < 1000000) n = n * 10 + (*(*p)++ - '0');
    if (**p == '|') ++*p;
    return n;
}

static void lists_load(void)
{
    char k[12], v[512];
    nch = nmem = 0;
    for (int i = 0; i < NCHOICE; i++) {
        ph_snprintf(k, sizeof k, "req.%d", i);
        if (!cfg_get_str("sleep", k, v, sizeof v) || v[0] < '0' || v[0] > '2' || v[1] < '0' || v[1] > '2') continue;
        if (!MultiByteToWideChar(CP_UTF8, 0, v + 2, -1, ch[nch].name, RQ_NAME) || !ch[nch].name[0]) continue;
        ch[nch].type = (uint8_t)(v[0] - '0');
        ch[nch].run = v[1] == '2';
        ch[nch++].may = v[1] == '1';
    }
    for (int i = 0; i < NMEM; i++) {
        const char *p = v;
        ph_snprintf(k, sizeof k, "ask.%d", i);
        if (!cfg_get_str("sleep", k, v, sizeof v)) continue;
        memory *m = &mem[nmem];
        m->type = (uint8_t)part(&p);
        m->bits = (uint8_t)part(&p);
        m->day = part(&p);
        m->slept = (uint8_t)(part(&p) != 0);
        if (m->type > 2 || today() - m->day > KEEP_DAYS || !MultiByteToWideChar(CP_UTF8, 0, p, -1, m->name, RQ_NAME) || !m->name[0]) continue;
        nmem++;
    }
}

static choice *choice_of(int type, const wchar_t *name)
{
    for (int i = 0; i < nch; i++) if (ch[i].type == type && !lstrcmpiW(ch[i].name, name)) return &ch[i];
    return NULL;
}

/* may: 0 or 1, -1 = none; run: it asks for execution too, which is a bit of its own */
static void choose(int type, const wchar_t *name, int may, int run)
{
    EnterCriticalSection(&sl);
    choice *c = choice_of(type, name);
    if (may < 0) { if (c) { *c = ch[nch - 1]; nch--; } }
    else if (c) { c->may = may != 0; c->run |= (uint8_t)run; }
    else if (nch < NCHOICE) {
        ch[nch].run = (uint8_t)run;
        ch[nch].type = (uint8_t)type;
        ch[nch].may = may != 0;
        lstrcpynW(ch[nch++].name, name, RQ_NAME);
    } else ui_toast(L"Too many are chosen: allow one first");
    lists_save(1);
    LeaveCriticalSection(&sl);
}

/* Written down only when it says something new: one line a day for each at most. */
static void remember(const rq_ask *a, int n, int asleep)
{
    int t = today(), new = 0, more = 0;
    EnterCriticalSection(&sl);
    /* blocked before it asked for execution as well */
    for (int k = 0; k < n; k++) {
        choice *c = a[k].bits & RQ_RUN ? choice_of(a[k].type, a[k].name) : NULL;
        if (c && !c->may && !c->run) c->run = (uint8_t)(more = 1);
    }
    if (more) lists_save(1);
    for (int i = 0; asleep && i < nmem; i++) {
        int is = 0;
        for (int k = 0; k < n; k++) is |= a[k].type == mem[i].type && !lstrcmpiW(a[k].name, mem[i].name);
        if (mem[i].slept && !is) { mem[i].slept = 0; new = 1; }
    }
    for (int k = 0; k < n; k++) {
        int i = 0, old = 0;
        if (!(a[k].bits & (RQ_SCREEN | RQ_SYSTEM | RQ_RUN))) continue;
        while (i < nmem && (mem[i].type != a[k].type || lstrcmpiW(mem[i].name, a[k].name))) { if (mem[i].day < mem[old].day) old = i; i++; }
        if (i == NMEM) { i = old; mem[i].day = 0; }
        else if (i == nmem) { nmem++; mem[i].day = 0; }
        else if (mem[i].day == t && (mem[i].bits | a[k].bits) == mem[i].bits && (mem[i].slept || !asleep)) continue;
        if (!mem[i].day) { mem[i].type = a[k].type; mem[i].bits = 0; mem[i].slept = 0; lstrcpyW(mem[i].name, a[k].name); }
        mem[i].bits |= a[k].bits;
        mem[i].slept |= asleep != 0;
        mem[i].day = t;
        new = 1;
    }
    if (new) lists_save(0);
    LeaveCriticalSection(&sl);
    if (more) sleep_work(SJ_REQS);
}

/* ---------- Wi-Fi ----------
   Microsoft names these values for every maker's driver (standardized INF keywords); a driver has the
   ones it knows. It reads them when it starts, so its adapter is restarted once. That is why this
   stays when Phawx ON closes. The offloads stay on: with them the card answers without the PC. */

#define NETCLASS L"SYSTEM\\CurrentControlSet\\Control\\Class\\"
#define JWIFI L"WifiWake"
static const wchar_t *const wake_val[] = { L"*WakeOnPattern", L"*WakeOnMagicPacket", L"*ModernStandbyWoLMagicPacket" };
typedef struct { wchar_t key[52]; DWORD bits; } wifi_was;    /* the driver's key; which of them were "1" */

static int is_wifi(const wchar_t *path)
{
    DWORD m;
    return (!reg_get_dword(HKEY_LOCAL_MACHINE, path, L"*MediaType", &m) && m == 16) ||      /* NdisMediumNative802_11 */
           (!reg_get_dword(HKEY_LOCAL_MACHINE, path, L"*PhysicalMediaType", &m) && m == 9);
}

/* do: 0 = how many there are to turn off, 1 = turn them off, -1 = back */
static int wifi(int act)
{
    SP_DEVINFO_DATA d_ = { .cbSize = sizeof d_ };
    static const GUID net = { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    wifi_was j[4] = { 0 };
    int nj = jr_get(JR_ANY, JWIFI, j, sizeof j) / (int)sizeof j[0], n = 0;
    HDEVINFO h = SetupDiGetClassDevsW(&net, NULL, NULL, DIGCF_PRESENT);
    if (h == INVALID_HANDLE_VALUE) return 0;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &d_); i++) {
        wchar_t key[52] = L"", path[128], v[8];
        DWORD hit = 0;
        int k = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(h, &d_, SPDRP_DRIVER, NULL, (BYTE *)key, sizeof key - 2, NULL)) continue;
        ph_swprintf(path, PH_ARRAY(path), NETCLASS L"%s", key);
        if (!is_wifi(path)) continue;
        while (k < nj && lstrcmpiW(j[k].key, key)) k++;
        if (act < 0 && k == nj) continue;
        for (int b = 0; b < PH_ARRAY(wake_val); b++) {
            if (reg_get_str(HKEY_LOCAL_MACHINE, path, wake_val[b], v, PH_ARRAY(v))) continue;
            if (act < 0 ? (j[k].bits >> b & 1) && !lstrcmpW(v, L"0") : !lstrcmpW(v, L"1")) hit |= 1u << b;
        }
        if (!hit || (act > 0 && k >= PH_ARRAY(j))) continue;
        n++;
        if (!act) continue;
        if (act > 0) {
            if (k == nj) { nj++; lstrcpyW(j[k].key, key); j[k].bits = 0; }
            j[k].bits |= hit;
            jr_put(JR_ANY, JWIFI, j, (DWORD)(nj * (int)sizeof j[0]));
        }
        for (int b = 0; b < PH_ARRAY(wake_val); b++) if (hit >> b & 1) reg_set_str(HKEY_LOCAL_MACHINE, path, wake_val[b], act > 0 ? L"0" : L"1");
        SP_PROPCHANGE_PARAMS pc = { { sizeof(SP_CLASSINSTALL_HEADER), DIF_PROPERTYCHANGE }, DICS_PROPCHANGE, DICS_FLAG_GLOBAL, 0 };
        if (!SetupDiSetClassInstallParamsW(h, &d_, &pc.ClassInstallHeader, sizeof pc) || !SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, h, &d_)) {
            ph_log("sleep: the Wi-Fi adapter did not restart (%lu)", GetLastError());
            ui_toast(L"Restart Windows to apply");
        }
    }
    SetupDiDestroyDeviceInfoList(h);
    if (act < 0) jr_put(JR_ANY, JWIFI, NULL, 0);
    return n;
}

/* ---------- the thread ---------- */

static struct found w;          /* what it is putting together */

static int log_event(void *ctx, const wchar_t *x) { return sf_event(ctx, x); }

static void read_log(void)
{
    /* the old kind of sleep has its own event after waking; with Modern Standby that one tells of hibernation only */
    static const wchar_t modern[] = L"*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and (EventID=42 or EventID=506 or EventID=507)"
                                    L" and TimeCreated[timediff(@SystemTime) <= 604800000]]]",
                         old[] = L"*[System[Provider[@Name='Microsoft-Windows-Power-Troubleshooter'] and EventID=1"
                                 L" and TimeCreated[timediff(@SystemTime) <= 604800000]]]";
    ZeroMemory(&w.f, sizeof w.f);
    w.read = ph_winlog(L"System", caps & PC_MODERN || !(caps & PC_S3) ? modern : old, 1000, log_event, &w.f) < 0 ? -1 : 1;
    ZeroMemory(&w.f.cur, sizeof w.f.cur);
    /* the energy of the old kind is not in the log: the app looked at the battery before and after */
    char v[96];
    const char *p = v;
    if (w.f.last.ac != -1 || !cfg_get_str("sleep", "nap", v, sizeof v)) return;
    int day = part(&p), sec = part(&p), used = part(&p), mw = part(&p), ac = part(&p);
    int64_t at = (int64_t)day * 86400 + sec;
    if (at < w.f.last.end - 120 || at > w.f.last.end + 600) return;
    w.f.last.ac = ac;
    if (!ac) { w.f.last.used = used; w.f.last.mw = mw; }
}

static int battery(int *left, int *full, int *ac)
{
    SYSTEM_BATTERY_STATE b;
    if (CallNtPowerInformation(SystemBatteryState, NULL, 0, &b, sizeof b) || !b.BatteryPresent || !b.MaxCapacity) return -1;
    *left = (int)b.RemainingCapacity;
    *full = (int)b.MaxCapacity;
    *ac = b.AcOnLine;
    return 0;
}

static void look(seen *s, const rq_ask *a)
{
    s->a = *a;
    s->mask = (uint8_t)rq_mask(a->type, a->name);
    s->ours = s->mask && rq_ours(a->type, a->name);
}

static int over(void *of, int type, const wchar_t *name, DWORD mask)
{
    if (rq_script(of, type, name, mask)) { w.junk++; return 0; }
    if (w.nover >= NASK || lstrlenW(name) >= RQ_NAME || !(mask & RQ_ANY)) return 0;
    rq_ask a = { .type = (uint8_t)type };
    lstrcpyW(a.name, name);
    look(&w.over[w.nover++], &a);
    return 0;
}

static void read_asks(int now)
{
    static int wait;
    static rq_ask a[NASK];
    ZeroMemory(a, sizeof a);
    int n = rq_now(a, NASK, 0);
    /* powercfg says it too, but it is a program to start: every ten seconds */
    if (n < 0 && !now && wait++ % 5) return;
    if (n < 0) n = rq_now(a, NASK, 1);
    w.asks = n;
    w.nnow = 0;
    ZeroMemory(w.now, sizeof w.now);
    for (int i = 0; i < n; i++) if (a[i].bits & ~RQ_AWAY) look(&w.now[w.nnow++], &a[i]);
    if (n > 0) remember(a, n, 0);
    w.state = rq_state();
    w.junk = w.nover = 0;
    ZeroMemory(w.over, sizeof w.over);
    int of[4] = { 0 };
    rq_each(rq_tally, of);
    rq_each(over, of);
}

static void read_more(void)
{
    static rq_ask a[NMORE];
    ZeroMemory(a, sizeof a);
    ZeroMemory(w.more, sizeof w.more);
    w.group = group;
    w.nmore = rq_group(w.group, a, NMORE);
    for (int i = 0; i < w.nmore && i < NMORE; i++) look(&w.more[i], &a[i]);
}

/* every choice as it should be, and nothing of ours that is no choice any more */
static int stray(void *ctx, int type, const wchar_t *name, DWORD mask)
{
    choice *c = ctx;
    (void)mask;
    if (lstrlenW(name) >= RQ_NAME || !rq_ours(type, name)) return 0;
    EnterCriticalSection(&sl);
    const choice *k = choice_of(type, name);
    int keep = k && !k->may;
    LeaveCriticalSection(&sl);
    if (keep) return 0;
    c->type = (uint8_t)type;
    lstrcpyW(c->name, name);
    return 1;
}

static void choices_apply(void)
{
    choice c;
    for (int i = 0; i < NCHOICE; i++) {
        c.name[0] = 0;
        rq_each(stray, &c);
        if (!c.name[0]) break;
        rq_block(c.type, c.name, -1);
    }
    for (int i = 0; ; i++) {
        EnterCriticalSection(&sl);
        int in = i < nch;
        if (in) c = ch[i];
        LeaveCriticalSection(&sl);
        if (!in) break;
        if (rq_block(c.type, c.name, c.may ? 0 : RQ_SCREEN | RQ_SYSTEM | (c.run ? RQ_RUN : 0))) {
            wchar_t m[160];
            ph_swprintf(m, PH_ARRAY(m), L"Windows did not take it: %s", c.name);
            ph_log("sleep: %ls", m);
            if (page_on) ui_toast(m);
        }
    }
}

static void report(void)
{
    wchar_t p[MAX_PATH], a[MAX_PATH + 64];
    ph_swprintf(p, PH_ARRAY(p), L"%s\\sleep-report.html", cfg_dir());
    ph_swprintf(a, PH_ARRAY(a), L"/sleepstudy /duration 7 /output \"%s\"", p);
    DeleteFileW(p);
    int r = rq_run(a, NULL, 0, 60000);
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) {
        ph_log("sleep: powercfg /sleepstudy: %d", r);
        ui_toast(L"Windows made no report");
    } else if (ph_open_url(p)) ui_toast(L"The report could not be opened");
}

#define JHIBER L"HiberOn"
static void hiber(int on)
{
    BYTE was = 1;                   /* 1 = off, 2 = a reduced file, which only a fast start can use */
    if (on) { was += caps > 0 && caps & PC_REDUCED; jr_put(JR_ANY, JHIBER, &was, 1); }
    else jr_get(JR_ANY, JHIBER, &was, 1);
    int r = rq_run(on ? L"/hibernate on" : was == 2 ? L"/hibernate /type reduced" : L"/hibernate off", NULL, 0, 30000);
    caps = ph_sleep_caps();
    if (on && caps > 0 && caps & PC_REDUCED) { r = rq_run(L"/hibernate /type full", NULL, 0, 30000); caps = ph_sleep_caps(); }
    if (!(caps & PC_HIBER)) jr_put(JR_ANY, JHIBER, NULL, 0);        /* Windows can refuse the way back as well */
    if (on) ui_toast(caps & PC_HIBER ? L"Hibernation is on" : L"Windows did not turn hibernation on");
    ph_log("sleep: hibernation %s: %d", on ? "on" : "off", r);
}

static void toast_n(const wchar_t *f, int n) { wchar_t m[96]; ph_swprintf(m, PH_ARRAY(m), f, n); ui_toast(m); }

/* what a script left: its overrides, and its task */
#define JTASK L"ScriptTask"
static void clean(int back)
{
    BYTE one = 1;
    if (back) {
        int k = rq_clean_back();
        if (k) toast_n(L"%d entries are back", k);
        else ui_toast(L"The script's task is on again");
        if (jr_get(JR_ANY, JTASK, &one, 1) && task_script(1) != 0) jr_put(JR_ANY, JTASK, NULL, 0);
        w.task = task_script(-1);
        return;
    }
    int k = rq_clean(), task = task_script(-1) == 1;
    if (task) {
        jr_put(JR_ANY, JTASK, &one, 1);
        w.task = task_script(0);
        if (w.task) { jr_put(JR_ANY, JTASK, NULL, 0); ui_toast(L"Windows did not turn the script's task off"); return; }
    }
    if (k) toast_n(L"%d entries taken out. Restart Windows once", k);
    else if (task) ui_toast(L"The script's task is off");
}
static int hibered(void) { BYTE b; return jr_get(JR_ANY, JHIBER, &b, 1) == 1; }
static int cleaned(void) { BYTE b; return rq_cleaned() > 0 || jr_get(JR_ANY, JTASK, &b, 1) > 0; }

/* The screen came on and nothing told of waking up. Windows writes 506 and 507 also when only the screen was
   off; since 2020 the event says whether it slept, older ones show it by the deepest state */
static int slept_event(void *ctx, const wchar_t *x)
{
    uint64_t v;
    *(int *)ctx = (sf_num(x, L"SleepEntered", &v) || sf_num(x, L"DripsResidencyInUs", &v)) && v;
    return 1;
}
static int slept(void)
{
    int yes = 0;
    ph_winlog(L"System", L"*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=507 and TimeCreated[timediff(@SystemTime) <= 60000]]]",
              1, slept_event, &yes);
    return yes;
}

static void do_jobs(LONG j)
{
    if (j & SJ_SYNC) wake_sync();
    if (j & SJ_REQS) choices_apply();
    if (j & SJ_HIBER) hiber(1);
    if (j & SJ_NOHIBER) hiber(0);
    if (j & SJ_CLEAN) clean(0);
    if (j & SJ_UNCLEAN) clean(1);
    if (j & SJ_SLEPT && slept()) sleep_news(SN_SLEPT);
    if (j & SJ_WIFI) wifi(1);
    if (j & SJ_NOWIFI) wifi(-1);
}

static DWORD WINAPI work(LPVOID p)
{
    (void)p;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (!stopping) {
        LONG j = InterlockedExchange(&jobs, 0);
        do_jobs(j);
        if (page_on || j & (SJ_CLEAN | SJ_UNCLEAN | SJ_WIFI | SJ_NOWIFI | SJ_HIBER | SJ_NOHIBER)) {
            if (j & SJ_LOG) { read_log(); w.task = task_script(-1); }
            read_asks(j != 0);
            if (j & (SJ_LIST | SJ_REQS | SJ_CLEAN | SJ_UNCLEAN) || w.group != group) read_more();
            if (j & (SJ_DEVS | SJ_SYNC)) { ZeroMemory(w.dev, sizeof w.dev); w.ndev = wake_devices(w.dev, WK_DEVS); }
            if (j & (SJ_DEVS | SJ_WIFI | SJ_NOWIFI)) w.wifi = wifi(0);
            EnterCriticalSection(&sl);
            int new = memcmp(&w, &d, sizeof d) != 0;
            if (new) d = w;
            LeaveCriticalSection(&sl);
            if (new || j) sleep_news(SN_PAGE);
        }
        if (j & SJ_REPORT) report();
        if (!jobs && !stopping) WaitForSingleObject(wake_up, page_on ? 2000 : INFINITE);
    }
    return 0;
}

void sleep_news(int what) { if (g_main) PostMessageW(g_main, WM_PH_SLEEP, (WPARAM)what, 0); }

void sleep_work(int job)
{
    if (stopping || !wake_up || !g_main) return;
    InterlockedOr(&jobs, job);
    if (!worker) worker = CreateThread(NULL, 0, work, NULL, 0, NULL);
    SetEvent(wake_up);
}

/* ---------- rows ---------- */

static const wchar_t *const may_ch[] = { L"Blocked", L"Allowed", NULL };
static ph_ctl dev_row[WK_DEVS], ask_row[NASK], more_row[NMORE];
static struct { rq_ask a; uint8_t mask, ours, now, ever, slept, group; int day; } who[NASK], what[NMORE];    /* what the rows stand for */
static wk_dev dev[WK_DEVS];
static int nwho, ndev;
static struct { int type, want; uint64_t at; wchar_t name[RQ_NAME]; } last_set;     /* the last change of the user's */
static uint8_t moved_dev[WK_DEVS];

enum { R_LASTHDR, R_LAST, R_DEEP, R_WOKE, R_WEEK, R_WORST, R_FIXHDR, R_FIX, R_HIBER, R_JUNK, R_REPORT, R_WHILEHDR, R_BAGHDR, R_WAKEHDR, R_WIFI,
       R_ASKHDR, R_ASKS, R_NOTE, R_MORE, R_OTHERHDR, R_N };
static ph_ctl rows[R_N];

static void show(ph_ctl *c, int on) { if (c) c->flags = (uint16_t)(on ? c->flags & ~CF_HIDDEN : c->flags | CF_HIDDEN); }

static int just_set(int type, const wchar_t *name) { return last_set.at && last_set.type == type && !lstrcmpiW(last_set.name, name); }

/* ----- the last sleep ----- */

static int g_last(ph_ctl *c, int32_t *o) { (void)c; *o = u.read < 0 ? TONE_BAD : u.f.last.end ? sf_tone(&u.f.last) : TONE_DIM; return 0; }
static void f_last(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    if (u.f.last.end) sf_text(&u.f.last, b, n);
    else lstrcpynW(b, !u.read ? L"Reading Windows' log" : u.read < 0 ? L"Windows' log cannot be read" : L"No sleep in the last 7 days", n);
}
static void f_deep(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; ph_swprintf(b, n, L"%d%% of the time", (u.f.last.deep + 5) / 10); }
static void f_woke(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    int64_t ago = clock_now() - u.f.last.end;
    wchar_t t[24];
    if (u.f.last.by[0]) lstrcpynW(b, u.f.last.by, n);
    else sf_reason(u.f.last.reason, b, n);
    int l = lstrlenW(b);
    if (ago < 0) return;
    sf_len(ago, t, PH_ARRAY(t));
    ph_swprintf(b + l, n - l, L", %s ago", t);
}
static void f_week(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c; (void)v;
    b[0] = 0;
    /* the two that did it most */
    for (int k = 0, before = 1 << 30, skip = -1; k < 2; k++) {
        int at = -1;
        for (int i = 0; i < SF_WAKES && u.f.woke[i].times; i++)
            if (i != skip && u.f.woke[i].times <= before && (at < 0 || u.f.woke[i].times > u.f.woke[at].times)) at = i;
        if (at < 0) break;
        wchar_t t[40];
        sf_reason(u.f.woke[at].reason, t, PH_ARRAY(t));
        int l = lstrlenW(b);
        ph_swprintf(b + l, n - l, L"%s%s %d\x00D7", k ? L", " : L"", t, u.f.woke[at].times);
        before = u.f.woke[at].times;
        skip = at;
    }
}
static void f_worst(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; sf_text(&u.f.worst, b, n); }

/* ----- one switch against drain ----- */

static const wchar_t fix_ask[] =
    L"Asleep, the PC has no network, and after an hour on battery it hibernates: waking up then takes 10 to 15 seconds. Only the power "
    L"button, the lid, the charger and a fingerprint reader wake it. Woken on battery and left alone for 2 minutes, it hibernates too. What you have set "
    L"yourself on this page stays. All of it goes back when you turn this off or close Phawx ON.";
static const wchar_t fix_ask_nohiber[] =
    L"Asleep, the PC has no network, and only the power button, the lid, the charger and a fingerprint reader wake it. Hibernation is off in "
    L"Windows, so a long sleep still drains the battery: turn it on in the row below. What you have set yourself on this page stays. All of it goes back when "
    L"you turn this off or close Phawx ON.";

static int set_fix(ph_ctl *c, int32_t on)
{
    wake_fix(on);
    if (on) c->active = 1;          /* else the plan's next commit takes what follows for a leftover */
    return wp_standby(c, on);
}
static int sub_fix(const ph_ctl *c, wchar_t *b, int n)
{
    if (!c->val && u.f.last.end && sf_tone(&u.f.last) == TONE_BAD) {
        ph_swprintf(b, n, L"The last sleep used %d%% of the battery", (u.f.last.used + 5) / 10);
        return TONE_BAD;
    }
    lstrcpynW(b, caps & PC_HIBER ? L"No network, hibernates after 1 hour" : L"No network, only the button wakes it", n);
    return TONE_DIM;
}

static int act_hiber(ph_ctl *c, int32_t v) { (void)c; (void)v; sleep_work(SJ_HIBER); return 0; }
static void rel_hiber(ph_ctl *c) { (void)c; sleep_work(SJ_NOHIBER); }
static int sub_hiber(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, c->active ? L"Turned on here. Hold X to turn it off" : L"Off in Windows: a bag can empty the battery", n);
    return c->active ? TONE_DIM : TONE_BAD;
}

static int act_junk(ph_ctl *c, int32_t v) { (void)c; (void)v; sleep_work(SJ_CLEAN); return 0; }
static void rel_junk(ph_ctl *c) { (void)c; sleep_work(SJ_UNCLEAN); }
static void f_junk(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; if (u.junk) ph_swprintf(b, n, L"%d", u.junk); else b[0] = 0; }
static int sub_junk(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, u.junk ? L"A script made Windows ignore them all" : u.task == 1 ? L"A script hibernates the PC by its own rule" :
              L"Taken out. Hold X to put them back", n);
    return TONE_DIM;
}

static int act_report(ph_ctl *c, int32_t v) { (void)c; (void)v; ui_toast(L"Windows makes the report. This takes a moment"); sleep_work(SJ_REPORT); return 0; }
static int sub_report(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"Shows which drivers kept it busy", n); return TONE_DIM; }

/* ----- the network ----- */

static int net_off(void)
{
    ph_ctl *c = ph_ctl_find("power.sleepnet");
    int32_t v;
    return c && !(c->flags & CF_HIDDEN) && !(c->active ? (v = c->val, 0) : c->get(c, &v)) && !v;
}
static int forced(void)
{
    DWORD v;
    return !reg_get_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"EnforceDisconnectedStandby", &v) && v == 1;
}
static int sub_net(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    int net = u.f.last.end ? u.f.last.net : -1;
    lstrcpynW(b, net == 1 ? L"It was off in the last sleep" : net == 0 ? L"It was on in the last sleep" : L"Off: nothing downloads asleep", n);
    return TONE_DIM;
}
static int set_wifi(ph_ctl *c, int32_t on) { (void)c; sleep_work(on ? SJ_WIFI : SJ_NOWIFI); return 0; }
static int get_wifi(ph_ctl *c, int32_t *o) { (void)c; wifi_was j[4]; *o = jr_get(JR_ANY, JWIFI, j, sizeof j) > 0; return 0; }
static void rel_wifi(ph_ctl *c) { (void)c; sleep_work(SJ_NOWIFI); }
static int sub_wifi(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"Its driver ignores wake packets. Stays set", n); return TONE_DIM; }

/* it was there before, or it is Phawx ON's */
static int sub_force(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, c->active ? L"Off in every sleep. Needs a restart" : forced() ? L"A script turned it on. Needs a restart" :
              L"It stayed on last time. Needs a restart", n);
    return TONE_DIM;
}

/* ----- devices ----- */

static int get_dev(ph_ctl *c, int32_t *o) { *o = dev[c->arg].armed; return 0; }
static int set_dev(ph_ctl *c, int32_t v)
{
    int i = c->arg;
    wake_pick(dev[i].name, v);
    dev[i].armed = v != 0;          /* until the thread has looked */
    moved_dev[i] = 1;
    sleep_work(SJ_DEVS);
    return 0;
}

/* did a device of this kind end the last sleep, though it might not wake the PC even then? */
static int woke_anyway(const wk_dev *x)
{
    if (!x->off_at || clock_now() - u.f.last.end + u.f.last.secs >= (int64_t)((ph_ms() - x->off_at) / 1000)) return 0;
    int k = u.f.last.end && u.f.last.reason >= 0 ? sf_kind(u.f.last.reason) : SK_USER;
    return !x->armed && x->ours && ((x->cls == DC_POINTER && k == SK_POINTER) || (x->cls == DC_KEYS && k == SK_KEYS) || (x->cls == DC_PAD && k == SK_PAD));
}

static int sub_dev(const ph_ctl *c, wchar_t *b, int n)
{
    const wk_dev *x = &dev[c->arg];
    int bad = x->stuck || woke_anyway(x);
    lstrcpynW(b, x->stuck ? L"Its driver does not give it up" : bad ? L"Blocked, but one like it woke the PC" :
              x->armed ? x->ours ? L"May wake it, by your choice" : L"May wake the PC" : x->ours ? L"Blocked by Phawx ON" : L"Off in Windows", n);
    return bad ? TONE_BAD : TONE_DIM;
}

/* ----- who keeps it awake ----- */

/* is what it asks for blocked? One that asks for nothing now: is anything of it blocked */
static int held(int asks, int mask) { asks &= RQ_ANY; return asks ? !(asks & ~mask) : (mask & RQ_ANY) != 0; }

static int g_asks(ph_ctl *c, int32_t *o) { (void)c; *o = u.asks == -1 ? TONE_BAD : TONE_DIM; return 0; }
static void f_asks(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    int k = 0;
    (void)c; (void)v;
    for (int i = 0; i < u.nnow; i++) k += !held(u.now[i].a.bits, u.now[i].mask);
    if (u.asks == -2) lstrcpynW(b, L"Looking", n);
    else if (u.asks < 0) lstrcpynW(b, L"Windows does not say who asks", n);
    else if (!k) lstrcpynW(b, L"Nothing keeps it awake right now", n);
    else ph_swprintf(b, n, k == 1 ? L"1 keeps it awake right now" : L"%d keep it awake right now", k);
}
static void f_note(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; lstrcpynW(b, L"Blocking lets the PC fall asleep. It stops no wake-up", n); }
static int g_note(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_DIM; return 0; }

static int get_ask(ph_ctl *c, int32_t *o)
{
    int m = c >= more_row && c < more_row + NMORE;
    const rq_ask *a = m ? &what[c->arg].a : &who[c->arg].a;
    *o = just_set(a->type, a->name) && ph_ms() - last_set.at < 3000 ? last_set.want :
         !(m ? held(what[c->arg].now, what[c->arg].mask) : held(who[c->arg].now, who[c->arg].mask));
    return 0;
}

static int set_ask(ph_ctl *c, int32_t may)
{
    int m = c >= more_row && c < more_row + NMORE;
    const rq_ask *a = m ? &what[c->arg].a : &who[c->arg].a;
    DWORD now = rq_mask(a->type, a->name);
    int ours = rq_ours(a->type, a->name);
    /* allowed again: without a choice, unless somebody else had blocked it */
    choose(a->type, a->name, may ? (now & RQ_ANY && !ours ? 1 : -1) : 0, ((m ? what[c->arg].now : who[c->arg].now | who[c->arg].ever) & RQ_RUN) != 0);
    last_set.type = a->type;
    last_set.want = may;
    last_set.at = ph_ms();
    lstrcpyW(last_set.name, a->name);
    sleep_work(SJ_REQS);
    return 0;
}

static int sub_ask(const ph_ctl *c, wchar_t *b, int n)
{
    int m = c >= more_row && c < more_row + NMORE, i = c->arg;
    const rq_ask *a = m ? &what[i].a : &who[i].a;
    int mask = m ? what[i].mask : who[i].mask, ours = m ? what[i].ours : who[i].ours, now = m ? what[i].now : who[i].now;
    int fresh = just_set(a->type, a->name) && ph_ms() - last_set.at < 4000;
    if (fresh) { lstrcpynW(b, last_set.want ? L"Allowed again" : L"Blocked", n); return TONE_DIM; }
    if (just_set(a->type, a->name) && !last_set.want && !held(now, mask)) { lstrcpynW(b, L"Windows still lets it", n); return TONE_BAD; }
    if (held(now, mask)) {
        /* it may go on asking: what Windows makes of it shows in the state of the whole PC, unless another asks too */
        int others = 0;
        for (int k = 0; k < u.nnow; k++) others |= u.now[k].a.bits & ~u.now[k].mask;
        if (now & 3 && u.state >= 0 && !(u.state & now & 3)) lstrcpynW(b, L"It asks, Windows does not listen", n);
        else if (now & 3 && u.state >= 0 && !(others & now & 3)) { lstrcpynW(b, L"Windows still lets it", n); return TONE_BAD; }
        else if (now) lstrcpynW(b, L"Blocked. It still asks", n);
        else lstrcpynW(b, ours ? L"Blocked by Phawx ON" : L"Blocked, not by Phawx ON", n);
        return TONE_DIM;
    }
    if (now) { lstrcpynW(b, now & ~mask & RQ_SCREEN ? L"Keeps the screen on now" : L"Keeps the PC awake now", n); return TONE_BAD; }
    int day = m ? 0 : who[i].day, ago = today() - day;
    if (!day) lstrcpynW(b, L"Does not ask right now", n);
    else if (who[i].slept) lstrcpynW(b, L"Asked when it last went to sleep", n);
    else if (ago < 1) lstrcpynW(b, L"Asked today", n);
    else ph_swprintf(b, n, ago == 1 ? L"Asked yesterday" : L"Asked %d days ago", ago);
    return TONE_DIM;
}

static const wchar_t *const group_ch[] = { L"Closed", L"Audio", L"Network", L"Bluetooth", L"USB and input", L"Other devices", L"Services", L"Programs", NULL };
static int get_more(ph_ctl *c, int32_t *o) { (void)c; *o = group; return 0; }
static int set_more(ph_ctl *c, int32_t v) { (void)c; InterlockedExchange(&group, v); sleep_work(SJ_LIST); return 0; }
static int sub_more(const ph_ctl *c, wchar_t *b, int n)
{
    int k = 0;
    (void)c;
    for (int i = 0; i < u.nmore && i < NMORE; i++) k += (u.more[i].mask & RQ_ANY) != 0;
    if (!group) lstrcpynW(b, L"More drivers, services, programs", n);
    else if (u.group != group) lstrcpynW(b, L"Looking", n);
    else if (u.nmore > NMORE) ph_swprintf(b, n, L"The first %d of %d", NMORE, u.nmore);
    else if (!u.nmore) lstrcpynW(b, L"None here", n);
    else ph_swprintf(b, n, L"%d here, %d blocked", u.nmore, k);
    return TONE_DIM;
}

/* ----- advice for the row that is selected ----- */

static int one_of(const wchar_t *n, const wchar_t *const *l) { for (; *l; l++) if (!lstrcmpiW(n, *l)) return 1; return 0; }

enum { K_PLAIN, K_WEB, K_SHOP, K_BROWSER, K_GAME, K_SERVICE, K_AUDIO, K_LEGACY, K_DRIVER };
static int sort_of(const rq_ask *a, int grp)
{
    static const wchar_t *const shop[] = { L"steam.exe", L"EpicGamesLauncher.exe", L"GalaxyClient.exe", L"EADesktop.exe", L"upc.exe", L"Battle.net.exe",
                                           L"XboxPcApp.exe", L"RockstarGamesLauncher.exe", L"Playnite.FullscreenApp.exe", L"Playnite.DesktopApp.exe", NULL };
    static const wchar_t *const web[] = { L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe", NULL };
    if (a->type == RQ_SERVICE) return K_SERVICE;
    if (a->type == RQ_DRIVER) {
        wchar_t t[RQ_NAME];
        CharLowerW(lstrcpyW(t, a->name));
        return !lstrcmpW(a->name, RQ_LEGACY) ? K_LEGACY : grp == RG_AUDIO || wcsstr(t, L"audio") || wcsstr(t, L"sound") ? K_AUDIO : K_DRIVER;
    }
    if (!lstrcmpiW(a->name, L"steamwebhelper.exe")) return K_WEB;
    return one_of(a->name, shop) ? K_SHOP : one_of(a->name, web) ? K_BROWSER : cfg_has_profile(a->name) ? K_GAME : K_PLAIN;
}

int sleep_help(const ph_ctl *c, wchar_t *b, int n)
{
    static const wchar_t *const ask[] = {
        [K_PLAIN] = L"Block it if it keeps the PC awake for no reason", [K_WEB] = L"Better blocked: Steam's pages hold the screen on",
        [K_SHOP] = L"Blocked, the PC may fall asleep in a download", [K_BROWSER] = L"Blocked, the PC may fall asleep in a video",
        [K_GAME] = L"A game: blocked, the screen may go off while you play", [K_SERVICE] = L"Blocked, an update or a backup may stop half way",
        [K_AUDIO] = L"Blocked, music or a film may end when it falls asleep", [K_LEGACY] = L"A driver Windows has no name for. A block may not help",
        [K_DRIVER] = L"Drivers like this rarely ask. Block it only if it does",
    };
    static const wchar_t *const wk[] = {
        [DC_OTHER] = L"Blocked saves battery, unless you wake the PC with it", [DC_POINTER] = L"Better blocked: a nudge in the bag wakes the PC",
        [DC_KEYS] = L"Better blocked, unless you wake it from a dock keyboard", [DC_PAD] = L"Better blocked: a button pressed in the bag wakes it",
        [DC_USB] = L"Better blocked: it wakes the PC for what is plugged in", [DC_NET] = L"Better blocked: the network can wake the PC any time",
        [DC_FINGER] = L"Leave it allowed: it is often in the power button", [DC_BUTTON] = L"Leave it allowed: it may be the power button itself",
    };
    if (c >= dev_row && c < dev_row + WK_DEVS) lstrcpynW(b, wk[dev[c->arg].cls], n);
    else if (c >= ask_row && c < ask_row + NASK) lstrcpynW(b, ask[sort_of(&who[c->arg].a, 0)], n);
    else if (c >= more_row && c < more_row + NMORE) lstrcpynW(b, ask[sort_of(&what[c->arg].a, what[c->arg].group)], n);
    else return 0;
    return 1;
}

/* the question before something is blocked that may be missed; none before it is allowed */
static void question(ph_ctl *c, const rq_ask *a, int blocked, int grp)
{
    int k = sort_of(a, grp);
    c->desc = k == K_GAME ? L"A gamepad is no input to Windows, so a game asks for the screen to stay on. Blocked, the screen may go off while you play. Block it?" :
              k == K_SERVICE ? L"Windows or a program may be in the middle of an update, a backup or a download when the PC falls asleep. Block it?" :
              k == K_AUDIO ? L"While music or a film plays and nobody touches the PC, it may now fall asleep. Block it?" :
              k == K_LEGACY ? L"Windows does not know which driver this is, and blocking it does not always work. Block it?" : NULL;
    c->flags = (uint16_t)(c->desc && !blocked ? c->flags | CF_CONFIRM : c->flags & ~CF_CONFIRM);
}

/* ----- what the thread found, into the rows ----- */

/* A row keeps what it stands for while the page is open: the list must not move under a thumb. */
static int slot(const rq_ask *a)
{
    int i = 0;
    while (i < nwho && (who[i].a.type != a->type || lstrcmpiW(who[i].a.name, a->name))) i++;
    if (i == NASK) return -1;
    if (i == nwho) { nwho++; ZeroMemory(&who[i], sizeof who[i]); who[i].a = *a; }
    return i;
}

static int begun;       /* the settings are in force: before that the network is not off yet */
static void fill(void)
{
    int hib = (caps & PC_HIBER) != 0, k;
    const sf_nap *l = &u.f.last;
    show(&rows[R_DEEP], l->end && l->deep >= 0);
    show(&rows[R_WOKE], l->end != 0);
    show(&rows[R_WEEK], u.f.woke[0].times != 0);
    show(&rows[R_WORST], u.f.worst.end && u.f.worst.end != l->end);
    rows[R_FIX].desc = hib || caps < 0 ? fix_ask : fix_ask_nohiber;
    if (u.read) rows[R_HIBER].active = hibered();
    show(&rows[R_HIBER], caps >= 0 && (!hib || rows[R_HIBER].active));
    /* without hibernation the rows that ask for it go; one whose setting this Windows does not have stays hidden */
    static const char *const need[] = { "power.hibernate", "power.resleep" };
    for (int i = 0; caps >= 0 && i < 2; i++) {
        ph_ctl *c = ph_ctl_find(need[i]);
        int32_t v;
        if (c) show(c, hib && !c->get(c, &v));
    }
    if (u.read) rows[R_JUNK].active = cleaned();
    show(&rows[R_JUNK], u.junk || u.task == 1 || rows[R_JUNK].active);
    if (u.junk || u.task == 1) {
        static wchar_t q[560];
        if (u.junk) ph_swprintf(q, PH_ARRAY(q), L"A script for handhelds told Windows to ignore %d drivers, services and programs that want the PC to stay awake, so sleep can "
                                L"cut off a download or an update. Take all %d out? One of your own goes too if it looks the same. What you block on this page stays.%s "
                                L"Holding this row puts all of it back.", u.junk, u.junk, u.task == 1 ? L" The script's task, which hibernates the PC after waking, is turned off." : L"");
        else lstrcpyW(q, L"A script for handhelds left the task Sleep_Lid_Fix in Windows. After each waking it hibernates the PC on battery where it finds no screen on, "
                         L"whatever is set on this page. Turn it off? Holding this row turns it on again.");
        rows[R_JUNK].desc = q;
        rows[R_JUNK].flags |= CF_CONFIRM;
    }
    int32_t on = 0;
    get_wifi(NULL, &on);
    rows[R_WIFI].active = on != 0;
    rows[R_WIFI].val = on;
    show(&rows[R_WIFI], on || (u.wifi > 0 && !net_off()));
    /* the network did not go off although it was told to before that sleep */
    ph_ctl *force = ph_ctl_find("sleep.netforce");
    int off = net_off(), since = cfg_get_int("sleep", "netoff", 0);
    if (begun && off != (since != 0)) { since = off ? (int)(clock_now() / 60) : 0; cfg_set_int("sleep", "netoff", since); }
    if (force) force->sub = sub_force;
    show(force, force && (force->active || forced() || (since && l->end && l->net == 0 && l->secs >= SF_SHORT && (l->end - l->secs) / 60 > since)));

    /* devices: the ones shown keep their places, the others follow */
    uint8_t here[WK_DEVS] = { 0 };
    for (int i = 0; i < u.ndev; i++) {
        for (k = 0; k < ndev && lstrcmpiW(dev[k].name, u.dev[i].name); k++) {}
        if (k == WK_DEVS) continue;
        if (k == ndev) ndev++;
        dev[k] = u.dev[i];
        moved_dev[k] = 0;
        here[k] = 1;
    }
    for (k = 0; k < ndev; k++) { dev_row[k].label = dev[k].name; show(&dev_row[k], here[k]); }

    for (k = 0; k < nwho; k++) who[k].now = who[k].mask = who[k].ours = 0;
    for (int i = 0; i < u.nnow; i++) if ((k = slot(&u.now[i].a)) >= 0) { who[k].now = u.now[i].a.bits; who[k].mask = u.now[i].mask; who[k].ours = u.now[i].ours; }
    for (int i = 0; i < u.nover; i++) if ((k = slot(&u.over[i].a)) >= 0) { who[k].mask = u.over[i].mask; who[k].ours = u.over[i].ours; }
    EnterCriticalSection(&sl);
    for (int i = 0; u.asks != -2 && i < nmem; i++) {
        rq_ask a = { .type = mem[i].type };
        lstrcpyW(a.name, mem[i].name);
        if ((k = slot(&a)) >= 0) { who[k].day = mem[i].day; who[k].ever = mem[i].bits; who[k].slept = mem[i].slept; }
    }
    LeaveCriticalSection(&sl);
    for (k = 0; k < nwho; k++) {
        ask_row[k].label = who[k].a.name;
        question(&ask_row[k], &who[k].a, held(who[k].now, who[k].mask), 0);
        show(&ask_row[k], 1);
    }

    int n = u.group == group && group ? u.nmore < NMORE ? u.nmore : NMORE : 0;
    for (k = 0; k < NMORE; k++) {
        show(&more_row[k], k < n);
        if (k >= n) continue;
        what[k].a = u.more[k].a;
        what[k].mask = u.more[k].mask;
        what[k].ours = u.more[k].ours;
        what[k].group = (uint8_t)u.group;
        what[k].now = 0;
        for (int i = 0; i < u.nnow; i++) if (u.now[i].a.type == what[k].a.type && !lstrcmpiW(u.now[i].a.name, what[k].a.name)) what[k].now = u.now[i].a.bits;
        more_row[k].label = what[k].a.name;
        question(&more_row[k], &what[k].a, held(what[k].now, what[k].mask), u.group);
    }
}

static int shown_group;
int sleep_msg(int why)
{
    if (why == SN_SCREEN) return wake_late();
    if (why == SN_SLEPT) { wake_slept(); return 0; }
    EnterCriticalSection(&sl);
    u = d;
    LeaveCriticalSection(&sl);
    int was = shown_group;
    shown_group = u.group == group ? u.group : 0;
    fill();
    ui_refresh();
    if (shown_group && shown_group != was) ui_to_top(&rows[R_MORE]);
    return 0;
}

void sleep_page(int open)
{
    if (!!open == page_on) return;
    InterlockedExchange(&page_on, open != 0);
    if (!open) return;
    int now = ph_sleep_caps();      /* hibernation can have been turned off since the start */
    if (now >= 0) caps = now;
    nwho = ndev = u.nnow = u.nover = 0;
    u.asks = -2;
    group = 0;
    last_set.at = 0;
    fill();
    sleep_work(SJ_LOG | SJ_DEVS | SJ_LIST);
}

/* ---------- sleep itself ---------- */

static struct { int left, full, ac; int64_t at; } nap;

void sleep_event(int why)
{
    int left, full, ac;
    if (why == PBT_APMSUSPEND) {
        rq_ask a[NASK];
        int n = rq_now(a, NASK, 0);
        if (n >= 0) remember(a, n, 1);
        if (caps & PC_MODERN || battery(&nap.left, &nap.full, &nap.ac)) return;
        nap.at = clock_now();
        return;
    }
    if (nap.at && !battery(&left, &full, &ac)) {
        int64_t t = clock_now();
        int s = (int)(t - nap.at), used = nap.left - left;
        char v[96];
        /* plugged in at one end only: what it lost says that it slept on battery */
        if (s > 60 && used >= 0) {
            ph_snprintf(v, sizeof v, "%d|%d|%d|%d|%d", (int)(t / 86400), (int)(t % 86400), (int)(used * 1000ll / full), (int)(used * 3600ll / s), used <= full / 100 && (ac || nap.ac));
            cfg_set_str("sleep", "nap", v);
        }
    }
    nap.at = 0;
    if (page_on) sleep_work(SJ_LOG);
}

/* a dock, a mouse or a pad came or went */
void sleep_devices(void) { sleep_work(SJ_SYNC); }

void sleep_forget(void)
{
    EnterCriticalSection(&sl);
    int had = nch;
    nch = 0;
    if (had) lists_save(1);
    LeaveCriticalSection(&sl);
    wake_forget();
    if (had) sleep_work(SJ_REQS);
}

/* ---------- rows ---------- */

#define ST(l, o, g, f) { .label = l, .type = CT_STATUS, .page = PG_SLEEP, .order = o, .get = g, .fmt = f }
#define INF(l, o, f)    { .label = l, .type = CT_INFO, .page = PG_SLEEP, .order = o, .fmt = f, .flags = CF_HIDDEN }
#define HD(l, o)       { .label = l, .type = CT_HEADER, .page = PG_SLEEP, .order = o }
static ph_ctl rows[R_N] = {
    [R_LASTHDR] = HD(L"Last sleep", SO_LAST),
    [R_LAST] = ST(L"Last sleep", SO_LAST + 1, g_last, f_last),
    [R_DEEP] = INF(L"In the deepest state", SO_LAST + 2, f_deep),
    [R_WOKE] = INF(L"Woken by", SO_LAST + 3, f_woke),
    [R_WEEK] = INF(L"Woke it this week", SO_LAST + 4, f_week),
    [R_WORST] = INF(L"Worst this week", SO_LAST + 5, f_worst),
    [R_FIXHDR] = HD(L"Fix", SO_FIX),
    [R_FIX] = { .key = "sleep.fix", .label = L"Fix standby drain", .type = CT_TOGGLE, .page = PG_SLEEP, .order = SO_FIX + 1, .flags = CF_CONFIRM,
        .set = set_fix, .sub = sub_fix },
    [R_HIBER] = { .key = "sleep.hiberfile", .label = L"Turn on hibernation", .type = CT_ACTION, .page = PG_SLEEP, .order = SO_FIX + 2,
        .flags = CF_OPTIONAL | CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN, .set = act_hiber, .release = rel_hiber, .sub = sub_hiber },
    [R_JUNK] = { .key = "sleep.junk", .label = L"Clean up a script's entries", .type = CT_ACTION, .page = PG_SLEEP, .order = SO_FIX + 4,
        .flags = CF_OPTIONAL | CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .set = act_junk, .release = rel_junk, .sub = sub_junk, .fmt = f_junk },
    [R_REPORT] = { .key = "sleep.report", .label = L"Windows' sleep report", .type = CT_ACTION, .page = PG_SLEEP, .order = SO_FIX + 5,
        .flags = CF_NOSAVE, .set = act_report, .sub = sub_report },
    [R_WHILEHDR] = HD(L"While asleep", SO_WHILE),
    [R_BAGHDR] = HD(L"In a bag", SO_BAG),
    [R_WAKEHDR] = HD(L"What may wake it", SO_WAKE),
    [R_WIFI] = { .key = "sleep.wifi", .label = L"Wi-Fi does not wake the PC", .type = CT_TOGGLE, .page = PG_SLEEP, .order = SO_WAKE + 3,
        .flags = CF_OPTIONAL | CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN, .acts = 1, .set = set_wifi, .get = get_wifi, .release = rel_wifi, .sub = sub_wifi,
        .desc = L"The Wi-Fi card no longer wakes the PC for packets from the network. Its driver starts anew for that, so Wi-Fi drops for a few "
                L"seconds. This stays when Phawx ON is closed, until you turn it off." },
    [R_ASKHDR] = HD(L"What keeps it awake", SO_ASK),
    [R_ASKS] = ST(L"Requests", SO_ASK + 1, g_asks, f_asks),
    [R_NOTE] = ST(L"Note", SO_ASK + 2, g_note, f_note),
    [R_MORE] = { .key = "sleep.more", .label = L"More", .type = CT_CHOICE, .page = PG_SLEEP, .order = SO_MORE, .flags = CF_NOSAVE | CF_NOPIN, .acts = 1,
        .choices = group_ch, .get = get_more, .set = set_more, .sub = sub_more },
    [R_OTHERHDR] = HD(L"Other sleep settings", SO_OTHER),
};

static void pool(ph_ctl *c, int n, const char *key, int order, ph_get_fn get, ph_set_fn set, ph_sub_fn sub)
{
    for (int i = 0; i < n; i++)
        c[i] = (ph_ctl){ .key = key, .label = L"", .type = CT_CHOICE, .page = PG_SLEEP, .order = (int16_t)order, .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN,
                         .choices = may_ch, .acts = 1, .get = get, .set = set, .sub = sub, .arg = i };
    ph_register_ctls(c, n);
}

/* with the backends, so before the settings are read */
void sleep_init(void)
{
    static wchar_t q[320];
    MEMORYSTATUSEX ms = { .dwLength = sizeof ms };
    int32_t on;
    InitializeCriticalSection(&sl);
    wake_up = CreateEventW(NULL, FALSE, FALSE, NULL);
    caps = ph_sleep_caps();
    lists_load();
    GlobalMemoryStatusEx(&ms);
    /* Windows sets 40 % of the memory aside for it, unless told otherwise */
    ph_swprintf(q, PH_ARRAY(q), L"Windows then keeps a file of about %d GB on drive C for it. Only hibernation stops the drain in a bag for good. It stays on when "
                L"Phawx ON is closed; holding this row turns it off again.", (int)((ms.ullTotalPhys * 2 / 5 + (1u << 29)) >> 30));
    rows[R_HIBER].desc = q;
    rows[R_HIBER].active = hibered();
    rows[R_JUNK].active = cleaned();
    if (!get_wifi(NULL, &on) && on) rows[R_WIFI].active = rows[R_WIFI].val = 1;
    if (caps >= 0 && !(caps & PC_MODERN)) show(&rows[R_REPORT], 0);
    ph_register_ctls(rows, R_N);
    pool(dev_row, WK_DEVS, "sleep.dev", SO_DEVS, get_dev, set_dev, sub_dev);
    pool(ask_row, NASK, "sleep.ask", SO_ASKERS, get_ask, set_ask, sub_ask);
    pool(more_row, NMORE, "sleep.ask", SO_MORE, get_ask, set_ask, sub_ask);
    ph_ctl *net = ph_ctl_find("power.sleepnet");
    if (net) net->sub = sub_net;
    fill();
}

/* the settings are read and in force; the window is there */
void sleep_start(void)
{
    begun = 1;
    fill();
    choice left = { 0 };
    rq_each(stray, &left);
    if (nch || left.name[0]) sleep_work(SJ_REQS);
    if (wake_picks()) sleep_work(SJ_SYNC);
}

void sleep_stop(void)
{
    InterlockedExchange(&stopping, 1);
    begun = 0;
    if (worker && !ph_restoring()) {
        rq_quit = 1;
        SetEvent(wake_up);
        WaitForSingleObject(worker, 15000);
        rq_quit = 0;
    }
    /* what it did not get to: the uninstall asks for it a moment before the end */
    if (!ph_restoring()) do_jobs(InterlockedExchange(&jobs, 0) & (SJ_HIBER | SJ_NOHIBER | SJ_CLEAN | SJ_UNCLEAN | SJ_WIFI | SJ_NOWIFI));
    for (int i = 0; i < nch; i++) if (ch[i].may) rq_block(ch[i].type, ch[i].name, ph_restoring() ? -2 : -1);
    rq_end(ph_restoring());
}
