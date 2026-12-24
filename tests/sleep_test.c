/* The Sleep page's readers: Windows' events into what the last sleep cost, and the two lists of who keeps
   the PC awake. Made-up events with the field names of Microsoft's manifest (Kernel-Power 507 in its first
   and its twelfth version), and lists laid out as System Informer's headers describe them. Built with the
   native compiler.

   make test */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#define SLEEP_TEST
#include "../src/sys/sleepfacts.c"
#include "../src/sys/requests.c"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define IS(s, want) do { checks++; if (wcscmp(s, want)) { fails++; printf("  FAIL %s:%d: \"%ls\", should be \"%ls\"\n", __FILE__, __LINE__, s, want); } } while (0)

int ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...)
{
    wchar_t f[256];
    int k = 0;
    for (const wchar_t *p = fmt; *p && k < 250; p++) { f[k++] = *p; if (p[0] == L'%' && p[1] == L's') f[k++] = L'l'; }
    f[k] = 0;
    va_list ap;
    va_start(ap, fmt);
    int r = vswprintf(b, (size_t)n, f, ap);
    va_end(ap);
    return r;
}

static wchar_t x[4096];
#define HEAD L"<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System><Provider Name='Microsoft-Windows-Kernel-Power' Guid='{331c3b3a}'/>"
/* one sleep that ended `end` seconds into 23 December; energy in mWh, times in seconds */
static void nap(sf_facts *f, int end, int secs, int from, int to, int ac, int reason, int deep, int ver)
{
    unsigned long long us = secs * 1000000ull;
    if (ver) swprintf(x, 4096, HEAD L"<EventID>507</EventID><Version>12</Version><TimeCreated SystemTime='2026-12-23T%02d:%02d:%02d.5Z'/></System><EventData><Data Name='EnergyDrain'>7</Data>"
                      L"<Data Name='DripsResidencyInUs'>%llu</Data><Data Name='DurationInUs'>%llu</Data><Data Name='Reason'>%d</Data><Data Name='PowerStateAc'>%ls</Data>"
                      L"<Data Name='HwDripsResidencyInUs'>0</Data><Data Name='DisconnectedStandby'>true</Data><Data Name='BatteryRemainingCapacityOnExit'>%d</Data>"
                      L"<Data Name='BatteryFullChargeCapacityOnExit'>50000</Data></EventData></Event>",
                      end / 3600, end / 60 % 60, end % 60, us / 1000 * (unsigned)deep, us, reason, ac ? L"true" : L"false", to);
    else swprintf(x, 4096, HEAD L"<EventID Qualifiers=\"0\">507</EventID><Version>0</Version><TimeCreated SystemTime=\"2026-12-23T%02d:%02d:%02d.5Z\"/></System><EventData>"
                  L"<Data Name=\"DurationInUs\">%llu</Data><Data Name=\"Reason\">%d</Data><Data Name=\"PowerStateAc\">%ls</Data></EventData></Event>",
                  end / 3600, end / 60 % 60, end % 60, us, reason, ac ? L"true" : L"false");
    sf_event(f, x);
    swprintf(x, 4096, HEAD L"<EventID>506</EventID><TimeCreated SystemTime='2026-12-22T01:00:00.5Z'/></System><EventData><Data Name='Reason'>12</Data>"
             L"<Data Name='BatteryRemainingCapacityOnEnter'>%d</Data></EventData></Event>", from);
    if (!ver) *wcsstr(x, L"<Data Name='Batt") = 0;
    sf_event(f, x);
}

