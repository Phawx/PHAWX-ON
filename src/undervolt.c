#include "phawx.h"

/* Undervolts of every backend in one place, because what goes wrong with them goes wrong
   the same way: Windows freezes or restarts, and a program that sets the value again at the
   next start would do it once more, and again.

   So the values in force are in the journal (restore.c), on disk before the hardware gets
   them. One entry outlives a restart of Windows and one does not. A clean exit removes both.
   Only the first one there at a start: Windows went down with an undervolt in force. It may
   have been something else, a flat battery for one, so nothing is thrown away: the values
   stay in the rows but reach the hardware only once the user says so. */

#define MAX_UV 8
#define JNAME L"Undervolt"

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
    L"and work that is not saved is lost. Go down in small steps. After such a restart Phawx ON leaves undervolts off "
    L"until you turn them on again.";

int uv_count(void) { return n_uv; }
ph_uv *uv_at(int i) { return i >= 0 && i < n_uv ? list[i] : NULL; }
int uv_waiting(void) { return waiting; }

int uv_any(void)
{
    for (int i = 0; i < n_uv; i++) if (list[i]->now != list[i]->orig) return 1;
    return 0;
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
    if (!r) u->now = v;
    else if (r > 0) u->row.flags |= CF_HIDDEN;      /* the firmware locks it */
    note(u, u->now);
    UL();
    return r ? -1 : 0;
}

static int row_set(ph_ctl *c, int32_t v)
{
    if (waiting) return 0;
    return uv_put(c->ctx, v);
}

static void row_release(ph_ctl *c)
{
    ph_uv *u = c->ctx;
    if (u->now != u->orig && uv_put(u, u->orig)) c->flags |= CF_KEPT;
}

static void row_fmt(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    const ph_uv *u = c->ctx;
    if (!v) lstrcpynW(b, L"None", n);
    else ph_swprintf(b, n, u->unit ? L"%s%d %s" : L"%s%d", v > 0 ? L"+" : L"\x2212", v > 0 ? v : -v, u->unit);
}

static int row_sub(const ph_ctl *c, wchar_t *b, int n)
{
    const ph_uv *u = c->ctx;
    if (waiting && c->active) { lstrcpynW(b, L"Not in use: Windows went down with it", n); return TONE_BAD; }
    lstrcpynW(b, u->sub ? u->sub : u->deepest > 0 ? L"Saves power together with a max GPU clock" : L"Further left is less voltage", n);
    return TONE_DIM;
}

void uv_register(ph_uv *u)
{
    int at = 0;
    while (at < n_uv && list[at] != u) at++;
    if (at >= MAX_UV) return;
    u->now = u->orig;
    ph_ctl *c = &u->row;
    int lo = u->deepest < 0 ? u->deepest : 0, hi = u->deepest > 0 ? u->deepest : 0;
    *c = (ph_ctl){
        .key = u->key, .label = u->label, .type = CT_SLIDER, .page = (uint8_t)u->page, .order = (int16_t)u->order,
        .flags = (uint16_t)(CF_OPTIONAL | CF_PROFILE | CF_REAPPLY | u->flags), .min = lo, .max = hi, .step = u->step,
        .def = PH_CLAMP(u->orig, lo, hi), .unit = u->unit, .desc = u->desc ? u->desc : ask_text, .set = row_set, .fmt = row_fmt,
        .sub = row_sub, .release = row_release, .ctx = u, .ask = u->deepest < 0 ? -1 : 1
    };
    list[at] = u;
    if (at == n_uv) n_uv++;
    ph_register_ctl(c);
}

void uv_start(void)
{
    entry e[MAX_UV];
    DWORD one = 0;
    int n = jr_get(JR_ANY, JNAME, e, sizeof e) / (int)sizeof e[0];
    if (n > 0 && !jr_get(JR_BOOT, JNAME, &one, sizeof one)) {
        cfg_set_int("global", "uv.wait", 1);
        for (int i = 0; i < n; i++) ph_log("undervolt: Windows went down with %.23s at %d", e[i].key, (int)e[i].v);
        cfg_save();
    }
    waiting = cfg_get_int("global", "uv.wait", 0) != 0;
}

/* ---------- going on after that ---------- */

static ph_ctl wait_row;

void uv_allow(void)
{
    if (!waiting) return;
    waiting = 0;
    cfg_set_int("global", "uv.wait", 0);
    wait_row.flags |= CF_HIDDEN;
    for (int i = 0; i < n_uv; i++) {
        ph_ctl *c = &list[i]->row;
        if (c->active && !(c->flags & CF_HIDDEN)) c->failed = uv_put(list[i], c->val) != 0;
    }
    cfg_mark_dirty();
}

static int act_allow(ph_ctl *c, int32_t v) { (void)c; (void)v; uv_allow(); return 0; }

static int wait_sub(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"Windows went down. None is in use", n); return TONE_BAD; }

static ph_ctl wait_row = {
    .key = "uv.allow", .label = L"Use undervolts again", .type = CT_ACTION, .page = PG_QUICK, .order = 8, .set = act_allow, .sub = wait_sub,
    .flags = CF_NOSAVE | CF_NOPIN | CF_CONFIRM | CF_HIDDEN,
    .desc = L"Windows went down while an undervolt was in use, so none is in use now. If that was not a flat battery, "
            L"set a smaller undervolt on the CPU and GPU pages first. Use the ones that are set there now?"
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
    if (waiting) wait_row.flags &= (uint16_t)~CF_HIDDEN;
    ph_register_ctl(&wait_row);
}
