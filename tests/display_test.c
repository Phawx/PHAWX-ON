/* The Radeon and Intel display settings on made-up drivers: the real src/gpu/amd_display.c and
   src/gpu/intel_display.c against an ADLX and an IGCL in memory. Does each row change what it
   says on every screen that has it, and is everything as it was afterwards, also after a run
   that was ended, with a screen plugged in or out, or with another GPU?

   make sim     (runs it under wine off Windows) */

#include "phawx.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL display_test.c:%d: %s\n", __LINE__, #c); } } while (0)

/* ---------- what the program lends ---------- */

static ph_ctl *rows[64];
static int nrows, saves;
static BYTE jd[2][2048];
static int jn[2];
static char rates[8][48];                              /* keys in phawx.ini, "" = deleted */
static int nrates(void) { int n = 0; for (int i = 0; i < 8; i++) n += rates[i][0] != 0; return n; }

void ph_register_ctls(ph_ctl *c, int n) { while (n--) rows[nrows++] = c++; }
static ph_ctl *row(const char *k) { for (int i = 0; i < nrows; i++) if (rows[i]->key && !strcmp(rows[i]->key, k)) return rows[i]; return NULL; }
static int ph_do(ph_ctl *c, int32_t v) { int e = c->set(c, v); if (!e) { c->val = v; c->active = 1; } return e; }
static int jx(const wchar_t *n) { return !wcscmp(n, L"IntelDisplay"); }
void jr_put(int s, const wchar_t *n, const void *d, DWORD len) { CHECK(s == JR_ANY && len <= 2048); if (len) memcpy(jd[jx(n)], d, len); jn[jx(n)] = (int)len; }
int jr_get(int s, const wchar_t *n, void *d, DWORD cap) { (void)s; int i = jx(n); if (!jn[i] || (DWORD)jn[i] > cap) return 0; memcpy(d, jd[i], jn[i]); return jn[i]; }
void cfg_mark_dirty(void) { saves++; }
static int rate(const char *k) { for (int i = 0; i < 8; i++) if (!strcmp(rates[i], k)) return i; return -1; }
int cfg_set_str(const char *s, const char *k, const char *v)
{
    (void)s;
    int i = rate(k);
    if (i < 0 && v) i = rate("");
    if (i >= 0) lstrcpynA(rates[i], v ? k : "", 48);
    return 0;
}
int cfg_get_str(const char *s, const char *k, char *b, int n) { (void)s; if (rate(k) < 0) return 0; lstrcpynA(b, "1", n); return 1; }
void cfg_front_sync(int a) { (void)a; }
static int loads;
void cfg_load_row(ph_ctl *c, const wchar_t *e) { CHECK(c->held && !wcscmp(e, L"g.exe")); c->held = 0; loads++; }
void cfg_del_like(const char *s, const char *h) { (void)s; for (int i = 0; i < 8; i++) if (!strncmp(rates[i], h, strlen(h))) rates[i][0] = 0; }
/* Windows knows the screens on targets 11 and 12; what stands there may be swapped */
static uint64_t win_uid[2] = { 0xA1, 0xB2 };
uint64_t display_uid(const LUID *a, uint32_t t) { return a->LowPart == 77 && t >= 11 && t <= 12 ? win_uid[t - 11] : 0; }
void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n) { (void)c; lstrcpynW(b, v ? L"On" : L"Off", n); }
int ph_snprintf(char *b, int n, const char *f, ...) { va_list a; va_start(a, f); int r = _vsnprintf(b, (size_t)n, f, a); va_end(a); return r; }
int ph_swprintf(wchar_t *b, int n, const wchar_t *f, ...) { va_list a; va_start(a, f); int r = _vsnwprintf(b, (size_t)n, f, a); va_end(a); return r; }

/* ---------- an ADLX: two screens, one Radeon ---------- */

enum { O_SYS, O_DS, O_3D, O_LIST, O_DISP, O_GPU, O_SET, O_CUSTOM, O_RES, O_RLIST };
typedef struct obj obj;
struct obj { void **vt; int type, a, b, refs; };
static void *VT[10][24];
static obj pool[4096];
static int npool, live, depth, refuse;

typedef struct { int w, h, hz, scan, standard; long clock; int t[11]; } mode;
static int unplugged;
static mode modes[2][8], now_mode[2];
static int nmodes[2];
static struct { int have, v, lv; } st[2][24];           /* by screen or GPU, by the slot that hands it out */
#define GPU_ST(slot) st[0][slot]
static int s3d[24][3];                                  /* have, value, level */

