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
typedef int (__stdcall *fn_takes)(void *self, int v, uint8_t *ok);

#define CALL(T, p, slot) ((T)(*(void ***)(p))[slot])
#define FREE(p) do { if (p) { CALL(fn_count, p, 1)(p); (p) = NULL; } } while (0)

enum { SYS_DISPLAYS = 3, SYS_3D = 7 };              /* IADLXSystem */
enum { LIST_BEGIN = 5, LIST_END = 6, LIST_AT = 11 };
enum { DS_LIST = 4, DS_CUSTOM = 18 };               /* IADLXDisplayServices */
enum { DISP_EDID = 7, DISP_UID = 13 };              /* IADLXDisplay */
enum { GPU_DEV = 14, GPU_SUB = 16 };                /* IADLXGPU */
enum { SUPPORTED = 3 };                             /* of every setting */

enum { BY_DISPLAY, BY_GPU };
enum { IS_BOOL, IS_INT, IS_AF, IS_TESS, IS_VARI, IS_BPC };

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
static const wchar_t *const vari_ch[] = { L"Off", L"On", L"Brightest", L"Bright", L"Balanced", L"Save battery", L"Save the most", NULL };
static const wchar_t *const bpc_ch[] = { L"6 bits", L"8 bits", L"10 bits", L"12 bits", NULL };
static const uint8_t tess_lv[] = { 0, 0, 1, 2, 4, 6, 8, 16, 32, 64 };

static const feat F[] = {
    { "radeon.gpuscale", L"GPU scaling", NULL, BY_DISPLAY, 11, 4, 5, IS_BOOL, PG_DISPLAY, 31, CF_FLICKER },
    { "radeon.scalemode", L"Lower resolutions", fit_ch, BY_DISPLAY, 12, 4, 5, IS_INT, PG_DISPLAY, 32, CF_FLICKER },
    { "radeon.intscale", L"Integer scaling", NULL, BY_DISPLAY, 13, 4, 5, IS_BOOL, PG_DISPLAY, 33, CF_FLICKER },
    { "radeon.vsr", L"Virtual Super Resolution", NULL, BY_DISPLAY, 10, 4, 5, IS_BOOL, PG_DISPLAY, 34, CF_FLICKER },
    { "radeon.varibright", L"Vari-Bright", vari_ch, BY_DISPLAY, 19, 4, 5, IS_VARI, PG_DISPLAY, 35, 0 },
    { "radeon.vsync", L"V-Sync", sync_ch, BY_GPU, 8, 5, 6, IS_INT, PG_GPU, 164, CF_ADVANCED },
    { "radeon.enhsync", L"Enhanced Sync", NULL, BY_GPU, 7, 4, 5, IS_BOOL, PG_GPU, 165, CF_ADVANCED },
    { "radeon.tess", L"Tessellation", tess_ch, BY_GPU, 13, 0, 0, IS_TESS, PG_GPU, 166, CF_ADVANCED },
    { "radeon.af", L"Texture filtering", af_ch, BY_GPU, 12, 0, 0, IS_AF, PG_GPU, 167, CF_ADVANCED },
    { "radeon.mlaa", L"Morphological anti-aliasing", NULL, BY_GPU, 11, 4, 5, IS_BOOL, PG_GPU, 168, CF_ADVANCED },
    { "radeon.depth", L"Color depth", bpc_ch, BY_DISPLAY, 14, 4, 5, IS_BPC, PG_DISPLAY, 36, CF_FLICKER | CF_ADVANCED },    /* last: the journal is in this order */
};
#define NF PH_ARRAY(F)
#define PER 6                                       /* displays or GPUs */

