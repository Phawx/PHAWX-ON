#include "phawx.h"
#include <stdbool.h>

/* How the Intel driver fits a lower resolution to the screen, its retro (integer and
   nearest neighbour) scaling, the range of its variable refresh rate (Arc Sync) and
   resolutions that the screen does not list, through the Intel Graphics Control Library
   (IGCL, igcl_api.h). src/gpu/intel.c owns the library, finds the GPUs and holds the lock.

   The driver keeps all of these, so the values from before go into the journal, by the
   screen they belong to: it may be unplugged when they go back. */

typedef struct { uint32_t Size; uint8_t Version; uint32_t types; } caps_t;       /* scaling and retro scaling alike */
typedef struct {
    uint32_t Size; uint8_t Version; bool Enable; uint32_t ScalingType, CustomScalingX, CustomScalingY;
    bool HardwareModeSet; uint32_t PreferredScalingType;
} scaling_t;
typedef struct { uint32_t Size; uint8_t Version; bool Get, Enable; uint32_t type; } retro_t;
typedef struct { uint32_t Size; uint8_t Version; bool Supported; float MinHz, MaxHz; uint32_t UpUs, DownUs; } sync_caps_t;
typedef struct { uint32_t Size; uint8_t Version; uint32_t Profile; float MaxHz, MinHz; uint32_t UpUs, DownUs; } sync_t;
typedef struct { uint32_t X, Y; } size_e;
typedef struct { uint32_t Size; uint8_t Version; uint32_t Op, Num; size_e *List; } modes_t;
typedef struct {
    uint32_t Size; uint8_t Version;
    union { uint32_t Target; struct { void *p; uint32_t n; } other; } Id;
    uint32_t Type, Mux, Converter;
    uint8_t Spec[3];
    uint32_t Bpc, ConverterAt, Config, Enabled, Supported, AdvEnabled, AdvSupported;
    struct {
        uint32_t Size; uint8_t Version; uint64_t Clock; uint32_t HActive, VActive, HTotal, VTotal, HBlank, VBlank, HSync, VSync;
        float Hz; uint32_t Standard; uint8_t Vic;
    } Timing;
    uint32_t Reserved[16];
} props_t;

_Static_assert(sizeof(caps_t) == 0xC, "scaling_caps");
_Static_assert(sizeof(scaling_t) == 0x1C, "scaling_settings");
_Static_assert(sizeof(retro_t) == 0xC, "retro_scaling_settings");
_Static_assert(sizeof(sync_caps_t) == 0x18, "intel_arc_sync_monitor_params");
_Static_assert(sizeof(sync_t) == 0x1C, "intel_arc_sync_profile_params");
_Static_assert(sizeof(modes_t) == 0x18, "get_set_custom_mode_args");
_Static_assert(sizeof(props_t) == 0xC8 && offsetof(props_t, Config) == 0x30 && offsetof(props_t, Timing) == 0x48, "display_properties");

static struct {
    int (*outputs)(void *dev, uint32_t *n, void **out);
    int (*props)(void *out, props_t *);
    int (*caps)(void *out, caps_t *);
    int (*get)(void *out, scaling_t *);
    int (*set)(void *out, scaling_t *);
    int (*rcaps)(void *dev, caps_t *);
    int (*retro)(void *dev, retro_t *);
    int (*scaps)(void *out, sync_caps_t *);
    int (*sget)(void *out, sync_t *);
    int (*sset)(void *out, sync_t *);
    int (*custom)(void *out, modes_t *);
} fn;

#define MAX_OUT 32
#define MAX_DEV 2
#define PER 8                                       /* screens whose old values are kept */
static struct { void *h; int dev; uint64_t uid; } out[MAX_OUT];     /* uid 0 = no screen is on there */
static ph_igcl dev[MAX_DEV];
static uint32_t rcan[MAX_DEV];
static int nout, ndev;

