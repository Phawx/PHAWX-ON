/* The Radeon and Intel display settings on made-up drivers: the real src/gpu/amd_display.c and
   src/gpu/intel_display.c against an ADLX and an IGCL in memory. Does each row change what it
   says on every screen that has it, and is everything as it was afterwards, also after a run
   that was ended?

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
static char rates[8][40];
static int nrates;
static wchar_t toast[128];

void ph_register_ctls(ph_ctl *c, int n) { while (n--) rows[nrows++] = c++; }
static ph_ctl *row(const char *k) { for (int i = 0; i < nrows; i++) if (rows[i]->key && !strcmp(rows[i]->key, k)) return rows[i]; return NULL; }
static int jx(const wchar_t *n) { return !wcscmp(n, L"IntelDisplay"); }
void jr_put(int s, const wchar_t *n, const void *d, DWORD len) { CHECK(s == JR_ANY && len <= 2048); if (len) memcpy(jd[jx(n)], d, len); jn[jx(n)] = (int)len; }
int jr_get(int s, const wchar_t *n, void *d, DWORD cap) { (void)s; int i = jx(n); if (!jn[i] || (DWORD)jn[i] > cap) return 0; memcpy(d, jd[i], jn[i]); return jn[i]; }
void cfg_mark_dirty(void) { saves++; }
int cfg_set_str(const char *s, const char *k, const char *v) { (void)s; (void)v; lstrcpynA(rates[nrates++], k, 40); return 0; }
int cfg_get_str(const char *s, const char *k, char *b, int n) { (void)s; for (int i = 0; i < nrates; i++) if (!strcmp(rates[i], k)) { lstrcpynA(b, "1", n); return 1; } return 0; }
void cfg_clear(const char *s) { (void)s; nrates = 0; }
void ui_toast(const wchar_t *t) { lstrcpynW(toast, t, 128); }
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
DS(10) DS(11) DS(12) DS(13) DS(18) DS(19)
#define T3(slot) static int __stdcall t3_##slot(obj *o, obj *g, obj **r) { (void)o; CHECK(g->type == O_GPU); *r = mk(O_SET, 100, slot); return 0; }
T3(7) T3(8) T3(11) T3(12) T3(13)

static int __stdcall c_sup(obj *o, uint8_t *b) { *b = (uint8_t)(o->a == 0); return 0; }
static int __stdcall set_sup(obj *o, uint8_t *b) { *b = (uint8_t)(o->a == 100 ? s3d[o->b][0] : st[o->a][o->b].have); return 0; }
/* the calls of the settings objects by slot; which one is which depends on the setting, as in the SDK */
static int *val(obj *o) { return o->a == 100 ? &s3d[o->b][1] : &st[o->a][o->b].v; }
static int is_bool(obj *o) { return o->a == 100 ? o->b == 7 || o->b == 11 : o->b != 12; }
static int __stdcall s4(obj *o, void *r)
{
    if (o->a == 100 && o->b == 8) *(uint8_t *)r = 1;
    else if (o->a == 100 && o->b == 13) *(int *)r = *val(o);
    else if (is_bool(o) || o->b == 12) { if (o->a != 100 && o->b == 12) *(int *)r = *val(o); else *(uint8_t *)r = (uint8_t)*val(o); }
    return 0;
}
static int __stdcall s5(obj *o, intptr_t v)
{
    if (o->a == 100 && o->b == 8) { *(int *)v = *val(o); return 0; }
    if (o->a == 100 && o->b >= 12) { *(int *)v = s3d[o->b][2]; return 0; }
    if (refuse) return 1;
    *val(o) = is_bool(o) ? (uint8_t)v : (int)v;
    return 0;
}
static int __stdcall s6(obj *o, intptr_t v) { CHECK(o->a == 100 && o->b != 7 && o->b != 11); *val(o) = o->b == 12 ? (uint8_t)v : (int)v; return 0; }
static int __stdcall s7(obj *o, int v) { CHECK(o->a == 100 && o->b >= 12); s3d[o->b][2] = v; return 0; }

static uint64_t uids[2] = { 0x1234567890ull, 0x99ull };
static int __stdcall d_uid(obj *o, size_t *id) { *id = (size_t)uids[o->a]; return 0; }

