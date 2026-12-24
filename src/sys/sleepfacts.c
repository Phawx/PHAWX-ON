#include "phawx.h"
#include "sleep.h"
#include <string.h>

/* What Windows' own log says about the sleeps of the last week: numbers, so the same in every
   language. Modern Standby writes Kernel-Power 506 when it begins and 507 when it ends, the old
   kind of sleep Power-Troubleshooter 1 after waking; Kernel-Power 42 says that it hibernates.
   Fields are looked up by name: newer versions of Windows only ever added some. */

/* the text of <Data Name='field'>, NULL = not there or empty */
static const wchar_t *data(const wchar_t *x, const wchar_t *field)
{
    size_t n = (size_t)lstrlenW(field);
    for (const wchar_t *p = x; (p = wcsstr(p, L"Name=")); p++) {
        wchar_t q = p[5];
        if ((q != L'\'' && q != L'"') || wcsncmp(p + 6, field, n) || p[6 + n] != q) continue;
        while (*p && *p != L'>') p++;
        return *p && p[-1] != L'/' && p[1] != L'<' ? p + 1 : NULL;
    }
    return NULL;
}

static int number(const wchar_t *p, uint64_t *v)
{
    uint64_t n = 0;
    if (!p) return 0;
    if (!wcsncmp(p, L"true", 4)) { *v = 1; return 1; }
    if (!wcsncmp(p, L"false", 5)) { *v = 0; return 1; }
    const wchar_t *s = p;
    for (; *p >= L'0' && *p <= L'9'; p++) n = n * 10 + (uint64_t)(*p - L'0');
    if (p == s || *p != L'<') return 0;
    *v = n;
    return 1;
}

int sf_num(const wchar_t *x, const wchar_t *field, uint64_t *v) { return number(data(x, field), v); }

int sf_str(const wchar_t *x, const wchar_t *field, wchar_t *b, int n)
{
    static const struct { const wchar_t *in; wchar_t out; } ent[] = { { L"&amp;", L'&' }, { L"&lt;", L'<' }, { L"&gt;", L'>' }, { L"&quot;", L'"' }, { L"&apos;", L'\'' } };
    const wchar_t *p = data(x, field);
    int k = 0;
    while (p && *p && *p != L'<' && k < n - 1) {
        int e = 0;
        while (e < PH_ARRAY(ent) && wcsncmp(p, ent[e].in, (size_t)lstrlenW(ent[e].in))) e++;
        b[k++] = e < PH_ARRAY(ent) ? ent[e].out : *p;
        p += e < PH_ARRAY(ent) ? lstrlenW(ent[e].in) : 1;
    }
    b[k] = 0;
    return k;
}

static int digits(const wchar_t *p, int n)
{
    int v = 0;
    for (; n--; p++) {
        if (*p < L'0' || *p > L'9') return -1;
        v = v * 10 + (*p - L'0');
    }
    return v;
}

int64_t sf_time(const wchar_t *p)
{
    int v[6];
    static const uint8_t at[6] = { 0, 5, 8, 11, 14, 17 };
    for (int i = 0; i < 19; i++) if (!p || !p[i]) return 0;
    for (int i = 0; i < 6; i++) if ((v[i] = digits(p + at[i], i ? 2 : 4)) < 0) return 0;
    if (v[0] < 1970 || v[1] < 1 || v[1] > 12) return 0;
    /* days since 1970 with March as the first month, so the leap day is the last */
    int y = v[0] - (v[1] <= 2), m = (v[1] + 9) % 12;
    int64_t d = (int64_t)y * 365 + y / 4 - y / 100 + y / 400 + (m * 153 + 2) / 5 + v[2] - 1 - 719468;
    return d * 86400 + v[3] * 3600 + v[4] * 60 + v[5];
}

static void take(sf_facts *f)
{
    sf_nap *p = &f->cur;
    if (!f->last.end || (f->last.secs < SF_SHORT && p->secs >= SF_SHORT)) f->last = *p;
    if (sf_kind(p->reason) != SK_USER && !p->hib && p->reason >= 0) {
        int i = 0;
        while (i < SF_WAKES && f->woke[i].times && f->woke[i].reason != p->reason) i++;
        if (i < SF_WAKES) { f->woke[i].reason = p->reason; f->woke[i].times++; }
    }
    if (p->mw >= 0 && p->secs >= SF_TELL && p->used * 3600ll / p->secs >= (f->worst.end ? f->worst.used * 3600ll / f->worst.secs : 0)) f->worst = *p;
    f->n++;
    f->open = 0;
}

