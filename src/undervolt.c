#include "phawx.h"

/* Undervolts of every backend in one place, because what goes wrong with them goes wrong
   the same way: Windows freezes or restarts, and a program that sets the value again at the
   next start would do it once more, and again.

   So the values in force are in the journal (restore.c), on disk before the hardware gets
   them. One entry outlives a restart of Windows and one does not. A clean exit removes both.
   Only the first one there at a start: Windows went down with an undervolt in force. It may
   have been something else, a flat battery for one, so nothing is thrown away: the values
   stay in the rows but reach the hardware only once the user says so.

   Too little voltage for a GPU mostly ends in a restart of the graphics driver alone, which
   drops the value. Where the hardware tells, that counts the same, for that one row.

   A row that is off after such a failure tests nothing, whatever it is set to. So until it is
   allowed again it only goes back, never deeper and never as deep as what is blamed.

   Before that, Windows often writes corrected errors of the cores, or the driver's reset, into its log.
   One such sign turns off what may have caused it (uvlog.c looks).

   How much a chip takes belongs to the chip, so the rows are the same for every game. */

#define MAX_UV 32
#define JNAME L"Undervolt"
#define JTRY  L"UndervoltTest"

typedef struct { char key[24]; int32_t v; } entry;

static ph_uv *list[MAX_UV];
static int n_uv, waiting;                       /* 1 Windows went down, 2 Phawx ON ended while it cycled the clocks */
static entry noted[MAX_UV];
static int n_noted;
static entry kept[MAX_UV];                      /* an ended run's, where nobody could put them back */
static int n_kept;
static CRITICAL_SECTION cs;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK cs_init(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&cs);
    return TRUE;
}
static void LK(void) { InitOnceExecuteOnce(&once, cs_init, NULL, NULL); ph_lock(&cs); }
static void UL(void) { LeaveCriticalSection(&cs); }

static const wchar_t ask_text[] =
    L"Less voltage at the same clock saves power. Too little of it freezes or restarts the PC, now or hours later, "
    L"and work that is not saved is lost. It goes down one small step at a time, and each has to be kept. After such a "
    L"restart Phawx ON leaves undervolts off until you turn them on again.";

int uv_count(void) { return n_uv; }
ph_uv *uv_at(int i) { return i >= 0 && i < n_uv ? list[i] : NULL; }
int uv_waiting(void) { return waiting; }

/* off since Windows went down with it. One that the user has set anew since then is not (ok). A row
   whose hardware was not there when the others were allowed again still has its own mark (down). */
static int waits(const ph_uv *u) { return !u->ok && (waiting || u->down); }

static int side(const ph_uv *u) { return u->deepest < 0 ? -1 : 1; }

/* the value a failure is blamed on, 0 = none */
static int blamed(const ph_uv *u) { return u->bad ? u->why == UB_OTHER ? 0 : u->bad : u->ok ? 0 : u->down; }

int uv_any(void)
{
    for (int i = 0; i < n_uv; i++) if (list[i]->now != list[i]->orig) return 1;
    return 0;
}

/* ---------- what is remembered per row ---------- */

static int get(const char *what, const char *key)
{
    char k[48];
    ph_snprintf(k, sizeof k, "%s%s", what, key);
    return cfg_get_int("global", k, 0);
}

static void set(const char *what, const char *key, int v)
{
    char k[48];
    ph_snprintf(k, sizeof k, "%s%s", what, key);
    if (v) cfg_set_int("global", k, v);
    else cfg_set_str("global", k, NULL);
}

/* the journal with u at v and the others as they are */
static void note(const ph_uv *u, int v)
{
    entry e[MAX_UV];
    int n = 0;
    memset(e, 0, sizeof e);
    for (int i = 0; i < n_uv; i++) {
        int x = list[i] == u ? v : list[i]->now;
        if (x == list[i]->orig) continue;
        lstrcpynA(e[n].key, list[i]->key, (int)sizeof e[n].key);
        e[n++].v = x;
    }
    for (int i = 0; i < n_kept && n < MAX_UV; i++) e[n++] = kept[i];
    if (n == n_noted && !memcmp(e, noted, sizeof e)) return;
    memcpy(noted, e, sizeof e);
    n_noted = n;
    DWORD one = 1;
    /* gone: first the one that outlives a restart. Set: the other way round. */
    if (n) jr_put(JR_BOOT, JNAME, &one, sizeof one);
    jr_put(JR_ANY, JNAME, e, (DWORD)(n * (int)sizeof e[0]));
    if (!n) jr_put(JR_BOOT, JNAME, NULL, 0);
    jr_flush();
}

