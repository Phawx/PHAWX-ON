#include "phawx.h"

/* The rest of what Adrenalin offers through ADLX: how a picture is fitted to the screen,
   Vari-Bright, virtual super resolution, and the 3D settings that are not on the GPU page
   yet. src/gpu/amd.c owns the library and lends it out, locked, with radeon_begin.

   All of these interfaces look alike: a service hands out one object per display or GPU,
   and the object can be asked whether it is supported, what it is set to, and to change it.
   So they are a table here, by the position of each call in its interface (ADLX SDK:
   IDisplays.h, IDisplaySettings.h, I3DSettings.h). On x64 every one of these calls takes its
   arguments the same way.

   The driver keeps what is set, so the values from before go into the journal. */

typedef int (__stdcall *fn_get)(void *self, void *out);
typedef int (__stdcall *fn_set)(void *self, int v);
typedef int (__stdcall *fn_item)(void *self, void *of, void **out);
typedef int (__stdcall *fn_at)(void *self, uint32_t i, void **out);
typedef uint32_t (__stdcall *fn_count)(void *self);

#define CALL(T, p, slot) ((T)(*(void ***)(p))[slot])
#define FREE(p) do { if (p) { CALL(fn_count, p, 1)(p); (p) = NULL; } } while (0)

enum { SYS_DISPLAYS = 3, SYS_3D = 7 };              /* IADLXSystem */
enum { LIST_BEGIN = 5, LIST_END = 6, LIST_AT = 11 };
enum { DS_LIST = 4, DS_CUSTOM = 18 };               /* IADLXDisplayServices */
enum { DISP_UID = 13 };                             /* IADLXDisplay */
enum { SUPPORTED = 3 };                             /* of every setting */

enum { BY_DISPLAY, BY_GPU };
enum { IS_BOOL, IS_INT, IS_AF, IS_TESS };

typedef struct {
    const char *key;
    const wchar_t *label;
    const wchar_t *const *choices;                  /* NULL = a switch */
    uint8_t by, item, get, set, kind, page;
    int16_t order;
    uint16_t flags;
} feat;

static const wchar_t *const fit_ch[] = { L"Keep the shape", L"Fill the screen", L"Centered", NULL };
static const wchar_t *const sync_ch[] = { L"Always off", L"Off, unless the game asks", L"On, unless the game asks", L"Always on", NULL };
static const wchar_t *const af_ch[] = { L"The game decides", L"2x", L"4x", L"8x", L"16x", NULL };
static const wchar_t *const tess_ch[] = { L"The game decides", L"AMD optimized", L"Off", L"2x", L"4x", L"6x", L"8x", L"16x", L"32x", L"64x", NULL };
static const uint8_t tess_lv[] = { 0, 0, 1, 2, 4, 6, 8, 16, 32, 64 };

static const feat F[] = {
    { "radeon.gpuscale", L"GPU scaling", NULL, BY_DISPLAY, 11, 4, 5, IS_BOOL, PG_DISPLAY, 31, CF_FLICKER },
    { "radeon.scalemode", L"Lower resolutions", fit_ch, BY_DISPLAY, 12, 4, 5, IS_INT, PG_DISPLAY, 32, CF_FLICKER },
    { "radeon.intscale", L"Integer scaling", NULL, BY_DISPLAY, 13, 4, 5, IS_BOOL, PG_DISPLAY, 33, CF_FLICKER },
    { "radeon.vsr", L"Virtual Super Resolution", NULL, BY_DISPLAY, 10, 4, 5, IS_BOOL, PG_DISPLAY, 34, CF_FLICKER },
    { "radeon.varibright", L"Vari-Bright", NULL, BY_DISPLAY, 19, 4, 5, IS_BOOL, PG_DISPLAY, 35, 0 },
    { "radeon.vsync", L"V-Sync", sync_ch, BY_GPU, 8, 5, 6, IS_INT, PG_GPU, 164, CF_ADVANCED },
    { "radeon.enhsync", L"Enhanced Sync", NULL, BY_GPU, 7, 4, 5, IS_BOOL, PG_GPU, 165, CF_ADVANCED },
    { "radeon.tess", L"Tessellation", tess_ch, BY_GPU, 13, 0, 0, IS_TESS, PG_GPU, 166, CF_ADVANCED },
    { "radeon.af", L"Texture filtering", af_ch, BY_GPU, 12, 0, 0, IS_AF, PG_GPU, 167, CF_ADVANCED },
    { "radeon.mlaa", L"Morphological anti-aliasing", NULL, BY_GPU, 11, 4, 5, IS_BOOL, PG_GPU, 168, CF_ADVANCED },
};
#define NF PH_ARRAY(F)
#define PER 6                                       /* displays or GPUs */