/* "Plugged in" is told of the end only, and plugging the charger in is itself what ends many a night: before
   that it was the other way round. And what it lost it lost on battery; a full one loses a little beside the charger too. */
static void energy(sf_nap *p, int from, int to, int full)
{
    if (p->reason == 5 || p->reason == 28) p->ac = !p->ac;
    if (from > 0 && to >= 0 && from - to > full / 100) p->ac = 0;
    if (p->ac || from <= 0 || to < 0 || full <= 0 || from < to || from > full * 2 || p->secs <= 0) return;
    p->used = (int)((from - to) * 1000ll / full);
    p->mw = (int)((from - to) * 3600ll / p->secs);
}

int sf_event(sf_facts *f, const wchar_t *x)
{
    const wchar_t *p = wcsstr(x, L"<EventID"), *t = wcsstr(x, L"SystemTime=");
    uint64_t id, v, u, s;
    while (p && *p && *p != L'>') p++;
    if (!p || !*p || !number(p + 1, &id) || !t) return 0;
    int64_t at = sf_time(t + 12);
    if (id == 42) {
        if (sf_num(x, L"TargetState", &v) && v == 5) f->hib_at = at;
        return 0;
    }
    if (id == 507) {
        sf_nap *n = &f->cur;
        *n = (sf_nap){ .end = at, .used = -1, .mw = -1, .deep = -1, .reason = -1, .net = -1 };
        if (!sf_num(x, L"DurationInUs", &u) || !u || u > 90ull * 86400 * 1000000) { f->open = 0; return 0; }
        n->secs = (int64_t)(u / 1000000);
        n->ac = !sf_num(x, L"PowerStateAc", &v) || v;
        if (sf_num(x, L"Reason", &v) && v < 0x7FFFFFFF) n->reason = (int)v;
        if (sf_num(x, L"DisconnectedStandby", &v)) n->net = v != 0;
        /* AMD chips may write 0 here for "not told": that is no share of the time */
        if (!sf_num(x, L"DripsResidencyInUs", &v)) v = 0;
        /* since 2020 it tells the part with only the screen off from the sleep, for which Microsoft's marks are;
           none = it never slept. The newest version has the deep time of the sleep alone too */
        if (sf_num(x, L"SleepDurationInUs", &s) && s <= u) {
            u = s;
            if (!sf_num(x, L"SleepSwDripsResidencyInUs", &v) && v > u) v = u;
        }
        if (v && v <= u) n->deep = (int)(v * 1000 / u);
        n->hib = f->hib_at && f->hib_at >= at - 5 && f->hib_at - at < 300;
        f->left = sf_num(x, L"BatteryRemainingCapacityOnExit", &v) && v < 1000000 ? (int)v : -1;
        f->full = sf_num(x, L"BatteryFullChargeCapacityOnExit", &v) && v < 1000000 ? (int)v : -1;
        f->open = 1;
        return 0;
    }
    if (id == 506) {
        if (!f->open) return 0;
        if (sf_num(x, L"BatteryRemainingCapacityOnEnter", &v) && v < 1000000) energy(&f->cur, (int)v, f->left, f->full);
        take(f);
        return 0;
    }
    if (id == 1) {
        wchar_t a[40], b[40];
        sf_nap *n = &f->cur;
        *n = (sf_nap){ .used = -1, .mw = -1, .deep = -1, .reason = -1, .net = -1, .ac = -1 };
        if (!sf_str(x, L"SleepTime", a, 40) || !sf_str(x, L"WakeTime", b, 40)) return 0;
        n->end = sf_time(b);
        n->secs = n->end - sf_time(a);
        if (!n->end || n->secs <= 0 || n->secs > 90 * 86400) return 0;
        sf_str(x, L"WakeSourceText", n->by, PH_ARRAY(n->by));
        if (!n->by[0] && sf_num(x, L"WakeSourceType", &v) && v == 1) lstrcpyW(n->by, L"Power button");
        take(f);
    }
    return 0;
}

int sf_bag_tick(sf_bag *b, uint64_t now, uint64_t input, int user, uint64_t wait)
{
    if (user) return SB_USER;
    if (input > b->woke + SF_TOUCH_MS && input > b->from && input <= now) {
        uint64_t p = (input - b->woke) / SF_PIECE_MS;
        if (!b->pieces || p != b->piece) { b->piece = p; b->pieces++; }
        b->from = input;
        b->note = 0;
        if (b->pieces >= 3) return SB_USER;
    }
    if (!b->note && now - b->from >= wait) b->note = now;
    return !b->note ? SB_WAIT : now - b->note < SF_NOTE_MS ? SB_NOTE : SB_GO;
}