int uv_put(ph_uv *u, int v)
{
    LK();
    if (v != u->orig) note(u, v);
    int r = u->put(u, v);
    if (!r) { u->now = v; u->slept = 0; }
    else if (r > 0) u->row.flags |= CF_HIDDEN;      /* the firmware locks it */
    note(u, u->now);
    UL();
    uv_log_watch(uv_any());
    return r ? -1 : 0;
}

/* ---------- one that failed ---------- */

static ph_ctl wait_row;
static void offer_show(void);
static void offer_check(const ph_uv *u, int v);

static void wait_show(void)
{
    int any = waiting, down = waiting == 1, driver = 0, test = 0, other = 0, ended = waiting == 2, errors = 0;
    for (int i = 0; i < n_uv; i++) {
        const ph_uv *u = list[i];
        if (u->bad) { any = 1; driver |= u->why == UB_DRIVER; test |= u->why == UB_DOWN; other |= u->why == UB_OTHER;
                      ended |= u->why == UB_ENDED; errors |= u->why == UB_ERRORS; }
        else if (u->down) any = down = 1;
    }
    if (any) wait_row.flags &= (uint16_t)~CF_HIDDEN;
    else wait_row.flags |= CF_HIDDEN;
    wait_row.desc =
        down ? L"Windows went down while an undervolt was in use, so the ones set then are off now. If that was not a flat battery, "
               L"set a smaller undervolt on the CPU and GPU pages first. Use the ones that are set there now?" :
        driver ? L"The graphics driver was reset while the GPU was undervolted, so that undervolt is off now. Set a smaller one on "
                 L"the GPU page first. Use the one that is set there now?" :
        test ? L"Windows went down in the undervolt test, and yours is deeper than what held there, so it is off now. Set a smaller "
               L"one first. Use the one that is set there now?" :
        ended ? L"Phawx ON ended in the middle of an undervolt test. Too little voltage can do that, so it is off now. Set a smaller "
                L"one first. Use the one that is set there now?" :
        errors ? L"Windows logged hardware errors of the processor while it was undervolted. That is what comes before a freeze, so the "
                 L"undervolt is off now. Set a smaller one first. Use the one that is set there now?" :
        other ? L"The GPU undervolt was taken away, by another tuning program or because the graphics driver was reset. If the screen went "
                L"black for a moment, set a smaller one on the GPU page first. Use the one that is set there now?" :
        L"An undervolt failed its test, so it is off now. Set a smaller one first. Use the one that is set there now?";
}

static void bad_set(ph_uv *u, int why, int v)
{
    if (v && why != UB_OTHER) offer_check(u, v);
    u->why = why;
    u->bad = v;
    set("uv.bad.", u->key, v);
    set("uv.why.", u->key, why);
    cfg_mark_dirty();
    wait_show();
    offer_show();
}

/* The marks are written at once and the rows a little later. Should the program end in between, the next
   start must not find the old value without its mark. */
static void settle(const ph_uv *u, int v)
{
    if ((cfg_get_int("global", u->key, u->orig) - v) * side(u) > 0) cfg_set_int("global", u->key, v);
}

/* A search saw bad fail after good had held: a value of the user's own that is deeper than good
   goes no further, whether or not it ever failed by itself. */
int uv_proved(ph_uv *u, int good, int bad)
{
    if (!bad || !u->row.active || (u->row.val - good) * side(u) <= 0) return 0;
    ph_log("undervolt: %s at %d is deeper than %d, the last that held", u->key, (int)u->row.val, good);
    bad_set(u, UB_TEST, bad);
    return 1;
}

void uv_fail(ph_uv *u, int why)
{
    int v = u->now;
    if (v == u->orig) return;
    ph_log("undervolt: %s failed at %d: %s", u->key, v, why == UB_ERRORS ? "Windows logged hardware errors" : why == UB_OTHER ? "something has taken it away" : why == UB_DRIVER ? "the graphics driver was reset" : "a wrong result in the test");
    uv_put(u, u->orig);
    if (u->row.active) bad_set(u, why, v);
}

static int reset_now;           /* a driver reset ends what is on trial */