/* the values from before, by the display they belong to: it may be unplugged when they go back */
typedef struct { uint64_t uid[2][PER]; int8_t orig[NF][PER]; } saved;    /* uid 0 = free, orig -1 = not changed */
static saved sv;
static ph_ctl ctls[NF + 6];

static int held(int f) { int n = 0; for (int i = 0; i < PER; i++) n += sv.orig[f][i] >= 0; return n; }

static void journal(void)
{
    int any = 0;
    for (int f = 0; f < NF; f++) any += held(f);
    jr_put(JR_ANY, L"RadeonDisplay", &sv, any ? sizeof sv : 0);
}

/* the place of a display in sv; add: a new one takes a place that nothing waits for */
static int place(int by, uint64_t uid, int add)
{
    for (int i = 0; i < PER; i++) if (sv.uid[by][i] == uid) return i;
    for (int i = 0; add && i < PER; i++) {
        int busy = 0;
        for (int f = 0; f < NF; f++) busy |= F[f].by == by && sv.orig[f][i] >= 0;
        if (!busy) { sv.uid[by][i] = uid; return i; }
    }
    return -1;
}

/* ---------- one setting of one display or GPU ---------- */

static int rd(int kind, void *o, int get, int *v)
{
    uint8_t b = 0;
    int m = 0, l = 0;
    switch (kind) {
    case IS_BOOL: if (CALL(fn_get, o, get)(o, &b)) return -1; *v = b != 0; return 0;
    case IS_INT: if (CALL(fn_get, o, get)(o, &m)) return -1; *v = m; return 0;
    case IS_AF:                                     /* on, then the level */
        if (CALL(fn_get, o, 4)(o, &b)) return -1;
        if (!b) { *v = 0; return 0; }
        if (CALL(fn_get, o, 5)(o, &l)) return -1;
        *v = l >= 16 ? 4 : l >= 8 ? 3 : l >= 4 ? 2 : 1;
        return 0;
    default:                                        /* tessellation: 0 AMD's, 1 the game's, 2 a level */
        if (CALL(fn_get, o, 4)(o, &m)) return -1;
        if (m != 2) { *v = m == 0; return 0; }
        if (CALL(fn_get, o, 5)(o, &l)) return -1;
        for (int i = 2; i < PH_ARRAY(tess_lv); i++) if (tess_lv[i] == l) { *v = i; return 0; }
        return -1;
    }
}

static int wr(int kind, void *o, int set, int v)
{
    switch (kind) {
    case IS_BOOL: case IS_INT: return CALL(fn_set, o, set)(o, v) ? -1 : 0;
    case IS_AF:
        if (v && CALL(fn_set, o, 7)(o, 1 << v)) return -1;
        return CALL(fn_set, o, 6)(o, v != 0) ? -1 : 0;
    default:
        if (v < 2) return CALL(fn_set, o, 6)(o, !v) ? -1 : 0;
        return CALL(fn_set, o, 6)(o, 2) || CALL(fn_set, o, 7)(o, tess_lv[v]) ? -1 : 0;
    }
}