static void test_facts(void)
{
    uint64_t v;
    wchar_t b[96];
    printf("fields by name\n");
    const wchar_t *e = L"<Data Name='EnergyDrain'>1200</Data><Data Name='HwDripsResidencyInUs'>26</Data><Data Name='DripsResidencyInUs'>27</Data><Data Name='A'></Data>"
                       L"<Data Name='B'/><Data Name='C'>12x</Data><Data Name=\"D\">true</Data><Data Name='T'>USB &amp; &lt;x&gt;</Data>";
    CHECK(sf_num(e, L"EnergyDrain", &v) && v == 1200);
    CHECK(sf_num(e, L"DripsResidencyInUs", &v) && v == 27);     /* not the one that only ends the same */
    CHECK(!sf_num(e, L"A", &v) && !sf_num(e, L"B", &v) && !sf_num(e, L"C", &v) && !sf_num(e, L"SleepEntered", &v));
    CHECK(sf_num(e, L"D", &v) && v == 1);
    CHECK(sf_str(e, L"T", b, 96) == 9); IS(b, L"USB & <x>");
    CHECK(sf_time(L"1970-01-01T00:00:00Z") == 0 && sf_time(L"2024-02-29T12:30:05.1Z") == 1709209805 && sf_time(L"2026-12-23T20:15:17Z") == 1798056917);
    CHECK(!sf_time(L"yesterday") && !sf_time(L"2026-13-23T20:15:17Z") && !sf_time(NULL));

    printf("good and bad nights\n");
    sf_facts f = { 0 };
    nap(&f, 7 * 3600, 7 * 3600 + 720, 45000, 43875, 0, 32, 960, 12);
    CHECK(f.n == 1 && f.last.used == 22 && f.last.deep == 960 && f.last.net == 1 && sf_tone(&f.last) == TONE_GOOD);
    sf_text(&f.last, b, 96); IS(b, L"7 h 12 min, 2.2% used, 0.1 W");
    nap(&f, 3600, 21 * 3600, 40000, 24500, 0, 1, 400, 12);
    CHECK(f.last.used == 22 && f.worst.used == 310 && sf_tone(&f.worst) == TONE_BAD);
    sf_text(&f.worst, b, 96); IS(b, L"21 h, 31% used, 0.7 W");
    nap(&f, 3600, 4 * 3600, 40000, 39000, 0, 36, 700, 12);      /* 0.5 % an hour, but not deep */
    CHECK(f.worst.used == 310 && f.woke[0].reason == 32 && f.woke[1].reason == 36 && !f.woke[2].times);     /* the power button is no device */
    f.cur.used = 5; f.cur.secs = 7200; f.cur.deep = 900; f.cur.ac = 0; CHECK(sf_tone(&f.cur) == TONE_GOOD || sf_tone(&f.cur) == TONE_DIM);

    printf("nights that tell nothing\n");
    static const struct { int secs, from, to, ac, deep, ver, tone; const wchar_t *t; } q[] = {
        { 1200, 40000, 30000, 0, 100, 12, TONE_DIM, L"20 min, 20% used, 30.0 W" },      /* too short */
        { 7200, 40000, 40000, 1, 100, 12, TONE_DIM, L"2 h, plugged in" },
        { 7200, 30000, 40000, 0, 950, 12, TONE_DIM, L"2 h" },                           /* it was charged meanwhile */
        { 7200, 0, 0, 0, 0, 0, TONE_DIM, L"2 h" },                                      /* an old Windows: neither energy nor depth */
        { 7200, 40000, 40000, 0, 0, 12, TONE_GOOD, L"2 h, 0% used, 0.0 W" },            /* a 0 for the depth is "not told" */
    };
    for (int i = 0; i < PH_ARRAY(q); i++) {
        sf_facts g = { 0 };
        nap(&g, 10 * 3600, q[i].secs, q[i].from, q[i].to, q[i].ac, 32, q[i].deep, q[i].ver);
        CHECK(g.n == 1 && sf_tone(&g.last) == q[i].tone && (q[i].tone != TONE_GOOD || g.last.deep == -1));
        sf_text(&g.last, b, 96); IS(b, q[i].t);
    }
    sf_facts g = { 0 };
    nap(&g, 9000, 40, 40000, 40000, 0, 32, 900, 12); CHECK(g.last.secs == 40);
    nap(&g, 8000, 6000, 40000, 39900, 0, 32, 900, 12); CHECK(g.last.secs == 6000);      /* a look at the clock is not the last sleep */
    nap(&g, 7000, 7000, 40000, 39900, 0, 32, 900, 12); CHECK(g.last.secs == 6000 && g.n == 3);

    printf("it hibernated\n");
    sf_facts h = { 0 };
    swprintf(x, 4096, HEAD L"<EventID>42</EventID><TimeCreated SystemTime='2026-12-23T08:00:04.5Z'/></System><EventData><Data Name='TargetState'>5</Data><Data Name='Reason'>6</Data></EventData></Event>");
    sf_event(&h, x);
    nap(&h, 8 * 3600, 3600, 40000, 39000, 0, 20, 900, 12);
    CHECK(h.last.hib && !h.woke[0].times); sf_text(&h.last, b, 96); IS(b, L"1 h, 2% used, then hibernated");
    nap(&h, 3600, 3600, 40000, 39000, 0, 32, 900, 12); CHECK(!h.cur.hib);

    printf("plugged in at one end\n");
    static const struct { int from, to, ac, reason; const wchar_t *t; int tone; } e2[] = {
        { 45000, 25000, 1, 5, L"8 h, 40% used, 2.5 W", TONE_BAD }, { 45000, 25000, 1, 32, L"8 h, 40% used, 2.5 W", TONE_BAD },
        { 45000, 45000, 1, 28, L"8 h, 0% used, 0.0 W", TONE_GOOD }, { 45000, 46000, 1, 5, L"8 h", TONE_DIM },
        { 45000, 45000, 0, 5, L"8 h, plugged in", TONE_DIM }, { 45000, 45000, 1, 1, L"8 h, plugged in", TONE_DIM },
        { 50000, 49700, 1, 1, L"8 h, plugged in", TONE_DIM }, { 50000, 49700, 0, 28, L"8 h, plugged in", TONE_DIM } };      /* it lost a little beside the charger */
    for (int i = 0; i < PH_ARRAY(e2); i++) {
        sf_facts k = { 0 };
        nap(&k, 9 * 3600, 8 * 3600, e2[i].from, e2[i].to, e2[i].ac, e2[i].reason, 950, 12);
        sf_text(&k.last, b, 96); IS(b, e2[i].t); CHECK(sf_tone(&k.last) == e2[i].tone && !k.worst.end == (e2[i].tone == TONE_DIM));
    }

    printf("an hour of download with the screen off is not the sleep\n");
    static const struct { const wchar_t *add; int deep; } e3[] = {
        { L"<Data Name='SleepDurationInUs'>1800000000</Data>", 960 }, { L"<Data Name='SleepDurationInUs'>1800000000</Data><Data Name='SleepSwDripsResidencyInUs'>900000000</Data>", 500 },
        { L"<Data Name='SleepDurationInUs'>1000000000</Data>", 1000 }, { L"<Data Name='SleepDurationInUs'>0</Data>", -1 }, { L"", 480 } };
    for (int i = 0; i < PH_ARRAY(e3); i++) {
        sf_facts k = { 0 };
        swprintf(x, 4096, HEAD L"<EventID>507</EventID><TimeCreated SystemTime='2026-12-23T08:00:04.5Z'/></System><EventData><Data Name='DripsResidencyInUs'>1728000000</Data>"
                 L"<Data Name='DurationInUs'>3600000000</Data><Data Name='Reason'>1</Data><Data Name='PowerStateAc'>false</Data>%ls</EventData></Event>", e3[i].add);
        sf_event(&k, x); CHECK(k.cur.deep == e3[i].deep && k.cur.secs == 3600);
    }

    printf("damaged and odd events\n");
    sf_facts z = { 0 };
    sf_event(&z, L""); sf_event(&z, L"<Event>"); sf_event(&z, L"<EventID>507"); sf_event(&z, L"<EventID>507</EventID>");
    sf_event(&z, HEAD L"<EventID>507</EventID><TimeCreated SystemTime='x'/>"); sf_event(&z, HEAD L"<EventID>506</EventID><TimeCreated SystemTime='2026-12-22T01:00:00Z'/>");
    CHECK(!z.n && !z.last.end);
    sf_reason(999, b, 96); IS(b, L"Windows, reason 999"); sf_reason(-1, b, 96); IS(b, L"Not known"); sf_reason(16777224, b, 96); IS(b, L"Windows Update");
    CHECK(sf_kind(1) == SK_USER && sf_kind(32) == SK_POINTER && sf_kind(36) == SK_PAD && sf_kind(16777217) == SK_NET && sf_kind(999) == SK_OTHER);

    printf("the old kind of sleep\n");
    sf_facts s = { 0 };
    sf_event(&s, L"<Event><System><Provider Name='Microsoft-Windows-Power-Troubleshooter'/><EventID>1</EventID><TimeCreated SystemTime='2026-12-23T08:00:00Z'/></System><EventData>"
                 L"<Data Name='SleepTime'>2026-12-22T22:00:00.1Z</Data><Data Name='WakeTime'>2026-12-23T07:59:58.9Z</Data><Data Name='WakeSourceType'>5</Data>"
                 L"<Data Name='WakeSourceText'>USB Root Hub (USB 3.0)</Data></EventData></Event>");
    CHECK(s.last.secs == 35998 && s.last.ac == -1); IS(s.last.by, L"USB Root Hub (USB 3.0)");
    sf_text(&s.last, b, 96); IS(b, L"9 h 59 min");
    s.last.ac = 0; s.last.used = 60; s.last.mw = 300; sf_text(&s.last, b, 96); IS(b, L"9 h 59 min, 6% used, 0.3 W"); CHECK(sf_tone(&s.last) == TONE_DIM);
    for (int i = 0; i < 3; i++) { static const int t[] = { 90, 36060, 260000 }; static const wchar_t *const w[] = { L"1 min", L"10 h", L"3 days" }; sf_len(t[i], b, 96); IS(b, w[i]); }
}