static void after_fail(const wchar_t *t)
{
    /* the value from before a trial comes back to its row, not to the hardware */
    if (ui_mode_trial()) { reset_now = 1; ui_mode_revert(); reset_now = 0; }
    ui_toast(t);
    ui_refresh();
}

/* Errors of the cores are blamed on the undervolts of the CPU, or the iGPU's where that is the only one. A
   graphics driver that was reset, on an iGPU's: a card's driver says so itself (gone). */
void uv_logged(int bits)
{
    int n = 0;
    if (testclk_running() && !testclk_cycling()) return;
    for (int cpu = 1; cpu >= 0 && (bits & UL_CPU_ERR) && !n; cpu--)
        for (int i = 0; i < n_uv; i++) {
            ph_uv *u = list[i];
            if (u->now != u->orig && (cpu ? u->load != UL_GPU : u->igpu)) { uv_fail(u, UB_ERRORS); n++; }
        }
    if (n) after_fail(L"Windows logged hardware errors. Undervolt off");
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        if (!(bits & (UL_RESET | (u->vendor == 0x1002 ? UL_AMD : UL_INTEL)))) continue;
        if (u->load != UL_GPU || !u->igpu || u->gone || u->now == u->orig) continue;
        uv_fail(u, UB_DRIVER);
        after_fail(L"Graphics driver reset. The GPU undervolt is off");
    }
}

void uv_check(void)
{
    if (testclk_running() && !testclk_cycling()) return;    /* it looks for itself */
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        int how = !u->gone || u->now == u->orig || u->slept ? 0 : u->gone(u);
        if (how < 1) continue;
        uv_fail(u, how == 1 ? UB_DRIVER : UB_OTHER);
        after_fail(how == 1 ? L"Graphics driver reset. The GPU undervolt is off" : L"Another program or a driver reset ended the undervolt");
    }
}

void uv_slept(void)
{
    for (int i = 0; i < n_uv; i++) list[i]->slept = 1;
    uv_log_watch(uv_any() ? 2 : 0);                 /* what drivers write while they go to sleep or wake up is no sign either */
}

/* ---------- the rows ---------- */

static ph_uv *of(const ph_ctl *c)
{
    for (int i = 0; i < n_uv; i++) if (&list[i]->row == c) return list[i];
    return NULL;
}
int uv_is(const ph_ctl *c) { return of(c) != NULL; }

/* not while the row is off: v is as deep as what is blamed, or a step deeper that nothing would test */
static int refused(const ph_uv *u, int v)
{
    const ph_ctl *c = &u->row;
    int s = side(u), b = blamed(u);
    if (b && (v - b) * s >= 0) return 1;
    return waits(u) && (v - (c->active ? c->val : u->orig)) * s > 0;
}

static int row_set(ph_ctl *c, int32_t v)
{
    ph_uv *u = c->ctx;
    int had = u->bad, same = c->active && c->val == v;
    if (reset_now && u->bad) return 0;
    uv_check();
    if (!same) u->merged = 0;
    if (!u->bad && !waits(u)) return uv_put(u, v);
    if (same) return 0;                             /* only the user brings it back */
    if (refused(u, v)) {
        wchar_t t[24], m[96];
        if (u->bad && !had) return -1;              /* uv_check has said why */
        uv_text(u, blamed(u), t, PH_ARRAY(t));
        if (waits(u)) lstrcpynW(m, L"Off: see Use undervolts again on Quick", PH_ARRAY(m));
        else ph_swprintf(m, PH_ARRAY(m), L"%s failed. Set a smaller one", t);
        ui_toast(m);
        return -1;
    }
    if (waits(u) || !had) return 0;                 /* also what a trial goes back to when the reset is only seen now */
    settle(u, v);
    bad_set(u, 0, 0);
    return uv_put(u, v);
}

static void row_release(ph_ctl *c)
{
    ph_uv *u = c->ctx;
    u->merged = 0;
    if (u->bad) { settle(u, u->orig); bad_set(u, 0, 0); }
    if (u->now != u->orig && uv_put(u, u->orig)) c->flags |= CF_KEPT;
}

void uv_text(const ph_uv *u, int v, wchar_t *b, int n)
{
    if (!v) lstrcpynW(b, u->zero ? u->zero : L"None", n);
    else ph_swprintf(b, n, u->unit ? L"%s%d %s" : L"%s%d", v > 0 ? L"+" : L"\x2212", v > 0 ? v : -v, u->unit);
}

