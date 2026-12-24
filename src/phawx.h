#ifndef PHAWX_H
#define PHAWX_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <stdint.h>

#include "version.h"
#define PH_APPNAME_W L"Phawx ON"

/* ---------- pages shown in the overlay ---------- */
/* Windows power settings, fans, lights and hardware info are sections of System */
enum {
    PG_QUICK,
    PG_CPU,
    PG_GPU,
    PG_DISPLAY,
    PG_SYSTEM,
    PG_SLEEP,
    PG_PLUGINS,
    PG_SETTINGS,
    PG_COUNT
};

/* ---------- controls: every tunable is one of these ---------- */
/* CT_STATUS: full-width line; get() returns its tone (TONE_*), fmt() its text.
   CT_CURVE: a fan curve graph (fans.c); ctx is its ph_fan, it has no config key. */
enum { CT_SLIDER, CT_TOGGLE, CT_CHOICE, CT_ACTION, CT_INFO, CT_HEADER, CT_STATUS, CT_CURVE };
enum { TONE_DIM, TONE_GOOD, TONE_BAD };

enum {
    CF_NOSAVE    = 1 << 0,  /* never persisted */
    CF_REAPPLY   = 1 << 1,  /* only for ph_apply_all(1), which nothing calls: ph_apply_all(0) re-applies every active row */
    CF_OPTIONAL  = 1 << 2,  /* "Default" position = leave hardware untouched */
    CF_ADVANCED  = 1 << 3,  /* hidden unless advanced mode */
    CF_DANGER    = 1 << 4,  /* confirm before applying */
    CF_LIVE      = 1 << 5,  /* apply while sliding, not only on release */
    CF_HIDDEN    = 1 << 6,  /* not rendered (probe failed / n/a) */
    CF_AUTOTDP   = 1 << 7,  /* locked while AutoTDP owns it */
    CF_PROFILE   = 1 << 8,  /* saved per game profile */
    CF_SIGNED    = 1 << 9,  /* display with explicit sign */
    CF_FLICKER   = 1 << 10, /* a screen mode: goes back unless "Keep this mode?" is answered */
    CF_NOPIN     = 1 << 11, /* cannot be pinned to the Quick page */
    CF_CONFIRM   = 1 << 12, /* asks first (message in desc) without being shown as dangerous */
    CF_SECTION   = 1 << 13, /* CT_HEADER: a page section; the plain headers under it are its parts */
    CF_TABLE     = 1 << 14, /* CT_INFO: a compact line of the Hardware info table */
    CF_KEPT      = 1 << 15  /* set by release: the old value could not be put back, the change stays until Windows restarts */
};

typedef struct ph_ctl ph_ctl;
typedef int  (*ph_get_fn)(ph_ctl *c, int32_t *out);
typedef int  (*ph_set_fn)(ph_ctl *c, int32_t v);
typedef void (*ph_fmt_fn)(const ph_ctl *c, int32_t v, wchar_t *buf, int n);
typedef int  (*ph_sub_fn)(const ph_ctl *c, wchar_t *buf, int n);   /* second line; returns TONE_* */

struct ph_ctl {
    const char        *key;       /* config key "cpu.pl1"; NULL for headers/info */
    const wchar_t     *label;
    uint8_t            type;
    uint8_t            page;
    uint16_t           flags;
    int32_t            min, max, step, def;
    const wchar_t     *unit;
    const wchar_t     *desc;      /* optional: the confirmation text of a CF_DANGER / CF_CONFIRM row (not shown otherwise) */
    const wchar_t *const *choices; /* CT_CHOICE labels, NULL terminated */
    const uint8_t     *shown;     /* optional: the places of all choices in the order to step through them; saved are the places */
    ph_get_fn          get;       /* optional: read current hardware value */
    ph_set_fn          set;       /* apply value; returns 0 on success */
    ph_fmt_fn          fmt;       /* optional custom value formatter */
    void              *ctx;
    int32_t            arg;       /* backend private (plane id, index...) */
    /* runtime */
    int32_t            val;
    uint8_t            active;    /* user chose a value (not "Default") */
    uint8_t            dirty;
    int16_t            order;     /* sort key within page, lower first */
    ph_sub_fn          sub;       /* optional status line under the label */
    void             (*release)(ph_ctl *c);  /* optional, CF_OPTIONAL: it went back to Default */
    /* on-battery value (config.c): val/active are always the value in force, the
       other power source's waits here */
    uint8_t            dc;        /* has a value of its own on battery */
    uint8_t            ac_active; /* while the battery value is in force: the plugged-in one */
    uint8_t            failed : 1;    /* the hardware refused val when it was applied again */
    /* a CT_CHOICE that is saved by its text, as its list differs: 1 = with the monitor, key@cfg_monitor;
       2 = with the driver, and a list position is what 1.7 saved */
    uint8_t            by_text : 2;
    uint8_t            by_name : 1;   /* saved by its text too, under its own key: the list is this PC's (power plans) */
    uint8_t            old_index : 1; /* by_text 1: a list position saved by 1.5 still means the same */
    uint8_t            all_games : 1; /* may have a battery value (CF_PROFILE), but is the same in every game */
    uint8_t            held : 1;      /* ... and the file has a choice that is not offered now */
    uint8_t            two_src : 1;   /* Windows keeps a value for each power source: the row writes both (wp_sources) */
    uint8_t            zero_top : 2;  /* a clock limit (1 CPU, 2 GPU, 3 uncore): 0 is "No limit", past the highest value */
    uint8_t            lent : 1;      /* the hardware holds another value for now (the refresh rate that follows the FPS target) */
    /* choosing a value does something once, it is never a setting in force that is put again: a TDP
       preset, Start with Windows, a plugin's switch. Such a row shows what get says, unless it is
       CF_OPTIONAL (Windows keeps the change; Default takes it back) */
    uint8_t            acts : 1;
    int32_t            ac_val;
    int32_t            dc_val;    /* while plugged in: the battery value */
    int32_t            ask;       /* values above this ask once (cfg_ask), below it where it is negative; 0 = never */
};

/* ---------- clock domains used by AutoTDP ---------- */
enum { HB_POWER = 1, HB_HEAT = 2 };
typedef struct ph_clk {
    const wchar_t *name;
    int  min_mhz, max_mhz, step_mhz;
    int  fine_mhz;                                /* optional: a smaller step that still does something, to settle with */
    int  (*set_max)(struct ph_clk *d, int mhz);   /* cap; returns 0 on success */
    int  (*set_min)(struct ph_clk *d, int mhz);   /* optional */
    int  (*reset)(struct ph_clk *d);              /* remove cap */
    int  (*cur)(struct ph_clk *d, int *mhz);      /* optional telemetry */
    int  (*util)(struct ph_clk *d, int *pct);     /* optional busy % */
    void *ctx;
    int  prio;                                    /* higher wins among same kind */
    int  plugin;                                  /* a plugin's: after a crash the plugin host resets it */
    volatile int off;                             /* there, but the user has not allowed it: nothing uses it */
    int  fixed;                                   /* set_max fixes the clock instead of capping it; `cur` then shows whether it follows */
    int  (*rest)(struct ph_clk *d);               /* optional, for a fixed one: the clock between games, in MHz */
    uint16_t vendor;                              /* a GPU's PCI vendor, 0 = not known: whose adapter Test clocks loads */
    uint8_t igpu;                                 /* it is the integrated one */
    uint8_t rated;                                /* the TDP in force cannot be read: max_mhz is what this device is known to have */
    void (*refused)(struct ph_clk *d);            /* optional: the hardware takes the value but does not follow it */
    const unsigned int *list;                     /* optional: the only clocks it takes, the highest first */
    int  nlist;
    int  (*held)(struct ph_clk *d);               /* optional: what slows it down now, HB_*; -1 = not known */
} ph_clk;