enum { FIT, SYNC, KINDS };                          /* settings of a screen; retro scaling is one of the GPU */
typedef union { scaling_t fit; sync_t sync; } val;
typedef struct {
    uint64_t uid[PER];
    uint8_t ok[KINDS][PER], retro_ok[MAX_DEV];
    uint32_t retro_id[MAX_DEV];
    val was[KINDS][PER];
    retro_t retro[MAX_DEV];
} saved;
static saved sv;
/* 1.7.0: a screen by its place among the driver's outputs, a GPU by its place among those with retro scaling */
typedef struct { uint8_t fit_set, retro_set, fit_ok[24], retro_ok[MAX_DEV]; scaling_t fit[24]; retro_t retro[MAX_DEV]; } saved17;
_Static_assert(sizeof(saved17) == 724 && sizeof(saved17) != sizeof(saved), "1.7.0's journal");
#define BY_PLACE (1ull << 63)                       /* a uid that is still such a place, until a screen is seen there */
static struct { val to, got; } last[KINDS][PER];    /* what was written, and what the driver made of it */

/* what the rows can choose, and the driver's word for each */
typedef struct { const wchar_t *name; uint8_t flag; } way;
static const way fits[] = { { L"Keep the shape", 8 }, { L"Fill the screen", 4 }, { L"Centered", 2 }, { L"By the screen", 1 } },
                 retros[] = { { L"Off", 0 }, { L"Integer", 1 }, { L"Nearest pixel", 2 } };
/* the ones of them that this driver has (relist) */
static const wchar_t *fit_ch[PH_ARRAY(fits) + 1], *retro_ch[PH_ARRAY(retros) + 1];
static uint8_t fit_flag[PH_ARRAY(fits)], retro_flag[PH_ARRAY(retros)];
static const wchar_t *const sync_ch[] = { L"The driver decides", L"Full range", L"Small limits", L"Least flicker", L"Range of my own", L"Off", NULL };
static const uint8_t sync_prof[] = { 1, 2, 3, 4, 7, 5 };
enum { FIT_CUSTOM = 16, SYNC_CUSTOM = 7, OWN = 4 };

enum { K_HDR, K_FIT, K_RETRO, K_SYNC, K_LO, K_HI, K_N };
static ph_ctl ctls[K_N];
static ph_ctl *edit;                                /* a limit that is being set, and to what */
static int edit_v;

static int held(int kind) { int n = 0; for (int i = 0; i < PER; i++) n += sv.ok[kind][i]; return n; }
static int retro_held(void) { return sv.retro_ok[0] | sv.retro_ok[1]; }
static void journal(void) { jr_put(JR_ANY, L"IntelDisplay", &sv, held(FIT) || held(SYNC) || retro_held() ? sizeof sv : 0); }

/* ---------- the screens ---------- */

static int props(int i, props_t *p)
{
    *p = (props_t){ .Size = sizeof *p, .Timing.Size = sizeof p->Timing };
    return !fn.props || fn.props(out[i].h, p) ? -1 : 0;
}

static int place(uint64_t uid, int add);

/* the driver lists every output, also those with nothing plugged in */
static void find_outputs(void)
{
    nout = 0;
    for (int d = 0; fn.outputs && d < ndev; d++) {
        void *o[16];
        uint32_t no = 0;
        if (fn.outputs(dev[d].dev, &no, NULL) || !no) continue;
        if (no > 16) no = 16;
        if (fn.outputs(dev[d].dev, &no, o)) continue;
        for (uint32_t j = 0; j < no && j < 16 && nout < MAX_OUT; j++) {
            props_t p;
            caps_t c = { .Size = sizeof c };
            uint64_t uid = (uint64_t)dev[d].id << 8 | (j + 1);              /* by its socket, if Windows cannot tell */
            if (!o[j]) continue;
            out[nout].h = o[j];
            out[nout].dev = d;
            if (!props(nout, &p)) {
                uint64_t w = p.Config & 1 ? display_uid(&dev[d].luid, p.Id.Target) : 0;
                uid = !(p.Config & 1) ? 0 : w ? w : uid;
            } else if (!fn.caps || fn.caps(o[j], &c)) uid = 0;
            for (int k = 0; k < PER && uid; k++)
                if (sv.uid[k] == (BY_PLACE | (uint32_t)nout)) {
                    int twice = place(uid, 0) >= 0;
                    sv.uid[k] = twice ? 0 : uid;
                    if (twice) sv.ok[FIT][k] = 0;
                }
            out[nout++].uid = uid;
        }
    }
}

