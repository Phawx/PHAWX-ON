/* fake atiadlxx.dll: one discrete Radeon the user has tuned in Adrenalin: 600-2000 MHz and +10 % power, where the
 * factory has 500-2500 MHz and 0 %. Only what gpu/amd.c calls; the structs follow its layout. */
#include "hw.h"
#define X __declspec(dllexport)
#define N 77
typedef struct {
    int size, idx;
    char udid[256];
    int bus, dev, fn, ven;
    char name[256], disp[256];
    int present, exist;
    char drv[256], drvx[256], pnp[256];
    int os;
} info;
typedef struct {
    int id, lo, hi, def;
} one;
typedef struct {
    int count, caps;
    one t[N];
} init;
typedef struct {
    int count, t[N];
} cur;
typedef struct {
    int count;
    struct {
        int value, requested, reset;
    } t[N];
} set;
static int g(const char *k, int d)
{
    unsigned long long v;
    return st_get(k, &v) ? (int)v : d;
}
X int ADL2_Main_Control_Create(void *m, int a, void **c)
{
    *c = (void *)1;
    return 0;
}
X int ADL2_Main_Control_Destroy(void *c) { return 0; }
X int ADL2_Adapter_NumberOfAdapters_Get(void *c, int *n)
{
    *n = 1;
    return 0;
}
X int ADL2_Adapter_AdapterInfo_Get(void *c, info *i, int n)
{
    memset(i, 0, sizeof *i);
    i->ven = 0x1002;
    i->bus = 3;
    strcpy(i->name, "Fake RX");
    return 0;
}
X int ADL2_Overdrive_Caps(void *c, int i, int *s, int *e, int *v)
{
    *s = *e = 1;
    *v = 8;
    return 0;
}
X int ADL2_Overdrive8_Init_Setting_Get(void *c, int i, init *s)
{
    s->caps = 1 | 8;
    s->t[0] = (one){0, 500, 3000, 2500};
    s->t[1] = (one){1, 500, 3000, 500};
    s->t[9] = (one){9, -10, 15, 0};
    return 0;
}
X int ADL2_Overdrive8_Current_Setting_Get(void *c, int i, cur *s)
{
    s->t[0] = g("adl_0", 2000);
    s->t[1] = g("adl_1", 600);
    s->t[9] = g("adl_9", 10);
    return 0;
}
X int ADL2_Overdrive8_Setting_Set(void *c, int i, set *s, cur *o)
{
    for (int k = 0; k < N; k++)
        if (s->t[k].requested) {
            char b[16];
            sprintf(b, "adl_%d", k);
            st_set(b, (unsigned)s->t[k].value);
            hlog("RADEON %s = %d%s", b, s->t[k].value, s->t[k].reset ? " (reset)" : "");
        }
    return 0;
}