/* ---------- backends (plugins) ---------- */
enum { BK_DRIVER, BK_CPU, BK_POWER, BK_GPU, BK_SYS, BK_DEVICE, BK_PLUGIN };

typedef struct ph_backend {
    const char    *id;
    const wchar_t *name;
    uint8_t        kind;
    int  (*probe)(void);          /* nonzero if this backend applies to this machine */
    int  (*init)(void);           /* register controls/clock domains; 0 = ok */
    void (*shutdown)(void);       /* restore anything that must not persist */
    void (*resume)(void);         /* optional: after sleep */
    void (*tick)(void);           /* optional: called ~1 Hz while menu visible, and at the end of ph_apply_all */
    volatile LONG alive;
} ph_backend;

/* registry.c */
void     ph_register_ctl(ph_ctl *c);
void     ph_register_ctls(ph_ctl *c, int n);
void     ph_register_cpu_clk(ph_clk *d);
void     ph_register_gpu_clk(ph_clk *d);
int      ph_ctl_count(void);
int      ph_ctl_room(void);           /* rows that can still be registered */
ph_ctl  *ph_ctl_at(int i);
ph_ctl  *ph_ctl_find(const char *key);
int      ph_ctl_apply(ph_ctl *c, int32_t v);
void     ph_ctl_reset(ph_ctl *c);
int32_t  ph_ctl_step(const ph_ctl *c, int32_t cur, int dir, int32_t lo, int32_t hi);  /* one step, on the grid */
ph_ctl  *ph_tdp_ctl(void);           /* the sustained TDP: the built-in cpu.tdp, else the RyzenAdj plugin's */
void     ph_apply_all(int reapply_only);
void     ph_apply_row(ph_ctl *c);                 /* the same for one row */
int      ph_ctl_acts(const ph_ctl *c);  /* a row with .acts that shows what holds now */
/* the uncore, ring and memory controller: lowered like the cores and EPP, one trial at a time */
void     ph_register_unc_clk(ph_clk *d);
ph_clk  *ph_unc_clk(void);
/* the power limit as a clock domain in mW, for AutoTDP where there is no GPU clock: set_max holds
   every limit of the chip there, reset gives them back to the rows. max_mhz is the TDP in force and
   follows the user, the profile and the power source; NULL while that is not known */
void     ph_register_tdp_clk(ph_clk *d);
ph_clk  *ph_tdp_clk(void);
/* a graphics card's memory: Test clocks measures it, nothing else moves it by itself */
void     ph_register_mem_clk(ph_clk *d);
ph_clk  *ph_mem_clk(void);
/* the integrated GPU's clock (MHz) and load (%), -1 where the driver does not say */
void     ph_set_igpu_reader(int (*fn)(int *mhz, int *pct));
int      ph_igpu_read(int *mhz, int *pct);
void     ph_igpu_restart(int done);    /* cpu/amd.c: the Radeon driver is about to restart (0), or has (1): does that end the fixed iGPU clock? */
ph_clk  *ph_cpu_clk(void);
ph_clk  *ph_gpu_clk(void);
ph_clk  *ph_gpu_clk_at(int i);
int      ph_gpu_clk_count(void);
void     ph_select_gpu_clk(int i);
void     ph_backends_init(void);
void     ph_backends_shutdown(void);  /* also from the crash handler: only backends still alive */
extern volatile LONG ph_shutdown_n;   /* steps begun by it */
void     ph_backends_resume(void);
void     ph_backends_tick(void);
extern ph_backend *const ph_backends[];

/* ---------- putting things back (restore.c) ---------- */
enum { JR_ANY, JR_BOOT };              /* how long an original counts: always, or until Windows restarts */
int  jr_get(int boot, const wchar_t *name, void *d, DWORD n);         /* bytes read, 0 = no such entry or a longer one */
void jr_put(int boot, const wchar_t *name, const void *d, DWORD n);   /* n 0 removes it */
void jr_flush(void);                   /* what jr_put wrote for JR_ANY is on disk when this returns */
#define RV_NONE 0xFFFFFFFFu            /* the value is not there */
#define RV_NAME 200
typedef struct ph_rv {                 /* a registry value a row changes */
    HKEY root;
    const wchar_t *path, *name;
    int  bin, id;                      /* REG_BINARY instead of a DWORD; for same() */
    int  (*same)(int id, DWORD a, DWORD b);   /* optional: two ways to write one setting */
} ph_rv;
int  rv_set(const ph_rv *r, DWORD v);          /* write it, the original goes into the journal first */
int  rv_held(const ph_rv *r);                  /* it still holds what rv_set wrote, also in an earlier run */
int  rv_back(const ph_rv *r, DWORD *was);      /* 1 = the original is back, 0 = nothing to put back, -1 = failed */
extern volatile DWORD ph_restore_tid;          /* the crash path's thread */
extern volatile LONG ph_force;                 /* go on without a shared mutex somebody does not give back */
int  ph_restoring(void);                       /* called on the crash path */
void ph_lock(CRITICAL_SECTION *c);
int  ph_take(HANDLE mutex);                    /* 0 = go on; ReleaseMutex afterwards either way */

/* ---------- values that firmware, a vendor's tool or Windows may change (watch.c) ---------- */
#define TM_WATCH 30                    /* timer of g_main; another thread posts it with one of these added: */
enum { WT_TIMER, WT_START, WT_SOON, WT_PLAN };
void ph_watch(void (*look)(void), int on);     /* look every few seconds while on, every second while it is 2; any thread */
void ph_watch_row(void);               /* there are limits that the maker's software may change: the row that insists on them */
int  ph_watch_insist(void);            /* it counts now, and a game runs */
void ph_watch_soon(void);              /* a power setting became active: look as soon as Windows is done with it */
void ph_watch_plan(void);              /* Windows says that another power plan or mode is active */
void ph_watch_tick(int why);           /* main thread */

/* ---------- undervolting (undervolt.c) ---------- */
/* Less voltage at the same clock. Too little of it stops Windows, hours later or at once, so
   as long as any is in force that is written down where it survives a crash of Windows. Found
   there after a restart that was no clean one, every undervolt waits until the user allows it
   again. A backend fills key, label, put, orig and deepest and calls uv_register. */
typedef struct ph_uv ph_uv;
enum { UL_CPU, UL_GPU, UL_MEM };    /* what the undervolt test loads for it */
struct ph_uv {
    const char    *key;
    const wchar_t *label;
    const wchar_t *unit;            /* L"mV", or NULL for a bare count */
    int   deepest;                  /* the far end: -150 mV, -30 counts, or +150 MHz at the same voltage */
    int   step;
    int   stage;                    /* the most that one change in the menu goes deeper */
    int   orig;                     /* what the firmware had set, 0 = nothing */
    int  (*put)(ph_uv *u, int v);   /* write v (orig = as it was); 0 ok, 1 locked for good, -1 failed */
    int  (*gone)(ph_uv *u);         /* optional: 1 = the graphics driver was reset and it is gone; 2 = gone or changed, and nothing says by whom */
    int   arg, page, order, flags;  /* more CF_* */
    const wchar_t *desc;            /* optional: asked before the first use instead of the plain question */
    const wchar_t *sub;             /* optional: the second line */
    const wchar_t *zero;            /* optional: what 0 is called instead of "None" */
    uint8_t  load, igpu, core;      /* UL_*; whose GPU; a single core's: its number from 1 */
    uint8_t  unsure;                /* a single core's, whose number is not sure: its test loads all of them */
    uint16_t vendor;
    /* undervolt.c */
    int     now;                    /* in force */
    int     bad, why, down, slept;  /* the value the graphics driver or a test failed with; Windows went down with; sleep may have dropped it */
    uint8_t ok, merged;             /* set anew since Windows went down; one value took the place of several (2: none did) */
    int     before;                 /* then: the most there was */
    int     none;                   /* a search saw no drop in watts: the chip ignores it */
    ph_ctl  row;
};
/* UB_DOWN: Windows went down in the test; UB_OTHER: a reset of the driver or another program, so the value itself is
   not to blame; UB_ENDED: Phawx ON itself ended in the middle of the test; UB_ERRORS: Windows logged hardware errors */