/* ---------- walking them ---------- */

typedef struct { void *svc, *of[PER]; uint64_t uid[PER]; int n, mine; } walk;

static int walk_begin(walk *w, int by)
{
    void *sys, **gpu;
    int n;
    ZeroMemory(w, sizeof *w);
    if (radeon_begin(&sys, &gpu, &n)) return -1;    /* the lock is held from here on, also after a -1 below */
    if (by == BY_GPU) {
        if (CALL(fn_get, sys, SYS_3D)(sys, &w->svc) || !w->svc) goto no;
        for (; w->n < n && w->n < PER; w->n++) { w->of[w->n] = gpu[w->n]; w->uid[w->n] = (uint64_t)w->n + 1; }
        return 0;
    }
    void *list = NULL;
    w->mine = 1;
    if (CALL(fn_get, sys, SYS_DISPLAYS)(sys, &w->svc) || !w->svc) goto no;
    if (CALL(fn_get, w->svc, DS_LIST)(w->svc, &list) || !list) goto no;
    for (uint32_t i = CALL(fn_count, list, LIST_BEGIN)(list), e = CALL(fn_count, list, LIST_END)(list); i != e && w->n < PER; i++)
        if (!CALL(fn_at, list, LIST_AT)(list, i, &w->of[w->n]) && w->of[w->n]) {
            size_t id = 0;
            if (CALL(fn_get, w->of[w->n], DISP_UID)(w->of[w->n], &id) || !id) id = w->n + 1u;
            w->uid[w->n++] = id;
        }
    FREE(list);
    return 0;
no:
    FREE(w->svc);
    radeon_end();
    return -1;
}

static void walk_end(walk *w)
{
    for (int i = 0; w->mine && i < w->n; i++) FREE(w->of[i]);
    FREE(w->svc);
    radeon_end();
}

/* the setting's object, if this display or GPU has it */
static void *item(const walk *w, int i, int slot)
{
    void *o = NULL;
    uint8_t ok = 0;
    if (CALL(fn_item, w->svc, slot)(w->svc, w->of[i], &o) || !o) return NULL;
    if (CALL(fn_get, o, SUPPORTED)(o, &ok) || !ok) FREE(o);
    return o;
}

/* v -1: back to what each had; one that is not connected keeps its place until it is */
static int put(int f, int v)
{
    walk w;
    int done = 0, bad = 0, by = F[f].by;
    if (walk_begin(&w, by)) return -1;
    for (int i = 0; i < w.n; i++) {
        int now, at = place(by, w.uid[i], v >= 0);
        if (at < 0 || (v < 0 && sv.orig[f][at] < 0)) continue;
        void *p = item(&w, i, F[f].item);
        if (!p) continue;
        if (rd(F[f].kind, p, F[f].get, &now)) { FREE(p); continue; }
        if (v >= 0 && sv.orig[f][at] < 0 && now != v) {
            sv.orig[f][at] = (int8_t)now;
            journal();
        }
        int to = v >= 0 ? v : sv.orig[f][at];
        if (now != to && wr(F[f].kind, p, F[f].set, to)) bad = 1;
        else {
            done++;
            if (to == sv.orig[f][at]) sv.orig[f][at] = -1;
        }
        FREE(p);
    }
    walk_end(&w);
    journal();
    return done && !bad ? 0 : -1;
}

static int f_get(ph_ctl *c, int32_t *out)
{
    walk w;
    int r = -1, v;
    const feat *f = &F[c->arg];
    if (walk_begin(&w, f->by)) return -1;
    for (int i = 0; i < w.n && r; i++) {
        void *p = item(&w, i, f->item);
        if (p && !rd(f->kind, p, f->get, &v)) { *out = v; r = 0; }
        FREE(p);
    }
    walk_end(&w);
    return r;
}