/* the place of a screen in sv; add: a new one takes a place that nothing waits for */
static int place(uint64_t uid, int add)
{
    for (int i = 0; i < PER; i++) if (sv.uid[i] == uid) return i;
    for (int i = 0; add && i < PER; i++) {
        if (sv.ok[FIT][i] || sv.ok[SYNC][i]) continue;
        sv.uid[i] = uid;
        for (int k = 0; k < KINDS; k++) ZeroMemory(&last[k][i], sizeof last[k][i]);
        return i;
    }
    return -1;
}

static int sync_caps(int i, sync_caps_t *c)
{
    *c = (sync_caps_t){ .Size = sizeof *c };
    return !fn.scaps || !fn.sget || !fn.sset || fn.scaps(out[i].h, c) || !c->Supported || !(c->MinHz > 0 && c->MaxHz > c->MinHz && c->MaxHz < 2000) ? -1 : 0;
}

/* ---------- one setting of one screen ---------- */

static int rd(int kind, int i, val *v)
{
    sync_caps_t s;
    ZeroMemory(v, sizeof *v);
    if (kind == FIT) {
        v->fit.Size = sizeof v->fit;
        return !fn.caps || !fn.get || !fn.set || fn.get(out[i].h, &v->fit) ? -1 : 0;
    }
    v->sync.Size = sizeof v->sync;
    return sync_caps(i, &s) || fn.sget(out[i].h, &v->sync) ? -1 : 0;
}

static int same(int kind, const val *a, const val *b)
{
    if (kind == FIT)
        return a->fit.Enable == b->fit.Enable && a->fit.ScalingType == b->fit.ScalingType &&
               (a->fit.ScalingType != FIT_CUSTOM || (a->fit.CustomScalingX == b->fit.CustomScalingX && a->fit.CustomScalingY == b->fit.CustomScalingY));
    const sync_t *x = &a->sync, *y = &b->sync;
    float lo = x->MinHz - y->MinHz, hi = x->MaxHz - y->MaxHz;
    return x->Profile == y->Profile && (x->Profile != SYNC_CUSTOM || (lo < 0.5f && lo > -0.5f && hi < 0.5f && hi > -0.5f && x->UpUs == y->UpUs && x->DownUs == y->DownUs));
}

static int own(int k) { const ph_ctl *c = &ctls[k]; return c == edit ? edit_v : c->active ? c->val : 0; }

/* what choice v means for this screen, starting from what it had; -1 = it does not have that,
   1 = it makes no sense */
static int goal(int kind, int i, int v, val *to)
{
    if (kind == FIT) {
        caps_t c = { .Size = sizeof c };
        if (fn.caps(out[i].h, &c) || !(c.types & fit_flag[v])) return -1;
        to->fit.Enable = true;
        to->fit.ScalingType = fit_flag[v];
        to->fit.CustomScalingX = to->fit.CustomScalingY = 0;
        return 0;
    }
    sync_caps_t c;
    sync_t was = to->sync;
    if (sync_caps(i, &c)) return -1;
    to->sync = (sync_t){ .Size = sizeof to->sync, .Profile = sync_prof[v] };
    if (v != OWN) return 0;
    /* never past what the screen says, and no faster from one frame time to another than it or the driver allows */
    float lo = (float)own(K_LO), hi = (float)own(K_HI);
    to->sync.MinHz = lo < c.MinHz || lo > c.MaxHz ? c.MinHz : lo;
    to->sync.MaxHz = hi < c.MinHz || hi > c.MaxHz ? c.MaxHz : hi;
    to->sync.UpUs = c.UpUs ? c.UpUs : was.UpUs;
    to->sync.DownUs = c.DownUs ? c.DownUs : was.DownUs;
    return to->sync.MinHz < to->sync.MaxHz ? 0 : 1;
}