static void row_fmt(const ph_ctl *c, int32_t v, wchar_t *b, int n) { uv_text(c->ctx, v, b, n); }

static int row_sub(const ph_ctl *c, wchar_t *b, int n)
{
    const ph_uv *u = c->ctx;
    wchar_t t[24];
    uv_text(u, u->bad ? u->bad : u->down, t, PH_ARRAY(t));
    if (c->active && (waits(u) || u->bad)) {
        if (u->bad) ph_swprintf(b, n, u->why == UB_DRIVER ? L"Off: the graphics driver was reset at %s" : u->why == UB_OTHER ?
                                L"Off: driver reset or another program (%s)" : u->why == UB_DOWN ?
                                L"Off: Windows went down at %s" : u->why == UB_ENDED ? L"Off: Phawx ON ended while testing %s" :
                                u->why == UB_ERRORS ? L"Off: hardware errors in Windows' log at %s" : L"Off: %s failed the test", t);
        else if (u->down) ph_swprintf(b, n, L"Not in use: Windows went down at %s", t);
        else lstrcpynW(b, L"Not in use until you allow it on Quick", n);
        return TONE_BAD;
    }
    if (u->merged == 2) {
        uv_text(u, u->before, t, PH_ARRAY(t));
        ph_swprintf(b, n, L"Off: it was not set everywhere. It was %s", t);
        return TONE_BAD;
    }
    if (u->merged) { lstrcpynW(b, L"Now one for all games: the smallest", n); return TONE_DIM; }
    if (u->none) { lstrcpynW(b, L"No effect was seen: the chip may ignore it", n); return TONE_DIM; }
    lstrcpynW(b, u->sub ? u->sub : u->deepest > 0 ? L"Saves power together with a max GPU clock" : L"Further left is less voltage", n);
    return TONE_DIM;
}

void uv_register(ph_uv *u)
{
    int at = 0;
    while (at < n_uv && list[at] != u) at++;
    if (at >= MAX_UV) return;
    u->now = u->orig;
    u->slept = 0;
    u->bad = get("uv.bad.", u->key);
    u->why = get("uv.why.", u->key);
    u->down = get("uv.down.", u->key);
    u->ok = get("uv.ok.", u->key) != 0;
    u->none = get("uv.none.", u->key);
    u->merged = 0;
    ph_ctl *c = &u->row;
    int lo = u->deepest < 0 ? u->deepest : 0, hi = u->deepest > 0 ? u->deepest : 0;
    *c = (ph_ctl){
        .key = u->key, .label = u->label, .type = CT_SLIDER, .page = (uint8_t)u->page, .order = (int16_t)u->order,
        .flags = (uint16_t)(CF_OPTIONAL | CF_REAPPLY | u->flags), .min = lo, .max = hi, .step = u->step,
        .def = PH_CLAMP(u->orig, lo, hi), .unit = u->unit, .desc = u->desc ? u->desc : ask_text, .set = row_set, .fmt = row_fmt,
        .sub = row_sub, .release = row_release, .ctx = u
    };
    list[at] = u;
    if (at == n_uv) n_uv++;
    ph_register_ctl(c);
}

/* ---------- a change in the menu ---------- */

int uv_ask(const ph_ctl *c, int32_t *v)
{
    const ph_uv *u = of(c);
    if (!u || refused(u, *v)) return UVA_NO;        /* row_set says no, and why */
    int s = u->deepest < 0 ? -1 : 1, base = c->active ? c->val : u->orig, end = base + s * u->stage;
    if ((*v - base) * s <= 0) return UVA_NO;
    int deep = (*v - end) * s > 0;
    if (deep) *v = end;
    return deep || ((base - u->orig) * s <= 0 && !get("ask.", u->key)) ? UVA_ASK : UVA_TRY;
}

void uv_ask_yes(const ph_ctl *c) { if (uv_is(c)) set("ask.", c->key, 1); }

void uv_forget(void)
{
    for (int i = 0; i < n_uv; i++) { set("ask.", list[i]->key, 0); uv_no_effect(list[i], 0); }
    cfg_del_like("global", "uv.fail.");
    uv_offer(NULL, 0, 0, 0, 0, 0, 0, 0);
    uv_allow();
}

/* ---------- tests ----------
   testclk.c goes down step by step until something fails. What it tries is on disk first: if
   that takes Windows down, the next start knows, blames that value alone and offers the last
   one that held, with room to spare. */

