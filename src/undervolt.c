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

   How much a chip takes belongs to the chip, so the rows are the same for every game. */

#define MAX_UV 32
#define JNAME L"Undervolt"
#define JTRY  L"UndervoltTest"

typedef struct { char key[24]; int32_t v; } entry;

static ph_uv *list[MAX_UV];
static int n_uv, waiting;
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
    return r ? -1 : 0;
}

/* ---------- one that failed ---------- */

static ph_ctl wait_row;

static void wait_show(void)
{
    int any = waiting, driver = 0;
    for (int i = 0; i < n_uv; i++) if (list[i]->bad) { any = 1; driver |= list[i]->why == UB_DRIVER; }
    if (any) wait_row.flags &= (uint16_t)~CF_HIDDEN;
    else wait_row.flags |= CF_HIDDEN;
    wait_row.desc =
        waiting ? L"Windows went down while an undervolt was in use, so none is in use now. If that was not a flat battery, "
                  L"set a smaller undervolt on the CPU and GPU pages first. Use the ones that are set there now?" :
        driver ? L"The graphics driver was reset while the GPU was undervolted, so that undervolt is off now. Set a smaller one on "
                 L"the GPU page first. Use the one that is set there now?" :
        L"An undervolt failed its test, so it is off now. Set a smaller one first. Use the one that is set there now?";
}

static void bad_set(ph_uv *u, int why, int v)
{
    u->why = why;
    u->bad = v;
    set("uv.bad.", u->key, v);
    set("uv.why.", u->key, why);
    cfg_mark_dirty();
    wait_show();
}

void uv_fail(ph_uv *u, int why)
{
    int v = u->now;
    if (v == u->orig) return;
    ph_log("undervolt: %s failed at %d: %s", u->key, v, why == UB_DRIVER ? "the graphics driver was reset" : "a wrong result in the test");
    uv_put(u, u->orig);
    if (u->row.active) bad_set(u, why, v);
}

void uv_check(void)
{
    if (testclk_running()) return;                  /* it looks for itself */
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        if (!u->gone || u->now == u->orig || u->slept || u->gone(u) != 1) continue;
        uv_fail(u, UB_DRIVER);
        ui_toast(L"Graphics driver reset. The GPU undervolt is off");
        ui_refresh();
    }
}

void uv_slept(void) { for (int i = 0; i < n_uv; i++) list[i]->slept = 1; }

/* ---------- the rows ---------- */

static ph_uv *of(const ph_ctl *c)
{
    for (int i = 0; i < n_uv; i++) if (&list[i]->row == c) return list[i];
    return NULL;
}
int uv_is(const ph_ctl *c) { return of(c) != NULL; }

static int row_set(ph_ctl *c, int32_t v)
{
    ph_uv *u = c->ctx;
    if (waiting) return 0;
    uv_check();
    if (u->bad) {
        if (c->active && c->val == v) return 0;     /* only the user brings it back */
        bad_set(u, 0, 0);
    }
    return uv_put(u, v);
}

static void row_release(ph_ctl *c)
{
    ph_uv *u = c->ctx;
    if (u->bad) bad_set(u, 0, 0);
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
    if (c->active && (waiting || u->bad)) {
        if (u->bad) ph_swprintf(b, n, u->why == UB_DRIVER ? L"Off: the graphics driver was reset at %s" : L"Off: it failed the test at %s", t);
        else if (u->down) ph_swprintf(b, n, L"Not in use: Windows went down at %s", t);
        else lstrcpynW(b, L"Not in use until you allow it on Quick", n);
        return TONE_BAD;
    }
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
    if (!u) return UVA_NO;
    int s = u->deepest < 0 ? -1 : 1, base = c->active ? c->val : u->orig, end = base + s * u->stage;
    if ((*v - base) * s <= 0) return UVA_NO;
    int deep = (*v - end) * s > 0;
    if (deep) *v = end;
    return deep || ((base - u->orig) * s <= 0 && !get("ask.", u->key)) ? UVA_ASK : UVA_TRY;
}

void uv_ask_yes(const ph_ctl *c) { if (uv_is(c)) set("ask.", c->key, 1); }

void uv_forget(void)
{
    for (int i = 0; i < n_uv; i++) set("ask.", list[i]->key, 0);
    uv_offer(NULL, 0, 0, 0, 0);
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
        else if (u->row.active && !waiting && !u->bad && !(u->row.flags & CF_HIDDEN)) u->row.failed = uv_put(u, u->row.val) != 0;
    }
}

/* back from the deepest value that held by a stage, or a quarter of the way where that is more */
int uv_pick(const ph_uv *u, int good)
{
    int s = u->deepest < 0 ? -1 : 1, d = (good - u->orig) * s, room = d / 4 > u->stage ? d / 4 : u->stage;
    int at = u->orig * s + d - room;
    return d <= room ? u->orig : s * (at / u->step * u->step);
}

static ph_uv *offered;
static int offer_v;
static wchar_t offer_name[64], offer_sub_t[80];

static ph_ctl offer_row;

static int offer_set(ph_ctl *c, int32_t v)
{
    (void)v;
    ph_uv *u = offered;
    int to = offer_v;
    c->flags |= CF_HIDDEN;
    if (!u) return 0;
    uv_offer(NULL, 0, 0, 0, 0);
    if (waiting || u->bad) uv_allow();
    uv_ask_yes(&u->row);
    int r = ph_ctl_apply(&u->row, to);
    cfg_mark_dirty();
    return r;
}

int uv_take(void) { return offer_set(&offer_row, 1); }

static int offer_sub(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, offer_sub_t, n); return TONE_DIM; }