static int __stdcall c_list(obj *o, obj **r) { *r = mk(O_RLIST, o->a, 0); return 0; }
static int __stdcall c_now(obj *o, obj **r) { *r = mk(O_RES, o->a, -1); return 0; }
static mode work;
static int __stdcall r_get(obj *o, mode *m) { *m = o->b < 0 ? now_mode[o->a] : modes[o->a][o->b]; return 0; }
static int __stdcall r_set(obj *o, mode m) { (void)o; work = m; return 0; }
static int __stdcall c_new(obj *o, obj *r) { CHECK(r->type == O_RES); if (work.hz > 90) return 1; modes[o->a][nmodes[o->a]++] = work; return 0; }
static int __stdcall c_del(obj *o, obj *r)
{
    if (modes[o->a][r->b].hz == now_mode[o->a].hz) return 1;
    modes[o->a][r->b].standard = -1;                    /* gone; the list keeps its order while it is walked */
    return 0;
}

static obj *sys_o, *gpu_o[1];
int radeon_begin(void **s, void ***g, int *n) { depth++; CHECK(depth == 1); *s = sys_o; *g = (void **)gpu_o; *n = 1; return 0; }
void radeon_end(void) { depth--; }

static void adlx(void)
{
    for (int t = 0; t < 10; t++) { for (int i = 0; i < 24; i++) VT[t][i] = (void *)never; VT[t][1] = (void *)o_release; }
    VT[O_SYS][3] = (void *)sys_ds; VT[O_SYS][7] = (void *)sys_3d;
    void **d = VT[O_DS], **g = VT[O_3D];
    d[4] = (void *)ds_list; d[10] = (void *)ds_10; d[11] = (void *)ds_11; d[12] = (void *)ds_12; d[13] = (void *)ds_13; d[18] = (void *)ds_18; d[19] = (void *)ds_19;
    g[7] = (void *)t3_7; g[8] = (void *)t3_8; g[11] = (void *)t3_11; g[12] = (void *)t3_12; g[13] = (void *)t3_13;
    for (int t = O_LIST; t <= O_RLIST; t += O_RLIST - O_LIST) { VT[t][5] = (void *)l_begin; VT[t][6] = (void *)l_end; VT[t][11] = (void *)l_at; }
    VT[O_SET][3] = (void *)set_sup; VT[O_SET][4] = (void *)s4; VT[O_SET][5] = (void *)s5; VT[O_SET][6] = (void *)s6; VT[O_SET][7] = (void *)s7;
    VT[O_DISP][13] = (void *)d_uid;
    VT[O_CUSTOM][3] = (void *)c_sup; VT[O_CUSTOM][4] = (void *)c_list; VT[O_CUSTOM][5] = (void *)c_now; VT[O_CUSTOM][6] = (void *)c_new; VT[O_CUSTOM][7] = (void *)c_del;
    VT[O_RES][3] = (void *)r_get; VT[O_RES][4] = (void *)r_set;
    sys_o = mk(O_SYS, 0, 0);
    gpu_o[0] = mk(O_GPU, 0, 0);
    for (int i = 0; i < 2; i++) { now_mode[i] = modes[i][0] = (mode){ 1920, 1200, 60, 0, 0, 0, { 0 } }; nmodes[i] = 1; }
}

static int same(void)
{
    return st[0][10].v == 0 && st[1][10].v == 0 && st[0][11].v == 0 && st[1][11].v == 1 && st[0][12].v == 1 && st[1][12].v == 2 && st[0][19].v == 1 &&
           s3d[8][1] == 1 && s3d[12][1] == 0 && s3d[13][1] == 0 && s3d[7][1] == 0 && s3d[11][1] == 0;
}

static void radeon(void)
{
    ph_ctl *c;
    int32_t v;
    adlx();
    st[0][10].have = st[0][11].have = st[1][11].have = st[0][12].have = st[1][12].have = st[0][19].have = 1;
    st[1][11].v = 1; st[0][12].v = 1; st[1][12].v = 2; st[0][19].v = 1;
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
    CHECK(!c->set(c, 0) && st[0][19].v == 0 && st[1][19].v == 0);

    /* the run is ended here; the next one starts with what is left in the journal */
    CHECK(!same() && jn[0] > 0);
    nrows = 0;
    radeon_display_init();
    CHECK(same() && !jn[0]);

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

    /* a refresh rate of one's own */
    row("radeon.newrate")->val = 45;
    c = row("radeon.addrate");
    CHECK(!c->set(c, 1) && nmodes[0] == 2 && nmodes[1] == 1 && modes[0][1].hz == 45 && modes[0][1].w == 1920 && modes[0][1].standard == 1 && nrates == 1);
    row("radeon.newrate")->val = 120;
    c->set(c, 1);
    CHECK(nmodes[0] == 2 && nrates == 1 && wcsstr(toast, L"does not take"));
    now_mode[0] = modes[0][1];
    c = row("radeon.delrate");
    c->set(c, 1);
    CHECK(nrates == 1 && wcsstr(toast, L"In use"));
    now_mode[0] = modes[0][0];
    c->set(c, 1);
    CHECK(nrates == 0 && modes[0][1].standard == -1 && modes[0][0].standard == 0);
    CHECK(live == l0 && depth == 0);
}