void uv_note_try(const uv_trying *t)
{
    jr_put(JR_ANY, JTRY, t, t ? sizeof *t : 0);
    if (t) jr_flush();
}

void uv_hold(int on)
{
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        if (on) { if (u->now != u->orig) uv_put(u, u->orig); }
        else if (u->row.active && !waits(u) && !u->bad && !(u->row.flags & CF_HIDDEN)) u->row.failed = uv_put(u, u->row.val) != 0;
    }
    if (!on) uv_log_watch(uv_any() ? 2 : 0);
}

/* back from the deepest value that held by a stage, or a quarter of the way where that is more */
int uv_pick(const ph_uv *u, int good)
{
    int s = u->deepest < 0 ? -1 : 1, d = (good - u->orig) * s, room = d / 4 > u->stage ? d / 4 : u->stage;
    int at = u->orig * s + d - room;
    return d <= room ? u->orig : s * (at / u->step * u->step);
}

/* nothing waits any more, but for rows that are not here now: their own mark stays */
static void wait_over(void)
{
    if (waiting) { cfg_set_int("global", "uv.wait", 0); cfg_set_str("global", "uv.at", NULL); }
    waiting = 0;
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        if (u->down) set("uv.down.", u->key, 0);
        if (u->ok) set("uv.ok.", u->key, 0);
        u->down = u->ok = 0;
    }
    wait_show();
    cfg_mark_dirty();
}

static ph_uv *offered;
static int offer_v;
static wchar_t offer_name[64], offer_sub_t[96];

static ph_ctl offer_row;

/* The yes is for this value on this row: whatever else is off stays off. */
static int offer_set(ph_ctl *c, int32_t v)
{
    (void)v;
    ph_uv *u = offered;
    int to = offer_v, others = 0;
    c->flags |= CF_HIDDEN;
    if (!u) return 0;
    ph_uv was = *u;
    uv_offer(NULL, 0, 0, 0, 0, 0, 0, 0);
    u->bad = u->down = 0;
    u->ok = waiting != 0;
    int r = ph_ctl_apply(&u->row, to);
    if (r) { u->bad = was.bad; u->down = was.down; u->ok = was.ok; return r; }
    settle(u, to);
    uv_ask_yes(&u->row);
    set("uv.ok.", u->key, u->ok);
    set("uv.down.", u->key, 0);
    bad_set(u, 0, 0);
    for (int i = 0; i < n_uv; i++) others |= list[i] != u && list[i]->row.active && !(list[i]->row.flags & CF_HIDDEN) && waits(list[i]);
    if (waiting && !others) wait_over();
    return r;
}

int uv_take(void) { return offer_set(&offer_row, 1); }

static int offer_sub(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, offer_sub_t, n); return TONE_DIM; }

static ph_ctl offer_row = {
    .key = "uv.offer", .label = offer_name, .type = CT_ACTION, .page = PG_QUICK, .order = 9, .set = offer_set, .sub = offer_sub,
    .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN,
    .desc = L"The undervolt test found this value: every step down to it and beyond held, and this keeps a distance from the last one. A game "
            L"can still ask more of the PC than the test. If it freezes or restarts, undervolts stay off until you allow them again."
};

/* "key value held failed MHz how mW all"; the value is 0 where the test was cut short and it is still to be worked out.
   all: 0 only the short test was done, 1 the whole, 2 the whole was begun and took the PC or the program down */
enum { F_V, F_GOOD, F_BAD, F_MHZ, F_HOW, F_MW, F_ALL, F_N };

static void numbers(const char *p, int *x, int n)
{
    for (int i = 0; i < n; i++) {
        while (*p == ' ') p++;
        int neg = *p == '-';
        for (x[i] = 0, p += neg; *p >= '0' && *p <= '9'; p++) x[i] = x[i] * 10 + *p - '0';
        if (neg) x[i] = -x[i];
    }
}

static ph_uv *found_read(int x[F_N])
{
    char t[96], k[24] = "", *p = t;
    if (!cfg_get_str("global", "uv.found", t, sizeof t)) return NULL;
    for (int i = 0; *p && *p != ' ' && i < (int)sizeof k - 1; i++) k[i] = *p++;
    numbers(p, x, F_N);
    for (int i = 0; i < n_uv; i++) if (!strcmp(list[i]->key, k)) return list[i];
    return NULL;
}