/* v -1: back to what each had; one that is not connected keeps its place until it is */
static int put(int kind, int v)
{
    int done = 0, bad = 0;
    igcl_lock();
    find_outputs();
    for (int i = 0; i < nout; i++) {
        val now, to;
        int at = out[i].uid ? place(out[i].uid, v >= 0) : -1;
        if (at < 0 || (v < 0 && !sv.ok[kind][at]) || rd(kind, i, &now)) continue;
        int ok = sv.ok[kind][at];
        to = ok ? sv.was[kind][at] : now;
        int no = v >= 0 ? goal(kind, i, v, &to) : 0;
        if (no > 0) { bad = 1; continue; }
        if (no) {
            if (!ok) continue;                      /* it had another choice of the row before */
            to = sv.was[kind][at];
        } else done++;
        /* the driver may report a choice by what it came to */
        if (!same(kind, &now, &to) && !(same(kind, &to, &last[kind][at].to) && same(kind, &now, &last[kind][at].got))) {
            if (!ok) {
                sv.was[kind][at] = now;
                sv.ok[kind][at] = 1;
                journal();
            }
            to.fit.Size = kind == FIT ? sizeof to.fit : sizeof to.sync;
            to.fit.Version = 0;
            if (kind == FIT) to.fit.HardwareModeSet = false;
            if (kind == FIT ? fn.set(out[i].h, &to.fit) : fn.sset(out[i].h, &to.sync)) { bad = 1; continue; }
            last[kind][at].to = to;
            if (rd(kind, i, &last[kind][at].got)) last[kind][at].got = to;
        }
        if (sv.ok[kind][at] && same(kind, &to, &sv.was[kind][at])) sv.ok[kind][at] = 0;
    }
    journal();
    igcl_unlock();
    return done && !bad ? 0 : -1;
}

/* ---------- retro scaling, one setting per GPU ----------
   Each write of it is a mode set that blanks the screen, so only what is a change is written. */

static int retro_read(int i, retro_t *r)
{
    *r = (retro_t){ .Size = sizeof *r, .Get = true };
    return fn.retro(dev[i].dev, r) ? -1 : 0;
}

static int retro_same(const retro_t *a, const retro_t *b) { return a->Enable == b->Enable && (!a->Enable || a->type == b->type); }

static int retro_put(int v)                         /* -1 = as it was */
{
    int done = 0, bad = 0;
    igcl_lock();
    for (int i = 0; i < ndev; i++) {
        retro_t now, to;
        int at = -1;
        for (int k = 0; k < MAX_DEV; k++) if (sv.retro_ok[k] && sv.retro_id[k] == dev[i].id) at = k;
        if (!rcan[i] || (v < 0 && at < 0) || retro_read(i, &now)) continue;
        to = at >= 0 ? sv.retro[at] : now;
        if (v >= 0 && (!v || rcan[i] & retro_flag[v])) {
            to.Enable = v > 0;
            if (v) to.type = retro_flag[v];
            done++;
        } else if (v < 0) done++;
        if (!retro_same(&now, &to)) {
            for (int k = 0; k < MAX_DEV && at < 0; k++) if (!sv.retro_ok[k]) {
                at = k;
                sv.retro[k] = now;
                sv.retro_id[k] = dev[i].id;
                sv.retro_ok[k] = 1;
                journal();
            }
            if (at < 0) { bad = 1; continue; }
            to.Size = sizeof to;
            to.Version = 0;
            to.Get = false;
            if (fn.retro(dev[i].dev, &to)) { bad = 1; continue; }
        }
        if (at >= 0 && retro_same(&to, &sv.retro[at])) sv.retro_ok[at] = 0;
    }
    journal();
    igcl_unlock();
    return done && !bad ? 0 : -1;
}

/* ---------- the rows ---------- */

static int get(int kind, int32_t *v)
{
    int r = -1;
    igcl_lock();
    for (int i = 0; i < nout && r; i++) {
        val s;
        if (!out[i].uid || rd(kind, i, &s)) continue;
        for (int k = 0; r && (kind == FIT ? fit_ch[k] : sync_ch[k]); k++)
            if (kind == FIT ? s.fit.ScalingType & fit_flag[k] : s.sync.Profile == sync_prof[k]) { *v = k; r = 0; }
    }
    igcl_unlock();
    return r;
}

static int retro_get(ph_ctl *c, int32_t *v)
{
    int r = -1;
    (void)c;
    igcl_lock();
    for (int i = 0; i < ndev && r; i++) {
        retro_t t;
        if (!rcan[i] || retro_read(i, &t)) continue;
        *v = 0;
        r = 0;
        for (int k = 1; t.Enable && retro_ch[k]; k++) if (t.type & retro_flag[k]) *v = k;
    }
    igcl_unlock();
    return r;
}