/* what the timer of the bag does with inputs at these seconds after waking, looking every five seconds: when it
   hibernates, 0 = somebody is there */
static int bag_ends(const int *at, int wait, int user, int *notes)
{
    sf_bag g = { 1000000, 1000000, 0, 0, 0 };
    uint64_t in = 0;
    int was = 0;
    *notes = 0;
    for (int s = 0; s < 3600; s += was == SB_NOTE ? 1 : 5) {
        while (*at >= 0 && *at <= s) in = g.woke + 1000 * (uint64_t)*at++;
        int r = sf_bag_tick(&g, g.woke + 1000 * (uint64_t)s, in, user >= 0 && s >= user, (uint64_t)wait * 1000);
        if (r == SB_USER) return 0;
        if (r == SB_GO) return s;
        *notes += r == SB_NOTE && was != SB_NOTE;
        was = r;
    }
    return -1;
}

static void test_bag(void)
{
    int k;
    printf("nobody there\n");
#define BAG(wait, user, ...) bag_ends((const int[]){ __VA_ARGS__, -1 }, wait, user, &k)
    CHECK(BAG(120, -1, 1) == 140 && k == 1);                    /* the press that woke it */
    CHECK(BAG(120, -1, 4) == 145);                              /* one brush: the count starts anew */
    CHECK(BAG(120, -1, 11, 12, 13, 14, 15, 16, 17, 18) == 160); /* ... and many of them at once */
    CHECK(BAG(120, -1, 4, 100) == 240);
    CHECK(BAG(120, -1, 4, 15, 26) == 0 && !k);                  /* somebody plays */
    CHECK(BAG(120, 30, -1) == 0);                               /* signed in */
    CHECK(BAG(300, -1, 1) == 320);                              /* a game that holds the screen on: later, not never */
    CHECK(BAG(300, -1, 310) == 630 && k == 2);                  /* a film: the notice is pressed away, and comes again */
    CHECK(BAG(15, -1, 1) == 35);                                /* the lid */
}