/* the values from before, by the display they belong to: it may be unplugged when they go back */
typedef struct { uint64_t uid[2][PER]; int8_t orig[NF][PER]; } saved;    /* uid 0 = free, orig -1 = not changed */
#define OLD_SAVED 160                               /* up to 1.8.0: the same without the color depth */
static saved sv;
static ph_ctl ctls[NF + 1];                         /* and their title */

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
    case IS_BPC: if (CALL(fn_get, o, get)(o, &m) || m < 1 || m > 4) return -1; *v = m - 1; return 0;    /* 0 = it does not know */
    case IS_AF:                                     /* on, then the level */
        if (CALL(fn_get, o, 4)(o, &b)) return -1;
        if (!b) { *v = 0; return 0; }
        if (CALL(fn_get, o, 5)(o, &l)) return -1;
        *v = l >= 16 ? 4 : l >= 8 ? 3 : l >= 4 ? 2 : 1;
        return 0;
    case IS_VARI:                                   /* on or off, and the level it has in either case, 0 = not said */
        if (CALL(fn_get, o, 4)(o, &b)) return -1;
        *v = b != 0;
        for (l = 1; l <= 5; l++) if (b = 0, !CALL(fn_get, o, 5 + l)(o, &b) && b) { *v |= l << 1; break; }
        return 0;
    default:                                        /* tessellation: 0 AMD's, 1 the game's, 2 a level */
        if (CALL(fn_get, o, 4)(o, &m)) return -1;
        if (m != 2) { *v = m == 0; return 0; }
        if (CALL(fn_get, o, 5)(o, &l)) return -1;
        for (int i = 2; i < PH_ARRAY(tess_lv); i++) if (tess_lv[i] == l) { *v = i; return 0; }
        return -1;
    }
}

/* What a row's choice asks for, from what is set now and what was before (-1 = the same), and the
   choice that what is set now stands for. Vari-Bright: 1 is on at the level the driver had, which
   is all that 1.7.0 knew and saved. */
static int goal(int kind, int v, int now, int was) { return kind != IS_VARI ? v : v > 1 ? (v - 1) << 1 | 1 : v ? (was >= 0 ? was : now) | 1 : now & ~1; }
static int shown(int kind, int now) { return kind != IS_VARI ? now : now & 1 ? (now >> 1) + 1 : 0; }

static int wr(int kind, void *o, int set, int v, int now)
{
    int bad = 0;
    switch (kind) {
    case IS_BOOL: case IS_INT: return CALL(fn_set, o, set)(o, v) ? -1 : 0;
    case IS_BPC: return CALL(fn_set, o, set)(o, v + 1) ? -1 : 0;
    case IS_AF:
        if (v && CALL(fn_set, o, 7)(o, 1 << v)) return -1;
        return CALL(fn_set, o, 6)(o, v != 0) ? -1 : 0;
    case IS_VARI:                                   /* the level is taken while it is on */
        if (v >> 1 && v >> 1 != now >> 1) {
            if (!(now & 1) && CALL(fn_set, o, set)(o, 1)) return -1;
            now |= 1;
            bad = (int)CALL(fn_count, o, 10 + (v >> 1))(o);
        }
        if ((now ^ v) & 1) bad |= CALL(fn_set, o, set)(o, v & 1);
        return bad ? -1 : 0;
    default:
        if (v < 2) return CALL(fn_set, o, 6)(o, !v) ? -1 : 0;
        return CALL(fn_set, o, 6)(o, 2) || CALL(fn_set, o, 7)(o, tess_lv[v]) ? -1 : 0;
    }
}

/* ---------- walking them ---------- */

typedef struct { void *svc, *of[PER]; uint64_t uid[PER]; int n, mine; } walk;