static obj *mk(int type, int a, int b) { obj *o = &pool[npool++ % 4096]; *o = (obj){ VT[type], type, a, b, 1 }; live++; return o; }
static long __stdcall o_release(obj *o) { CHECK(o->refs == 1); o->refs = 0; live--; return 0; }
static int __stdcall never(obj *o) { printf("  FAIL a call that is not there, type %d\n", o->type); fails++; return 1; }
static int __stdcall sys_ds(obj *o, obj **r) { (void)o; *r = mk(O_DS, 0, 0); return 0; }
static int __stdcall sys_3d(obj *o, obj **r) { (void)o; *r = mk(O_3D, 0, 0); return 0; }
static int __stdcall ds_list(obj *o, obj **r) { (void)o; *r = mk(O_LIST, 0, 0); return 0; }
static uint32_t __stdcall l_begin(obj *o) { (void)o; return 0; }
static uint32_t __stdcall l_end(obj *o) { return o->type == O_LIST ? unplugged ? 1u : 2u : (uint32_t)nmodes[o->a]; }
static int __stdcall l_at(obj *o, uint32_t i, obj **r) { *r = o->type == O_LIST ? mk(O_DISP, (int)i, 0) : mk(O_RES, o->a, (int)i); return 0; }
#define DS(slot) static int __stdcall ds_##slot(obj *o, obj *d, obj **r) { (void)o; CHECK(d->type == O_DISP && d->refs == 1); *r = mk(slot == 18 ? O_CUSTOM : O_SET, d->a, slot); return 0; }
DS(10) DS(11) DS(12) DS(13) DS(14) DS(18) DS(19)
#define T3(slot) static int __stdcall t3_##slot(obj *o, obj *g, obj **r) { (void)o; CHECK(g->type == O_GPU); *r = mk(O_SET, 100 + g->a, slot); return 0; }
static int swapped;                                     /* an external GPU came: this one is no longer the first */
static int __stdcall g_dev(obj *o, const char **t) { *t = o->a ? "744C" : "15BF"; return 0; }
static int __stdcall g_sub(obj *o, const char **t) { (void)o; *t = "1458"; return 0; }
T3(7) T3(8) T3(11) T3(12) T3(13)

static int __stdcall c_sup(obj *o, uint8_t *b) { *b = 1; return 0; }
static int __stdcall set_sup(obj *o, uint8_t *b) { *b = (uint8_t)(o->a == 101 ? 0 : o->a == 100 ? s3d[o->b][0] : st[o->a][o->b].have); return 0; }
/* the calls of the settings objects by slot; which one is which depends on the setting, as in the SDK */
static int *val(obj *o) { return o->a == 100 ? &s3d[o->b][1] : &st[o->a][o->b].v; }
static int is_bool(obj *o) { return o->a == 100 ? o->b == 7 || o->b == 11 : o->b != 12 && o->b != 14; }
static int __stdcall s4(obj *o, void *r)
{
    if (o->a == 100 && o->b == 8) *(uint8_t *)r = 1;
    else if (o->a == 100 && o->b == 13) *(int *)r = *val(o);
    else if (is_bool(o) || o->b == 12 || o->b == 14) { if (o->a != 100 && (o->b == 12 || o->b == 14)) *(int *)r = *val(o); else *(uint8_t *)r = (uint8_t)*val(o); }
    return 0;
}
static int writes;                                      /* to the setting that is looked at */
static int __stdcall s5(obj *o, intptr_t v)
{
    if (o->a == 100 && o->b == 8) { *(int *)v = *val(o); return 0; }
    if (o->a == 100 && o->b >= 12) { *(int *)v = s3d[o->b][2]; return 0; }
    if (refuse) return 1;
    writes++;
    *val(o) = is_bool(o) ? (uint8_t)v : (int)v;
    return 0;
}
static int __stdcall s6(obj *o, intptr_t v) { CHECK(o->a == 100 && o->b != 7 && o->b != 11); *val(o) = o->b == 12 ? (uint8_t)v : (int)v; return 0; }
static int __stdcall s7(obj *o, int v) { CHECK(o->a == 100 && o->b >= 12); s3d[o->b][2] = v; return 0; }

/* Vari-Bright: five questions, five orders; the level is taken only while it is on */
#define VB(n) static int __stdcall vb_is##n(obj *o, uint8_t *b) { *b = (uint8_t)(st[o->a][19].lv == n); return 0; } \
              static int __stdcall vb_do##n(obj *o) { if (!st[o->a][19].v) return 1; st[o->a][19].lv = n; return 0; }
VB(1) VB(2) VB(3) VB(4) VB(5)
/* the settings share a table: slot 6 and 7 are another call for Vari-Bright */
static int most_bpc[2] = { 2, 4 };                      /* the built-in screen: 8 bits; the TV: 12 */
static int __stdcall bpc_takes(obj *o, int v, uint8_t *b) { CHECK(o->b == 14); *b = (uint8_t)(v <= most_bpc[o->a]); return 0; }
static int __stdcall s6v(obj *o, intptr_t v, uint8_t *b) { return o->a < 100 && o->b == 14 ? bpc_takes(o, (int)v, b) : o->a < 100 ? vb_is1(o, (uint8_t *)v) : s6(o, v); }
static int __stdcall s7v(obj *o, intptr_t v) { return o->a < 100 ? vb_is2(o, (uint8_t *)v) : s7(o, (int)v); }

/* an EDID as text: "BOE" 0A1B and "GSM" 5BBF */
static const char *edids[2] = { "00FFFFFFFFFFFF0009E51B0A00000000", "00FFFFFFFFFFFF001E6DBF5B00000000" };
static int __stdcall d_edid(obj *o, const char **t) { *t = edids[o->a]; return *t ? 0 : 1; }
static uint64_t uids[2] = { 0x1234567890ull, 0x99ull };
static int __stdcall d_uid(obj *o, size_t *id) { *id = (size_t)uids[o->a]; return 0; }

