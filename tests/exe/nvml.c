#include "hw.h"
#define X __declspec(dllexport)
typedef unsigned u;
static int st1(const char *k)
{
    unsigned long long v = 0;
    return st_get(k, &v) && v;
}
static u g(const char *k, u d)
{
    unsigned long long v;
    return st_get(k, &v) ? (u)v : d;
}
X int nvmlInit_v2(void) { return 0; }
X int nvmlShutdown(void) { return 0; }
X int nvmlDeviceGetCount_v2(u *n)
{
    *n = 1;
    return 0;
}
X int nvmlDeviceGetHandleByIndex_v2(u i, void **d)
{
    *d = (void *)1;
    return 0;
}
X int nvmlDeviceGetName(void *d, char *b, u n)
{
    lstrcpynA(b, "Fake RTX", n);
    return 0;
}
X int nvmlDeviceGetClockInfo(void *d, int t, u *v)
{
    *v = g("nv_max", 0);
    if (!*v) *v = 2100;
    return 0;
}
X int nvmlDeviceGetMaxClockInfo(void *d, int t, u *v)
{
    *v = 2100;
    return 0;
}
X int nvmlDeviceGetUtilizationRates(void *d, u *v)
{
    v[0] = g("gpubusy", 50);
    v[1] = 10;
    return 0;
}
X int nvmlDeviceGetPowerUsage(void *d, u *v)
{
    *v = 40000;
    return 0;
}
X int nvmlDeviceGetPowerManagementLimit(void *d, u *v)
{
    *v = g("nv_plim", 80000);
    return 0;
}
X int nvmlDeviceGetPowerManagementLimitConstraints(void *d, u *a, u *b)
{
    *a = 35000;
    *b = 115000;
    return 0;
}
X int nvmlDeviceSetPowerManagementLimit(void *d, u v)
{
    st_set("nv_plim", v);
    hlog("NV power limit %u", v);
    return 0;
}
/* "fault_nv 1": the next call that changes the clock crashes; with "hang_nv 1" the ones after that never come back, as in
 * a library that its own crash left locked */
static void trouble(void)
{
    if (st1("fault_nv")) {
        st_set("fault_nv", 0);
        hlog("FAULT in nvml");
        *(volatile int *)0 = 1;
    }
    if (st1("hang_nv")) {
        hlog("HANG in nvml");
        Sleep(INFINITE);
    }
}
X int nvmlDeviceSetGpuLockedClocks(void *d, u a, u b)
{
    if (st1("clk_fail")) return 999;
    trouble();
    st_set("nv_max", b);
    hlog("NV lock %u-%u", a, b);
    return 0;
}
X int nvmlDeviceResetGpuLockedClocks(void *d)
{
    if (st1("clk_fail")) return 999;
    trouble();
    st_set("nv_max", 0);
    hlog("NV lock released");
    return 0;
}
/* the V/F curve's offset (driver 555 and later): "nv_off", signed, -1000 to 1000 MHz; "off_fail 1" = refused */
typedef struct { u version; int type, pstate, offset, min, max; } offs;
X int nvmlDeviceGetClockOffsets(void *d, offs *o)
{
    if (o->version != (sizeof *o | 1u << 24) || o->type || o->pstate) return 2;
    o->offset = (int)g("nv_off", 0);
    o->min = -1000;
    o->max = 1000;
    return 0;
}
X int nvmlDeviceSetClockOffsets(void *d, offs *o)
{
    if (st1("off_fail")) return 999;
    if (o->offset != (int)g("nv_off", 0)) hlog("NV offset %d, lock %u", o->offset, g("nv_max", 0));
    st_set("nv_off", (u)o->offset);
    return 0;
}
/* the memory's clock: "nv_mem", 0 = free; "mem_old 1" = a card from before Ampere */
X int nvmlDeviceGetSupportedMemoryClocks(void *d, u *n, u *v)
{
    static const u m[] = { 10501, 9501, 5001, 810, 405 };
    if (*n < 5) return 7;
    *n = 5;
    memcpy(v, m, sizeof m);
    return 0;
}
X int nvmlDeviceSetMemoryLockedClocks(void *d, u a, u b)
{
    if (st1("mem_old")) return 3;
    st_set("nv_mem", b);
    hlog("NV memory %u-%u", a, b);
    return 0;
}
X int nvmlDeviceResetMemoryLockedClocks(void *d)
{
    if (st1("mem_old")) return 3;
    st_set("nv_mem", 0);
    hlog("NV memory released");
    return 0;
}
