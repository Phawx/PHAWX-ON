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
X int nvmlDeviceSetGpuLockedClocks(void *d, u a, u b)
{
    if (st1("clk_fail")) return 999;
    if (st1("fault_nv")) {
        st_set("fault_nv", 0);
        hlog("FAULT in nvml");
        *(volatile int *)0 = 1;
    }
    st_set("nv_max", b);
    hlog("NV lock %u-%u", a, b);
    return 0;
}
X int nvmlDeviceResetGpuLockedClocks(void *d)
{
    if (st1("clk_fail")) return 999;
    if (st1("hang_nv")) { /* a library that its own crash left locked */
        hlog("HANG in nvml");
        Sleep(INFINITE);
    }
    st_set("nv_max", 0);
    hlog("NV lock released");
    return 0;
}