static int __stdcall c_list(obj *o, obj **r) { *r = mk(O_RLIST, o->a, 0); return 0; }
static int __stdcall c_now(obj *o, obj **r) { *r = mk(O_RES, o->a, -1); return 0; }
static mode work;
static int __stdcall r_get(obj *o, mode *m) { *m = o->b < 0 ? now_mode[o->a] : modes[o->a][o->b]; return 0; }
static int __stdcall r_set(obj *o, mode m) { (void)o; work = m; return 0; }
static int gone(obj *o, int i) { return modes[o->a][i].standard == -1; }
static int __stdcall c_new(obj *o, obj *r) { CHECK(r->type == O_RES); if (work.hz > 90) return 1; modes[o->a][nmodes[o->a]++] = work; return 0; }
static int __stdcall c_del(obj *o, obj *r)
{
    CHECK(!gone(o, r->b));
    if (modes[o->a][r->b].hz == now_mode[o->a].hz && modes[o->a][r->b].w == now_mode[o->a].w) return 1;
    modes[o->a][r->b].standard = -1;                    /* gone; the list keeps its order while it is walked */
    return 0;
}

static obj *sys_o, *gpu_o[2];
static int closed;                                      /* the driver is restarting */
int radeon_begin(void **s, void ***g, int *n) { if (closed) return -1; depth++; CHECK(depth == 1); *s = sys_o; *g = (void **)gpu_o; *n = swapped ? 2 : 1; return 0; }
void radeon_end(void) { depth--; }

static void adlx(void)
{
    for (int t = 0; t < 10; t++) { for (int i = 0; i < 24; i++) VT[t][i] = (void *)never; VT[t][1] = (void *)o_release; }
    VT[O_SYS][3] = (void *)sys_ds; VT[O_SYS][7] = (void *)sys_3d;
    void **d = VT[O_DS], **g = VT[O_3D];
    d[4] = (void *)ds_list; d[10] = (void *)ds_10; d[11] = (void *)ds_11; d[12] = (void *)ds_12; d[13] = (void *)ds_13; d[14] = (void *)ds_14; d[18] = (void *)ds_18; d[19] = (void *)ds_19;
    g[7] = (void *)t3_7; g[8] = (void *)t3_8; g[11] = (void *)t3_11; g[12] = (void *)t3_12; g[13] = (void *)t3_13;
    for (int t = O_LIST; t <= O_RLIST; t += O_RLIST - O_LIST) { VT[t][5] = (void *)l_begin; VT[t][6] = (void *)l_end; VT[t][11] = (void *)l_at; }
    VT[O_SET][3] = (void *)set_sup; VT[O_SET][4] = (void *)s4; VT[O_SET][5] = (void *)s5; VT[O_SET][6] = (void *)s6v; VT[O_SET][7] = (void *)s7v;
    void **v = VT[O_SET];
    v[8] = (void *)vb_is3; v[9] = (void *)vb_is4; v[10] = (void *)vb_is5;
    v[11] = (void *)vb_do1; v[12] = (void *)vb_do2; v[13] = (void *)vb_do3; v[14] = (void *)vb_do4; v[15] = (void *)vb_do5;
    VT[O_GPU][14] = (void *)g_dev; VT[O_GPU][16] = (void *)g_sub;
    VT[O_DISP][7] = (void *)d_edid;
    VT[O_DISP][13] = (void *)d_uid;
    VT[O_CUSTOM][3] = (void *)c_sup; VT[O_CUSTOM][4] = (void *)c_list; VT[O_CUSTOM][5] = (void *)c_now; VT[O_CUSTOM][6] = (void *)c_new; VT[O_CUSTOM][7] = (void *)c_del;
    VT[O_RES][3] = (void *)r_get; VT[O_RES][4] = (void *)r_set;
    sys_o = mk(O_SYS, 0, 0);
    gpu_o[0] = mk(O_GPU, 0, 0);
    for (int i = 0; i < 2; i++) { now_mode[i] = modes[i][0] = (mode){ 1920, 1200, 60, 0, 0, 0, { 0 } }; nmodes[i] = 1; }
}

static int same(void)
{
    return st[0][10].v == 0 && st[1][10].v == 0 && st[0][11].v == 0 && st[1][11].v == 1 && st[0][12].v == 1 && st[1][12].v == 2 && st[0][19].v == 1 && st[0][19].lv == 2 &&
           s3d[8][1] == 1 && s3d[12][1] == 0 && s3d[13][1] == 0 && s3d[7][1] == 0 && s3d[11][1] == 0 &&
           st[0][14].v == 2 && st[1][14].v == 3;
}