static int s_get(ph_ctl *c, int32_t *v) { return get(c->arg, v); }
static int s_set(ph_ctl *c, int32_t v) { return put(c->arg, v); }
static void s_release(ph_ctl *c) { if (held(c->arg)) put(c->arg, -1); }
static int retro_set(ph_ctl *c, int32_t v) { (void)c; return retro_put(v); }
static void retro_release(ph_ctl *c) { (void)c; if (retro_held()) retro_put(-1); }

/* a limit counts while the row above says "Range of my own" */
static int lim_put(void) { const ph_ctl *c = &ctls[K_SYNC]; return c->active && c->val == OWN ? put(SYNC, OWN) : 0; }
static int lim_set(ph_ctl *c, int32_t v)
{
    edit = c;
    edit_v = v;
    int r = lim_put();
    edit = NULL;
    return r;
}
static void lim_release(ph_ctl *c) { (void)c; lim_put(); }
static int lim_sub(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"For a range of your own", n); return TONE_DIM; }

static ph_ctl ctls[K_N] = {
    [K_HDR] = { .label = L"Intel picture", .type = CT_HEADER, .page = PG_DISPLAY, .order = 40, .flags = CF_HIDDEN },
    [K_FIT] = { .key = "intelgpu.scaling", .label = L"Lower resolutions", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 41, .arg = FIT,
                .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER | CF_HIDDEN, .choices = fit_ch, .get = s_get, .set = s_set, .release = s_release, .by_text = 2 },
    [K_RETRO] = { .key = "intelgpu.retro", .label = L"Retro scaling", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 42,
                  .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER | CF_HIDDEN, .choices = retro_ch, .get = retro_get, .set = retro_set, .release = retro_release, .by_text = 2 },
    [K_SYNC] = { .key = "intelgpu.vrr", .label = L"Variable refresh rate", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 43, .arg = SYNC,
                 .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER | CF_HIDDEN, .choices = sync_ch, .get = s_get, .set = s_set, .release = s_release },
    [K_LO] = { .key = "intelgpu.vrrmin", .label = L"Lowest variable rate", .type = CT_SLIDER, .page = PG_DISPLAY, .order = 44, .unit = L"Hz", .step = 1,
               .flags = CF_OPTIONAL | CF_PROFILE | CF_HIDDEN, .set = lim_set, .release = lim_release, .sub = lim_sub },
    [K_HI] = { .key = "intelgpu.vrrmax", .label = L"Highest variable rate", .type = CT_SLIDER, .page = PG_DISPLAY, .order = 45, .unit = L"Hz", .step = 1,
               .flags = CF_OPTIONAL | CF_PROFILE | CF_HIDDEN, .set = lim_set, .release = lim_release, .sub = lim_sub },
};

static void show(int k)
{
    int32_t v;
    ph_ctl *c = &ctls[k];
    if (!(c->flags & CF_HIDDEN)) return;
    c->flags &= (uint16_t)~CF_HIDDEN;
    ctls[K_HDR].flags &= (uint16_t)~CF_HIDDEN;
    if (c->get && !c->get(c, &v)) { c->def = v; if (!c->active) c->val = v; }
}

/* A row lists what the driver has for one of the screens. More may come with another screen, and
   then the values keep their meaning. A choice for that screen that was saved waits until then. */
static int relist(int k, const way *all, int n, const wchar_t **ch, uint8_t *flag, uint32_t has)
{
    ph_ctl *c = &ctls[k];
    int32_t *v[] = { &c->val, &c->ac_val, &c->dc_val, &c->def };
    uint8_t was[PH_ARRAY(fits)];
    int old = 0, m = 0;
    while (ch[old]) { was[old] = flag[old]; old++; }
    for (int i = 0; i < n; i++) if (!all[i].flag || has & all[i].flag) { ch[m] = all[i].name; flag[m++] = all[i].flag; }
    ch[m] = NULL;
    c->max = m - 1;
    if (!old || m == old) return 0;
    for (int i = 0; i < PH_ARRAY(v); i++)
        for (int j = 0; *v[i] >= 0 && *v[i] < old && j < m; j++) if (flag[j] == was[*v[i]]) { *v[i] = j; break; }
    return 1;
}