static ph_ctl offer_row = {
    .key = "uv.offer", .label = offer_name, .type = CT_ACTION, .page = PG_QUICK, .order = 9, .set = offer_set, .sub = offer_sub,
    .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN,
    .desc = L"The undervolt test found this value: every deeper step up to the last one held, and this keeps a distance from it. A game "
            L"can still ask more of the PC than the test. If it freezes or restarts, undervolts stay off until you allow them again."
};

/* "key value held failed MHz"; the value is 0 where the test was cut short and it is still to be worked out */
static ph_uv *found_read(int x[4])
{
    char t[96], k[24] = "", *p = t;
    if (!cfg_get_str("global", "uv.found", t, sizeof t)) return NULL;
    for (int i = 0; *p && *p != ' ' && i < (int)sizeof k - 1; i++) k[i] = *p++;
    for (int i = 0; i < 4; i++) {
        while (*p == ' ') p++;
        int neg = *p == '-';
        for (x[i] = 0, p += neg; *p >= '0' && *p <= '9'; p++) x[i] = x[i] * 10 + *p - '0';
        if (neg) x[i] = -x[i];
    }
    for (int i = 0; i < n_uv; i++) if (!strcmp(list[i]->key, k)) return list[i];
    return NULL;
}

static void offer_show(void)
{
    int x[4], v, good, bad, mhz;
    wchar_t a[24], b[24];
    offer_row.flags |= CF_HIDDEN;
    if (!(offered = found_read(x))) return;
    v = x[0]; good = x[1]; bad = x[2]; mhz = x[3];
    if (!v || v < offered->row.min || v > offered->row.max) { offered = NULL; return; }
    offer_v = v;
    uv_text(offered, v, a, PH_ARRAY(a));
    ph_swprintf(offer_name, PH_ARRAY(offer_name), L"Use %s for the %s", a, offered->load == UL_GPU ? L"GPU" : offered->load == UL_MEM ? L"system agent" : L"CPU");
    uv_text(offered, good, a, PH_ARRAY(a));
    uv_text(offered, bad, b, PH_ARRAY(b));
    if (bad) ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), mhz ? L"%s held, %s failed at %d MHz" : L"%s held, %s failed", a, b, mhz);
    else ph_swprintf(offer_sub_t, PH_ARRAY(offer_sub_t), L"Undervolt test: %s held", a);
    offer_row.flags &= (uint16_t)~CF_HIDDEN;
}

void uv_offer(const ph_uv *u, int v, int good, int bad, int mhz)
{
    char t[96];
    if (u && v != u->orig) ph_snprintf(t, sizeof t, "%s %d %d %d %d", u->key, v, good, bad, mhz);
    cfg_set_str("global", "uv.found", u && v != u->orig ? t : NULL);
    offer_show();
}

/* ---------- a start after Windows went down ---------- */

void uv_start(void)
{
    entry e[MAX_UV];
    uv_trying t;
    DWORD one = 0;
    int n = jr_get(JR_ANY, JNAME, e, sizeof e) / (int)sizeof e[0], down = n > 0 && !jr_get(JR_BOOT, JNAME, &one, sizeof one);
    int trying = jr_get(JR_ANY, JTRY, &t, sizeof t) == sizeof t;
    if (trying) {
        t.key[sizeof t.key - 1] = 0;
        ph_log("undervolt: %s during the test of %s at %d, %d MHz", down ? "Windows went down" : "ended", t.key, (int)t.v, (int)t.mhz);
        if (t.find) {
            char s[96];
            ph_snprintf(s, sizeof s, "%s 0 %d %d %d", t.key, (int)t.good, down ? (int)t.v : 0, (int)t.mhz);
            cfg_set_str("global", "uv.found", s);
        }
        uv_note_try(NULL);
    }
    if (down) {
        /* the test's own value failed, not the ones in the rows, unless one is as deep */
        int saved = trying && t.find ? cfg_get_int("global", t.key, 0) : 0;
        if (trying && t.find && (t.v < 0 ? saved > t.v : saved < t.v)) down = 0;
    }
    if (down) {
        cfg_set_int("global", "uv.wait", 1);
        for (int i = 0; i < n; i++) {
            e[i].key[sizeof e[i].key - 1] = 0;
            ph_log("undervolt: Windows went down with %s at %d", e[i].key, (int)e[i].v);
            set("uv.down.", e[i].key, e[i].v);
        }
        cfg_save();
    }
    waiting = cfg_get_int("global", "uv.wait", 0) != 0;
}

/* ---------- going on after that ---------- */

void uv_allow(void)
{
    if (waiting) cfg_set_int("global", "uv.wait", 0);
    int was = waiting;
    waiting = 0;
    for (int i = 0; i < n_uv; i++) {
        ph_uv *u = list[i];
        ph_ctl *c = &u->row;
        int again = was || u->bad;
        if (u->down) { u->down = 0; set("uv.down.", u->key, 0); }
        if (u->bad) bad_set(u, 0, 0);
        if (again && c->active && !(c->flags & CF_HIDDEN)) c->failed = uv_put(u, c->val) != 0;
    }
    wait_show();
    cfg_mark_dirty();
}

static int act_allow(ph_ctl *c, int32_t v) { (void)c; (void)v; uv_allow(); return 0; }

static int wait_sub(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, waiting ? L"Windows went down. None is in use" : L"One failed and is off", n);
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
    /* a test that was cut short: only now is it known which row, and so the distance to keep */
    int x[4];
    ph_uv *u = found_read(x);
    if (u && !x[0]) uv_offer(u, uv_pick(u, x[1]), x[1], x[2], x[3]);
    offer_show();
}