enum { UB_DRIVER = 1, UB_TEST, UB_DOWN, UB_OTHER, UB_ENDED, UB_ERRORS };
void uv_register(ph_uv *u);
void uv_start(void);                /* before the backends: did Windows go down with one in force? */
int  uv_count(void);
ph_uv *uv_at(int i);
int  uv_put(ph_uv *u, int v);       /* the marker comes first */
int  uv_waiting(void);              /* Windows went down: nothing is applied until uv_allow */
void uv_allow(void);
int  uv_any(void);
void uv_register_ctls(void);        /* after the backends: the rows that ask whether to go on */
enum { UVA_NO, UVA_TRY, UVA_ASK };
int  uv_ask(const ph_ctl *c, int32_t *v);   /* the menu wants v, which is cut to one stage. TRY: goes back by itself unless kept; ASK: a question before that */
void uv_ask_yes(const ph_ctl *c);
int  uv_is(const ph_ctl *c);
void uv_forget(void);               /* after "Revert everything": every question is asked again */
void uv_check(void);                /* has a graphics driver lost one? */
void uv_slept(void);                /* sleep: a value that is gone now is no sign of a crash */
void uv_fail(ph_uv *u, int why);    /* off until the user allows it */
int  uv_proved(ph_uv *u, int good, int bad);    /* a search found where it ends: 1 = the user's own is deeper and is off now */
int  uv_cfg_loaded(void);           /* the settings are read: undervolts 1.7.0 kept per game become one; 0, 1 = one changed, 2 = one is off now */
void uv_hold(int on);               /* all of them off for a test, and back */
int  uv_pick(const ph_uv *u, int good);     /* clear of the deepest value that held */
void uv_text(const ph_uv *u, int v, wchar_t *b, int n);
/* a test of undervolts leaves word, on disk, of what it tries */
enum { UT_TEST, UT_FIND, UT_CYCLE };        /* find: the undervolts in use, a search, "Cycle the clocks" */
/* under what it failed. CUT: nothing did, the test was not finished */
enum { UH_FULL, UH_LIGHT, UH_JUMP, UH_IDLE, UH_MEM, UH_BOTH, UH_LOG, UH_CUT };
typedef struct { char key[24]; int32_t find, v, mhz, good, how, all; } uv_trying;    /* all: in the whole test, not the short one */
void uv_note_try(const uv_trying *t);       /* NULL = over */
int  uv_take(void);                 /* use what uv_offer keeps */
void uv_offer(const ph_uv *u, int v, int good, int bad, int mhz, int how, int mw, int all);  /* v 0 = none, or none for this row; mw: what it saved in the test, 0 = not known; all: it held the whole test */
void uv_failed(const ph_uv *u, int v, int mhz, int how);   /* a test saw v go wrong: remembered, and no offer stands that is as deep */
int  uv_failed_at(const ph_uv *u, int *mhz, int *how, int *all);   /* a value that is known to be too deep: a search need not try it again. 0 = none */
void uv_where(int how, int mhz, wchar_t *b, int n);        /* " at 3500 MHz", " at light load" ... */
void uv_no_effect(ph_uv *u, int none);
void uv_logged(int bits);           /* UL_RESET, UL_CPU: found in Windows' log while undervolts are in force */
void uv_hint_show(void);            /* the line below Power use */
/* the first signs of too little voltage, in Windows' System log (uvlog.c) */
enum { UL_RESET = 1, UL_CPU_ERR, UL_NV = 4, UL_AMD = 8, UL_INTEL = 16 };     /* a graphics driver's reset: UL_RESET where it is not said whose */
uint64_t uv_log_now(void);
int  uv_log_since(uint64_t t);      /* the bits of what was logged since then */
void uv_log_watch(int on);          /* look now and then; 2: and forget what was logged until now, which a test did. Main thread */
void uv_log_soon(void);             /* the screen went black for a moment: look in a few seconds */

/* ---------- low level hardware access (hw/drv.c) ---------- */
typedef struct ph_drv {
    const char *id;
    int  (*open)(void);
    void (*close)(void);
    int  (*rdmsr)(uint32_t msr, int cpu, uint64_t *v);   /* cpu -1 = current */
    int  (*wrmsr)(uint32_t msr, int cpu, uint64_t v);
    int  (*pci_rd)(uint32_t bdf, uint32_t off, uint32_t *v);
    int  (*pci_wr)(uint32_t bdf, uint32_t off, uint32_t v);
    int  (*mem_rd)(uint64_t pa, void *buf, uint32_t unit, uint32_t count);
    int  (*mem_wr)(uint64_t pa, const void *buf, uint32_t unit, uint32_t count);
    int  (*io_rd8)(uint16_t port, uint8_t *v);
    int  (*io_wr8)(uint16_t port, uint8_t v);
} ph_drv;

#define PH_BDF(b, d, f) (((uint32_t)(b) << 8) | ((uint32_t)(d) << 3) | (uint32_t)(f))

enum { DRV_MISSING, DRV_STOPPED, DRV_NOMODULES, DRV_OK };
int  drv_open(void);
int  drv_ok(void);
int  drv_came_back(void);              /* there now, not at start: a restart would use it */
int  drv_state(void);                 /* DRV_OK, or why drv_ok() is false */
const char *drv_name(void);
const char *drv_version(void);        /* "2.0", "" if unknown */
const char *drv_missing(void);        /* CPU modules that failed to load, "" if none */
int  drv_rdmsr(uint32_t msr, uint64_t *v);
int  drv_wrmsr(uint32_t msr, uint64_t v);
int  drv_rdmsr_cpu(uint32_t msr, int cpu, uint64_t *v);
int  drv_wrmsr_cpu(uint32_t msr, int cpu, uint64_t v);
int  drv_wrmsr_all(uint32_t msr, uint64_t v);
int  drv_rmw_all(uint32_t msr, uint64_t mask, uint64_t val);
int  drv_pci_rd(uint32_t bdf, uint32_t off, uint32_t *v);
int  drv_pci_wr(uint32_t bdf, uint32_t off, uint32_t v);
int  drv_mem_rd32(uint64_t pa, uint32_t *v);
int  drv_mem_wr32(uint64_t pa, uint32_t v);
int  drv_mem_rd16(uint64_t pa, uint16_t *v);
int  drv_mem_wr16(uint64_t pa, uint16_t v);
int  drv_mem_rd8(uint64_t pa, uint8_t *v);
int  drv_mem_wr8(uint64_t pa, uint8_t v);
int  drv_io_rd8(uint16_t port, uint8_t *v);
int  drv_io_wr8(uint16_t port, uint8_t v);
void drv_close(void);
extern const ph_drv drv_pawnio;

