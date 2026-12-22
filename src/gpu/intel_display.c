#include "phawx.h"
#include <stdbool.h>

/* How the Intel driver fits a lower resolution to the screen, and its retro (integer and
   nearest neighbour) scaling, through the Intel Graphics Control Library (IGCL, igcl_api.h).
   src/gpu/intel.c owns the library, finds the GPUs and holds the lock.

   The driver keeps both settings, so the values from before go into the journal. */

typedef struct { uint32_t Size; uint8_t Version; uint32_t types; } caps_t;       /* scaling and retro scaling alike */
typedef struct {
    uint32_t Size; uint8_t Version; bool Enable; uint32_t ScalingType, CustomScalingX, CustomScalingY;
    bool HardwareModeSet; uint32_t PreferredScalingType;
} scaling_t;
typedef struct { uint32_t Size; uint8_t Version; bool Get, Enable; uint32_t type; } retro_t;

_Static_assert(sizeof(caps_t) == 0xC, "scaling_caps");
_Static_assert(sizeof(scaling_t) == 0x1C, "scaling_settings");
_Static_assert(sizeof(retro_t) == 0xC, "retro_scaling_settings");

static struct {
    int (*outputs)(void *dev, uint32_t *n, void **out);
    int (*caps)(void *out, caps_t *);
    int (*get)(void *out, scaling_t *);
    int (*set)(void *out, scaling_t *);
    int (*rcaps)(void *dev, caps_t *);
    int (*retro)(void *dev, retro_t *);
} fn;

#define MAX_OUT 24
#define MAX_DEV 2
static void *out[MAX_OUT], *dev[MAX_DEV];
static uint32_t can[MAX_OUT], rcan[MAX_DEV];
static int nout, ndev;

typedef struct { uint8_t fit_set, retro_set, fit_ok[MAX_OUT], retro_ok[MAX_DEV]; scaling_t fit[MAX_OUT]; retro_t retro[MAX_DEV]; } saved;
static saved sv;

/* what the rows can choose, and the driver's flag for each */
static const struct { const wchar_t *name; uint32_t flag; } FIT[] = {
    { L"Keep the shape", 8 }, { L"Fill the screen", 4 }, { L"Centered", 2 }, { L"The screen decides", 1 } };
static const struct { const wchar_t *name; uint32_t flag; } RETRO[] = { { L"Off", 0 }, { L"Integer", 1 }, { L"Nearest pixel", 2 } };
static const wchar_t *fit_ch[PH_ARRAY(FIT) + 1], *retro_ch[PH_ARRAY(RETRO) + 1];
static uint32_t fit_flag[PH_ARRAY(FIT)], retro_flag[PH_ARRAY(RETRO)];

static void journal(void) { jr_put(JR_ANY, L"IntelDisplay", &sv, sv.fit_set || sv.retro_set ? sizeof sv : 0); }

static int fit_read(int i, scaling_t *s)
{
    *s = (scaling_t){ .Size = sizeof *s };
    return fn.get(out[i], s) ? -1 : 0;
}

/* what the screen on this output can do now, 0 = none there */
static uint32_t fit_can(int i)
{
    caps_t c = { .Size = sizeof c };
    can[i] = fn.caps(out[i], &c) ? 0 : c.types & 15;
    return can[i];
}

static int retro_read(int i, retro_t *r)
{
    *r = (retro_t){ .Size = sizeof *r, .Get = true };
    return fn.retro(dev[i], r) ? -1 : 0;
}

/* flag 0: back to what each screen had */
static int fit_put(uint32_t flag)
{
    int done = 0, bad = 0;
    igcl_lock();
    /* the driver lists every output, also those with nothing plugged in now */
    for (int i = 0; flag && i < nout; i++) {
        scaling_t s;
        if (sv.fit_ok[i] || !fit_can(i) || fit_read(i, &s)) continue;
        sv.fit[i] = s;
        sv.fit_ok[i] = sv.fit_set = 1;
        journal();
    }
    for (int i = 0; i < nout; i++) {
        scaling_t s, now;
        if (!sv.fit_ok[i] || !fit_can(i) || (flag && !(can[i] & flag))) continue;
        s = sv.fit[i];
        if (flag) { s.Enable = true; s.ScalingType = flag; s.CustomScalingX = s.CustomScalingY = 0; }
        s.Size = sizeof s;
        s.Version = 0;
        s.HardwareModeSet = false;
        if (!fit_read(i, &now) && now.ScalingType == s.ScalingType && now.Enable == s.Enable) { }
        else if (fn.set(out[i], &s)) { bad = 1; continue; }
        done++;
        if (!flag) sv.fit_ok[i] = 0;
    }
    if (!flag) {
        sv.fit_set = 0;
        for (int i = 0; i < MAX_OUT; i++) sv.fit_set |= sv.fit_ok[i];
        journal();
    }
    igcl_unlock();
    return done && !bad ? 0 : -1;
}