static uint32_t fnv(uint32_t h, const char *s) { while (s && *s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }

/* a GPU by its device and board: its place among them changes when an external one comes or goes */
static uint64_t gpu_uid(void *g, int at)
{
    const char *dev = NULL, *sub = NULL;
    if (CALL(fn_get, g, GPU_DEV)(g, &dev) || !dev || !*dev) return (uint64_t)at + 1;
    if (CALL(fn_get, g, GPU_SUB)(g, &sub)) sub = NULL;
    return 1ull << 32 | fnv(fnv(2166136261u, dev), sub);
}

static int walk_begin(walk *w, int by)
{
    void *sys, **gpu;
    int n;
    ZeroMemory(w, sizeof *w);
    if (radeon_begin(&sys, &gpu, &n)) return -1;    /* the lock is held from here on, also after a -1 below */
    if (by == BY_GPU) {
        if (CALL(fn_get, sys, SYS_3D)(sys, &w->svc) || !w->svc) goto no;
        for (; w->n < n && w->n < PER; w->n++) {
            uint64_t id = gpu_uid(w->of[w->n] = gpu[w->n], w->n);
            for (int i = 0; i < w->n; i++) if (w->uid[i] == id) id += 1ull << 33;       /* two of a kind */
            w->uid[w->n] = id;
        }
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
        uint8_t ok = 0;
        int now, at = place(by, w.uid[i], v >= 0);
        if (at < 0 || (v < 0 && sv.orig[f][at] < 0)) continue;
        void *p = item(&w, i, F[f].item);
        if (!p) continue;
        if (rd(F[f].kind, p, F[f].get, &now)) { FREE(p); continue; }
        /* a depth is for the TV that takes it: the built-in screen keeps its own */
        if (F[f].kind == IS_BPC && v >= 0 && (CALL(fn_takes, p, 6)(p, v + 1, &ok) || !ok)) { FREE(p); continue; }
        int to = v >= 0 ? goal(F[f].kind, v, now, sv.orig[f][at]) : sv.orig[f][at];
        if (v >= 0 && sv.orig[f][at] < 0 && now != to) {
            sv.orig[f][at] = (int8_t)now;
            journal();
        }
        if (now != to && wr(F[f].kind, p, F[f].set, to, now)) bad = 1;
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
        if (p && !rd(f->kind, p, f->get, &v)) { *out = shown(f->kind, v); r = 0; }
        FREE(p);
    }
    walk_end(&w);
    return r;
}

static int f_set(ph_ctl *c, int32_t v) { return put(c->arg, v); }
static void f_release(ph_ctl *c) { if (held(c->arg)) put(c->arg, -1); }

static int sub_int(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"With GPU scaling on", n); return TONE_DIM; }
static int sub_depth(const ph_ctl *c, wchar_t *b, int n) { (void)c; lstrcpynW(b, L"On a TV, 8 bits can allow a higher rate", n); return TONE_DIM; }

/* ---------- modes that the screen does not list ----------
   The driver works out the timing (CVT, reduced blanking) and offers the mode to Windows. It
   stays there until it is removed. The rows for it are in sys/display.c. */

typedef struct {
    int w, h, hz, scan, standard;
    long clock;
    int timing[11];                                 /* flags, totals, then the active width and height */
} mode;                                             /* ADLX_CustomResolution */
typedef int (__stdcall *fn_setmode)(void *self, mode m);
enum { CR_LIST = 4, CR_NOW = 5, CR_NEW = 6, CR_DEL = 7, RES_GET = 3, RES_SET = 4, CVT_RB = 1 };
#define ADDED "radeon.rates"

static void mode_key(char *k, int n, uint64_t uid, const mode *m) { ph_snprintf(k, n, "%llx.%dx%d.%d", (unsigned long long)uid, m->w, m->h, m->hz); }

static int hex(const char *s, int i)
{
    int v = 0;
    for (s += 2 * i, i = 0; i < 2; i++) {
        int c = s[i] | 32;
        if ((s[i] < '0' || s[i] > '9') && (c < 'a' || c > 'f')) return -1;
        v = v << 4 | (s[i] <= '9' ? s[i] - '0' : c - 'a' + 10);
    }
    return v;
}

/* the screen's EDID, which ADLX gives as text, says that it is s: 1 yes, 0 no, -1 it does not say */
static int is_screen(void *d, const ph_screen *s)
{
    static const char head[] = "00ffffffffffff00";
    const char *e = NULL;
    char id[17];
    int b[4];
    if (CALL(fn_get, d, DISP_EDID)(d, &e) || !e) return -1;
    for (int i = 0; head[i]; i++) if ((e[i] | 32) != (head[i] | 32)) return -1;
    for (int i = 0; i < 4; i++) if ((b[i] = hex(e, 8 + i)) < 0) return -1;
    ph_snprintf(id, sizeof id, "%c%c%c%02X%02X", '@' + (b[0] >> 2 & 31), '@' + ((b[0] & 3) << 3 | b[1] >> 5), '@' + (b[1] & 31), b[3], b[2]);
    return !lstrcmpiA(id, s->mon);
}