/* ---------- platform info (sys/platform.c) ---------- */
enum { VENDOR_UNKNOWN, VENDOR_INTEL, VENDOR_AMD };
typedef struct ph_platform {
    int      vendor;
    uint32_t family, model, stepping;
    wchar_t  cpu_name[64];
    wchar_t  maker[64];
    wchar_t  product[64];
    wchar_t  board[64];
    int      nlogical, ncores;
    int      hybrid;                 /* has more than one efficiency class */
    int      n_class0, n_class1;     /* logical cpus in low (E) / high (P) efficiency class */
    int      ncores0, ncores1;       /* physical cores in class 0 (E, or all of them) / class 1 (P) */
    uint8_t  cls[256];               /* efficiency class per logical processor */
    uint8_t  core_of[256];           /* physical core index per logical processor */
    int      max_class;
    int      hwp, epp, cppc;         /* capability flags */
    int      on_ac;
} ph_platform;
extern ph_platform g_plat;
void platform_detect(void);
int  platform_on_ac(void);
int  ph_win_build(void);                /* tweaks.c; 0 = not known */
enum { PC_MODERN = 1, PC_S3 = 2, PC_HIBER = 4, PC_LID = 8, PC_BATTERY = 16, PC_REDUCED = 32 };
int  ph_sleep_caps(void);               /* tweaks.c: the kinds of sleep of this PC, PC_*; -1 = Windows does not say.
                                          PC_REDUCED: a hibernation file that is only good for a fast start, so no PC_HIBER */
void cpuidex(uint32_t leaf, uint32_t sub, uint32_t r[4]);

/* ---------- Windows power settings (sys/winpower.c) ---------- */
int  wp_read(const GUID *sub, const GUID *set, int dc, DWORD *v);
int  wp_write(const GUID *sub, const GUID *set, DWORD ac, DWORD dc);
int  wp_write_both(const GUID *sub, const GUID *set, DWORD v);
int  wp_write_owned(const GUID *sub, const GUID *set, DWORD ac, DWORD dc, ph_ctl *owner); /* put back when owner goes to Default */
void wp_commit(void);                 /* PowerSetActiveScheme(current) once after batch */
void wp_release(ph_ctl *c);           /* release of a row that owns power settings */
extern const GUID GUID_SUB_PROCESSOR_, GUID_SUB_NONE_, GUID_SUB_IGFX_;
int  wp_set_epp(int cls, int pct);             /* cls 0 = base (E or all), 1 = "...1" (P), -1 = both */
int  wp_get_epp(int cls);                      /* -1 unknown */
void wp_epp_seen(int pct);                     /* the EPP the cores really have in a game: the row says so where it is not the plan's */
void ph_game_mode_epp(volatile LONG v[2]);     /* sys/gamemode.c: asks powercfg, and fills in plugged in and on battery when it knows */
int  wp_set_cores(int cls, int min_pct, int max_pct); /* core parking CPMIN/CPMAXCORES(1) */
void wp_park_rounds_up(void);                  /* AutoTDP saw Windows round CPMAXCORES up to whole cores */
void wp_sources(ph_ctl *c);           /* a two_src row's value for the power source not in use was changed */
int  wp_moved(void);                  /* another power plan or power mode is active: the rows' values move there; 1 = again a little later */
int  wp_standby(ph_ctl *owner, int on);         /* less drain while asleep, where the user has chosen nothing (sleep.c) */
void wp_latency_hint(int off);        /* AutoTDP has a game: input and app starts no longer send every core to full speed */
void wp_cfg_loaded(void);                      /* after cfg_load: carry over settings saved by older versions */

/* ---------- display (sys/display.c) ---------- */
int  display_refresh(void);                    /* current refresh of the foreground monitor */
int  display_changed(void);                    /* WM_DISPLAYCHANGE: another primary monitor, or another list of modes */
void display_use(const wchar_t *exe);          /* ... then put it in force, with the choices saved for it */

int  display_plugged(void);                    /* WM_DISPLAYCHANGE: other screens are on than at the last call */
#define TM_SCREENS 18                          /* the main window's timer: the driver knows them a moment later */
typedef struct ph_screen {                     /* the primary screen, whose rows Refresh rate and Resolution are */
    char     mon[17];                          /* maker and model, "BOE0A1B" */
    uint8_t  only;                             /* no other one is on */
    LUID     adapter;                          /* and its target there, 0 = not known */
    uint32_t target;
    int      w, h, hz;
} ph_screen;
uint64_t display_uid(const LUID *a, uint32_t target);   /* the screen on this output, the same after a restart; 0 = not on */
/* modes that a screen does not list: through its graphics driver, for the rows in display.c */
enum { MD_CAN, MD_ADD, MD_DEL };               /* what to do; MD_DEL takes every one that was added */
enum { MD_SIZES = 1, MD_RATES = 2 };           /* what MD_CAN answers */
enum { MD_REFUSED = -1, MD_WHICH = -2, MD_IN_USE = -3 };    /* the others: 0 = done, or why not */
int  radeon_modes(int op, const ph_screen *s, int w, int h, int hz);
int  intel_modes(int op, const ph_screen *s, int w, int h, int hz);

/* ---------- the program in front (foreground.c) ---------- */
enum { FG_NONE, FG_SHELL, FG_APP };            /* Phawx ON or nothing; the desktop, taskbar or File Explorer; a program */
int  ph_fg_app(DWORD *pid, wchar_t *exe, int n);   /* exe and pid of an FG_APP */
void ph_proc_path(DWORD pid, wchar_t *out, int n); /* its file, "" = not to be had */
int  ph_full_screen(HWND w);                       /* fps.c: it covers its screen, as a game does */

/* ---------- FPS (fps.c) ---------- */
typedef struct ph_fps {
    DWORD  pid;
    float  fps;          /* over ~0.5 s */
    float  fps_fast;     /* over ~150 ms, without a single stutter in it */
    float  fps_even;     /* fps without a single stutter in it */
    float  low1;         /* 1% low over ~3 s */
    float  frametime_ms; /* latest */
    float  ft_p99_ms;
    float  ft_top;       /* the longest of the last 0.5 s, two frames in a row together as one */
    float  gpu_busy_ms;  /* PresentMon only, else 0 */
    float  cpu_busy_ms;  /* PresentMon only, else 0 */
    float  gpu_p95, cpu_p95;    /* what 19 of 20 frames in 2 s stay under, 0 = not known */
    float  ft_now, cpu_now, gpu_now;    /* the frame time and the busy times of the newest frames (six, less an odd one), 0 = not known */
    uint32_t frames;     /* monotonically increasing */
    int    source;       /* 0 none, 1 PresentMon, 2 ETW */
    int    game;         /* AutoTDP may tune for it: it covers its screen, or it has a saved profile */
    wchar_t exe[64];
} ph_fps;
int  fps_start(void);                  /* 0 ok, -1 PresentMon unavailable */
int  fps_status(void);                 /* 0 missing, 1 service unreachable, 2 ok, -1 first check running */
const wchar_t *fps_version(void);      /* version of the loaded PresentMon, L"" if unknown */
void fps_stop(void);
int  fps_sample(ph_fps *out);          /* foreground presenting process */
HANDLE fps_event(void);                /* signalled while a game shows new frames */
void fps_profile_saved(void);          /* a profile was saved: its program counts as a game */