/* The least deep value of a row that has gone wrong in a test, as "value MHz how all". It stays when an offer is
   taken, replaced or dropped: what froze the PC once is not tried again. */
enum { L_V, L_MHZ, L_HOW, L_ALL, L_N };

static void fail_read(const char *key, int x[L_N])
{
    char k[48], t[48];
    memset(x, 0, L_N * sizeof *x);
    ph_snprintf(k, sizeof k, "uv.fail.%s", key);
    if (cfg_get_str("global", k, t, sizeof t)) numbers(t, x, L_N);
}

static void fail_note(const char *key, int v, int mhz, int how, int all)
{
    int x[L_N];
    char k[48], t[48];
    fail_read(key, x);
    if (!v || (x[L_V] && (v < 0 ? v <= x[L_V] : v >= x[L_V]))) return;
    ph_snprintf(k, sizeof k, "uv.fail.%s", key);
    ph_snprintf(t, sizeof t, "%d %d %d %d", v, mhz, how, all);
    cfg_set_str("global", k, t);
}

/* v has gone wrong: an offer from before that does not keep its distance from v any more is none */
static void offer_check(const ph_uv *u, int v)
{
    int x[F_N];
    if (found_read(x) == u && x[F_V] && (x[F_V] - uv_pick(u, v - side(u) * u->step)) * side(u) > 0) uv_offer(u, u->orig, 0, 0, 0, 0, 0, 0);
}

void uv_failed(const ph_uv *u, int v, int mhz, int how)
{
    fail_note(u->key, v, mhz, how, 0);
    offer_check(u, v);
}

int uv_failed_at(const ph_uv *u, int *mhz, int *how, int *all)
{
    int x[L_N], own = u->why == UB_OTHER ? 0 : u->bad;
    fail_read(u->key, x);
    if (own && (!x[L_V] || (x[L_V] - own) * side(u) > 0)) { x[L_V] = own; x[L_MHZ] = x[L_ALL] = 0; x[L_HOW] = UH_CUT; }
    *mhz = x[L_MHZ]; *how = x[L_HOW]; *all = x[L_ALL] == 2;
    return x[L_V];
}

void uv_where(int how, int mhz, wchar_t *b, int n)
{
    static const wchar_t *const t[] = { [UH_LIGHT] = L" at light load", [UH_JUMP] = L" when the clock jumped", [UH_IDLE] = L" when idle",
        [UH_MEM] = L" at memory load", [UH_BOTH] = L" with CPU and GPU busy", [UH_LOG] = L": errors in Windows' log" };
    b[0] = 0;
    if (how == UH_FULL && mhz > 0) ph_swprintf(b, n, L" at %d MHz", mhz);
    else if (how > 0 && how < PH_ARRAY(t)) lstrcpynW(b, t[how], n);
}

static void offer_show(void)
{
    int x[F_N];
    wchar_t a[24], b[24], w[40];
    offer_row.flags |= CF_HIDDEN;
    if (!(offered = found_read(x))) return;
    int v = x[F_V];
    if (!v || v < offered->row.min || v > offered->row.max) { offered = NULL; return; }
    offer_v = v;
    uv_text(offered, v, a, PH_ARRAY(a));
    ph_swprintf(offer_name, PH_ARRAY(offer_name), L"Use %s for the %s", a, offered->load == UL_GPU ? L"GPU" : offered->load == UL_MEM ? L"system agent" : L"CPU");
    uv_text(offered, x[F_GOOD], a, PH_ARRAY(a));
    uv_text(offered, x[F_BAD], b, PH_ARRAY(b));
    uv_where(x[F_HOW], x[F_MHZ], w, PH_ARRAY(w));
    if (x[F_HOW] == UH_CUT) ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"%s held so far, the search was cut short", a);
    else if (x[F_BAD] && !x[F_ALL]) ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"%s held the short test, %s failed", a, b);
    else if (x[F_BAD]) ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"%s held, %s failed%s", a, b, w);
    else if (x[F_MW] >= 100) ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"%s held. Saved %d.%d W in the test", a, x[F_MW] / 1000, x[F_MW] / 100 % 10);
    else ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"Undervolt test: %s held", a);
    offer_row.flags &= (uint16_t)~CF_HIDDEN;
}