static int mode_now(void *cr, mode *m, void **res)
{
    *res = NULL;
    return CALL(fn_get, cr, CR_NOW)(cr, res) || !*res || CALL(fn_get, *res, RES_GET)(*res, m) ? -1 : 0;
}

/* which of them Windows' s is: by its EDID, then by the mode it is in; -1 = cannot be told */
static int pick(walk *w, const ph_screen *s)
{
    int is[PER], yes = 0, at = -1, n = 0;
    if (w->n == 1 && s->only) return 0;
    for (int i = 0; i < w->n; i++) yes += (is[i] = is_screen(w->of[i], s)) == 1;
    for (int i = 0; i < w->n; i++) {
        if (yes ? is[i] != 1 : !is[i]) continue;
        if (yes != 1) {
            void *cr = item(w, i, DS_CUSTOM), *res = NULL;
            mode m;
            int same = cr && !mode_now(cr, &m, &res) && (m.w == s->w ? m.h == s->h : m.w == s->h && m.h == s->w) && m.hz >= s->hz - 1 && m.hz <= s->hz + 1;
            FREE(res);
            FREE(cr);
            if (!same) continue;
        }
        at = i;
        n++;
    }
    return n == 1 ? at : -1;
}

static int mode_add(walk *w, const ph_screen *s, int wd, int ht, int hz)
{
    int at = pick(w, s), r = MD_REFUSED;
    if (at < 0) return MD_WHICH;
    void *cr = item(w, at, DS_CUSTOM), *res = NULL;
    mode m;
    if (cr && !mode_now(cr, &m, &res)) {
        int turned = (m.w < m.h) != (wd < ht);      /* a panel built upright: Windows turns the picture */
        m.w = m.timing[3] = turned ? ht : wd;
        m.h = m.timing[4] = turned ? wd : ht;
        m.hz = hz;
        m.standard = CVT_RB;
        if (!CALL(fn_setmode, res, RES_SET)(res, m) && !CALL(fn_get, cr, CR_NEW)(cr, res)) {
            char k[48];
            mode_key(k, sizeof k, w->uid[at], &m);
            cfg_set_str(ADDED, k, "1");
            r = 0;
        }
    }
    FREE(res);
    FREE(cr);
    return r;
}

/* only those that were added here; one of a screen that is not connected stays noted */
static int mode_del(walk *w)
{
    int left = 0;
    for (int i = 0; i < w->n; i++) {
        void *cr = item(w, i, DS_CUSTOM), *list = NULL;
        char key[48], on[4];
        int kept = !cr;
        if (cr && (CALL(fn_get, cr, CR_LIST)(cr, &list) || !list)) kept = 1;
        if (list)
            for (uint32_t k = CALL(fn_count, list, LIST_BEGIN)(list), e = CALL(fn_count, list, LIST_END)(list); k != e; k++) {
                void *res = NULL;
                mode m;
                if (CALL(fn_at, list, LIST_AT)(list, k, &res) || !res) continue;
                if (!CALL(fn_get, res, RES_GET)(res, &m)) {
                    mode_key(key, sizeof key, w->uid[i], &m);
                    if (cfg_get_str(ADDED, key, on, sizeof on)) { if (CALL(fn_get, cr, CR_DEL)(cr, res)) kept = left = 1; else cfg_set_str(ADDED, key, NULL); }
                }
                FREE(res);
            }
        FREE(list);
        FREE(cr);
        if (kept) continue;
        ph_snprintf(key, sizeof key, "%llx.", (unsigned long long)w->uid[i]);
        cfg_del_like(ADDED, key);                   /* what the driver has no longer */
    }
    return left ? MD_IN_USE : 0;
}

int radeon_modes(int op, const ph_screen *s, int wd, int ht, int hz)
{
    walk w;
    int r = 0;
    if (walk_begin(&w, BY_DISPLAY)) return op == MD_CAN ? 0 : MD_REFUSED;
    if (op == MD_ADD) r = mode_add(&w, s, wd, ht, hz);
    else if (op == MD_DEL) r = mode_del(&w);
    else for (int i = 0; i < w.n && !r; i++) {
        void *p = item(&w, i, DS_CUSTOM);
        if (p) r = MD_SIZES | MD_RATES;
        FREE(p);
    }
    walk_end(&w);
    return r;
}