/* ---------- AutoTDP (autotdp.c) ---------- */
enum { EPP_LEAVE, EPP_ZERO, EPP_TUNE };   /* what AutoTDP does with EPP */
typedef struct ph_auto_cfg {
    int target_fps;       /* 0 = match refresh rate */
    int tolerance_pct;    /* dead band below target, default 3 */
    int raise_aggr;       /* 1..5 */
    int lower_aggr;       /* 1..5 */
    int settle_ms;        /* stable time before probing down */
    int cpu_floor_mhz, cpu_ceil_mhz;
    int gpu_floor_mhz, gpu_ceil_mhz;
    int manage_cores;     /* look for the fewest unparked cores that hold the target */
    int epp_mode;         /* EPP_* */
    int half_refresh;
    int manage_unc;       /* look for the lowest uncore clock that holds the target */
} ph_auto_cfg;
typedef struct ph_auto_state {
    int   running;
    int   cpu_mhz, gpu_mhz;   /* the caps in force, not what the parts run at; 0 = none or not known */
    int   clk_fail;           /* 1 the CPU's, 2 the GPU's could not be set */
    int   tdp_mw;             /* the TDP it set instead of a GPU clock, 0 = none */
    int   target;             /* what is held: less than `asked` where that is out of reach */
    int   asked;
    int   limit;              /* what keeps it there: 1 the CPU, 2 the GPU, 3 the game, +4 = by the ceiling the user set */
    int   ceil_mhz, turbo;    /* that ceiling; 1 = it is the turbo limit, 2 = the max clock on the Quick page, 3 = the one on the part's own page */
    int   easier;             /* out of reach: a lower target that is not, 0 = none */
    float fps;
    int   cpu_util, gpu_util;
    int   bottleneck;     /* 0 none, 1 cpu, 2 gpu */
    int   power_mw;       /* what the machine draws, -1 unknown */
    int   power_src;      /* PSRC_* */
    int   cores, cores_max;   /* cores AutoTDP lets Windows use, of cores_max (0 = not managed) */
    int   cores_on;       /* cores Windows has unparked now, -1 unknown */
    int   epp;            /* EPP AutoTDP set, -1 = Windows' own */
    int   cores_c[2];     /* cores it lets Windows use per kind (0 = E or all, 1 = P); -1 = not managed */
    int   unc_mhz;        /* the uncore limit it set, 0 = none, -1 = not managed */
    int   trial;          /* what it is trying now, 0 = nothing (autotdp.c) */
} ph_auto_state;
extern ph_auto_cfg g_auto;
int  autotdp_start(void);
void autotdp_stop(void);
void autotdp_crash_release(DWORD crashed_tid);   /* crash path: uncap clocks without joining the worker */
int  autotdp_running(void);
void autotdp_save(void);                         /* where games settled, into the settings; with cfg_save_all */
void autotdp_forget(void);                       /* "Revert everything" */
void autotdp_limits_of_gpu(void);               /* the GPU floor and ceiling rows are those of the GPU in use now, also in Test clocks */
void autotdp_resume(void);                       /* after sleep: write everything it holds again */
void autotdp_state(ph_auto_state *s);
void autotdp_register_ctls(void);
void autotdp_clks_changed(void);                 /* a clock domain was allowed or not: its rows come or go */
int  autotdp_cfg_loaded(void);                   /* after cfg_load: find the saved GPU domain by name; how many limits 1.7 kept per game are gone */
int  autotdp_owns(const ph_ctl *c);              /* AutoTDP holds this setting now (locked in the UI) */
int  autotdp_live(const ph_ctl *c, int32_t *out); /* the value it holds it at: 1, 2 = trying it now; 0 = none */

/* ---------- Test clocks (testclk.c, loads.c) ---------- */
int  testclk_running(void);                      /* it has the clocks: nothing else may move them */
int  testclk_cycling(void);                      /* ... but only their limits, while the user plays: no window, and the menu works */
int  testclk_sweet(int mhz);                    /* this GPU max clock is the sweet spot that it set, for play without AutoTDP */
int  testclk_ceil_ok(int gpu, int mhz);         /* 0: it found this ceiling under a lower TDP, or on another GPU */
int  testclk_cfg_loaded(void);                  /* 1: dropped what the test of 1.7.0 or 1.8.0 had found */
int  testclk_open(void);                         /* its window is there */
void testclk_nav(int action);                    /* IN_* from a gamepad */
void testclk_abort(int sleep);                   /* stop now; the clocks are back when it returns. Main thread. */
void testclk_crash(void);
void testclk_register_ctls(void);
/* one core, all, memory copies, single reads, the GPU; from LD_VCORE on every result is checked:
   one core (its number in place of the vendor), all, memory, the GPU. LD_GCOPY: copies in the GPU's memory.
   LD_VLIGHT: short bursts on one core; LD_VQUIET: hardly any work, on one core or on all (-1); LD_VGLIGHT: bursts on
   the GPU; LD_VBOTH: all cores and the GPU */
enum { LD_CORE, LD_CORES, LD_COPY, LD_WALK, LD_GPU, LD_VCORE, LD_VCORES, LD_VMEM, LD_VGPU, LD_GCOPY, LD_VLIGHT, LD_VQUIET, LD_VGLIGHT, LD_VBOTH };
int    ld_begin(int kind, int vendor, int igpu); /* 0 = it runs */
double ld_done(void);                            /* work done so far; LD_COPY in bytes, LD_WALK in reads */
void   ld_end(void);
void   ld_abandon(void);
int    ld_errors(void);                          /* wrong results since ld_begin; a lost graphics driver counts */
void   ld_forget(void);                          /* the results that later ones are compared with */
double ld_others(void);                          /* processors kept busy by other programs since the last call, -1 = not known */
int    ld_ram_speed(void);                       /* MT/s, 0 = not told */

/* ---------- session log for testers (sessionlog.c) ---------- */
typedef struct ph_slog_row {
    const wchar_t *exe;
    float fps, low1;
    int   target, cpu_mhz, gpu_mhz;
    int   cores_on, cores_max, epp;     /* -1 = unknown / not managed */
    int   power_mw, power_src;          /* -1 = no reading; PSRC_* */
    int   tdp_mw;                       /* -1 = Default */
    const char *trying;                 /* "" = nothing */
    int   bottleneck;                   /* 0 none, 1 CPU, 2 GPU */
} ph_slog_row;
extern volatile LONG g_slog;            /* "Save a session log" is on */
void slog_row(uint64_t now, const ph_slog_row *r);  /* the AutoTDP worker, once a second with a game */
void slog_close(void);                  /* flush and close; the worker, or after it stopped */
int  slog_dir(wchar_t *out, int n);     /* the logs folder, created; -1 if none can be written */
int  slog_head(char *b, int n);
int  slog_text(char *b, int n, const ph_slog_row *r, const char *clock, unsigned secs);  /* one CSV line, 0 if it does not fit */
void slog_name(wchar_t *b, int n, int y, int mo, int d, int h, int mi, int s, const wchar_t *exe);