/* ---------- who asks ---------- */

static uint8_t buf[4096];
static size_t req(int i, size_t at, int type, const char *name, int bits, uint32_t tag)
{
    uint64_t o = at, sz = 40 + 2 * (name ? strlen(name) + 1 : 0), nm = name ? 40 : 0;
    uint32_t mask = 0x3F, ty = (uint32_t)type, one = 1;
    memcpy(buf + 8 + 8 * i, &o, 8);
    memset(buf + at, 0, 32 + sz);
    memcpy(buf + at, &mask, 4);
    for (int k = 0; k < 6; k++) if (bits >> k & 1) memcpy(buf + at + 4 + 4 * k, &one, 4);
    memcpy(buf + at + 32, &sz, 8); memcpy(buf + at + 40, &ty, 4); memcpy(buf + at + 48, &nm, 8); memcpy(buf + at + 60, &tag, 4);
    for (size_t k = 0; name && k < strlen(name); k++) { uint16_t c = (uint8_t)name[k]; memcpy(buf + at + 72 + 2 * k, &c, 2); }
    return (at + 32 + sz + 7) & ~(size_t)7;
}
static void head(uint64_t n) { memset(buf, 0, sizeof buf); memcpy(buf, &n, 8); }

static void test_requests(void)
{
    rq_ask a[8];
    printf("the kernel's list\n");
    head(6);
    size_t n = req(0, 56, 1, "\\Device\\HarddiskVolume3\\Program Files (x86)\\Steam\\steamwebhelper.exe", 1, 0);
    n = req(1, n, 0, "Realtek High Definition Audio", 2, 0);
    n = req(2, n, 2, "\\Device\\HarddiskVolume3\\Windows\\System32\\svchost.exe", 8, 77);
    n = req(3, n, 0, NULL, 2, 0);
    n = req(4, n, 1, "\\Device\\HarddiskVolume3\\x\\steamwebhelper.exe", 2, 0);
    n = req(5, n, 1, "C:\\idle.exe", 32, 0);
    memset(a, 0xA5, sizeof a);
    CHECK(rq_list(buf, sizeof buf, a, 8) == 4);
    IS(a[0].name, L"steamwebhelper.exe"); CHECK(a[0].type == RQ_PROCESS && a[0].bits == 3);         /* twice in the list, one row */
    IS(a[1].name, L"Realtek High Definition Audio"); CHECK(a[1].type == RQ_DRIVER && a[1].bits == 2);
    CHECK(a[2].type == RQ_SERVICE && a[2].bits == 8 && a[2].tag == 77); IS(a[3].name, RQ_LEGACY);
    CHECK(rq_list(buf, sizeof buf, a, 2) == 2);
    CHECK(rq_list(buf, n, a, 8) == 4 && rq_list(buf, n - 40, a, 8) == -1);                          /* cut off */
    for (size_t k = 0; k < n; k += 3) rq_list(buf, k, a, 8);
    uint64_t v = 60; memcpy(buf + 8, &v, 8); CHECK(rq_list(buf, sizeof buf, a, 8) == -1);           /* an odd offset */
    v = 1u << 30; memcpy(buf, &v, 8); CHECK(rq_list(buf, sizeof buf, a, 8) == -1);
    head(0); CHECK(rq_list(buf, sizeof buf, a, 8) == 0 && rq_list(buf, 4, a, 8) == -1);
    /* Windows 8.1 had five counters: everything after them lies four bytes off */
    head(1); req(0, 16, 1, "a.exe", 1, 0); memmove(buf + 16 + 24, buf + 16 + 28, 200); CHECK(rq_list(buf, sizeof buf, a, 8) == -1);
    /* a name that would be cut is another name: left out */
    char big[200]; memset(big, 'a', 199); big[199] = 0;
    head(1); req(0, 16, 0, big, 2, 0); CHECK(rq_list(buf, sizeof buf, a, 8) == 0);
    /* noise */
    srand(1);
    for (int k = 0; k < 20000; k++) { for (int i = 0; i < 160; i++) buf[i] = (uint8_t)(rand() & (i & 7 && k & 1 ? 0 : 255)); buf[1] = buf[2] = buf[3] = 0; rq_list(buf, 1 + (size_t)(rand() % 160), a, 8); }

    printf("what powercfg prints\n");
    const wchar_t *t = L"DISPLAY:\r\n[PROCESS] \\Device\\HarddiskVolume3\\Program Files (x86)\\Steam\\steamwebhelper.exe\r\nVideo Wake Lock\r\n\r\nSYSTEM:\r\n"
                       L"[DRIVER] Realtek High Definition Audio (HDAUDIO\\FUNC_01&VEN_10EC (x)\\4&2)\r\nAn audio stream is currently in use.\r\n[DRIVER] Legacy Kernel Caller\r\n"
                       L"\r\nAWAYMODE:\r\nNone.\r\n\r\nEXECUTION:\r\n[SERVICE] \\Device\\HarddiskVolume3\\Windows\\System32\\svchost.exe (wuauserv)\r\nHint:\r\n\r\nPERFBOOST:\r\n[PROCESS] \\Device\\x.exe\r\n";
    CHECK(rq_words(t, a, 8) == 4);
    IS(a[0].name, L"steamwebhelper.exe"); CHECK(a[0].bits == RQ_SCREEN); IS(a[1].name, L"Realtek High Definition Audio"); CHECK(a[1].bits == RQ_SYSTEM && !a[1].type);
    IS(a[2].name, RQ_LEGACY); IS(a[3].name, L"wuauserv"); CHECK(a[3].type == RQ_SERVICE && a[3].bits == RQ_RUN);
    CHECK(rq_words(L"ANZEIGE:\r\nKeine.\r\n\r\nSYSTEM:\r\nKeine.\r\n", a, 8) == 0);
    CHECK(rq_words(L"This command requires administrator privileges.\r\n", a, 8) == -1 && rq_words(L"", a, 8) == -1);
    CHECK(rq_words(L"SYSTEM:\r\n[TREIBER] x\r\n", a, 8) == -1);

    printf("what the scripts leave\n");
    CHECK(rq_junk(RQ_DRIVER, L"PCI\\VEN_1022&DEV_14E8\\3&11583659&0&00", 2) && rq_junk(RQ_SERVICE, L"BITS", 2) && rq_junk(RQ_PROCESS, L"explorer.exe", 8));
    int of[4] = { 0 };
    wchar_t nm[24];
    for (int i = 0; i < 200; i++) { swprintf(nm, 24, L"Svc%d", i); rq_tally(of, RQ_SERVICE, nm, 2); if (i < 19) rq_tally(of, RQ_PROCESS, L"a.exe", 8); }
    CHECK(of[RQ_SERVICE] == 200 && rq_script(of, RQ_SERVICE, L"BITS", 2) && !rq_script(of, RQ_SERVICE, L"BITS", 3));
    CHECK(!rq_script(of, RQ_PROCESS, L"mine.exe", 8) && !rq_script(of, RQ_DRIVER, L"PCI\\VEN\\1", 2));          /* few of a kind */
    rq_tally(of, RQ_PROCESS, L"b.exe", 8); CHECK(rq_script(of, RQ_PROCESS, L"mine.exe", 8));
    for (int i = 0; i < 20; i++) rq_tally(of, RQ_PROCESS, L"   c.exe", 8);
    CHECK(rq_script(of, RQ_PROCESS, L"   c.exe", 8) && !rq_script(of, RQ_PROCESS, L"mine.exe", 8));                 /* the bat's have spaces before them */
    CHECK(!rq_junk(RQ_DRIVER, L"Realtek High Definition Audio", 2) && !rq_junk(RQ_PROCESS, L"steamwebhelper.exe", 3) && !rq_junk(RQ_SERVICE, L"BITS", 3));
}

int main(void)
{
    test_facts();
    test_bag();
    test_requests();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
