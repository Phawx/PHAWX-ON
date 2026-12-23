#ifndef PH_SMU_H
#define PH_SMU_H
#include "phawx.h"

enum {
    AF_UNKNOWN = -1, AF_RAVEN = 0, AF_PICASSO, AF_DALI, AF_RENOIR, AF_LUCIENNE, AF_CEZANNE,
    AF_VANGOGH, AF_REMBRANDT, AF_MENDOCINO, AF_PHOENIX, AF_HAWKPOINT,
    AF_KRACKAN, AF_STRIX, AF_STRIXHALO, AF_DRAGON, AF_FIRE, AF_COUNT
};

enum {
    S_STAPM_LIMIT, S_FAST_LIMIT, S_SLOW_LIMIT, S_APU_SLOW_LIMIT, S_STAPM_TIME, S_SLOW_TIME,
    S_TCTL_TEMP, S_MAX_GFXCLK, S_MIN_GFXCLK, S_POWER_SAVING, S_MAX_PERF,
    S_GFX_CLK,                             /* the iGPU at one clock; nothing is known that lets go of it */
    S_CO_ALL, S_CO_GFX,                    /* Curve Optimizer counts of all cores / the iGPU, smu_co() */
    S_CO_PER,                              /* one core's, smu_co_one() */
    S_VRMGFX_CUR,                          /* Van Gogh: the iGPU's current limit, mA */
    S_MAX_FCLK,                            /* Raven, Picasso, Dali: the memory's and the fabric's highest clock, MHz */
    S_COUNT
};

enum {
    PM_STAPM_LIM, PM_STAPM_VAL, PM_FAST_LIM, PM_FAST_VAL, PM_SLOW_LIM, PM_SLOW_VAL,
    PM_APU_SLOW_LIM, PM_TCTL_LIM, PM_TCTL_VAL, PM_COUNT
};

int      smu_detect(void);                 /* family from CPUID table, AF_UNKNOWN if not listed */
int      smu_init(void);                   /* 0 when the MP1 mailbox answers */
int      smu_family(void);
uint32_t smu_version(void);
int      smu_has(int s);
int      smu_set(int s, uint32_t v);       /* 0 ok, 1 unsupported by firmware, -1 failed */
#define smu_co(v) ((uint32_t)(v) & 0xFFFFFu)   /* 20-bit two's complement */
/* one core's: 16 bits, the core in 20 to 23, its block of cores in 28 and up; the rest stays 0 */
#define smu_co_one(ccd, core, v) ((uint32_t)(ccd) << 28 | (uint32_t)(core) << 20 | ((uint32_t)(v) & 0xFFFFu))
int      smu_gfx_top(void);                /* the highest iGPU clock AMD rates this chip for, 0 = not known */
int      smu_pm_ok(void);
int      smu_tctl(int *celsius);     /* Tctl from the SMN thermal register, without the PM table */
int      smu_pm_refresh(void);
int      smu_pm_now(void);           /* the same, but anew however fresh it is */
int      smu_pm_get(int field, float *v);
int      smu_pm_cores(float *ghz, float *celsius, int max);   /* per-core arrays of known tables: count, or -1 */

#endif