/* ---------- config (config.c) ---------- */
extern char cfg_monitor[17];                /* maker and model of the primary monitor, for by_text rows */
void cfg_load(void);
void cfg_save(void);
int  cfg_get_int(const char *sec, const char *key, int def);
void cfg_set_int(const char *sec, const char *key, int v);
int  cfg_get_str(const char *sec, const char *key, char *out, int n); /* 1 = found; cut at a UTF-8 character to fit */
int  cfg_set_str(const char *sec, const char *key, const char *v);   /* NULL deletes the key; -1 if too long (511) */
void cfg_clear(const char *sec);                                    /* delete a whole section */
const wchar_t *cfg_file(void);
/* phawx.ini is kept in memory; a change goes to disk as a new file in the old one's place, before the call returns */
enum { CFG_OK, CFG_NEW, CFG_COPY, CFG_DAMAGED, CFG_IN_USE };        /* found at start: whole; none; damaged, with a copy to go on from; or without one; not to be read */
int  cfg_found(void);
int  cfg_odd(void);                         /* an undervolt in it was out of range and counts as Default */
void cfg_hold(int on);                      /* 1: several changes that belong together; 0: now write them, once */
int  cfg_unsaved(void);                     /* how often writing has failed in a row, 0 = the file has everything */
int  cfg_flush(void);                       /* try again; the same answer */
const wchar_t *cfg_why(void);               /* why it failed, for the user */
void cfg_backup(void);                      /* after a good start: the copy */
void cfg_load_profile(const wchar_t *exe);  /* NULL = global */
void cfg_load_row(ph_ctl *c, const wchar_t *exe);   /* one row again, after cfg_monitor or its choices changed */
void cfg_save_profile(const wchar_t *exe);
void cfg_save_all(const wchar_t *exe);      /* everything, while exe's profile (or none) is in force */
void cfg_save_fresh(void);                  /* after "Revert everything": forget other monitors' choices too */
void cfg_front(const wchar_t *exe);         /* now in front on the global set, "" = the desktop; NULL: a profile is in force */
void cfg_front_saved(void);                 /* its profile was saved: save the global set without the changes made in it */
void cfg_front_sync(int all);               /* the values in force (else only the monitor's rows) belong to no program */
int32_t ph_ask_above(int32_t start, int32_t rated);  /* mW: where a limit starts to ask, clear of the start value */
int  cfg_ask(ph_ctl *c, int32_t v);         /* v needs a yes first */
void cfg_ask_yes(ph_ctl *c);                /* it was given: this row never asks again */
#define PROF_LEN 128                        /* a profile's name: the program's file name, or "Game.exe (its folder)" for a second one */
int  cfg_has_profile(const wchar_t *exe);   /* any program of that name has one */
int  cfg_profile_of(const wchar_t *exe, const wchar_t *path, wchar_t *name);    /* the one that counts for this file; 1 = there is one */
void cfg_profile_name(const wchar_t *exe, const wchar_t *path, wchar_t *name);  /* ... or the name for a new one */
void cfg_profile_path(const wchar_t *name, const wchar_t *path);                /* the file it is for */
void cfg_copy_profile(const wchar_t *from, const wchar_t *to);
int  cfg_any(const char *sec);              /* the section has a line */
void cfg_del_like(const char *sec, const char *head);   /* the keys that begin with this */
void cfg_del_profile(const wchar_t *exe);  /* with its battery values */
int  cfg_any_profile(void);                 /* any [game:*] section saved */
int cfg_drop_sets(const char *key);        /* the same, but only the global value counts; how many others there were */
int cfg_one_set(ph_ctl *c, int side, int *most);      /* a row that is no longer per game or for battery: the smallest of its values; 1 = that changes something */
wchar_t *cfg_profiles(int *n);              /* "a.exe\0b.exe\0\0" and how many; ph_free */
const wchar_t *cfg_dir(void);
void cfg_mark_dirty(void);
/* on-battery values: a CF_PROFILE control may keep one of its own, saved as [dc]
   (or [dc:game:x.exe]) under the same key; none means the same as plugged in.
   set 0 = plugged in, 1 = on battery. */
int  cfg_dc_able(const ph_ctl *c);                 /* can have an on-battery value */
int  cfg_dc_in(void);                              /* the battery values are in force */
int  cfg_dc_get(const ph_ctl *c, int set, int32_t *v);  /* that set's value; returns its active */
int  cfg_dc_edit(ph_ctl *c, int set, int32_t v);   /* change one set; applied only if it is in force */
void cfg_dc_clear(ph_ctl *c, int set);             /* hold-to-reset: battery = same as plugged in */
void cfg_dc_use(int dc);                           /* put one set in force, hardware untouched */
void cfg_dc_power(int dc);                         /* the power source changed: swap, reset what went to Default */

/* ---------- input (input.c) ---------- */
/* the pad's X and keyboard R reset only when held, reported through ui_hold. IN_PIN is
   the pad's Y. IN_AUX and IN_RESET are not used. */
enum {
    IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT, IN_OK, IN_BACK, IN_TAB_PREV, IN_TAB_NEXT,
    IN_TOGGLE_MENU, IN_AUX, IN_RESET, IN_PIN, IN_NAV_COUNT
};
enum { HOLD_PAD = 1, HOLD_KEY = 2, HOLD_PTR = 4 };  /* sources of a hold-to-reset */
#define HOLD_MS       500
#define HOLD_TOUCH_MS 2000
void input_init(HWND owner);
void input_menu_open(int open);         /* raise poll rate while visible */
void input_shutdown(void);
void input_capture_combo(int act);      /* the next held combo goes to the menu (-1) or to hotkeys_pad_set(act) */
void input_capture_end(void);           /* no longer */
int  input_capturing(void);             /* the menu's */
#define INPUT_ACTS 24
void input_set_action(int act, uint32_t mask);  /* posts WM_PH_PAD while the menu combo stays what it is; 0 = none */
int  input_combo_has(uint32_t mask);    /* these buttons open the menu, or are part of what does */
int  input_combo_ok(uint32_t mask);     /* a game hardly ever sees it by chance: Back, Start or Guide with another button */
int  input_has_pad(void);
uint64_t input_pressed(void);           /* ph_ms when a pad's button or stick last changed, 0 = not yet */
int  input_played(void);                /* since the last call a pad was used as a hand does: ten changes of four buttons in ten seconds */
void input_on_rawinput(HWND h, LPARAM lp);
void input_on_timer(void);
void input_on_devchange(void);
uint32_t input_combo(void);
enum { SW_RIGHT, SW_LEFT, SW_TOP, SW_OFF };
void input_set_swipe(int s);            /* SW_*: the edge of the screen from which a swipe opens the menu */
void input_set_combo(uint32_t mask);
void combo_to_text(uint32_t mask, wchar_t *buf, int n);

/* ---------- UI (ui.c) ---------- */
void ui_init(HINSTANCE hi);
void ui_toggle(void);
void ui_show(int show);
void ui_show_page(int pg);
int  ui_visible(void);
int  ui_change(ph_ctl *c, int32_t v);     /* as if set in the menu, which opens if there is a question: 1; 0 = done, -1 = not */
int  ui_set(void);                        /* the set of values the menu shows, else the one in force (cfg_dc_edit) */
void ui_set_scale(int pct);                   /* Settings -> UI scale, % of the monitor's own */
void ui_nav(int action);                /* IN_*, how often a held direction has repeated << 8 */
void ui_hold(int src, int down);        /* HOLD_* source pressed / released */
void ui_refresh(void);
HWND ui_hwnd(void);
void ui_toast(const wchar_t *msg);
int  ui_mode_trial(void);               /* "Keep this mode?" is open: nothing about it may be saved */
void ui_mode_revert(void);              /* ... nobody can answer it now: the old mode comes back; no "no" to the row that asked for ui_mode_ask */
void ui_mode_note(void);                /* the screen mode now is a good one: never asked about again on this monitor */
int  ui_mode_ask(ph_ctl *c);            /* c changed the mode: 0 = it is a known one, 1 = asks, "no" turns c off, -1 = cannot ask now */
void ui_goto(int pg, const char *key);  /* another page of the open menu, and the row with this key there */
void ui_to_top(const ph_ctl *c);        /* the selected row to the top of the page */
void ui_refused(const ph_ctl *c);       /* a value was not taken: says so and why, and writes it into the log */
void ui_drop(void);                     /* other settings take over: close an open question, forget a value not applied yet */

/* ---------- what the menu says about its rows (guide.c) ---------- */
int  ph_help(const ph_ctl *c, wchar_t *b, int n);       /* which way saves power, and what that costs; 0 = nothing to say */
void ph_why_not(const ph_ctl *c, wchar_t *b, int n);    /* who refused a value of this row */
extern ph_ctl guide_row;                /* "Get started" */
void guide_update(void);
void guide_hide(void);