/* the rows for what the screens have now; a row stays when its screen goes */
static int find(void)
{
    static uint32_t fit;
    uint32_t retro = 0;
    int lo = 0, hi = 0, more = 0;
    igcl_lock();
    find_outputs();
    for (int i = 0; i < nout; i++) {
        caps_t c = { .Size = sizeof c };
        sync_caps_t s;
        if (!out[i].uid) continue;
        if (fn.caps && fn.get && fn.set && !fn.caps(out[i].h, &c)) fit |= c.types & 15;
        if (sync_caps(i, &s)) continue;
        int a = (int)s.MinHz + (s.MinHz > (float)(int)s.MinHz), b = (int)s.MaxHz;
        if (!lo || a < lo) lo = a;
        if (b > hi) hi = b;
    }
    igcl_unlock();
    for (int i = 0; i < ndev; i++) retro |= rcan[i];
    if (fit) { more = relist(K_FIT, fits, PH_ARRAY(fits), fit_ch, fit_flag, fit); show(K_FIT); }
    if (retro) { relist(K_RETRO, retros, PH_ARRAY(retros), retro_ch, retro_flag, retro); show(K_RETRO); }
    if (hi <= lo) return more;
    for (int k = K_LO; k <= K_HI; k++) {
        ph_ctl *c = &ctls[k];
        c->min = lo;
        c->max = hi;
        c->def = k == K_LO ? lo : hi;
        if (!c->active) c->val = c->def;
        show(k);
    }
    show(K_SYNC);
    return more;
}

/* ---------- resolutions that the screen does not list ----------
   The call takes the size of the picture alone; the GPU then fits it to the screen's own
   timing. So no refresh rate can be added this way, and nothing about the screen changes. */

enum { CM_LIST, CM_ADD, CM_DEL };
#define ADDED "intel.modes"
static int custom(int i, int op, size_e *l, uint32_t *n)
{
    modes_t a = { .Size = sizeof a, .Op = (uint32_t)op, .Num = *n, .List = l };
    int r = fn.custom(out[i].h, &a);
    *n = a.Num;
    return r;
}

static int is_primary(int i, const ph_screen *s, props_t *p)
{
    const LUID *a = &dev[out[i].dev].luid;
    if (!out[i].uid) return 0;
    if (props(i, p)) return s->only;
    return s->only || ((s->adapter.LowPart || s->adapter.HighPart) && p->Id.Target == s->target && a->LowPart == s->adapter.LowPart && a->HighPart == s->adapter.HighPart);
}

static int mode_add(const ph_screen *s, int w, int h)
{
    int at = -1;
    char k[48];
    props_t p = { 0 }, q;
    for (int i = 0; i < nout; i++) if (is_primary(i, s, &q)) { if (at >= 0) return MD_WHICH; at = i; p = q; }
    if (at < 0) return MD_WHICH;
    int turned = p.Timing.HActive && (p.Timing.HActive < p.Timing.VActive) != (w < h);      /* a panel built upright */
    size_e m = { (uint32_t)(turned ? h : w), (uint32_t)(turned ? w : h) };
    uint32_t n = 1;
    if (custom(at, CM_ADD, &m, &n)) return MD_REFUSED;
    ph_snprintf(k, sizeof k, "%llx.%ux%u", (unsigned long long)out[at].uid, m.X, m.Y);
    cfg_set_str(ADDED, k, "1");
    return 0;
}

/* only those that were added here; one of a screen that is not connected stays noted */
static int mode_del(const ph_screen *s)
{
    int left = 0;
    for (int i = 0; i < nout; i++) {
        size_e l[32];
        uint32_t n = 0, one;
        char k[48], on[4];
        props_t p;
        int kept = 0;
        if (!out[i].uid || custom(i, CM_LIST, NULL, &n)) continue;
        if (n > PH_ARRAY(l)) n = PH_ARRAY(l);
        if (n && custom(i, CM_LIST, l, &n)) continue;
        for (uint32_t j = 0; j < n && j < PH_ARRAY(l); j++) {
            ph_snprintf(k, sizeof k, "%llx.%ux%u", (unsigned long long)out[i].uid, l[j].X, l[j].Y);
            if (!cfg_get_str(ADDED, k, on, sizeof on)) continue;
            int used = ((int)l[j].X == s->w && (int)l[j].Y == s->h) || ((int)l[j].X == s->h && (int)l[j].Y == s->w);
            if ((used && is_primary(i, s, &p)) || (one = 1, custom(i, CM_DEL, &l[j], &one))) kept = left = 1;
            else cfg_set_str(ADDED, k, NULL);
        }
        ph_snprintf(k, sizeof k, "%llx.", (unsigned long long)out[i].uid);
        if (!kept) cfg_del_like(ADDED, k);          /* what the driver has no longer */
    }
    return left ? MD_IN_USE : 0;
}