static void radeon(void)
{
    ph_ctl *c;
    int32_t v;
    adlx();
    st[0][10].have = st[0][11].have = st[1][11].have = st[0][12].have = st[1][12].have = st[0][19].have = 1;
    st[1][11].v = 1; st[0][12].v = 1; st[1][12].v = 2; st[0][19].v = 1; st[0][19].lv = 2;
    st[0][14].have = st[1][14].have = 1; st[0][14].v = 2; st[1][14].v = 3;
    int have[] = { 7, 8, 12, 13 };
    for (int i = 0; i < 4; i++) s3d[have[i]][0] = 1;
    s3d[8][1] = 1; s3d[12][2] = 4; s3d[13][2] = 8;
    int l0 = live;
    radeon_display_init();
    CHECK(live == l0 && depth == 0);
    CHECK(same());
    CHECK(row("radeon.intscale")->flags & CF_HIDDEN);   /* neither screen has it */
    CHECK(row("radeon.mlaa")->flags & CF_HIDDEN);
    CHECK(!(row("radeon.gpuscale")->flags & CF_HIDDEN));

    c = row("radeon.gpuscale");
    CHECK(!c->get(c, &v) && v == 0);
    CHECK(!c->set(c, 1) && st[0][11].v == 1 && st[1][11].v == 1);
    c->release(c);
    CHECK(st[0][11].v == 0 && st[1][11].v == 1);        /* each as it was */
    c = row("radeon.scalemode");
    CHECK(!c->set(c, 0) && st[0][12].v == 0 && st[1][12].v == 0);
    c->release(c);
    CHECK(st[0][12].v == 1 && st[1][12].v == 2);
    c = row("radeon.vsync");
    CHECK(!c->get(c, &v) && v == 1);
    CHECK(!c->set(c, 3) && s3d[8][1] == 3);
    c = row("radeon.af");
    CHECK(!c->get(c, &v) && v == 0);
    for (int i = 1; i <= 4; i++) CHECK(!c->set(c, i) && s3d[12][1] == 1 && s3d[12][2] == 1 << i && !c->get(c, &v) && v == i);
    c = row("radeon.tess");
    CHECK(!c->get(c, &v) && v == 1);                    /* AMD's */
    CHECK(!c->set(c, 0) && s3d[13][1] == 1 && !c->get(c, &v) && v == 0);
    for (int i = 2; c->choices[i]; i++) CHECK(!c->set(c, i) && s3d[13][1] == 2 && !c->get(c, &v) && v == i);
    CHECK(s3d[13][2] == 64);
    c = row("radeon.varibright");
    CHECK(!c->get(c, &v) && v == 3);
    for (int i = 1; i <= 5; i++) CHECK(!c->set(c, i + 1) && st[0][19].v == 1 && st[0][19].lv == i && !c->get(c, &v) && v == i + 1);
    CHECK(!c->set(c, 1) && st[0][19].v == 1 && st[0][19].lv == 2);     /* 1.7.0's "On": at the driver's own level */
    CHECK(!c->set(c, 0) && st[0][19].v == 0 && !c->get(c, &v) && v == 0);
    c->release(c);
    CHECK(st[0][19].v == 1 && st[0][19].lv == 2);       /* on, at the level it had */
    st[0][19].v = 0; st[0][19].lv = 4;                  /* off, with a level that waits */
    CHECK(!c->set(c, 2) && st[0][19].v == 1 && st[0][19].lv == 1);
    c->release(c);
    CHECK(st[0][19].v == 0 && st[0][19].lv == 4);
    CHECK(!c->set(c, 1) && st[0][19].v == 1 && st[0][19].lv == 4);
    c->release(c);
    CHECK(st[0][19].v == 0 && st[0][19].lv == 4);
    st[0][19].v = 1; st[0][19].lv = 2;
    CHECK(!c->set(c, 6) && !c->set(c, 0) && st[0][19].v == 0 && st[1][19].v == 0);
    c = row("radeon.depth");                            /* ADLX counts 1 = 6 bits, 2 = 8, 3 = 10, 4 = 12 */
    CHECK(!c->get(c, &v) && v == 1);
    CHECK(!c->set(c, 3) && st[0][14].v == 2 && st[1][14].v == 4);       /* the built-in screen cannot, and stays */
    c->release(c);
    CHECK(st[1][14].v == 3);
    most_bpc[1] = 2;
    CHECK(c->set(c, 3) && st[1][14].v == 3);            /* no screen can: said */
    most_bpc[1] = 4;
    CHECK(!c->set(c, 1) && st[0][14].v == 2 && st[1][14].v == 2);

    /* the run is ended here; the next one starts with what is left in the journal */
    CHECK(!same() && jn[0] > 0);
    nrows = 0;
    radeon_display_init();
    CHECK(same() && !jn[0]);

    /* the same after 1.7.0, which wrote down the GPU by its place, and Vari-Bright without its level */
    struct { uint64_t uid[2][6]; int8_t orig[10][6]; } o = { .uid = { { uids[0] }, { 1 } } };
    memset(o.orig, -1, sizeof o.orig);
    o.orig[4][0] = 1; o.orig[5][0] = 1; o.orig[7][0] = 1; o.orig[8][0] = 0;
    st[0][19].v = 0; s3d[8][1] = 3; s3d[13][1] = 2; s3d[12][1] = 1;
    jr_put(JR_ANY, L"RadeonDisplay", &o, sizeof o);
    nrows = 0;
    radeon_display_init();
    CHECK(same() && !jn[0]);

    CHECK(sizeof o == 160 && row("radeon.depth")->def == 1);

    /* the driver refuses: said, and kept in the journal */
    c = row("radeon.vsr");
    CHECK(!c->set(c, 1));
    refuse = 1;
    CHECK(row("radeon.gpuscale")->set(row("radeon.gpuscale"), 1));
    radeon_display_shutdown();
    CHECK(jn[0] > 0 && st[0][10].v == 1);
    refuse = 0;
    radeon_display_shutdown();
    CHECK(same() && !jn[0]);

    /* the second screen is gone at the end of the run, and back in a later one */
    c = row("radeon.scalemode");
    CHECK(!c->set(c, 0));
    unplugged = 1;
    radeon_display_shutdown();
    CHECK(st[0][12].v == 1 && st[1][12].v == 0 && jn[0] > 0);
    nrows = 0;
    radeon_display_init();
    CHECK(jn[0] > 0);
    unplugged = 0;
    nrows = 0;
    radeon_display_init();
    CHECK(same() && !jn[0]);

    /* a screen that is plugged in while the program runs gets what the rows say, and what it had
       when it comes back after the row went to Default. What is set already is not written again. */
    nrows = 0;
    st[0][13].have = 0; st[1][13].have = 1; st[1][13].v = 1;
    unplugged = 1;
    radeon_display_init();
    c = row("radeon.gpuscale");
    CHECK(row("radeon.intscale")->flags & CF_HIDDEN);
    c = row("radeon.scalemode");
    CHECK(!ph_do(c, 0) && st[1][12].v == 2);
    unplugged = 0;
    writes = 0;
    closed = 1;
    CHECK(radeon_display_screens() == -1 && !c->failed);
    closed = 0;
    CHECK(!radeon_display_screens() && st[1][12].v == 0 && writes == 1);
    CHECK(!(row("radeon.intscale")->flags & CF_HIDDEN) && row("radeon.intscale")->def == 1);
    radeon_display_screens();
    CHECK(!c->set(c, 0) && writes == 1);
    unplugged = 1;
    c->active = 0;
    c->release(c);
    CHECK(st[0][12].v == 1 && st[1][12].v == 0 && jn[0]);
    unplugged = 0;
    radeon_display_screens();
    CHECK(st[1][12].v == 2 && !jn[0]);

    /* an external GPU was there when the run ended, and shifted the places */
    swapped = 1;
    gpu_o[1] = gpu_o[0];
    gpu_o[0] = mk(O_GPU, 1, 0);
    c = row("radeon.vsync");
    CHECK(!c->set(c, 3) && s3d[8][1] == 3);
    swapped = 0;
    gpu_o[0] = gpu_o[1];
    nrows = 0;
    radeon_display_init();
    CHECK(s3d[8][1] == 1 && !jn[0]);
    l0 = live;

    /* a mode of one's own goes to the screen that Windows' rows are about, here the second one */
    ph_screen scr = { .mon = "GSM5BBF", .w = 1920, .h = 1200, .hz = 60 };
    CHECK(radeon_modes(MD_CAN, &scr, 0, 0, 0) == (MD_SIZES | MD_RATES));
    CHECK(!radeon_modes(MD_ADD, &scr, 1920, 1200, 45) && nmodes[0] == 1 && nmodes[1] == 2);
    CHECK(modes[1][1].hz == 45 && modes[1][1].w == 1920 && modes[1][1].standard == 1 && nrates() == 1);
    CHECK(!radeon_modes(MD_ADD, &scr, 1280, 800, 40) && modes[1][2].w == 1280 && modes[1][2].h == 800 && modes[1][2].t[3] == 1280 && modes[1][2].t[4] == 800 && nrates() == 2);
    CHECK(radeon_modes(MD_ADD, &scr, 1920, 1200, 120) == MD_REFUSED && nmodes[1] == 3 && nrates() == 2);
    edids[0] = edids[1];                                /* two of a kind in the same mode: not told apart */
    CHECK(radeon_modes(MD_ADD, &scr, 1920, 1200, 50) == MD_WHICH && nmodes[0] == 1 && nmodes[1] == 3);
    now_mode[0].hz = 90;                                /* now they are */
    CHECK(!radeon_modes(MD_ADD, &scr, 1920, 1200, 50) && nmodes[0] == 1 && nmodes[1] == 4);
    now_mode[0].hz = 60;
    edids[0] = edids[1] = NULL;
    CHECK(radeon_modes(MD_ADD, &scr, 1920, 1200, 55) == MD_WHICH);
    unplugged = 1;
    CHECK(radeon_modes(MD_ADD, &scr, 1920, 1200, 55) == 0 && nmodes[0] == 2);       /* the only one, and in that mode */
    now_mode[0] = (mode){ .w = 1200, .h = 1920, .hz = 60 };      /* a panel built upright */
    CHECK(!radeon_modes(MD_ADD, &scr, 1280, 800, 60) && modes[0][2].w == 800 && modes[0][2].h == 1280);
    CHECK(nrates() == 5);
    CHECK(!radeon_modes(MD_DEL, &scr, 0, 0, 0) && nrates() == 3 && modes[0][1].standard == -1 && modes[0][0].standard == 0);    /* the other screen's stay noted */
    unplugged = 0;
    nmodes[0] = 1;
    now_mode[1] = modes[1][1];
    CHECK(radeon_modes(MD_DEL, &scr, 0, 0, 0) == MD_IN_USE && nrates() == 1);
    now_mode[1] = modes[1][0];
    modes[1][2] = modes[1][3] = modes[1][0];
    CHECK(!radeon_modes(MD_DEL, &scr, 0, 0, 0) && nrates() == 0 && modes[1][0].standard == 0);
    CHECK(live == l0 && depth == 0);
}

