#include "phawx.h"

/* The first signs of too little voltage that Windows writes into its System log:
   - "Display" 4101: a graphics driver stopped answering and was restarted (Microsoft: display driver timeout
     detection and recovery);
   - "Microsoft-Windows-WHEA-Logger" 19: the processor corrected an error of its own; 18: it could not. Event 17
     and the others are about PCI Express and memory modules, which have their own reasons, a Wi-Fi card for one.
   Only the provider, the number and the time of an event are read, and which driver 4101 names: a card's says
   nothing about the undervolt of the integrated GPU.

   The log is read from its newest entry backwards until one is older than the last look, so it costs next to
   nothing: every five minutes while an undervolt is in force, and a few seconds after the screen changed. */

#define LOOK_MS 300000
#define SOON_MS 4000            /* the event is written a moment after the reset */
#define TM_LOG  60              /* timer of g_main, with a function of its own */

uint64_t uv_log_now(void)
{
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime;
}

/* what follows `head` in the event, as far as the quote or bracket that ends it */
static int part(const wchar_t *x, const wchar_t *head, wchar_t *b, int n)
{
    int k = lstrlenW(head), i = 0;
    for (; *x; x++) {
        for (i = 0; i < k && x[i] == head[i]; i++) { }
        if (i == k) break;
    }
    if (!*x) return -1;
    for (x += k, i = 0; i < n - 1 && x[i] && x[i] != L'\'' && x[i] != L'"' && x[i] != L'<'; i++) b[i] = x[i];
    b[i] = 0;
    return 0;
}

static int number(const wchar_t **p)
{
    int v = 0;
    while (**p && (**p < L'0' || **p > L'9')) ++*p;
    for (; **p >= L'0' && **p <= L'9'; ++*p) if (v < 100000) v = v * 10 + **p - L'0';
    return v;
}

typedef struct { uint64_t since; int bits; } look;

static int got(void *ctx, const wchar_t *xml)
{
    look *l = ctx;
    wchar_t t[64], name[64];
    const wchar_t *p = t;
    WORD v[6];
    FILETIME f;
    if (part(xml, L"SystemTime='", t, 64) && part(xml, L"SystemTime=\"", t, 64)) return 0;
    for (int i = 0; i < 6; i++) v[i] = (WORD)number(&p);        /* 2026-12-23T20:15:13.1234567Z, in UTC */
    SYSTEMTIME s = { .wYear = v[0], .wMonth = v[1], .wDay = v[2], .wHour = v[3], .wMinute = v[4], .wSecond = v[5] };
    if (!SystemTimeToFileTime(&s, &f)) return 0;
    if (((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime) + 10000000 < l->since) return 1;
    if (part(xml, L"<Provider Name='", name, 64) && part(xml, L"<Provider Name=\"", name, 64)) return 0;
    /* <EventID>4101 or <EventID Qualifiers='0'>4101 */
    p = wcsstr(xml, L"<EventID");
    if (!p || !(p = wcschr(p, L'>'))) return 0;
    int n = number(&p);
    if (!lstrcmpiW(name, L"Display") && n == 4101) {
        static const struct { wchar_t head[5]; int bit; } of[] = { { L"nvl", UL_NV }, { L"amd", UL_AMD }, { L"ati", UL_AMD }, { L"igfx", UL_INTEL }, { L"igd", UL_INTEL } };
        int bit = UL_RESET;
        if (part(xml, L"<Data>", t, 64)) t[0] = 0;
        for (int i = 0; i < PH_ARRAY(of); i++) if (!_wcsnicmp(t, of[i].head, (size_t)lstrlenW(of[i].head))) bit = of[i].bit;
        l->bits |= bit;
    }
    if (!lstrcmpiW(name, L"Microsoft-Windows-WHEA-Logger") && (n == 18 || n == 19)) l->bits |= UL_CPU_ERR;
    return 0;
}

int uv_log_since(uint64_t t)
{
    look l = { t, 0 };
    ph_winlog(L"System", L"*", 200, got, &l);
    return l.bits;
}

/* ---------- while undervolts are in force ---------- */

static uint64_t from;                           /* all before this has been looked at */
static volatile LONG found = -1;
static HANDLE job;

static DWORD WINAPI worker(LPVOID p) { InterlockedExchange(&found, uv_log_since((uint64_t)(uintptr_t)p)); return 0; }

static void CALLBACK tick(HWND h, UINT m, UINT_PTR id, DWORD now)
{
    (void)m; (void)now;
    if (job) {
        if (WaitForSingleObject(job, 0) == WAIT_TIMEOUT) return;
        CloseHandle(job);
        job = NULL;
        SetCoalescableTimer(h, id, LOOK_MS, tick, 30000);
        if (found > 0) uv_logged(found);
        return;
    }
    if (!uv_any()) { KillTimer(h, id); return; }
    uint64_t t = from;
    from = uv_log_now();
    found = 0;
    job = CreateThread(NULL, 0, worker, (LPVOID)(uintptr_t)t, 0, NULL);
    SetTimer(h, id, 1000, tick);                /* the answer */
}

static int here(void) { return g_main && GetWindowThreadProcessId(g_main, NULL) == GetCurrentThreadId(); }

void uv_log_watch(int on)
{
    static int was;
    if (!here()) return;                        /* a test's worker; its end comes by here on the main thread */
    if (on == was && on == 1) return;
    was = on != 0;
    from = uv_log_now();
    if (on) SetCoalescableTimer(g_main, TM_LOG, LOOK_MS, tick, 30000);
    else if (!job) KillTimer(g_main, TM_LOG);
}

void uv_log_soon(void) { if (here() && !job && uv_any()) SetTimer(g_main, TM_LOG, SOON_MS, tick); }