int intel_modes(int op, const ph_screen *s, int w, int h, int hz)
{
    int r = 0;
    (void)hz;
    if (!ndev || !fn.custom) return op == MD_CAN ? 0 : MD_REFUSED;
    igcl_lock();
    find_outputs();
    if (op == MD_ADD) r = mode_add(s, w, h);
    else if (op == MD_DEL) r = mode_del(s);
    else for (int i = 0; i < nout && !r; i++) {
        uint32_t n = 0;
        if (out[i].uid && !custom(i, CM_LIST, NULL, &n)) r = MD_SIZES;
    }
    igcl_unlock();
    return r;
}

/* ---------- called by gpu/intel.c ---------- */

#define SYM(f, s) (fn.f = (__typeof__(fn.f))(void *)GetProcAddress(lib, s))

static void from17(const saved17 *o)
{
    ZeroMemory(&sv, sizeof sv);
    for (int i = 0, k = 0; i < PH_ARRAY(o->fit_ok) && k < PER; i++) {
        if (!o->fit_set || !o->fit_ok[i]) continue;
        sv.uid[k] = BY_PLACE | (uint32_t)i;
        sv.ok[FIT][k] = 1;
        sv.was[FIT][k++].fit = o->fit[i];
    }
    for (int i = 0, k = 0; i < ndev; i++) {
        if (!rcan[i]) continue;
        if (o->retro_set && o->retro_ok[k]) { sv.retro_ok[k] = 1; sv.retro_id[k] = dev[i].id; sv.retro[k] = o->retro[k]; }
        k++;
    }
    journal();
}

/* once it knows the GPUs */
void intel_display_init(HMODULE lib, const ph_igcl *gpus, int n)
{
    SYM(outputs, "ctlEnumerateDisplayOutputs");
    SYM(props, "ctlGetDisplayProperties");
    SYM(caps, "ctlGetSupportedScalingCapability");
    SYM(get, "ctlGetCurrentScaling");
    SYM(set, "ctlSetCurrentScaling");
    SYM(rcaps, "ctlGetSupportedRetroScalingCapability");
    SYM(retro, "ctlGetSetRetroScaling");
    SYM(scaps, "ctlGetIntelArcSyncInfoForMonitor");
    SYM(sget, "ctlGetIntelArcSyncProfile");
    SYM(sset, "ctlSetIntelArcSyncProfile");
    SYM(custom, "ctlGetSetCustomMode");
    for (ndev = 0; ndev < n && ndev < MAX_DEV; ndev++) {
        caps_t c = { .Size = sizeof c };
        dev[ndev] = gpus[ndev];
        rcan[ndev] = fn.rcaps && fn.retro && !fn.rcaps(gpus[ndev].dev, &c) ? c.types & 3 : 0;
    }
    union { saved now; saved17 old; } j;
    int len = jr_get(JR_ANY, L"IntelDisplay", &j, sizeof j);
    if (len == sizeof j.old) from17(&j.old);
    else if (len == sizeof j.now) sv = j.now;
    else ZeroMemory(&sv, sizeof sv);
    intel_display_shutdown();                       /* left by a run that was ended */
    find();
    ph_register_ctls(ctls, K_N);
}

/* another screen: it gets what the rows say, and one that is back gets back what it had */
void intel_display_screens(const wchar_t *exe)
{
    if (!ndev) return;
    if (find()) {
        cfg_front_sync(0);
        if (ctls[K_FIT].held && !ctls[K_FIT].active) cfg_load_row(&ctls[K_FIT], exe);
    }
    for (int k = K_FIT; k <= K_SYNC; k++) {
        ph_ctl *c = &ctls[k];
        if (k == K_RETRO) continue;
        if (c->active && !(c->flags & CF_HIDDEN)) c->failed = put(c->arg, c->val) != 0;
        else s_release(c);
    }
}

void intel_display_shutdown(void)
{
    for (int k = 0; k < KINDS; k++) if (held(k)) put(k, -1);
    if (retro_held()) retro_put(-1);
}