/* ---------- an IGCL: one GPU, a built-in screen, a socket for another and an empty one ---------- */

typedef struct { uint32_t Size; uint8_t Version; uint32_t types; } caps_t;
typedef struct { uint32_t Size; uint8_t Version; bool Enable; uint32_t type, x, y; bool modeset; uint32_t pref; } scaling_t;
typedef struct { uint32_t Size; uint8_t Version; bool Get, Enable; uint32_t type; } retro_t;
typedef struct { uint32_t Size; uint8_t Version; bool sup; float lo, hi; uint32_t up, down; } sync_caps_t;
typedef struct { uint32_t Size; uint8_t Version; uint32_t prof; float hi, lo; uint32_t up, down; } sync_t;
typedef struct { uint32_t x, y; } size2;
typedef struct { uint32_t Size; uint8_t Version; uint32_t op, n; size2 *l; } modes_t;

/* by what stands there, not by the socket: 0 and 1 on targets 11 and 12, 2 in place of 1 */
static struct { scaling_t fit; sync_t vrr; size2 m[8]; int nm; } is[3];
static int second = 1, plugged, no_props, ilock, flashes, swrites, sync_as;
static retro_t irt[2];
static uint32_t scr_w = 1920, scr_h = 1080;
void igcl_lock(void) { ilock++; CHECK(ilock == 1); }
void igcl_unlock(void) { ilock--; }
static int at(void *o) { return (intptr_t)o == 1 ? 0 : (intptr_t)o == 2 && plugged ? second : -1; }