static int f_set(ph_ctl *c, int32_t v) { return put(c->arg, v); }
static void f_release(ph_ctl *c) { if (held(c->arg)) put(c->arg, -1); }

static int sub_int(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"With GPU scaling on", n); return TONE_DIM; }

/* ---------- refresh rates that the screen does not list ----------
   The driver works out the timing (CVT, reduced blanking) and offers the mode to Windows. It
   stays there until it is removed; the Refresh rate row then has it, with its usual question. */

typedef struct {
    int w, h, hz, scan, standard;
    long clock;
    int timing[11];
} mode;                                             /* ADLX_CustomResolution */
typedef int (__stdcall *fn_setmode)(void *self, mode m);
enum { CR_LIST = 4, CR_NOW = 5, CR_NEW = 6, CR_DEL = 7, RES_GET = 3, RES_SET = 4, CVT_RB = 1 };

enum { X_HDR = NF, X_RHDR, X_HZ, X_ADD, X_DEL, X_N };

static void mode_key(char *k, int n, uint64_t uid, const mode *m) { ph_snprintf(k, n, "%llx.%dx%d.%d", (unsigned long long)uid, m->w, m->h, m->hz); }

static int mode_add(ph_ctl *c, int32_t v)
{
    walk w;
    int r = -1, hz = ctls[X_HZ].val;
    (void)c; (void)v;
    if (walk_begin(&w, BY_DISPLAY)) return -1;
    for (int i = 0; i < w.n && r; i++) {
        void *cr = item(&w, i, DS_CUSTOM), *res = NULL;
        mode m;
        if (cr && !CALL(fn_get, cr, CR_NOW)(cr, &res) && res && !CALL(fn_get, res, RES_GET)(res, &m)) {
            m.hz = hz;
            m.standard = CVT_RB;
            if (!CALL(fn_setmode, res, RES_SET)(res, m) && !CALL(fn_get, cr, CR_NEW)(cr, res)) {
                char k[40];
                r = 0;
                mode_key(k, sizeof k, w.uid[i], &m);
                cfg_set_str("radeon.rates", k, "1");
                cfg_mark_dirty();
            }
        }
        FREE(res);
        FREE(cr);
    }
    walk_end(&w);
    ui_toast(r ? L"The driver does not take this refresh rate" : L"Added. Pick it under Refresh rate");
    return 0;
}

/* only those that were added here */
static int mode_del(ph_ctl *c, int32_t v)
{
    walk w;
    int gone = 0, left = 0;
    (void)c; (void)v;
    if (walk_begin(&w, BY_DISPLAY)) return -1;
    for (int i = 0; i < w.n; i++) {
        void *cr = item(&w, i, DS_CUSTOM), *list = NULL;
        if (cr && !CALL(fn_get, cr, CR_LIST)(cr, &list) && list)
            for (uint32_t k = CALL(fn_count, list, LIST_BEGIN)(list), e = CALL(fn_count, list, LIST_END)(list); k != e; k++) {
                void *res = NULL;
                mode m;
                char hz[40], on[4];
                if (CALL(fn_at, list, LIST_AT)(list, k, &res) || !res) continue;
                if (!CALL(fn_get, res, RES_GET)(res, &m)) {
                    mode_key(hz, sizeof hz, w.uid[i], &m);
                    if (cfg_get_str("radeon.rates", hz, on, sizeof on)) { if (CALL(fn_get, cr, CR_DEL)(cr, res)) left++; else gone++; }
                }
                FREE(res);
            }
        FREE(list);
        FREE(cr);
    }
    walk_end(&w);
    if (!left) { cfg_clear("radeon.rates"); cfg_mark_dirty(); }
    ui_toast(left ? L"In use now. Choose another refresh rate first" : gone ? L"Removed" : L"There is none");
    return 0;
}

static int store(ph_ctl *c, int32_t v) { c->val = v; return 0; }
static void fmt_hz(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; ph_swprintf(b, n, L"%d Hz", v); }