/* Microsoft's own marks for the sleep study: bad from 1 % of the battery an hour or with less than
   80 % of the time in the deepest state, good below a third of a percent and from 94 % on */
int sf_tone(const sf_nap *p)
{
    if (!p->end || p->secs < SF_TELL || p->ac == 1 || p->used < 0) return TONE_DIM;
    int64_t hour = p->used * 3600ll * 10 / p->secs;         /* hundredths of a percent */
    if (hour >= 100 || (p->deep >= 0 && p->deep < 800)) return TONE_BAD;
    return hour < 33 && (p->deep < 0 || p->deep >= 940) ? TONE_GOOD : TONE_DIM;
}

void sf_len(int64_t s, wchar_t *b, int n)
{
    int m = (int)(s / 60);
    if (m < 60) ph_swprintf(b, n, L"%d min", m);
    else if (m % 60 && m < 600) ph_swprintf(b, n, L"%d h %d min", m / 60, m % 60);
    else if (m < 48 * 60) ph_swprintf(b, n, L"%d h", (m + 30) / 60);
    else ph_swprintf(b, n, L"%d days", (m + 720) / 1440);
}

void sf_text(const sf_nap *p, wchar_t *b, int n)
{
    wchar_t w[40];
    sf_len(p->secs, b, n);
    int l = lstrlenW(b);
    if (p->ac == 1) lstrcpyW(w, L", plugged in");
    else if (p->used < 0) w[0] = 0;
    else if (p->used < 100 && p->used % 10) ph_swprintf(w, 40, L", %d.%d%% used", p->used / 10, p->used % 10);
    else ph_swprintf(w, 40, L", %d%% used", (p->used + 5) / 10);
    lstrcpynW(b + l, w, n - l);
    l = lstrlenW(b);
    if (p->hib) lstrcpynW(b + l, L", then hibernated", n - l);
    else if (p->used >= 0 && p->ac != 1) ph_swprintf(b + l, n - l, L", %d.%d W", p->mw / 1000, p->mw % 1000 / 100);
}

/* Microsoft's list of reasons, "Modern standby SleepStudy" */
static const struct { uint32_t r; uint8_t kind; const wchar_t *t; } why[] = {
    { 1, SK_USER, L"Power button" }, { 4, SK_OTHER, L"A key or another input" }, { 5, SK_USER, L"Charger" }, { 28, SK_USER, L"Charger" },
    { 14, SK_USER, L"Sleep button" }, { 15, SK_USER, L"Lid" }, { 16, SK_OTHER, L"Battery reading" }, { 49, SK_OTHER, L"Battery reading" },
    { 20, SK_USER, L"Hibernation or shutdown" }, { 21, SK_OTHER, L"Windows' sleep timer" }, { 23, SK_OTHER, L"Heat" }, { 27, SK_OTHER, L"Windows" },
    { 31, SK_KEYS, L"Keyboard" }, { 32, SK_POINTER, L"Mouse" }, { 33, SK_POINTER, L"Touchpad" }, { 34, SK_OTHER, L"Pen" },
    { 36, SK_PAD, L"Controller or other input" }, { 37, SK_USER, L"You were there" }, { 40, SK_OTHER, L"Windows" }, { 41, SK_OTHER, L"Windows" },
    { 42, SK_OTHER, L"Windows" }, { 43, SK_OTHER, L"Windows" }, { 44, SK_USER, L"Fingerprint" }, { 45, SK_OTHER, L"A device that was reset" },
    { 52, SK_USER, L"Presence sensor" }, { 53, SK_OTHER, L"Battery almost empty" }, { 54, SK_POINTER, L"Touch" },
    { 55, SK_OTHER, L"Windows, for the battery" }, { 56, SK_OTHER, L"Windows, for the battery" }, { 57, SK_OTHER, L"Windows, for the battery" },
    { 16777217, SK_NET, L"Network" }, { 16777220, SK_OTHER, L"Maintenance" }, { 16777224, SK_OTHER, L"Windows Update" },
    { 16777225, SK_NET, L"Wake on LAN" },
};

int sf_kind(int r)
{
    for (int i = 0; i < PH_ARRAY(why); i++) if (why[i].r == (uint32_t)r) return why[i].kind;
    return SK_OTHER;
}

void sf_reason(int r, wchar_t *b, int n)
{
    for (int i = 0; i < PH_ARRAY(why); i++) if (why[i].r == (uint32_t)r) { lstrcpynW(b, why[i].t, n); return; }
    if (r < 0) lstrcpynW(b, L"Not known", n);
    else ph_swprintf(b, n, L"Windows, reason %d", r);
}