static int i_outputs(void *d, uint32_t *n, void **o)
{
    CHECK(d == (void *)7 || d == (void *)8);
    if (d == (void *)8) { *n = 0; return 0; }
    if (o) for (int i = 0; i < 3; i++) o[i] = (void *)(intptr_t)(i + 1);
    *n = 3;
    return 0;
}
static int i_props(void *o, uint8_t *p)                 /* ctl_display_properties_t by its offsets */
{
    if (no_props) return 0x40000001;
    CHECK(*(uint32_t *)p == 200 && *(uint32_t *)(p + 0x48) == 64);
    *(uint32_t *)(p + 8) = 10 + (uint32_t)(intptr_t)o;
    *(uint32_t *)(p + 0x30) = at(o) >= 0 ? 3 : 0;
    *(uint32_t *)(p + 0x58) = scr_w;
    *(uint32_t *)(p + 0x5C) = scr_h;
    return 0;
}
static int i_caps(void *o, caps_t *c) { CHECK(c->Size == 12); if (at(o) < 0) return 0x40000001; c->types = at(o) ? 1 | 2 | 4 | 8 : 1 | 4 | 8; return 0; }
static int i_get(void *o, scaling_t *s) { CHECK(at(o) >= 0 && s->Size == 28); scaling_t *f = &is[at(o)].fit; s->Enable = f->Enable; s->type = f->type; s->x = f->x; s->y = f->y; return 0; }
static int i_set(void *o, scaling_t *s) { CHECK(at(o) >= 0 && s->Size == 28 && !s->modeset); is[at(o)].fit = *s; swrites++; return 0; }
static int i_rcaps(void *d, caps_t *c) { (void)d; c->types = 1; return 0; }
static int i_retro(void *d, retro_t *r)
{
    retro_t *t = &irt[d == (void *)8];
    CHECK(r->Size == 12);
    if (r->Get) { r->Enable = t->Enable; r->type = t->type; }
    else { *t = *r; flashes++; }
    return 0;
}
static int i_scaps(void *o, sync_caps_t *c)
{
    CHECK(c->Size == 24);
    c->sup = at(o) == 0;
    c->lo = 47.95f; c->hi = 120.0f; c->up = 0; c->down = 900;
    return 0;
}
static int i_sget(void *o, sync_t *s) { CHECK(at(o) == 0 && s->Size == 28); *s = is[0].vrr; s->Size = 28; if (sync_as && s->prof == 1) s->prof = 3; return 0; }
static int i_sset(void *o, sync_t *s)
{
    CHECK(at(o) == 0 && s->Size == 28 && s->prof >= 1 && s->prof <= 7);
    if (s->prof == 7) CHECK(s->lo >= 47.9f && s->hi <= 120.0f && s->lo < s->hi);
    is[0].vrr = *s;
    swrites++;
    return 0;
}
static int i_custom(void *o, modes_t *a)
{
    CHECK(a->Size == 24 && at(o) >= 0);
    size2 *m = is[at(o)].m;
    int *n = &is[at(o)].nm;
    if (a->op == 0) { if (a->l) for (int i = 0; i < *n && i < (int)a->n; i++) a->l[i] = m[i]; a->n = (uint32_t)*n; return 0; }
    CHECK(a->n == 1);
    if (a->l->x == 666) return 0x4800001a;
    if (a->op == 1) { m[(*n)++] = *a->l; return 0; }
    for (int i = 0; i < *n; i++) if (m[i].x == a->l->x && m[i].y == a->l->y) { m[i] = m[--*n]; return 0; }
    return 1;
}
FARPROC __stdcall fake_proc(HMODULE h, const char *n)
{
    static const struct { const char *n; void *f; } t[] = {
        { "ctlEnumerateDisplayOutputs", (void *)i_outputs }, { "ctlGetSupportedScalingCapability", (void *)i_caps }, { "ctlGetCurrentScaling", (void *)i_get },
        { "ctlSetCurrentScaling", (void *)i_set }, { "ctlGetSupportedRetroScalingCapability", (void *)i_rcaps }, { "ctlGetSetRetroScaling", (void *)i_retro },
        { "ctlGetDisplayProperties", (void *)i_props }, { "ctlGetIntelArcSyncInfoForMonitor", (void *)i_scaps }, { "ctlGetIntelArcSyncProfile", (void *)i_sget },
        { "ctlSetIntelArcSyncProfile", (void *)i_sset }, { "ctlGetSetCustomMode", (void *)i_custom } };
    (void)h;
    for (int i = 0; i < PH_ARRAY(t); i++) if (!strcmp(t[i].n, n)) return (FARPROC)t[i].f;
    CHECK(!"a function IGCL has");
    return NULL;
}