/* ---------- called by gpu/amd.c ---------- */

void radeon_display_init(void)
{
    walk w;
    int seen = 0, custom = 0;
    uint8_t there[NF] = { 0 };
    if (jr_get(JR_ANY, L"RadeonDisplay", &sv, sizeof sv) != sizeof sv) { ZeroMemory(&sv, sizeof sv); memset(sv.orig, -1, sizeof sv.orig); }
    for (int by = BY_DISPLAY; by <= BY_GPU; by++) {
        if (walk_begin(&w, by)) continue;
        for (int i = 0; i < w.n; i++) {
            void *p;
            for (int f = 0; f < NF; f++) if (F[f].by == by && (p = item(&w, i, F[f].item))) { there[f] = 1; FREE(p); }
            if (by == BY_DISPLAY && (p = item(&w, i, DS_CUSTOM))) { custom = 1; FREE(p); }
        }
        walk_end(&w);
    }
    for (int f = 0; f < NF; f++) if (held(f)) put(f, -1);           /* left by a run that was ended */
    ctls[X_HDR] = (ph_ctl){ .label = L"Radeon picture", .type = CT_HEADER, .page = PG_DISPLAY, .order = 30 };
    for (int f = 0; f < NF; f++) {
        int n = 0;
        while (F[f].choices && F[f].choices[n]) n++;
        ctls[f] = (ph_ctl){ .key = F[f].key, .label = F[f].label, .type = F[f].choices ? CT_CHOICE : CT_TOGGLE, .page = F[f].page, .order = F[f].order,
                            .flags = (uint16_t)(CF_OPTIONAL | CF_PROFILE | F[f].flags | (there[f] ? 0 : CF_HIDDEN)), .choices = F[f].choices,
                            .fmt = F[f].choices ? NULL : fmt_onoff, .get = f_get, .set = f_set, .release = f_release, .arg = f };
        if (F[f].item == 13 && F[f].by == BY_DISPLAY) ctls[f].sub = sub_int;
        if (there[f] && F[f].page == PG_DISPLAY) seen = 1;
        int32_t v;
        if (there[f] && !f_get(&ctls[f], &v)) ctls[f].def = v;
    }
    if (!seen) ctls[X_HDR].flags |= CF_HIDDEN;
    uint16_t h = custom ? 0 : CF_HIDDEN;
    ctls[X_RHDR] = (ph_ctl){ .label = L"More refresh rates", .type = CT_HEADER, .page = PG_DISPLAY, .order = 36, .flags = h };
    ctls[X_HZ] = (ph_ctl){ .key = "radeon.newrate", .label = L"New refresh rate", .type = CT_SLIDER, .page = PG_DISPLAY, .order = 37, .min = 30, .max = 240,
                           .step = 1, .def = 40, .val = 40, .fmt = fmt_hz, .set = store, .flags = h };
    ctls[X_ADD] = (ph_ctl){ .key = "radeon.addrate", .label = L"Add it", .type = CT_ACTION, .page = PG_DISPLAY, .order = 38, .set = mode_add,
                            .flags = (uint16_t)(h | CF_NOSAVE | CF_NOPIN | CF_CONFIRM),
                            .desc = L"The graphics driver then offers this refresh rate too. It stays after Phawx ON exits, until you remove it here. "
                                    L"Not every screen can show it: when you choose it, the old one comes back by itself unless you keep it." };
    ctls[X_DEL] = (ph_ctl){ .key = "radeon.delrate", .label = L"Remove the added ones", .type = CT_ACTION, .page = PG_DISPLAY, .order = 39,
                            .set = mode_del, .flags = (uint16_t)(h | CF_NOSAVE | CF_NOPIN) };
    ph_register_ctls(ctls, X_N);
}

void radeon_display_shutdown(void) { for (int f = 0; f < NF; f++) if (held(f)) put(f, -1); }