void uv_offer(const ph_uv *u, int v, int good, int bad, int mhz, int how, int mw, int all)
{
    char t[96];
    int x[F_N];
    if (u && v == u->orig && found_read(x) != u) return;            /* the one there is another row's */
    if (u && v != u->orig) ph_snprintf(t, sizeof t, "%s %d %d %d %d %d %d %d", u->key, v, good, bad, mhz, how, mw, all);
    cfg_set_str("global", "uv.found", u && v != u->orig ? t : NULL);
    offer_show();
}

void uv_no_effect(ph_uv *u, int none)
{
    if (u->none != none) set("uv.none.", u->key, none);
    u->none = none;
}

/* One line below Power use, for whoever plays with AutoTDP: only while no undervolt is in use or on offer, and
   there is one that nobody has tried yet or that was not seen to be ignored. */
static int get_hint(ph_ctl *c, int32_t *o) { (void)c; *o = TONE_DIM; return 0; }
static void fmt_hint(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; (void)v; lstrcpynW(b, L"An undervolt may lower this. See the CPU page", n); }
static ph_ctl hint_row = { .label = L"Undervolt", .type = CT_STATUS, .page = PG_QUICK, .order = 6, .flags = CF_NOSAVE | CF_HIDDEN, .get = get_hint, .fmt = fmt_hint };

void uv_hint_show(void)
{
    int can = 0, used = waiting || offered;
    for (int i = 0; i < n_uv; i++) {
        const ph_uv *u = list[i];
        if (u->row.flags & CF_HIDDEN) continue;
        used |= u->row.active || u->bad || u->down;
        can |= !u->none && !u->core && u->load != UL_MEM;
    }
    if (can && !used && autotdp_running()) hint_row.flags &= (uint16_t)~CF_HIDDEN;
    else hint_row.flags |= CF_HIDDEN;
}

/* ---------- a start after Windows went down ----------
   Or after Phawx ON alone did, in the middle of a test: a core with too little voltage can end a program as well
   as Windows. A test that ends in order takes its note away, so whatever is still there has failed. */

void uv_start(void)
{
    entry e[MAX_UV];
    uv_trying t;
    DWORD one = 0;
    int n = jr_get(JR_ANY, JNAME, e, sizeof e) / (int)sizeof e[0], down = n > 0 && !jr_get(JR_BOOT, JNAME, &one, sizeof one);
    memset(&t, 0, sizeof t);
    int trying = jr_get(JR_ANY, JTRY, &t, sizeof t) >= (int)offsetof(uv_trying, how);      /* 1.8.0 had no `how` */
    if (trying) {
        t.key[sizeof t.key - 1] = 0;
        ph_log("undervolt: %s during the test of %s at %d, %d MHz (%d)", down ? "Windows went down" : "ended", t.key, (int)t.v, (int)t.mhz, (int)t.how);
        if (t.find == UT_FIND) {
            char s[96];
            ph_snprintf(s, sizeof s, "%s 0 %d %d %d %d 0 %d", t.key, (int)t.good, (int)t.v, (int)t.mhz, (int)t.how, t.all ? 2 : 0);
            cfg_set_str("global", "uv.found", s);
        }
        if (t.find != UT_CYCLE) fail_note(t.key, t.v, t.mhz, t.how, t.all ? 2 : 0);
        uv_note_try(NULL);
    }
    if (trying && t.find == UT_CYCLE) {
        /* all that were in use are off until the user says so, however it ended */
        cfg_set_int("global", "uv.at", t.mhz);
        if (!down) { cfg_set_int("global", "uv.wait", 2); cfg_del_like("global", "uv.ok."); }
    } else if (trying && !down && t.find == UT_TEST && t.v) {
        set("uv.bad.", t.key, t.v);
        set("uv.why.", t.key, UB_ENDED);
    } else if (trying && t.find == UT_FIND) {
        /* the search had all the others off. The user's own value for this one is good only as far as
           the search has seen one hold */
        int s = t.v < 0 ? -1 : 1, others = 0;
        if ((cfg_get_int("global", t.key, 0) - (int)t.good) * s > 0) { set("uv.bad.", t.key, t.v); set("uv.why.", t.key, down ? UB_DOWN : UB_ENDED); }
        for (int i = 0; i < n; i++) { e[i].key[sizeof e[i].key - 1] = 0; others |= strcmp(e[i].key, t.key) != 0; }
        down = down && others;
    }
    if (trying && !down) cfg_save();
    if (down) {
        if (!trying || t.find != UT_CYCLE) cfg_set_str("global", "uv.at", NULL);
        cfg_set_int("global", "uv.wait", 1);
        cfg_del_like("global", "uv.ok.");
        for (int i = 0; i < n; i++) {
            e[i].key[sizeof e[i].key - 1] = 0;
            ph_log("undervolt: Windows went down with %s at %d", e[i].key, (int)e[i].v);
            set("uv.down.", e[i].key, e[i].v);
        }
        cfg_save();
    }
    waiting = PH_CLAMP(cfg_get_int("global", "uv.wait", 0), 0, 2);
}