/* intel_display.c is compiled with GetProcAddress renamed to this one, which it takes for a DLL's */
FARPROC (__stdcall *__imp_fake_proc)(HMODULE, const char *) = fake_proc;

typedef struct { uint8_t fit_set, retro_set, fit_ok[24], retro_ok[2]; scaling_t fit[24]; retro_t retro[2]; } saved17;
static void off(ph_ctl *c) { c->active = 0; c->val = c->def; c->release(c); }

static void intel(void)
{
    ph_igcl g[2] = { { (void *)7, { 77, 0 }, 0x64A0 }, { (void *)8, { 78, 0 }, 0xE20B } };
    int32_t v;
    for (int i = 0; i < 3; i++) is[i].fit = (scaling_t){ .Enable = true, .type = i == 2 ? 4 : 1 };
    is[0].vrr = (sync_t){ .prof = 1, .hi = 120, .lo = 60, .up = 700, .down = 800 };
    nrows = 0;
    intel_display_init(NULL, g, 1);
    ph_ctl *f = row("intelgpu.scaling"), *r = row("intelgpu.retro"), *s = row("intelgpu.vrr"), *lo = row("intelgpu.vrrmin"), *hi = row("intelgpu.vrrmax");
    CHECK(f && r && s && lo && hi && !((f->flags | r->flags | s->flags | lo->flags | hi->flags) & CF_HIDDEN));
    CHECK(!wcscmp(f->choices[1], L"Fill the screen") && !wcscmp(f->choices[2], L"By the screen") && f->max == 2);     /* this screen has no "Centered" */
    CHECK(!wcscmp(r->choices[1], L"Integer") && r->max == 1);
    CHECK(!f->get(f, &v) && v == 2 && f->def == 2);
    CHECK(!f->set(f, 0) && is[0].fit.type == 8 && is[0].fit.Enable && !f->get(f, &v) && v == 0);

    /* every write of the retro scaling blanks the screen: only a change is written */
    CHECK(!r->set(r, 0) && !flashes && !irt[0].Enable);
    CHECK(!r->set(r, 1) && flashes == 1 && irt[0].Enable && irt[0].type == 1 && !r->get(r, &v) && v == 1);
    CHECK(!r->set(r, 1) && !r->set(r, 1) && flashes == 1);
    CHECK(!r->set(r, 0) && flashes == 2 && !irt[0].Enable && !r->get(r, &v) && v == 0);
    r->release(r);
    CHECK(flashes == 2);
    r->set(r, 1);
    nrows = 0;
    intel_display_init(NULL, g, 1);                     /* after a run that was ended */
    CHECK(is[0].fit.type == 1 && !irt[0].Enable && !jn[1]);
    f->set(f, 1);
    CHECK(is[0].fit.type == 4 && jn[1]);
    f->release(f);
    CHECK(is[0].fit.type == 1 && !jn[1]);

    /* the same after 1.7.0, which knew screens by their place; the one on the second output is not there now */
    saved17 o = { 1, 1, { 1, 1 }, { 1 }, .fit = { is[0].fit, is[1].fit } };
    o.fit[0].Size = o.fit[1].Size = 28;
    is[0].fit.type = is[1].fit.type = 8;
    irt[0] = (retro_t){ .Enable = true, .type = 1 };
    jr_put(JR_ANY, L"IntelDisplay", &o, sizeof o);
    nrows = 0;
    intel_display_init(NULL, g, 1);
    CHECK(is[0].fit.type == 1 && is[1].fit.type == 8 && !irt[0].Enable && jn[1] && jn[1] != sizeof o);
    ph_do(f, 2);
    plugged = 1;
    intel_display_shutdown();
    CHECK(is[1].fit.type == 1 && is[0].fit.type == 1 && !jn[1]);
    plugged = 0;
    ph_do(f, 1);

    /* another screen comes, goes, and a third stands in its place: each keeps its own */
    plugged = 1;
    swrites = 0;
    intel_display_screens(L"g.exe");
    CHECK(is[1].fit.type == 4 && swrites == 1 && is[0].fit.type == 4);
    CHECK(!wcscmp(f->choices[2], L"Centered") && f->max == 3 && f->val == 1 && f->def == 3 && !loads);      /* it can do more */
    intel_display_screens(L"g.exe");
    CHECK(swrites == 1);
    CHECK(!ph_do(f, 2) && is[1].fit.type == 2 && is[0].fit.type == 1);  /* "Centered" is for the second alone, the first has what it had */
    second = 2;
    win_uid[1] = 0xC3;
    is[2].fit.type = 8;
    intel_display_screens(L"g.exe");
    CHECK(is[2].fit.type == 2);
    off(f);
    CHECK(is[2].fit.type == 8 && is[1].fit.type == 2 && jn[1]);
    second = 1;
    win_uid[1] = 0xB2;
    intel_display_screens(L"g.exe");                            /* back, with the row at Default */
    CHECK(is[1].fit.type == 1 && !jn[1]);
    ph_do(f, 1);
    plugged = 0;
    intel_display_shutdown();
    CHECK(is[0].fit.type == 1 && is[1].fit.type == 4 && jn[1]);
    f->active = 0;
    plugged = 1;
    nrows = 0;
    intel_display_init(NULL, g, 1);
    CHECK(is[1].fit.type == 1 && !jn[1]);

    /* the range of the variable refresh rate: never past what the screen says */
    CHECK(lo->min == 48 && lo->max == 120 && hi->def == 120 && lo->def == 48);
    CHECK(!s->get(s, &v) && v == 0);
    CHECK(!ph_do(lo, 55) && is[0].vrr.prof == 1);       /* only for a range of one's own */
    CHECK(!ph_do(s, 4) && is[0].vrr.prof == 7 && is[0].vrr.lo == 55 && is[0].vrr.hi == 120 && is[0].vrr.up == 700 && is[0].vrr.down == 900);
    CHECK(!ph_do(hi, 90) && is[0].vrr.hi == 90 && is[0].vrr.lo == 55);
    CHECK(hi->set(hi, 50) && is[0].vrr.hi == 90);
    swrites = 0;
    CHECK(!s->set(s, 4) && !lo->set(lo, 55) && !hi->set(hi, 90) && !swrites);
    off(lo);
    CHECK(is[0].vrr.lo > 47.9f && is[0].vrr.lo < 48);
    CHECK(!ph_do(s, 1) && is[0].vrr.prof == 2 && jn[1]);
    off(s);
    CHECK(is[0].vrr.prof == 1 && !jn[1]);
    is[0].vrr = (sync_t){ .prof = 7, .hi = 100, .lo = 50, .up = 1, .down = 2 };     /* set in Intel's own program */
    ph_do(s, 5);
    CHECK(is[0].vrr.prof == 5);
    s->active = 0;
    nrows = 0;
    intel_display_init(NULL, g, 1);
    CHECK(is[0].vrr.prof == 7 && is[0].vrr.hi == 100 && is[0].vrr.lo == 50 && is[0].vrr.up == 1 && is[0].vrr.down == 2 && !jn[1]);
    is[0].vrr = (sync_t){ .prof = 5 };
    sync_as = 1;                                        /* a driver that answers with what its choice came to */
    ph_do(s, 0);
    swrites = 0;
    CHECK(!s->set(s, 0) && !swrites);
    off(s);
    sync_as = 0;
    CHECK(is[0].vrr.prof == 5 && !jn[1]);

    /* resolutions of one's own */
    memset(rates, 0, sizeof rates);
    ph_screen scr = { .adapter = { 77, 0 }, .target = 12, .w = 1920, .h = 1080, .hz = 60 };
    CHECK(intel_modes(MD_CAN, &scr, 0, 0, 0) == MD_SIZES);
    CHECK(!intel_modes(MD_ADD, &scr, 1600, 900, 0) && is[1].nm == 1 && !is[0].nm && is[1].m[0].x == 1600 && is[1].m[0].y == 900 && nrates() == 1);
    scr.target = 13;
    CHECK(intel_modes(MD_ADD, &scr, 1600, 900, 0) == MD_WHICH);
    scr.target = 11;
    scr_w = 1080; scr_h = 1920;
    CHECK(!intel_modes(MD_ADD, &scr, 1280, 720, 0) && is[0].m[0].x == 720 && is[0].m[0].y == 1280 && nrates() == 2);
    scr_w = 1920; scr_h = 1080;
    CHECK(intel_modes(MD_ADD, &scr, 666, 500, 0) == MD_REFUSED && nrates() == 2);
    is[0].m[is[0].nm++] = (size2){ 1024, 576 };         /* somebody else's */
    scr.w = 1280; scr.h = 720;
    CHECK(intel_modes(MD_DEL, &scr, 0, 0, 0) == MD_IN_USE && is[0].nm == 2 && !is[1].nm && nrates() == 1);
    scr.w = 1920; scr.h = 1080;
    plugged = 0;
    CHECK(!intel_modes(MD_DEL, &scr, 0, 0, 0) && is[0].nm == 1 && is[0].m[0].x == 1024 && !nrates());
    no_props = 1;                                       /* an older driver: only where there is no choice */
    CHECK(intel_modes(MD_ADD, &scr, 1600, 900, 0) == MD_WHICH);
    scr.only = 1;
    CHECK(!intel_modes(MD_ADD, &scr, 1600, 900, 0) && is[0].nm == 2);
    no_props = 0;

    /* two GPUs: a run is ended with the card there, and it is gone or first the next time */
    memset(irt, 0, sizeof irt);
    irt[1].Enable = true; irt[1].type = 1;
    nrows = 0;
    intel_display_init(NULL, g, 2);
    CHECK(!r->set(r, 1) && irt[0].Enable && irt[1].Enable);
    CHECK(!r->set(r, 0) && !irt[0].Enable && !irt[1].Enable && jn[1]);
    ph_igcl h[2] = { g[1], g[0] };
    nrows = 0;
    intel_display_init(NULL, g, 1);
    CHECK(!irt[0].Enable && !irt[1].Enable && jn[1]);
    nrows = 0;
    intel_display_init(NULL, h, 2);
    CHECK(!irt[0].Enable && irt[1].Enable && !jn[1]);
    CHECK(ilock == 0);
}

int main(void)
{
    radeon();
    intel();
    printf("display_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