/* ---------- Radeon extras (gpu/amd_display.c, called by gpu/amd.c) ---------- */
int  radeon_begin(void **sys, void ***gpus, int *n);
void radeon_end(void);
void radeon_display_init(void);
int  radeon_display_screens(void);         /* another screen is there: it gets the settings too; -1 = not yet */
void radeon_display_shutdown(void);

/* ---------- Intel extras (gpu/intel_display.c, called by gpu/intel.c) ---------- */
void igcl_lock(void);
void igcl_unlock(void);
typedef struct ph_igcl { void *dev; LUID luid; uint32_t id; } ph_igcl;     /* a GPU: IGCL's handle, Windows' and PCI id */
void intel_display_init(HMODULE lib, const ph_igcl *gpus, int n);
void intel_display_screens(const wchar_t *exe);   /* exe: whose profile is in force */
void intel_display_shutdown(void);

/* ---------- sleep and waking (sys/sleep.c, wake.c; more in sys/sleep.h) ---------- */
#define TM_BAG 23           /* timer of the main window: awake, and nobody there */
void wake_event(int what);                 /* PBT_APMSUSPEND, PBT_APMRESUME*, 0 = only the screen came on */
void wake_user(void);                      /* somebody signed in or unlocked Windows */
void wake_slept(void);
int  wake_left(wchar_t *b, int n);         /* the devices whose right to wake the PC is not as it was; 0 = none */
void wake_tick(void);                      /* TM_BAG */
void sleep_page(int open);                 /* the Sleep page is shown or not: nothing is read while it is not */
int  sleep_msg(int what);                  /* WM_PH_SLEEP; 1 = the PC may have been asleep and nothing said so */
void sleep_devices(void);                  /* devices came or went */
void sleep_forget(void);                   /* "Revert everything" */
void sleep_start(void);                    /* the settings are in force and the window is there */
int  sleep_help(const ph_ctl *c, wchar_t *b, int n);    /* advice for a device, driver, service or program */
#define TM_DEVICES 24
/* Windows' event log, the newest first: got sees each event as XML and returns nonzero to stop. The
   number of events, -1 = the log cannot be read (sys/winlog.c) */
int  ph_winlog(const wchar_t *channel, const wchar_t *query, int max, int (*got)(void *ctx, const wchar_t *xml), void *ctx);

/* ---------- presets, the user's hotkeys, HWiNFO (hotkeys.c) ---------- */
#define TM_HOTKEY 16        /* timers of the main window */
#define TM_HWINFO 17
void hotkeys_register_ctls(void);
void hotkeys_start(void);               /* after cfg_load */
void hotkeys_stop(void);
void hotkeys_tick(void);
void hotkeys_fire(int id);              /* WM_HOTKEY */
void hotkeys_pad(int act);              /* WM_PH_PAD */
int  hotkeys_pad_set(int act, uint32_t mask);   /* recorded: 0 = taken over; else it has said why not */
const wchar_t *hotkeys_pad_of(uint32_t mask, int act);  /* the other action these buttons, for act, would also start; act -1: for the menu */
const wchar_t *hotkeys_menu(void);      /* the key that opens the menu, NULL = another program has it */
void hotkeys_tdp_text(const ph_ctl *t, int32_t v, wchar_t *b, int n);   /* the TDP in the set shown, with the cap that holds it on battery */
void hotkeys_steps(int on);             /* the TDP and GPU step keys */
void hotkeys_picked(int i, const wchar_t *path);
/* "Screen follows the FPS target": the lowest refresh rate that is a whole multiple of fps, 0 = as
   it was. Main thread. AutoTDP says its target here, whether the row is on or not. */
int  display_follow_saves(void);       /* it would let the screen run slower for the target that was picked */
void display_follow(int fps);
void display_follow_back(void);         /* the user's own rate for now; the row stays as it is */
void display_follow_again(void);        /* the screen, its rate or the target's kind changed */
void hwinfo_tick(void);
void hwinfo_off(void);

/* ---------- pins on the Quick page (pins.c) ---------- */
void pins_load(void);
int  pin_count(void);
const char *pin_at(int i);
int  pin_has(const char *key);
int  pin_toggle(const char *key);       /* returns 1 if now pinned, 0 if removed, -1 if full */
int  ph_ctl_pinnable(const ph_ctl *c);

/* ---------- plugins (plugins.c) ---------- */
extern ph_backend bk_plugins;
int  plugins_restart_pending(void);
void plugins_page_opened(void);              /* look again for a driver that was missing at start */
void plugins_started(void);                  /* the first ph_apply_all after loading has returned */
void plugins_update(void *plugin, void *control);  /* WM_PH_UPDATE: host->update from another thread */
void plugins_crash_note(EXCEPTION_POINTERS *ep);   /* crash filter, on the faulting thread: which plugin faulted */

/* ---------- tray / app (main.c) ---------- */
#define WM_PH_TRAY     (WM_APP + 1)
#define WM_PH_TOGGLE   (WM_APP + 2)
#define WM_PH_NAV      (WM_APP + 3)
#define WM_PH_REFRESH  (WM_APP + 4)
#define WM_PH_FGCHANGE (WM_APP + 5)
#define WM_PH_HOLD     (WM_APP + 6)     /* wParam HOLD_* source, lParam 1 down / 0 up */
#define WM_PH_UPDATE   (WM_APP + 7)     /* wParam plugin, lParam its phx_control */
#define WM_PH_PAD      (WM_APP + 30)    /* wParam: the action whose gamepad combination was pressed */
#define WM_PH_SLEEP    (WM_APP + 32)    /* wParam: sleep_msg */
#define WM_PH_PICKED   (WM_APP + 31)    /* wParam PICK_*, lParam the path from ph_pick_file (ph_free) */
#define TM_FANS        13               /* timer of g_main, run by fans.c */
extern HWND g_main;
extern HINSTANCE g_inst;
enum { TOGGLE_ANY, TOGGLE_PAD };        /* wParam of WM_PH_TOGGLE: a gamepad asked for it */
void app_tray_update(void);
void app_front_again(void);             /* what is in front decides about the profile again: it was held back for a while */
int  app_step(int gpu, int dir);        /* the TDP or the GPU max clock one step up or down; 0 = done */
void app_auto_toggle(void);             /* AutoTDP on or off, in the set of values that is in force */
void profiles_list(void);               /* the Settings page opens: which profiles there are */
const wchar_t *app_profile(void);       /* the game whose profile is in force, "" = global */
void app_quit(void);
int  app_restart(void);                 /* relaunch; the new instance waits for this one to exit */
int  app_autostart_get(void);
int  app_autostart_set(int on);
int  ph_advanced(void);

/* ---------- the "Start with Windows" task (shell.c) ---------- */
/* TASK_OLD starts this exe, but not on battery (made by 1.5 or older); TASK_MOVED and
   TASK_OTHER start another path, one that is gone and one that is there */
enum { TASK_NONE, TASK_ON, TASK_OLD, TASK_MOVED, TASK_OTHER };
int  task_script(int on);               /* the scripts' task that hibernates after waking: 1, 0 = off, -1 = none; on: 1, 0, -1 = as it is */
int  task_state(void);                  /* TASK_*, -1 = Windows did not say */
int  task_set(int on);                  /* make it, or replace what is there, for this exe; or delete it */