/* ---------- called by gpu/amd.c ---------- */

/* show what a screen or GPU has now; a row stays when its screen goes */
static void find(int by)
{
    walk w;
    int32_t v;
    uint8_t there[NF] = { 0 };
    if (walk_begin(&w, by)) return;
    for (int f = 0; f < NF; f++)
        for (int i = 0; i < w.n && F[f].by == by && !there[f]; i++) {
            void *p = item(&w, i, F[f].item);
            if (p) there[f] = 1;
            FREE(p);
        }
    walk_end(&w);
    for (int f = 0; f < NF; f++) {
        if (!there[f] || !(ctls[f].flags & CF_HIDDEN)) continue;
        ctls[f].flags &= (uint16_t)~CF_HIDDEN;
        if (F[f].page == PG_DISPLAY) ctls[NF].flags &= (uint16_t)~CF_HIDDEN;
        if (!f_get(&ctls[f], &v)) { ctls[f].def = v; if (!ctls[f].active) ctls[f].val = v; }
    }
}

/* 1.7.0 wrote down GPUs by their place, from 1 */
static void name_gpus(void)
{
    walk w;
    if (walk_begin(&w, BY_GPU)) return;
    for (int i = 0; i < PER; i++) {
        uint64_t *u = &sv.uid[BY_GPU][i];
        if (*u && *u <= (uint64_t)w.n) *u = w.uid[*u - 1];
    }
    walk_end(&w);
}

void radeon_display_init(void)
{
    int n = jr_get(JR_ANY, L"RadeonDisplay", &sv, sizeof sv);
    if (n == OLD_SAVED) memset(sv.orig[NF - 1], -1, PER);
    else if (n != sizeof sv) { ZeroMemory(&sv, sizeof sv); memset(sv.orig, -1, sizeof sv.orig); }
    if (n == OLD_SAVED || n == sizeof sv) name_gpus();
    for (int f = 0; f < NF; f++) if (held(f)) put(f, -1);           /* left by a run that was ended */
    for (int f = 0; f < NF; f++) {
        ctls[f] = (ph_ctl){ .key = F[f].key, .label = F[f].label, .type = F[f].choices ? CT_CHOICE : CT_TOGGLE, .page = F[f].page, .order = F[f].order,
                            .flags = (uint16_t)(CF_OPTIONAL | CF_PROFILE | CF_HIDDEN | F[f].flags), .choices = F[f].choices,
                            .fmt = F[f].choices ? NULL : fmt_onoff, .get = f_get, .set = f_set, .release = f_release, .arg = f };
        if (F[f].item == 13 && F[f].by == BY_DISPLAY) ctls[f].sub = sub_int;
        if (F[f].kind == IS_BPC) ctls[f].sub = sub_depth;
    }
    ctls[NF] = (ph_ctl){ .label = L"Radeon picture", .type = CT_HEADER, .page = PG_DISPLAY, .order = 30, .flags = CF_HIDDEN };
    find(BY_DISPLAY);
    find(BY_GPU);
    ph_register_ctls(ctls, NF + 1);
}

/* another screen: it gets what the rows say, and one that is back gets back what it had.
   -1 = there is something to do and the library is closed, as after a driver restart */
int radeon_display_screens(void)
{
    int n = 0;
    walk w;
    for (int f = 0; f < NF; f++) n += F[f].by == BY_DISPLAY && (ctls[f].active || held(f));
    if (walk_begin(&w, BY_DISPLAY)) return n ? -1 : 0;
    walk_end(&w);
    find(BY_DISPLAY);
    for (int f = 0; f < NF; f++) {
        ph_ctl *c = &ctls[f];
        if (F[f].by != BY_DISPLAY) continue;
        if (c->active && !(c->flags & CF_HIDDEN)) c->failed = put(f, c->val) != 0;
        else if (held(f)) put(f, -1);
    }
    return 0;
}

void radeon_display_shutdown(void) { for (int f = 0; f < NF; f++) if (held(f)) put(f, -1); }
