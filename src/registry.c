#include "phawx.h"

extern ph_backend bk_drv, bk_intel, bk_inteltune, bk_amd, bk_winpower, bk_nvidia, bk_amdgpu,
    bk_intelgpu, bk_display, bk_tweaks, bk_wake, bk_devices, bk_hwinfo;

ph_backend *const ph_backends[] = {
    &bk_drv,
    &bk_intel,
    &bk_inteltune,
    &bk_amd,
    &bk_winpower,
    &bk_amdgpu,
    &bk_nvidia,
    &bk_intelgpu,
    &bk_display,
    &bk_tweaks,
    &bk_wake,
    &bk_devices,
    &bk_plugins,    /* plugins may look at what the built-ins registered */
    &bk_hwinfo,     /* last: its table shows the sensors everyone else registered */
    NULL
};

#ifndef MAX_CTLS            /* the tests start the backends many times */
#define MAX_CTLS 1024
#define MAX_CLK  8
#endif

static ph_ctl *ctls[MAX_CTLS];
static int nctls;
static ph_clk *cpu_clks[MAX_CLK], *gpu_clks[MAX_CLK];
static int ncpu, ngpu, gpu_sel = -1;
static CRITICAL_SECTION lock;
static INIT_ONCE lock_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK lock_init(PINIT_ONCE o, PVOID p, PVOID *ctx)
{
    (void)o; (void)p; (void)ctx;
    InitializeCriticalSection(&lock);
    return TRUE;
}

static void L(void) { InitOnceExecuteOnce(&lock_once, lock_init, NULL, NULL); EnterCriticalSection(&lock); }
static void U(void) { LeaveCriticalSection(&lock); }

void ph_register_ctl(ph_ctl *c)
{
    if (!c) return;
    if (nctls >= MAX_CTLS) { ph_log("registry: no room for %s", c->key ? c->key : "a row"); return; }
    if (!c->step) c->step = 1;
    if (!c->active) c->val = c->def;
    if (c->type == CT_CHOICE && c->choices && c->max == 0) {
        int n = 0;
        while (c->choices[n]) n++;
        c->min = 0;
        c->max = n - 1;
    }
    if (c->type == CT_TOGGLE) { c->min = 0; c->max = 1; }
    int i = nctls++;
    while (i > 0 && (ctls[i - 1]->page > c->page ||
                     (ctls[i - 1]->page == c->page && ctls[i - 1]->order > c->order))) {
        ctls[i] = ctls[i - 1];
        i--;
    }
    ctls[i] = c;
}

void ph_register_ctls(ph_ctl *c, int n)
{
    for (int i = 0; i < n; i++) ph_register_ctl(&c[i]);
}

int ph_ctl_count(void) { return nctls; }
int ph_ctl_room(void) { return MAX_CTLS - nctls; }
ph_ctl *ph_ctl_at(int i) { return (i >= 0 && i < nctls) ? ctls[i] : NULL; }

ph_ctl *ph_ctl_find(const char *key)
{
    if (!key) return NULL;
    for (int i = 0; i < nctls; i++)
        if (ctls[i]->key && !lstrcmpA(ctls[i]->key, key)) return ctls[i];
    return NULL;
}

int ph_ctl_acts(const ph_ctl *c) { return c->acts && !(c->flags & CF_OPTIONAL); }

int ph_ctl_apply(ph_ctl *c, int32_t v)
{
    if (!c) return -1;
    if (c->type == CT_SLIDER || c->type == CT_CHOICE || c->type == CT_TOGGLE)
        v = PH_CLAMP(v, c->min, c->max);
    int r = 0;
    L();
    if (c->set) r = c->set(c, v);
    U();
    if (r == 0) {
        c->val = v;
        c->active = !ph_ctl_acts(c);
        c->failed = 0;
        c->dirty = 1;
    }
    return r;
}

void ph_ctl_reset(ph_ctl *c)
{
    if (!c) return;
    c->active = c->failed = 0;
    c->val = c->def;
    c->dirty = 1;
    c->flags &= (uint16_t)~CF_KEPT;
    if (!(c->flags & CF_OPTIONAL) && c->set) {
        L();
        c->set(c, c->def);
        U();
    } else if ((c->flags & CF_OPTIONAL) && c->release) {
        L();
        c->release(c);
        U();
    }
}

/* one step up or down from cur within lo..hi; a value between steps (a hardware
   reading) first goes onto the step grid, so it never moves more than one step */
int32_t ph_ctl_step(const ph_ctl *c, int32_t cur, int dir, int32_t lo, int32_t hi)
{
    int32_t st = c->step > 0 ? c->step : 1, off = (cur - c->min) % st;
    if (off < 0) off += st;
    int32_t v = cur - off;
    if (dir > 0 || v == cur) v += (dir > 0 ? 1 : -1) * st;
    return PH_CLAMP(v, lo, hi);
}

ph_ctl *ph_tdp_ctl(void)
{
    static const char *const keys[] = { "cpu.tdp", "ryzenadj.stapm" };
    for (int i = 0; i < PH_ARRAY(keys); i++) {
        ph_ctl *c = ph_ctl_find(keys[i]);
        if (c && !(c->flags & CF_HIDDEN) && c->set) return c;
    }
    return NULL;
}