/* ---------- utilities (util.c) ---------- */
void  ph_log(const char *fmt, ...);
int   ph_snprintf(char *b, int n, const char *fmt, ...);
int   ph_swprintf(wchar_t *b, int n, const wchar_t *fmt, ...);
uint64_t ph_ms(void);
double   ph_qpc_ms(void);
int   reg_get_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD *v);
int   reg_set_dword(HKEY root, const wchar_t *path, const wchar_t *name, DWORD v);
int   reg_del_value(HKEY root, const wchar_t *path, const wchar_t *name);
int   reg_get_str(HKEY root, const wchar_t *path, const wchar_t *name, wchar_t *out, DWORD cch);
int   reg_set_str(HKEY root, const wchar_t *path, const wchar_t *name, const wchar_t *v);
int   reg_set_bin(HKEY root, const wchar_t *path, const wchar_t *name, const void *d, DWORD n);
int   gpu_class_keys(const wchar_t *ven, wchar_t keys[][128], int max);  /* display class driver keys for PCI\VEN_xxxx */
int   ph_exe_dir(wchar_t *out, int n);                  /* folder of PhawxON.exe, no trailing slash */
int   ph_path_protected(const wchar_t *path);           /* inside Program Files, by its name alone */
int   ph_path_safe(const wchar_t *path);                /* ... and only administrators can change it */
int   ph_exe_safe(void);                                /* ph_path_safe of PhawxON.exe and its plugins folder, asked once */
int   ph_exe_fixable(void);                             /* it is in a folder below Program Files */
int   ph_exe_secure(void);                              /* gives that folder to Administrators; 0 = safe from the next start on */
int   ph_file_version(const wchar_t *path, int ver[3], wchar_t *desc, int ndesc); /* product version + FileDescription */
int   ph_file_string(const wchar_t *path, const wchar_t *name, wchar_t *out, int n); /* a StringFileInfo value */
int   ph_program_files(wchar_t *out, int n);            /* the real Program Files, not %ProgramFiles% */
void  ph_fmt_version(wchar_t *out, int n, const int ver[3]);                  /* "2.0" or "2.0.1" */
/* events of a Windows log, the newest first (sys/winlog.c): how many were given to got, which ends it by not
   returning 0; -1 = the log could not be read. query is an XPath one, or L"*" */
int   ph_winlog(const wchar_t *channel, const wchar_t *query, int max, int (*got)(void *ctx, const wchar_t *xml), void *ctx);
int   ph_open_url(const wchar_t *target);               /* open in the user's (unelevated) shell */
int   ph_firmware(int go);                              /* 0 = this PC can restart into its BIOS; go: does it */
int   ph_run_user(const wchar_t *file);                 /* start the user's program or script, with the user's rights */
enum { PICK_PROFILE, PICK_COPY, PICK_PROGRAM };         /* PICK_PROGRAM + n: the n-th program */
void  ph_pick_file(int what, const wchar_t *title, const wchar_t *kinds);  /* a file dialog; WM_PH_PICKED if one was chosen */
void *ph_alloc(size_t n);
void  ph_free(void *p);

/* ---------- power draw (power.c) ---------- */
/* sys_mw is the whole machine, from the battery while it discharges off AC; the
   parts come from readers the backends register, and parts_mw is their sum when
   every one of them answered. -1 = unknown. */
typedef struct ph_power { int sys_mw, pkg_mw, gpu_mw, parts_mw; } ph_power;
enum { PWR_PKG, PWR_GPU, PWR_KINDS };          /* CPU package or APU; a discrete GPU */
enum { PSRC_NONE, PSRC_PARTS, PSRC_SYSTEM };    /* where a total came from */
void ph_set_power_reader(int kind, int (*fn)(int *mw));   /* the first one per kind stays */
void ph_drop_power_reader(int kind, int (*fn)(int *mw));  /* if it is this one */
int  ph_power_read(ph_power *p);                /* 0 if anything was read */
typedef struct ph_wear { int design_mwh, full_mwh, cycles; } ph_wear;   /* what it held new, holds now; 0 cycles = not told */
int ph_battery_wear(ph_wear *w);
int  ph_battery_mw(void);                       /* the battery's discharge rate alone, -1 on AC */
int  ph_power_total(const ph_power *p, int *src);   /* battery, else package + GPU; -1 */

/* ---------- fans (fans.c) ---------- */
/* The Fan mode of the GPD backend and of plugin fans. A curve sets the duty from the CPU
   temperature about once a second on the main thread; it hands the fan back to the firmware
   when the temperature cannot be read. A manual speed gives way to 100 % while the CPU is
   too hot. Curve is last so saved modes from before it keep their meaning. */
enum { FM_AUTO, FM_MANUAL, FM_FULL, FM_CURVE };
#define FAN_PTS 7                           /* curve points at 30, 40 ... 90 °C */
typedef struct ph_fan ph_fan;
struct ph_fan {
    /* the owner fills these */
    const wchar_t *name;
    int   min_pct;
    int  (*duty)(ph_fan *f, int pct);       /* manual duty; 0 = ok */
    int  (*autom)(ph_fan *f);               /* back to the firmware */
    int  (*busy)(ph_fan *f);                /* optional, once a second: 1 = leave the fan alone now */
    void *ctx;
    /* fans.c */
    char     cfg_key[80];                   /* [global] key holding the curve, "20,25,..." */
    uint8_t  pt[FAN_PTS];                   /* duty % at each point */
    int      on, fixed, hot, cur, fails, firmware, temp;
    uint64_t last_set;
    ph_ctl   row;                           /* the CT_CURVE row, shown in Curve mode */
};
int  fan_use(ph_fan *f, int mode, int pct); /* set of a Fan mode row; pct for Manual */
void fan_release(ph_fan *f);                /* its release */
int  fan_point_temp(int i);                 /* °C of point i */
void fan_curve_add(ph_fan *f, const char *cfg_key, int16_t order, uint16_t flags);  /* registers f->row */
int  fan_curve_eval(const ph_fan *f, int temp);
void fan_curve_point(ph_fan *f, int i, int pct, int save);   /* an edit from the UI */
void fans_tick(void);                       /* TM_FANS, about once a second while a fan needs it, main thread */
void fans_stop(void);                       /* exit and crash: nothing here touches a fan again */
void fans_sleep(void);                      /* PBT_APMSUSPEND, main thread: every fan is the firmware's until ph_apply_all after waking */
void ph_set_cpu_temp_reader(int (*fn)(int *celsius));        /* by the CPU backend that can read it */
int  ph_cpu_temp(int *celsius);             /* 0 = ok */

/* ---------- per-core clocks and temperatures (sys/hwinfo.c) ---------- */
/* Hardware info's per-core rows. The CPU backend that can read them sets a reader:
   it fills mhz[] and celsius[] for up to max cores (-1 = cannot be read, 0 = not
   known yet) and returns how many cores it filled. Called about once a second, and
   only while the System page is on screen. */
#define PH_MAX_CORES 32
void ph_set_core_reader(int (*fn)(int *mhz, int *celsius, int max));
int  ph_core_cpu(int core);                  /* a logical processor of physical core i, -1 if none */
int  ph_core_aperf(int *mhz, int max);       /* clock while busy per physical core (APERF/MPERF); cores, or -1 */

/* ---------- embedded controller (sys/devices.c) ---------- */
int   ph_ec_read(uint8_t reg, uint8_t *v);              /* ACPI EC 0x62/0x66 through PawnIO */
int   ph_ec_write(uint8_t reg, uint8_t v);
#define PH_ARRAY(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define PH_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* formatting helpers shared by backends */
void fmt_watts_mw(const ph_ctl *c, int32_t v, wchar_t *b, int n);
void fmt_mhz(const ph_ctl *c, int32_t v, wchar_t *b, int n);
void fmt_mv(const ph_ctl *c, int32_t v, wchar_t *b, int n);
void fmt_pct(const ph_ctl *c, int32_t v, wchar_t *b, int n);
void fmt_onoff(const ph_ctl *c, int32_t v, wchar_t *b, int n);

#endif
