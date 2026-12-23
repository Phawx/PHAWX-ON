/* fake PawnIOLib.dll: Intel MSRs + ACPI EC, state in C:\hw. "fail_msr 1" / "fail_ec 1" in state.txt make writes fail.
   "tune 1" adds the turbo ratios, the uncore limits and the overclocking mailbox ("uv_0" .. "uv_4", raw 11-bit offsets);
   with "uv_lock 1" the mailbox answers but keeps its offsets.
   "mch_pl1" and "mch_pl2" (raw, 1/8 W with bit 15 = in force) are the second limits, in MCHBAR; without them it is not there.
   "ec_rpm 76": the register of the fan's RPM, 78 without it.
 */
#include "hw.h"
#define X __declspec(dllexport)
static int n;
X HRESULT WINAPI pawnio_version(PULONG v)
{
    *v = 0x020001;
    return 0;
}
X HRESULT WINAPI pawnio_open(PHANDLE h)
{
    *h = (HANDLE)(ULONG_PTR)(++n);
    return 0;
}
X HRESULT WINAPI pawnio_close(HANDLE h) { return 0; }
X HRESULT WINAPI pawnio_load(HANDLE h, const UCHAR *b, SIZE_T s) { return 0; }
static unsigned long long msr(unsigned m)
{
    char k[32];
    unsigned long long v;
    sprintf(k, "msr_%x", m);
    if (st_get(k, &v)) return v;
    switch (m) {
    case 0x1AD:
    case 0x620:
    case 0x150:
        v = 0;
        if (!st_get("tune", &v) || !v) return ~0ULL;
        return m == 0x1AD ? 0x2A2A2C2E2E303030ULL : m == 0x620 ? 0x0828 : 0;
    case 0x606:
        return 0xA0E03; /* 1/8 W */
    case 0x610:
        return (((0xDDULL & 0x7F) << 17 | 1ULL << 16 | 1ULL << 15 | 200) << 32) |
               ((0xDDULL & 0x7F) << 17 | 1ULL << 16 | 1ULL << 15 | 120); /* PL1 15 W, PL2 25 W */
    case 0x614:
        return (35ULL * 8 << 32) | (5 * 8 << 16) | (15 * 8);
    case 0x1A2:
        return 100u << 16;
    case 0x1B1:
    case 0x19C: { /* "cputemp" in degrees C, 60 */
        unsigned long long t = 60;
        st_get("cputemp", &t);
        return 0x80000000u | ((100 - t) << 16);
    }
    case 0x611:
        return (unsigned long long)(GetTickCount64() * 10) * 16384 / 1000;
    case 0xE7:
    case 0xE8:
        return GetTickCount64() * 2800000;
    }
    return ~0ULL;
}
static int st1(const char *k)
{
    unsigned long long v = 0;
    return st_get(k, &v) && v;
}
/* ACPI EC behind ports 62/66 */
static int ec_cmd = 0, ec_step = 0;
static unsigned char ec_a, ec_out;
static int ec_obf = 0;
static int st1(const char *k);
static unsigned char ecr(unsigned a)
{
    char k[16];
    unsigned long long v;
    sprintf(k, "ec_%02x", a);
    if (st_get(k, &v)) return (unsigned char)v;
    unsigned long long at = 0x78;
    st_get("ec_rpm", &at);
    if (a == at || a == at + 1) { /* the fan's RPM: 3000 on automatic, else it follows byte 7a unless "fan_dead 1" */
        unsigned rpm = 3000, d = ecr(0x7A);
        if (d && !st1("fan_dead")) rpm = d * 5500 / 244;
        return (unsigned char)(a == at ? rpm >> 8 : rpm);
    }
    return 0;
}
X HRESULT WINAPI pawnio_execute(HANDLE h, PCSTR fn, const ULONG64 *in, SIZE_T ni, ULONG64 *out, SIZE_T no, PSIZE_T r)
{
    unsigned long long f = 0;
    if (r) *r = no;
    if (!strcmp(fn, "ioctl_read_msr")) {
        if (st1("fail_temp") && in[0] == 0x1B1) return E_FAIL;
        unsigned long long v = msr((unsigned)in[0]);
        if (v == ~0ULL) return E_FAIL;
        out[0] = v;
        return 0;
    }
    if (!strcmp(fn, "ioctl_write_msr")) {
        if (st1("fault_msrw")) {
            st_set("fault_msrw", 0);
            hlog("FAULT in PawnIOLib write");
            *(volatile int *)0 = 1;
        }
        char k[32];
        if (st_get("fail_msr", &f) && f) {
            hlog("MSR write %llx REFUSED", in[0]);
            return E_FAIL;
        }
        if (in[0] == 0x150 || in[0] == 0x1AD || in[0] == 0x620) {
            if (!st1("tune")) return E_FAIL;
        }
        if (in[0] == 0x150) { /* bit 63 run, 42:40 plane, 39:32 0x10 read / 0x11 write, 31:21 offset */
            int pl = (int)(in[1] >> 40) & 7;
            unsigned long long o = 0;
            char u[8];
            sprintf(u, "uv_%d", pl);
            if (((in[1] >> 32) & 0xFF) == 0x11 && !st1("uv_lock")) {
                st_set(u, in[1] >> 21 & 0x7FF);
                hlog("voltage plane %d = %d", pl, (int)((in[1] >> 21 & 0x7FF) ^ 0x400) - 0x400);
            }
            st_get(u, &o);
            st_set("msr_150", o << 21);
            return 0;
        }
        sprintf(k, "msr_%llx", in[0]);
        st_set(k, in[1]);
        if (in[0] == 0x610)
            hlog("MSR 610 = %016llx  PL1 %.1f W PL2 %.1f W", in[1], (in[1] & 0x7FFF) / 8.0,
                 ((in[1] >> 32) & 0x7FFF) / 8.0);
        else
            hlog("MSR %llx = %llx", in[0], in[1]);
        return 0;
    }
    if (!strcmp(fn, "ioctl_get_mchbar_addr")) {
        if (!st_get("mch_pl1", &f)) return E_FAIL;
        out[0] = 0xFEDC0000;
        return 0;
    }
    if (!strcmp(fn, "ioctl_read_dword")) {
        if (!st_get(in[0] == 0x59A4 ? "mch_pl2" : "mch_pl1", &f)) f = 0;
        out[0] = in[0] == 0x5938 ? 0xA0E03 : f;
        return 0;
    }
    if (!strcmp(fn, "ioctl_pio_read")) {
        if (st1("fail_ecr")) return E_FAIL;
        if (in[0] == 0x66)
            out[0] = ec_obf ? 1 : 0;
        else {
            out[0] = ec_out;
            ec_obf = 0;
        }
        return 0;
    }
    if (!strcmp(fn, "ioctl_pio_write")) {
        unsigned p = (unsigned)in[0];
        unsigned char b = (unsigned char)in[1];
        if (st1("fail_ecw")) {
            if (p == 0x66 && b == 0x81) hlog("EC write command REFUSED");
            if (!(p == 0x66 && b == 0x80) && ec_cmd != 0x80) return E_FAIL;
        }
        if (p == 0x66) {
            ec_cmd = b;
            ec_step = 0;
            return 0;
        }
        if (ec_cmd == 0x80) {
            ec_out = ecr(b);
            ec_obf = 1;
            ec_cmd = 0;
            return 0;
        }
        if (ec_cmd == 0x81) {
            if (!ec_step) {
                ec_a = b;
                ec_step = 1;
                return 0;
            }
            char k[16];
            sprintf(k, "ec_%02x", ec_a);
            st_set(k, b);
            hlog("EC %02x = %d", ec_a, b);
            ec_cmd = 0;
            return 0;
        }
        return 0;
    }
    return E_FAIL;
}