/* one row's value into the hardware, unless somebody else has the row now */
void ph_apply_row(ph_ctl *c)
{
    if (!c->active || !c->set || (c->flags & CF_HIDDEN)) return;
    if (c->type == CT_ACTION || c->type == CT_INFO || c->type == CT_HEADER || c->type == CT_CURVE) return;
    /* doing an action again would only undo what the user has changed since, elsewhere or in another row */
    if (c->acts || c->lent || autotdp_owns(c)) return;
    L();
    c->failed = c->set(c, c->val) != 0;
    U();
}

void ph_apply_all(int reapply_only)
{
    for (int i = 0; i < nctls; i++) if (!reapply_only || ctls[i]->flags & CF_REAPPLY) ph_apply_row(ctls[i]);
    if (!reapply_only) ph_backends_tick();
    wp_commit();
}

static void add_clk(ph_clk **arr, int *n, ph_clk *d)
{
    if (*n >= MAX_CLK || !d) return;
    int i = (*n)++;
    while (i > 0 && arr[i - 1]->prio < d->prio) { arr[i] = arr[i - 1]; i--; }
    arr[i] = d;
}

void ph_register_cpu_clk(ph_clk *d) { add_clk(cpu_clks, &ncpu, d); }
void ph_register_gpu_clk(ph_clk *d) { add_clk(gpu_clks, &ngpu, d); }
ph_clk *ph_cpu_clk(void) { return ncpu ? cpu_clks[0] : NULL; }
ph_clk *ph_gpu_clk(void)
{
    ph_clk *d = ngpu ? gpu_clks[(gpu_sel >= 0 && gpu_sel < ngpu) ? gpu_sel : 0] : NULL;
    return d && !d->off ? d : NULL;
}
ph_clk *ph_gpu_clk_at(int i) { return (i >= 0 && i < ngpu) ? gpu_clks[i] : NULL; }
int ph_gpu_clk_count(void) { return ngpu; }
void ph_select_gpu_clk(int i) { gpu_sel = i; }

static ph_clk *unc_clk;
void ph_register_unc_clk(ph_clk *d) { if (!unc_clk) unc_clk = d; }
ph_clk *ph_unc_clk(void) { return unc_clk && !unc_clk->off ? unc_clk : NULL; }

static ph_clk *power_clk;
void ph_register_tdp_clk(ph_clk *d) { if (!power_clk) power_clk = d; }
ph_clk *ph_tdp_clk(void) { return power_clk && !power_clk->off && power_clk->max_mhz > power_clk->min_mhz ? power_clk : NULL; }
static ph_clk *mem_clk;
void ph_register_mem_clk(ph_clk *d) { mem_clk = d; }
ph_clk *ph_mem_clk(void) { return mem_clk; }

static int (*volatile igpu_rd)(int *, int *);
void ph_set_igpu_reader(int (*fn)(int *mhz, int *pct)) { igpu_rd = fn; }
int ph_igpu_read(int *mhz, int *pct)
{
    int (*fn)(int *, int *) = igpu_rd;
    *mhz = *pct = -1;
    return fn ? fn(mhz, pct) : -1;
}

void ph_backends_init(void)
{
    for (int i = 0; ph_backends[i]; i++) {
        ph_backend *b = ph_backends[i];
        b->alive = 0;
        if (b->probe && !b->probe()) continue;
        if (b->init && b->init() != 0) { ph_log("backend %s init failed", b->id); continue; }
        b->alive = 1;
        ph_log("backend %s ready", b->id);
    }
}

/* First what matters most and needs only PawnIO or Windows (the fan, the CPU's limits, the
   power plan), then what calls into a graphics driver, then the plugins while PawnIO is
   still open, then the driver. After a crash this runs again for whatever a fault or a hang
   interrupted: a built-in is never called twice, the plugin host skips plugins that are
   done or that crashed. ph_shutdown_n tells the crash handler that it still gets on. */
volatile LONG ph_shutdown_n;

void ph_backends_shutdown(void)
{
    static const uint8_t pass_of[BK_PLUGIN + 1] = { [BK_DRIVER] = 4, [BK_SYS] = 1, [BK_GPU] = 2, [BK_PLUGIN] = 3 };
    for (int pass = 0; pass < 5; pass++)
        for (int i = PH_ARRAY(ph_backends) - 2; i >= 0; i--) {
            ph_backend *b = ph_backends[i];
            if (pass_of[b->kind] != pass) continue;
            InterlockedExchange(&ph_shutdown_n, ph_shutdown_n + 1);
            if (pass == 3 ? !b->alive : !InterlockedExchange(&b->alive, 0)) continue;
            if (b->shutdown) b->shutdown();
            b->alive = 0;
        }
}

void ph_backends_resume(void)
{
    for (int i = 0; ph_backends[i]; i++)
        if (ph_backends[i]->alive && ph_backends[i]->resume) ph_backends[i]->resume();
}

void ph_backends_tick(void)
{
    for (int i = 0; ph_backends[i]; i++)
        if (ph_backends[i]->alive && ph_backends[i]->tick) ph_backends[i]->tick();
}