/* ---------- values from 1.7.0 ----------
   It kept undervolts per game and on battery too, and one that a game or the battery held back was
   perhaps held back for a reason. So the one for all is the smallest there was, Default included.
   1.7.0 also wrote "Default" into every game's profile that was saved while none was set.
   Returns 1 when a row now has another value somewhere than it had, 2 when one is off now. */
int uv_cfg_loaded(void)
{
    int k = 0;
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        int most = 0;
        if (!cfg_one_set(&u->row, side(u), &most)) continue;
        ph_log("undervolt: %s is one for every game now: %d", u->key, u->row.active ? (int)u->row.val : u->orig);
        u->before = most;
        u->merged = u->row.active && u->row.val ? 1 : 2;
        if (u->merged > k) k = u->merged;
    }
    return k;
}

/* ---------- going on after that ---------- */

void uv_allow(void)
{
    uint8_t again[MAX_UV];
    for (int i = 0; i < n_uv; i++) again[i] = waits(list[i]) || list[i]->bad;
    wait_over();
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        ph_ctl *c = &u->row;
        if (u->bad) bad_set(u, 0, 0);
        if (again[i] && c->active && !(c->flags & CF_HIDDEN)) c->failed = uv_put(u, c->val) != 0;
    }
}

static int act_allow(ph_ctl *c, int32_t v) { (void)c; (void)v; uv_allow(); return 0; }

static int wait_sub(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    int down = waiting, on = 0;
    for (int i = 0; i < n_uv; i++) { down |= list[i]->down != 0; on |= list[i]->now != list[i]->orig; }
    int at = down ? cfg_get_int("global", "uv.at", 0) : 0;
    if (waiting == 2) lstrcpynW(b, L"Phawx ON ended while cycling. None is in use", n);
    else if (at) ph_swprintf(b, n, L"Windows went down at %d MHz. None is in use", at);
    else lstrcpynW(b, !down ? L"One failed and is off" : on ? L"Windows went down. The others are off" : L"Windows went down. None is in use", n);
    return TONE_BAD;
}

static ph_ctl wait_row = {
    .key = "uv.allow", .label = L"Use undervolts again", .type = CT_ACTION, .page = PG_QUICK, .order = 8, .set = act_allow, .sub = wait_sub,
    .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN
};

void uv_register_ctls(void)
{
    /* by now the backends have put back what an ended run left in the hardware, unless one could
       not start: then it is still there, and the marker with it */
    entry e[MAX_UV];
    DWORD one;
    LK();
    n_kept = 0;
    if (jr_get(JR_BOOT, JNAME, &one, sizeof one))
        for (int i = 0, n = jr_get(JR_ANY, JNAME, e, sizeof e) / (int)sizeof e[0]; i < n; i++) {
            int at = 0;
            while (at < n_uv && strcmp(list[at]->key, e[i].key)) at++;
            if (at == n_uv) kept[n_kept++] = e[i];
        }
    n_noted = -1;
    note(NULL, 0);
    UL();
    if (!n_uv) return;
    wait_show();
    ph_register_ctl(&wait_row);
    ph_register_ctl(&offer_row);
    ph_register_ctl(&hint_row);
    /* a test that was cut short: only now is it known which row, and so the distance to keep */
    int x[F_N];
    ph_uv *u = found_read(x);
    if (u) fail_note(u->key, x[F_BAD], x[F_MHZ], x[F_HOW], x[F_ALL]);      /* 1.8.0 kept it only there */
    if (u && !x[F_V] && uv_pick(u, x[F_GOOD]) != u->orig) uv_offer(u, uv_pick(u, x[F_GOOD]), x[F_GOOD], x[F_BAD], x[F_MHZ], x[F_HOW], 0, x[F_ALL]);
    /* what has gone wrong since, or before this version looked at it */
    for (int i = 0; i < n_uv; i++) if (blamed(list[i])) offer_check(list[i], blamed(list[i]));
    offer_show();
}