static int retro_put(int v)                         /* -1 = as it was */
{
    int done = 0, bad = 0;
    igcl_lock();
    if (v >= 0 && !sv.retro_set) {
        for (int i = 0; i < ndev; i++) sv.retro_ok[i] = !retro_read(i, &sv.retro[i]);
        sv.retro_set = 1;
        journal();
    }
    for (int i = 0; i < ndev; i++) {
        if (!sv.retro_ok[i] || (v > 0 && !(rcan[i] & retro_flag[v]))) continue;
        retro_t r = sv.retro[i];
        if (v >= 0) { r.Enable = v > 0; if (v) r.type = retro_flag[v]; }
        r.Size = sizeof r;
        r.Version = 0;
        r.Get = false;
        if (fn.retro(dev[i], &r)) bad = 1; else done++;
    }
    if (v < 0 && !bad) { sv.retro_set = 0; journal(); }
    igcl_unlock();
    return done && !bad ? 0 : -1;
}

static int fit_get(ph_ctl *c, int32_t *v)
{
    int r = -1;
    (void)c;
    igcl_lock();
    for (int i = 0; i < nout && r; i++) {
        scaling_t s;
        if (!can[i] || fit_read(i, &s)) continue;
        for (int k = 0; fit_ch[k]; k++) if (s.ScalingType & fit_flag[k]) { *v = k; r = 0; break; }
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
        if (retro_read(i, &t)) continue;
        *v = 0;
        r = 0;
        for (int k = 1; t.Enable && retro_ch[k]; k++) if (t.type & retro_flag[k]) *v = k;
    }
    igcl_unlock();
    return r;
}

static int fit_set(ph_ctl *c, int32_t v) { (void)c; return fit_put(fit_flag[v]); }
static int retro_set(ph_ctl *c, int32_t v) { (void)c; return retro_put(v); }
static void fit_release(ph_ctl *c) { (void)c; if (sv.fit_set) fit_put(0); }
static void retro_release(ph_ctl *c) { (void)c; if (sv.retro_set) retro_put(-1); }

static ph_ctl ctls[] = {
    { .label = L"Intel picture", .type = CT_HEADER, .page = PG_DISPLAY, .order = 40 },
    { .key = "intelgpu.scaling", .label = L"Lower resolutions", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 41,
      .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER, .choices = fit_ch, .get = fit_get, .set = fit_set, .release = fit_release },
    { .key = "intelgpu.retro", .label = L"Retro scaling", .type = CT_CHOICE, .page = PG_DISPLAY, .order = 42,
      .flags = CF_OPTIONAL | CF_PROFILE | CF_FLICKER, .choices = retro_ch, .get = retro_get, .set = retro_set, .release = retro_release },
};

#define SYM(f, s) (fn.f = (__typeof__(fn.f))(void *)GetProcAddress(lib, s))

/* called by gpu/intel.c once it knows the GPUs */
void intel_display_init(HMODULE lib, void *const *gpus, int n)
{
    uint32_t fit_all = 0, retro_all = 0;
    int k;
    nout = ndev = 0;
    SYM(outputs, "ctlEnumerateDisplayOutputs");
    SYM(caps, "ctlGetSupportedScalingCapability");
    SYM(get, "ctlGetCurrentScaling");
    SYM(set, "ctlSetCurrentScaling");
    SYM(rcaps, "ctlGetSupportedRetroScalingCapability");
    SYM(retro, "ctlGetSetRetroScaling");
    for (int i = 0; i < n; i++) {
        caps_t c = { .Size = sizeof c };
        void *o[16];
        uint32_t no = 0;
        if (fn.rcaps && fn.retro && ndev < MAX_DEV && !fn.rcaps(gpus[i], &c) && (c.types & 3)) {
            dev[ndev] = gpus[i];
            retro_all |= rcan[ndev++] = c.types;
        }
        if (!fn.outputs || !fn.caps || !fn.get || !fn.set) continue;
        if (fn.outputs(gpus[i], &no, NULL) || !no) continue;
        if (no > 16) no = 16;
        if (fn.outputs(gpus[i], &no, o)) continue;
        for (uint32_t j = 0; j < no && j < 16 && nout < MAX_OUT; j++) {
            out[nout] = o[j];
            if (o[j]) fit_all |= fit_can(nout++);
        }
    }
    k = 0;
    for (int i = 0; i < PH_ARRAY(FIT); i++) if (fit_all & FIT[i].flag) { fit_ch[k] = FIT[i].name; fit_flag[k++] = FIT[i].flag; }
    fit_ch[k] = NULL;
    k = 0;
    for (int i = 0; i < PH_ARRAY(RETRO); i++) if (!i || (retro_all & RETRO[i].flag)) { retro_ch[k] = RETRO[i].name; retro_flag[k++] = RETRO[i].flag; }
    retro_ch[k] = NULL;
    if (!fit_all && !ndev) return;
    if (jr_get(JR_ANY, L"IntelDisplay", &sv, sizeof sv) != sizeof sv) ZeroMemory(&sv, sizeof sv);
    if (sv.fit_set) fit_put(0);                     /* left by a run that was ended */
    if (sv.retro_set) retro_put(-1);
    if (!fit_all) ctls[1].flags |= CF_HIDDEN;
    if (!ndev) ctls[2].flags |= CF_HIDDEN;
    int32_t v;
    if (fit_all && !fit_get(NULL, &v)) ctls[1].def = v;
    if (ndev && !retro_get(NULL, &v)) ctls[2].def = v;
    ph_register_ctls(ctls, PH_ARRAY(ctls));
}

void intel_display_shutdown(void)
{
    if (sv.fit_set) fit_put(0);
    if (sv.retro_set) retro_put(-1);
}
