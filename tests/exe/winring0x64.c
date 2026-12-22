/* fake WinRing0x64.dll: MSRs in C:\hw\state.txt as wr_<msr>, one value for all cores. "wr_off 1" = Windows
   refuses the driver */
#include "hw.h"
#define X __declspec(dllexport)
static int off(void) { unsigned long long v = 0; return st_get("wr_off", &v) && v; }
X BOOL WINAPI InitializeOls(void) { return !off(); }
X void WINAPI DeinitializeOls(void) { hlog("OLS closed"); }
X DWORD WINAPI GetDllStatus(void) { return off() ? 2 : 0; }
static unsigned long long val(DWORD m)
{
    char k[16];
    unsigned long long v = m == 0x1FC ? 0x4005B : m == 0x642 ? 13 : m == 0x63A ? 9 : 0;
    sprintf(k, "wr_%lx", m);
    st_get(k, &v);
    return v;
}
X BOOL WINAPI RdmsrTx(DWORD m, PDWORD lo, PDWORD hi, DWORD_PTR cpu)
{
    unsigned long long v = val(m);
    *lo = (DWORD)v;
    *hi = (DWORD)(v >> 32);
    return cpu != 0;
}
X BOOL WINAPI WrmsrTx(DWORD m, DWORD lo, DWORD hi, DWORD_PTR cpu)
{
    char k[16];
    unsigned long long v = (unsigned long long)hi << 32 | lo;
    hlog("WRMSR %lx %llx cpu %llx", m, v, (unsigned long long)cpu);
    sprintf(k, "wr_%lx", m);
    if (v != val(m)) st_set(k, v);
    return 1;
}