/* ---------- an IGCL: one GPU, a built-in screen and an empty socket ---------- */

typedef struct { uint32_t Size; uint8_t Version; uint32_t types; } caps_t;
typedef struct { uint32_t Size; uint8_t Version; bool Enable; uint32_t type, x, y; bool modeset; uint32_t pref; } scaling_t;
typedef struct { uint32_t Size; uint8_t Version; bool Get, Enable; uint32_t type; } retro_t;
static scaling_t isc = { .Enable = true, .type = 1 };
static retro_t irt;
static int ilock, no_retro, plugged;
void igcl_lock(void) { ilock++; CHECK(ilock == 1); }
void igcl_unlock(void) { ilock--; }

static int i_outputs(void *d, uint32_t *n, void **o) { CHECK(d == (void *)7); if (o) { o[0] = (void *)1; o[1] = (void *)2; } *n = 2; return 0; }
static int i_caps(void *o, caps_t *c) { CHECK(c->Size == 12); if (o == (void *)2 && !plugged) return 0x40000001; c->types = 1 | 4 | 8; return 0; }
static int i_get(void *o, scaling_t *s) { CHECK(o == (void *)1 && s->Size == 28); s->Enable = isc.Enable; s->type = isc.type; s->x = isc.x; s->y = isc.y; return 0; }
static int i_set(void *o, scaling_t *s) { CHECK(o == (void *)1 && s->Size == 28 && !s->modeset); isc = *s; return 0; }
static int i_rcaps(void *d, caps_t *c) { (void)d; c->types = no_retro ? 0 : 1; return 0; }
static int i_retro(void *d, retro_t *r) { (void)d; CHECK(r->Size == 12); if (r->Get) { r->Enable = irt.Enable; r->type = irt.type; } else irt = *r; return 0; }
FARPROC __stdcall fake_proc(HMODULE h, const char *n)
{
    static const struct { const char *n; void *f; } t[] = {
        { "ctlEnumerateDisplayOutputs", (void *)i_outputs }, { "ctlGetSupportedScalingCapability", (void *)i_caps }, { "ctlGetCurrentScaling", (void *)i_get },
        { "ctlSetCurrentScaling", (void *)i_set }, { "ctlGetSupportedRetroScalingCapability", (void *)i_rcaps }, { "ctlGetSetRetroScaling", (void *)i_retro } };
    (void)h;
    for (int i = 0; i < PH_ARRAY(t); i++) if (!strcmp(t[i].n, n)) return (FARPROC)t[i].f;
    CHECK(!"a function IGCL has");
    return NULL;
}

/* intel_display.c is compiled with GetProcAddress renamed to this one, which it takes for a DLL's */
FARPROC (__stdcall *__imp_fake_proc)(HMODULE, const char *) = fake_proc;

static void intel(void)
{
    void *dev = (void *)7;
    int32_t v;
    nrows = 0;
    intel_display_init(NULL, &dev, 1);
    ph_ctl *f = row("intelgpu.scaling"), *r = row("intelgpu.retro");
    CHECK(f && r && !(f->flags & CF_HIDDEN) && !(r->flags & CF_HIDDEN));
    CHECK(!wcscmp(f->choices[1], L"Fill the screen") && !wcscmp(f->choices[2], L"The screen decides") && !f->choices[3]);  /* no "Centered" here */
    CHECK(r->choices[1] && !r->choices[2]);
    CHECK(!f->get(f, &v) && v == 2 && f->def == 2);
    CHECK(!f->set(f, 0) && isc.type == 8 && isc.Enable && !f->get(f, &v) && v == 0);
    CHECK(!r->set(r, 1) && irt.Enable && irt.type == 1 && !r->get(r, &v) && v == 1);
    CHECK(!r->set(r, 0) && !irt.Enable && !r->get(r, &v) && v == 0);
    r->set(r, 1);
    nrows = 0;
    intel_display_init(NULL, &dev, 1);                  /* after a run that was ended */
    CHECK(isc.type == 1 && !irt.Enable && !jn[1]);
    f->set(f, 1);
    CHECK(isc.type == 4 && jn[1]);
    f->release(f);
    CHECK(isc.type == 1 && !jn[1]);
    f->set(f, 1);
    intel_display_shutdown();
    CHECK(isc.type == 1 && !jn[1] && ilock == 0);
}

int main(void)
{
    radeon();
    intel();
    printf("display_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
