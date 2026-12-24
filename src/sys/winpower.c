#include "phawx.h"
#include "sleep.h"
#include <powrprof.h>

#define DG(n, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) \
    static const GUID n = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }

const GUID GUID_SUB_PROCESSOR_ = { 0x54533251, 0x82be, 0x4824, { 0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00 } };
const GUID GUID_SUB_NONE_      = { 0xfea3413e, 0x7e05, 0x4911, { 0x9a, 0x71, 0x70, 0x03, 0x31, 0xf1, 0xc2, 0x94 } };

DG(G_PERFEPP,        0x36687f9e, 0xe3a5, 0x4dbf, 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63);
DG(G_PERFEPP1,       0x36687f9e, 0xe3a5, 0x4dbf, 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x64);
DG(G_BOOSTMODE,      0xbe337238, 0x0d82, 0x4146, 0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7);
DG(G_BOOSTPOL,       0x45bcc044, 0xd885, 0x43e2, 0x86, 0x05, 0xee, 0x0e, 0xc6, 0xe9, 0x6b, 0x59);
DG(G_FREQMAX,        0x75b0ae3f, 0xbce0, 0x45a7, 0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x00);
DG(G_FREQMAX1,       0x75b0ae3f, 0xbce0, 0x45a7, 0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x01);
DG(G_THRMAX,         0xbc5038f7, 0x23e0, 0x4960, 0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec);
DG(G_THRMAX1,        0xbc5038f7, 0x23e0, 0x4960, 0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xed);
DG(G_THRMIN,         0x893dee8e, 0x2bef, 0x41e0, 0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c);
DG(G_THRMIN1,        0x893dee8e, 0x2bef, 0x41e0, 0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4d);
DG(G_CPMIN,          0x0cc5b647, 0xc1df, 0x4637, 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83);
DG(G_CPMIN1,         0x0cc5b647, 0xc1df, 0x4637, 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x84);
DG(G_CPMAX,          0xea062031, 0x0e34, 0x4ff1, 0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x28);
DG(G_CPMAX1,         0xea062031, 0x0e34, 0x4ff1, 0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x29);
DG(G_SCHED,          0x93b8b6dc, 0x0698, 0x4d1c, 0x9e, 0xe4, 0x06, 0x44, 0xe9, 0x00, 0xc8, 0x5d);
DG(G_SHORTSCHED,     0xbae08b81, 0x2d5e, 0x4688, 0xad, 0x6a, 0x13, 0x24, 0x33, 0x56, 0x65, 0x4b);
DG(G_HETEROPOL,      0x7f2f5cfa, 0xf10c, 0x4823, 0xb5, 0xe1, 0xe9, 0x3a, 0xe8, 0x5f, 0x46, 0xb5);
DG(G_HETINCTIME,     0x4009efa7, 0xe72d, 0x4cba, 0x9e, 0xdf, 0x91, 0x08, 0x4e, 0xa8, 0xcb, 0xc3);
DG(G_HETDECTIME,     0x7f2492b6, 0x60b1, 0x45e5, 0xae, 0x55, 0x77, 0x3f, 0x8c, 0xd5, 0xca, 0xec);
DG(G_HETC1INIT,      0x1facfc65, 0xa930, 0x4bc5, 0x9f, 0x38, 0x50, 0x4e, 0xc0, 0x97, 0xbb, 0xc0);
DG(G_HETC0FLOOR,     0xfddc842b, 0x8364, 0x4edc, 0x94, 0xcf, 0xc1, 0x7f, 0x60, 0xde, 0x1c, 0x80);
DG(G_AUTONOMOUS,     0x8baa4a8a, 0x14c6, 0x4451, 0x8e, 0x8b, 0x14, 0xbd, 0xbd, 0x19, 0x75, 0x37);
DG(G_AUTOWINDOW,     0xcfeda3d0, 0x7697, 0x4566, 0xa9, 0x22, 0xa9, 0x08, 0x6c, 0xd4, 0x9d, 0xfa);
DG(G_DUTYCYCLING,    0x4e4450b3, 0x6179, 0x4e91, 0xb8, 0xf1, 0x5b, 0xb9, 0x93, 0x8f, 0x81, 0xa1);
DG(G_LATPERF,        0x619b7505, 0x003b, 0x4e82, 0xb7, 0xa6, 0x4d, 0xd2, 0x9c, 0x30, 0x09, 0x71);
DG(G_LATPERF1,       0x619b7505, 0x003b, 0x4e82, 0xb7, 0xa6, 0x4d, 0xd2, 0x9c, 0x30, 0x09, 0x72);
DG(G_LATUNPARK,      0x616cdaa5, 0x695e, 0x4545, 0x97, 0xad, 0x97, 0xdc, 0x2d, 0x1b, 0xdd, 0x88);
DG(G_LATUNPARK1,     0x616cdaa5, 0x695e, 0x4545, 0x97, 0xad, 0x97, 0xdc, 0x2d, 0x1b, 0xdd, 0x89);
/* the EPP during such a hint; Windows 11 24H2 on, for CPUs that choose their clocks themselves */
DG(G_LATEPP,         0x4b70f900, 0xcdd9, 0x4e66, 0xaa, 0x26, 0xae, 0x84, 0x17, 0xf9, 0x81, 0x73);
DG(G_LATEPP1,        0x4b70f900, 0xcdd9, 0x4e66, 0xaa, 0x26, 0xae, 0x84, 0x17, 0xf9, 0x81, 0x74);
DG(G_INCTHR,         0x06cadf0e, 0x64ed, 0x448a, 0x89, 0x27, 0xce, 0x7b, 0xf9, 0x0e, 0xb3, 0x5d);
DG(G_INCTHR1,        0x06cadf0e, 0x64ed, 0x448a, 0x89, 0x27, 0xce, 0x7b, 0xf9, 0x0e, 0xb3, 0x5e);
DG(G_DECTHR,         0x12a0ab44, 0xfe28, 0x4fa9, 0xb3, 0xbd, 0x4b, 0x64, 0xf4, 0x49, 0x60, 0xa6);
DG(G_DECTHR1,        0x12a0ab44, 0xfe28, 0x4fa9, 0xb3, 0xbd, 0x4b, 0x64, 0xf4, 0x49, 0x60, 0xa7);
DG(G_INCTIME,        0x984cf492, 0x3bed, 0x4488, 0xa8, 0xf9, 0x42, 0x86, 0xc9, 0x7b, 0xf5, 0xaa);
DG(G_INCTIME1,       0x984cf492, 0x3bed, 0x4488, 0xa8, 0xf9, 0x42, 0x86, 0xc9, 0x7b, 0xf5, 0xab);
DG(G_DECTIME,        0xd8edeb9b, 0x95cf, 0x4f95, 0xa7, 0x3c, 0xb0, 0x61, 0x97, 0x36, 0x93, 0xc8);
DG(G_DECTIME1,       0xd8edeb9b, 0x95cf, 0x4f95, 0xa7, 0x3c, 0xb0, 0x61, 0x97, 0x36, 0x93, 0xc9);
DG(G_INCPOL,         0x465e1f50, 0xb610, 0x473a, 0xab, 0x58, 0x00, 0xd1, 0x07, 0x7d, 0xc4, 0x18);
DG(G_INCPOL1,        0x465e1f50, 0xb610, 0x473a, 0xab, 0x58, 0x00, 0xd1, 0x07, 0x7d, 0xc4, 0x19);
DG(G_PERFCHECK,      0x4d2b0152, 0x7d5c, 0x498b, 0x88, 0xe2, 0x34, 0x34, 0x53, 0x92, 0xa2, 0xc5);

/* sleep, PCI Express and the SSD */
DG(G_SUB_SLEEP,      0x238c9fa8, 0x0aad, 0x41ed, 0x83, 0xf4, 0x97, 0xbe, 0x24, 0x2c, 0x8f, 0x20);
DG(G_HIBERNATE,      0x9d7815a6, 0x7ee4, 0x497e, 0x88, 0x88, 0x51, 0x5a, 0x05, 0xf0, 0x23, 0x64);
DG(G_WAKETIMER,      0xbd3b718a, 0x0680, 0x4d9d, 0x8a, 0xb2, 0xe1, 0xd2, 0xb4, 0xac, 0x80, 0x6d);
DG(G_SUB_PRESENCE,   0x8619b916, 0xe004, 0x4dd8, 0x9b, 0x66, 0xda, 0xe8, 0x6f, 0x80, 0x66, 0x98);
DG(G_BUDGET,         0x9fe527be, 0x1b70, 0x48da, 0x93, 0x0d, 0x7b, 0xcf, 0x17, 0xb4, 0x49, 0x90);
DG(G_STANDBYNET,     0xf15576e8, 0x98b7, 0x4186, 0xb9, 0x44, 0xea, 0xfa, 0x66, 0x44, 0x02, 0xd9);
DG(G_UNATTEND,       0x7bc4a2f9, 0xd8fc, 0x4469, 0xb0, 0x7b, 0x33, 0xeb, 0x78, 0x5a, 0xac, 0xa0);
DG(G_DEVIDLE,        0x4faab71a, 0x92e5, 0x4726, 0xb5, 0x31, 0x22, 0x45, 0x59, 0x67, 0x2d, 0x19);
DG(G_SUB_PCIE,       0x501a4d13, 0x42af, 0x4429, 0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20);
DG(G_ASPM,           0xee12f906, 0xd277, 0x404b, 0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5);
DG(G_SUB_DISK,       0x0012ee47, 0x9041, 0x4b5d, 0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42);
DG(G_NVMEIDLE,       0xd639518a, 0xe56d, 0x4345, 0x8a, 0xf2, 0xb9, 0xf3, 0x2f, 0xb2, 0x61, 0x09);
DG(G_NVMELAT,        0xfc95af4d, 0x40e7, 0x4b6d, 0x83, 0x5a, 0x56, 0xd1, 0x31, 0xdb, 0xc8, 0x0e);
DG(G_NVMEIDLE2,      0xd3d55efd, 0xc1ff, 0x424e, 0x9d, 0xc3, 0x44, 0x1b, 0xe7, 0x83, 0x30, 0x10);
DG(G_NVMELAT2,       0xdbc9e238, 0x6de9, 0x49e3, 0x92, 0xcd, 0x8c, 0x2b, 0x49, 0x46, 0xb4, 0x72);
DG(G_DISKMAX,        0x51dea550, 0xbb38, 0x4bc4, 0x99, 0x1b, 0xea, 0xcf, 0x37, 0xbe, 0x5e, 0xc8);
DG(G_QUIETNET,       0x68afb2d9, 0xee95, 0x47a8, 0x8f, 0x50, 0x41, 0x15, 0x08, 0x80, 0x73, 0xb1);
DG(G_HYBRID,         0x94ac6d29, 0x73ce, 0x41a6, 0x80, 0x9f, 0x63, 0x63, 0xba, 0x21, 0xb4, 0x7e);
DG(G_SUB_USB,        0x2a737441, 0x1930, 0x4402, 0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3);
DG(G_USB3,           0xd4e98f31, 0x5ffe, 0x4ce1, 0xbe, 0x31, 0x1b, 0x38, 0xb3, 0x84, 0xc0, 0x09);
/* which plan is active */
DG(G_PLAN,           0x31f9f286, 0x5084, 0x42fe, 0xb7, 0x20, 0x2b, 0x02, 0x64, 0x99, 0x37, 0x63);

/* the Intel graphics driver's settings (gpu/intel.c) */
const GUID GUID_SUB_IGFX_ = { 0x44f3beca, 0xa7c0, 0x460e, { 0x9d, 0xf2, 0xbb, 0x8b, 0x99, 0xe0, 0xcb, 0xa6 } };

DG(OV_BEST_EFF,      0x961cc777, 0x2547, 0x4f9d, 0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a);
DG(OV_BALANCED,      0x00000000, 0x0000, 0x0000, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
DG(OV_BETTER_PERF,   0x3af9b8d9, 0x7c97, 0x431d, 0xad, 0x78, 0x34, 0xa8, 0xbf, 0xea, 0x43, 0x9f);
DG(OV_BEST_PERF,     0xded574b5, 0x45a0, 0x4f42, 0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38);

#define SUBP (&GUID_SUB_PROCESSOR_)
#define COMMIT_GAP_MS 250
#define MAX_TOUCH 192            /* a setting takes one entry in the plan and one in each power mode */

typedef DWORD (WINAPI *pfn_set_ov)(const GUID *);     /* the old one takes a GUID by value: the same call on x64 */
typedef DWORD (WINAPI *pfn_get_ov)(GUID *);

/* A value of a power plan that was changed. The journal has `now` only for what a row wrote:
   what AutoTDP writes changes all the time and is put back without a look at it. */
#define ANY 0xFFFFFFFFu
typedef struct { GUID scheme, sub, set; DWORD ac, dc, now_ac, now_dc; } jrec;
typedef struct {
    jrec r;
    ph_ctl *owner;
    uint8_t mod;
} wtouch;

static wtouch tt[MAX_TOUCH];
static int ntt;
static CRITICAL_SECTION wl;
static INIT_ONCE wl_once = INIT_ONCE_STATIC_INIT;
static PTP_TIMER ctimer;
static int armed, pending;
static uint64_t last_commit;

#define JVAL L"PowerRestore"
#define JOV  L"OverlayRestore"
#define JPL  L"PlanRestore"

static int jdirty;

/* The power mode. Windows keeps one for each power source. Windows 11 has a call for each
   ([0] plugged in, [1] on battery); the undocumented older ones are taken to change only the
   source in use, so the other one's original waits until that source is back, if need be in
   the next run. If Windows does not hold what was written there any more then, the user chose
   another one since, and that stays. */
static pfn_set_ov p_set_ov, p_set_src[2];
static pfn_get_ov p_get_ov, p_get_set, p_get_src[2];
static int ov_resolved;
static struct { GUID orig[2], now[2]; DWORD mod; } ov;  /* mod: a bit for each source that was changed */
static ph_ctl *ov_ctl;

/* The power plan that a row switched to, and the one before. As with the power mode, another one
   that is active now is somebody else's choice and stays. */
static struct { GUID orig, now; } pl;
static int pl_mod;
static ph_ctl *pl_ctl;

static BOOL CALLBACK lock_init(PINIT_ONCE o, PVOID p, PVOID *ctx)
{
    (void)o; (void)p; (void)ctx;
    InitializeCriticalSection(&wl);
    return TRUE;
}

static void LK(void) { InitOnceExecuteOnce(&wl_once, lock_init, NULL, NULL); ph_lock(&wl); }
static void UL(void) { LeaveCriticalSection(&wl); }

static int active_scheme(GUID *g);
static int ov_get(int src, GUID *g);

/* The power modes that are chosen, but for Balanced, which has no values of its own. A mode is a
   small plan: Microsoft lets it hold settings of the processor (and of graphics) and offers the
   same calls for it (powercfg's documentation: overlay schemes). Where it has a value, that one
   counts, else the plan's. */
static int modes(GUID m[2])
{
    int n = 0;
    for (int src = 0; src < 2; src++)
        if (!ov_get(src, &m[n]) && !IsEqualGUID(&m[n], &OV_BALANCED) && !(n && IsEqualGUID(&m[0], &m[n]))) n++;
    return n;
}

static int is_mode(const GUID *g)
{
    return IsEqualGUID(g, &OV_BEST_EFF) || IsEqualGUID(g, &OV_BEST_PERF) || IsEqualGUID(g, &OV_BETTER_PERF);
}

static int active_scheme(GUID *g)
{
    GUID *p = NULL;
    if (PowerGetActiveScheme(NULL, &p) != ERROR_SUCCESS || !p) return -1;
    *g = *p;
    LocalFree(p);
    return 0;
}

static int read_pair(const GUID *sch, const GUID *sub, const GUID *set, DWORD *ac, DWORD *dc)
{
    if (PowerReadACValueIndex(NULL, sch, sub, set, ac) != ERROR_SUCCESS) return -1;
    if (PowerReadDCValueIndex(NULL, sch, sub, set, dc) != ERROR_SUCCESS) *dc = *ac;
    return 0;
}

static int write_pair(const GUID *sch, const GUID *sub, const GUID *set, DWORD ac, DWORD dc)
{
    if (PowerWriteACValueIndex(NULL, sch, sub, set, ac) != ERROR_SUCCESS) return -1;
    if (PowerWriteDCValueIndex(NULL, sch, sub, set, dc) != ERROR_SUCCESS) return -1;
    return 0;
}

static void journal_sync(void)
{
    if (!jdirty) return;
    jdirty = 0;
    jrec r[MAX_TOUCH];
    int n = 0;
    for (int i = 0; i < ntt; i++) if (tt[i].mod) r[n++] = tt[i].r;
    jr_put(JR_ANY, JVAL, r, (DWORD)(n * sizeof r[0]));
    jr_put(JR_ANY, JOV, &ov, ov.mod ? sizeof ov : 0);
    jr_put(JR_ANY, JPL, &pl, pl_mod ? sizeof pl : 0);
}

static wtouch *find_touch(const GUID *sch, const GUID *sub, const GUID *set)
{
    for (int i = 0; i < ntt; i++)
        if (IsEqualGUID(&tt[i].r.scheme, sch) && IsEqualGUID(&tt[i].r.sub, sub) && IsEqualGUID(&tt[i].r.set, set))
            return &tt[i];
    return NULL;
}

static void commit_locked(void);

static VOID CALLBACK timer_cb(PTP_CALLBACK_INSTANCE inst, PVOID ctx, PTP_TIMER t)
{
    (void)inst; (void)ctx; (void)t;
    LK();
    armed = 0;
    commit_locked();
    UL();
}

static void arm_commit(void)
{
    if (armed) return;
    if (!ctimer) ctimer = CreateThreadpoolTimer(timer_cb, NULL, NULL);
    if (!ctimer) { commit_locked(); return; }
    uint64_t since = ph_ms() - last_commit;
    LONGLONG d = since >= COMMIT_GAP_MS ? 30 : (LONGLONG)(COMMIT_GAP_MS - since);
    if (d < 30) d = 30;
    ULARGE_INTEGER u;
    u.QuadPart = (ULONGLONG)(-(d * 10000));
    FILETIME ft = { u.LowPart, u.HighPart };
    armed = 1;
    SetThreadpoolTimer(ctimer, &ft, 0, 0);
}

/* one setting of one plan or power mode; under the lock */
static int write_to(const GUID *sch, const GUID *sub, const GUID *set, DWORD ac, DWORD dc, ph_ctl *owner)
{
    DWORD cac, cdc;
    if (read_pair(sch, sub, set, &cac, &cdc)) return -1;
    wtouch *t = find_touch(sch, sub, set);
    if (!t) {
        /* one that is not in use any more */
        for (int i = 0; i < ntt && !t; i++) if (!tt[i].mod && !IsEqualGUID(&tt[i].r.scheme, sch)) t = &tt[i];
        if (!t && ntt >= MAX_TOUCH) return -1;
        if (!t) t = &tt[ntt++];
        t->r = (jrec){ .scheme = *sch, .sub = *sub, .set = *set };
        t->mod = 0;
    }
    if (!t->mod) {
        t->r.ac = cac;
        t->r.dc = cdc;
    }
    if (cac != ac || cdc != dc) {
        DWORD nac = owner ? ac : ANY, ndc = owner ? dc : ANY;
        if (!t->mod || t->r.now_ac != nac || t->r.now_dc != ndc) {
            t->mod = 1;
            t->r.now_ac = nac;
            t->r.now_dc = ndc;
            jdirty = 1;
            journal_sync();
        }
        if (write_pair(sch, sub, set, ac, dc)) return -1;
        pending = 1;
        arm_commit();
    }
    t->owner = owner;
    return 0;
}

static int sub_deaf(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, L"Windows' power mode has its own value and keeps it", n);
    return TONE_BAD;
}

static LONG hint_off;                           /* AutoTDP has a game: see wp_latency_hint */

/* The plan first. A power mode that has no value of its own then reads like the plan. */
static int write_ex(const GUID *sub, const GUID *set, DWORD ac, DWORD dc, ph_ctl *owner)
{
    GUID sch, m[2];
    DWORD cac, cdc;
    LK();
    int r = active_scheme(&sch) ? -1 : write_to(&sch, sub, set, ac, dc, owner);
    for (int i = 0, n = !r && IsEqualGUID(sub, SUBP) ? modes(m) : 0; i < n; i++) {
        wtouch *t = find_touch(&m[i], sub, set);
        if (read_pair(&m[i], sub, set, &cac, &cdc) || (cac == ac && cdc == dc && !(t && t->mod))) continue;
        int bad = write_to(&m[i], sub, set, ac, dc, owner) || read_pair(&m[i], sub, set, &cac, &cdc) || cac != ac || cdc != dc;
        if (bad) ph_log("winpower: the power mode keeps its own value of %08x", (unsigned)set->Data1);
        if (bad && owner && !owner->sub) owner->sub = sub_deaf;
        else if (!bad && owner && owner->sub == sub_deaf) owner->sub = NULL;
    }
    UL();
    /* the EPP of a hint goes with the EPP in force */
    if (hint_off && (set == &G_PERFEPP || set == &G_PERFEPP1)) write_ex(sub, set == &G_PERFEPP ? &G_LATEPP : &G_LATEPP1, ac, dc, NULL);
    return r;
}

/* the value that counts now, for the source in use */
static int read_now(const GUID *set, DWORD *v)
{
    GUID g;
    int src = !g_plat.on_ac;
    if (!ov_get(src, &g) && !IsEqualGUID(&g, &OV_BALANCED) &&
        !(src ? PowerReadDCValueIndex : PowerReadACValueIndex)(NULL, &g, SUBP, set, v)) return 0;
    return wp_read(SUBP, set, src, v);
}

static void restore_touch(wtouch *t, const GUID *act)
{
    if (is_mode(&t->r.scheme)) act = &t->r.scheme;
    if (!t->mod) return;
    write_pair(&t->r.scheme, &t->r.sub, &t->r.set, t->r.ac, t->r.dc);
    t->mod = 0;
    t->owner = NULL;
    jdirty = 1;
    if (act && IsEqualGUID(&t->r.scheme, act)) pending = 1;
}

static void resolve_ov(void)
{
    if (ov_resolved) return;
    ov_resolved = 1;
    HMODULE m = GetModuleHandleW(L"powrprof.dll");
    if (!m) m = LoadLibraryExW(L"powrprof.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return;
    p_set_ov = (pfn_set_ov)(void *)GetProcAddress(m, "PowerSetActiveOverlayScheme");
    p_get_ov = (pfn_get_ov)(void *)GetProcAddress(m, "PowerGetEffectiveOverlayScheme");
    p_get_set = (pfn_get_ov)(void *)GetProcAddress(m, "PowerGetActualOverlayScheme");
    if (!p_get_ov) p_get_ov = p_get_set;
    p_set_src[0] = (pfn_set_ov)(void *)GetProcAddress(m, "PowerSetUserConfiguredACPowerMode");
    p_set_src[1] = (pfn_set_ov)(void *)GetProcAddress(m, "PowerSetUserConfiguredDCPowerMode");
    p_get_src[0] = (pfn_get_ov)(void *)GetProcAddress(m, "PowerGetUserConfiguredACPowerMode");
    p_get_src[1] = (pfn_get_ov)(void *)GetProcAddress(m, "PowerGetUserConfiguredDCPowerMode");
}

static int ov_set(int src, const GUID *g)
{
    if (p_set_src[src] && p_set_src[src](g) == ERROR_SUCCESS) return 0;
    return src == !platform_on_ac() && p_set_ov && p_set_ov(g) == ERROR_SUCCESS ? 0 : -1;
}

static int ov_get(int src, GUID *g)
{
    if (p_get_src[src] && p_get_src[src](g) == ERROR_SUCCESS) return 0;
    return src == !platform_on_ac() && p_get_ov && p_get_ov(g) == ERROR_SUCCESS ? 0 : -1;
}

/* The user's own choice since. The effective mode can be another one than was set (battery
   saver), so both ways to read it have to say so. */
static int ov_theirs(int src)
{
    GUID g;
    if (ov_get(src, &g) || IsEqualGUID(&g, &ov.now[src])) return 0;
    return !p_get_set || p_get_set(&g) != ERROR_SUCCESS || !IsEqualGUID(&g, &ov.now[src]);
}

/* every original that can be put back now */
static void ov_back(void)
{
    for (int i = 0; i < 2; i++) {
        if (!(ov.mod & (1u << i)) || ov_set(i, &ov.orig[i])) continue;
        ov.mod &= ~(1u << i);
        jdirty = 1;
        ph_watch_plan();        /* the mode Windows shows now may hold a cap or a boost mode of ours */
    }
}

/* the plan from before, if ours is still the one that is active; 1 = it was switched */
static int plan_back(void)
{
    GUID g;
    if (!pl_mod) return 0;
    int r = !active_scheme(&g) && IsEqualGUID(&g, &pl.now) && PowerSetActiveScheme(NULL, &pl.orig) == ERROR_SUCCESS;
    pl_mod = 0;
    jdirty = 1;
    if (r) ph_watch_plan();
    return r;
}

static int deactivated(ph_ctl *o) { return o && !o->active && !(o->two_src && o->dc); }

static void restore_deactivated(void)
{
    GUID act;
    int has = active_scheme(&act) == 0;
    for (int i = 0; i < ntt; i++)
        if (tt[i].mod && deactivated(tt[i].owner)) restore_touch(&tt[i], has ? &act : NULL);
    if (ov.mod && deactivated(ov_ctl)) ov_back();
    if (pl_mod && deactivated(pl_ctl)) plan_back();
    journal_sync();
}

static void commit_locked(void)
{
    restore_deactivated();
    if (!pending) return;
    GUID sch;
    if (active_scheme(&sch) == 0) PowerSetActiveScheme(NULL, &sch);
    ph_watch_soon();        /* Windows writes the CPU's clock limit anew (CPPC) */
    pending = 0;
    last_commit = ph_ms();
}

int wp_read(const GUID *sub, const GUID *set, int dc, DWORD *v)
{
    GUID sch;
    if (active_scheme(&sch)) return -1;
    DWORD r = dc ? PowerReadDCValueIndex(NULL, &sch, sub, set, v) : PowerReadACValueIndex(NULL, &sch, sub, set, v);
    return r == ERROR_SUCCESS ? 0 : -1;
}

int wp_write(const GUID *sub, const GUID *set, DWORD ac, DWORD dc) { return write_ex(sub, set, ac, dc, NULL); }
int wp_write_both(const GUID *sub, const GUID *set, DWORD v) { return write_ex(sub, set, v, v, NULL); }
int wp_write_owned(const GUID *sub, const GUID *set, DWORD ac, DWORD dc, ph_ctl *owner) { return write_ex(sub, set, ac, dc, owner); }

void wp_commit(void)
{
    LK();
    commit_locked();
    UL();
}

int wp_set_epp(int cls, int pct)
{
    DWORD v = (DWORD)PH_CLAMP(pct, 0, 100);
    int r = 0;
    if (cls != 1) r |= wp_write_both(SUBP, &G_PERFEPP, v);
    if (cls != 0) r |= wp_write_both(SUBP, &G_PERFEPP1, v);
    return r ? -1 : 0;
}

int wp_get_epp(int cls)
{
    DWORD v;
    if (read_now(cls == 1 ? &G_PERFEPP1 : &G_PERFEPP, &v)) return -1;
    return (int)v;
}

/* ---------- an EPP that is not the plan's ----------
   Game Mode has a power profile, which can hold an EPP. Microsoft documents that and how to read it, not
   which of the two counts, so cpu/amd.c looks at what the cores have. Nothing is written there. */

static volatile LONG seen_epp = -1, mode_epp[2] = { -1, -1 };       /* in a game; Game Mode's own: plugged in, on battery */

static int sub_epp(const ph_ctl *c, wchar_t *b, int n)
{
    int s = seen_epp, m = mode_epp[!g_plat.on_ac];
    (void)c;
    ph_swprintf(b, n, m >= 0 && s - m <= 2 && m - s <= 2 ? L"Windows' Game Mode puts %d %% in its place" : L"In games Windows used %d %% in its place", s);
    return TONE_BAD;
}

int wp_set_cores(int cls, int min_pct, int max_pct)
{
    const GUID *gmin = cls == 1 ? &G_CPMIN1 : &G_CPMIN, *gmax = cls == 1 ? &G_CPMAX1 : &G_CPMAX;
    int r = 0;
    if (max_pct >= 0) r |= wp_write_both(SUBP, gmax, (DWORD)PH_CLAMP(max_pct, 0, 100));
    if (min_pct >= 0) {
        if (max_pct >= 0 && min_pct > max_pct) min_pct = max_pct;
        r |= wp_write_both(SUBP, gmin, (DWORD)PH_CLAMP(min_pct, 0, 100));
    }
    return r ? -1 : 0;
}

/* ---------- controls ---------- */

typedef struct { const GUID *g0, *g1, *sub; } wpm;       /* sub NULL: the processor settings */

static wpm M_EPP = { &G_PERFEPP, &G_PERFEPP1 }, M_EPP0 = { &G_PERFEPP, NULL }, M_EPP1 = { &G_PERFEPP1, NULL };
static wpm M_BOOST = { &G_BOOSTMODE, NULL }, M_BOOSTPOL = { &G_BOOSTPOL, NULL };
static wpm M_FREQ0 = { &G_FREQMAX, NULL }, M_FREQ1 = { &G_FREQMAX1, NULL };
static wpm M_THRMIN = { &G_THRMIN, &G_THRMIN1 }, M_THRMAX = { &G_THRMAX, &G_THRMAX1 };
static wpm M_CPMIN0 = { &G_CPMIN, NULL }, M_CPMIN1 = { &G_CPMIN1, NULL };
static wpm M_SCHED = { &G_SCHED, NULL }, M_SHORT = { &G_SHORTSCHED, NULL }, M_HPOL = { &G_HETEROPOL, NULL };
static wpm M_HINC = { &G_HETINCTIME, NULL }, M_HDEC = { &G_HETDECTIME, NULL };
static wpm M_HC1 = { &G_HETC1INIT, NULL }, M_HC0 = { &G_HETC0FLOOR, NULL };
static wpm M_AUTO = { &G_AUTONOMOUS, NULL }, M_AWIN = { &G_AUTOWINDOW, NULL }, M_DUTY = { &G_DUTYCYCLING, NULL };
static wpm M_LATP = { &G_LATPERF, &G_LATPERF1 }, M_LATU = { &G_LATUNPARK, &G_LATUNPARK1 };
static wpm M_PCHK = { &G_PERFCHECK, NULL };
static wpm M_HIBER = { &G_HIBERNATE, NULL, &G_SUB_SLEEP }, M_WAKET = { &G_WAKETIMER, NULL, &G_SUB_SLEEP };
static wpm M_BUDGET = { &G_BUDGET, NULL, &G_SUB_PRESENCE }, M_SBNET = { &G_STANDBYNET, NULL, &GUID_SUB_NONE_ };
static wpm M_ASPM = { &G_ASPM, NULL, &G_SUB_PCIE };
static wpm M_NVMEIDLE = { &G_NVMEIDLE, NULL, &G_SUB_DISK }, M_NVMELAT = { &G_NVMELAT, NULL, &G_SUB_DISK };
static wpm M_NVMEIDLE2 = { &G_NVMEIDLE2, NULL, &G_SUB_DISK }, M_NVMELAT2 = { &G_NVMELAT2, NULL, &G_SUB_DISK };
static wpm M_DISKMAX = { &G_DISKMAX, NULL, &G_SUB_DISK };
static wpm M_QUIET = { &G_QUIETNET, NULL, &GUID_SUB_NONE_ }, M_HYBRID = { &G_HYBRID, NULL, &G_SUB_SLEEP }, M_USB3 = { &G_USB3, NULL, &G_SUB_USB };
static wpm M_UNATT = { &G_UNATTEND, NULL, &G_SUB_SLEEP }, M_DEVIDLE = { &G_DEVIDLE, NULL, &GUID_SUB_NONE_ };

enum { A_HYB = 1, A_EPP = 2, A_OV = 4, A_FLAT = 8, A_OLD = 16, A_TWO = 32, A_AOAC = 64, A_S3 = 128 };
/* A_FLAT: only on CPUs with one kind of core. A_OLD: not from Windows 11 24H2 on, which goes by its own rule there.
   A_AOAC, A_S3: only with Modern Standby, only without it.
   A_TWO: a sleeping PC is unplugged without Phawx ON, so the values for the charger and the battery are both in the plan. */

static void reapply_shared(const ph_ctl *c);
static void restore_setting(const GUID *set);

/* the EPP of all cores leaves out a kind of core whose own row is set */
static int own_epp(int cls)
{
    const ph_ctl *k = ph_ctl_find(cls ? "cpu.epp_p" : "cpu.epp_e");
    return k && k->active && !(k->flags & CF_HIDDEN);
}

/* what a two_src row wants for each source; the one that is at Default keeps Windows' own */
static int two_vals(ph_ctl *c, DWORD v[2], wtouch **pt)
{
    const wpm *m = c->ctx;
    GUID sch;
    DWORD own[2];
    if (active_scheme(&sch)) return -1;
    wtouch *t = *pt = find_touch(&sch, m->sub, m->g0);
    if (t && t->mod) { own[0] = t->r.ac; own[1] = t->r.dc; }
    else if (read_pair(&sch, m->sub, m->g0, &own[0], &own[1])) return -1;
    int any = 0;
    for (int s = 0; s < 2; s++) {
        int32_t x;
        int on = cfg_dc_get(c, s, &x);
        v[s] = on ? (DWORD)PH_CLAMP(x, c->min, c->max) : own[s];
        any |= on;
    }
    return any;
}

void wp_sources(ph_ctl *c)
{
    DWORD v[2];
    wtouch *t;
    LK();
    int any = two_vals(c, v, &t);
    if (any > 0 && !(t && t->owner == c && (t->mod ? t->r.now_ac == v[0] && t->r.now_dc == v[1] : t->r.ac == v[0] && t->r.dc == v[1])))
        write_ex(((const wpm *)c->ctx)->sub, ((const wpm *)c->ctx)->g0, v[0], v[1], c);
    else if (!any) {
        restore_deactivated();
        if (pending) arm_commit();
    }
    UL();
}

static DWORD freq_low(const GUID *g, DWORD v, int quick);

static int gen_set(ph_ctl *c, int32_t v)
{
    const wpm *m = c->ctx;
    const GUID *const *g = c->ctx, *sub = m->sub ? m->sub : SUBP;
    DWORD d = (DWORD)(v < 0 ? 0 : v);
    if (c->two_src) {
        DWORD b[2];
        wtouch *t;
        LK();
        int r = two_vals(c, b, &t);
        b[cfg_dc_in()] = d;
        if (!c->dc) b[0] = b[1] = d;
        r = r < 0 ? -1 : write_ex(sub, g[0], b[0], b[1], c);
        UL();
        return r;
    }
    for (int i = 0; i < 2; i++) {
        if (!g[i] || (c->ctx == &M_EPP && own_epp(i))) continue;
        DWORD k = g[i] == &G_FREQMAX || g[i] == &G_FREQMAX1 ? freq_low(g[i], d, 0) : d;
        if (write_ex(sub, g[i], k, k, c) && !i) return -1;
    }
    return 0;
}

static int gen_get(ph_ctl *c, int32_t *out)
{
    const wpm *m = c->ctx;
    DWORD v;
    if (m->sub ? wp_read(m->sub, m->g0, !g_plat.on_ac, &v) : read_now(m->g0, &v)) return -1;
    *out = v > INT32_MAX ? INT32_MAX : (int32_t)v;
    return 0;
}

/* ---------- how many cores Windows may keep unparked, as a count ---------- */

typedef struct { const GUID *max, *min; int cls; } wcores;
static wcores W_CORES0 = { &G_CPMAX, &G_CPMIN, 0 }, W_CORES1 = { &G_CPMAX1, &G_CPMIN1, 1 };
static volatile LONG park_up;       /* Windows rounds CPMAXCORES up to whole cores, as AutoTDP found */

void wp_park_rounds_up(void) { InterlockedExchange(&park_up, 1); }

static int class_cores(int cls) { return cls ? g_plat.ncores1 : g_plat.ncores0; }

/* the percentage for k of n cores: rounded up it gives at least k however Windows
   rounds, and once Windows is known to round up, rounded down gives exactly k */
static DWORD cores_pct(int k, int n) { return (DWORD)(park_up ? k * 100 / n : (k * 100 + n - 1) / n); }

static int cores_set(ph_ctl *c, int32_t v)
{
    const wcores *w = c->ctx;
    int n = class_cores(w->cls);
    if (n <= 0) return -1;
    DWORD pct = cores_pct(PH_CLAMP(v, 1, n), n), ac, dc;
    if (write_ex(SUBP, w->max, pct, pct, c)) return -1;
    /* a minimum above the new maximum would not make sense to Windows */
    if (wp_read(SUBP, w->min, 0, &ac) == 0 && wp_read(SUBP, w->min, 1, &dc) == 0 && (ac > pct || dc > pct))
        write_ex(SUBP, w->min, ac > pct ? pct : ac, dc > pct ? pct : dc, c);
    return 0;
}

static int cores_get(ph_ctl *c, int32_t *out)
{
    const wcores *w = c->ctx;
    int n = class_cores(w->cls);
    DWORD v;
    if (n <= 0 || read_now(w->max, &v)) return -1;
    int k = park_up ? (int)((v * (DWORD)n + 99) / 100) : (int)(v * (DWORD)n / 100);
    *out = PH_CLAMP(k, 1, n);
    return 0;
}

static void fmt_cores(const ph_ctl *c, int32_t v, wchar_t *b, int n) { ph_swprintf(b, n, L"%d of %d", v, c->max); }

static const GUID *const ov_list[] = { &OV_BEST_EFF, &OV_BALANCED, &OV_BEST_PERF };

static int mode_set(ph_ctl *c, int32_t v)
{
    int src = !platform_on_ac(), r = -1;
    DWORD bit = 1u << src;
    if (v < 0 || v >= PH_ARRAY(ov_list)) return -1;
    LK();
    int had = (ov.mod & bit) != 0;
    if (!had && ov_get(src, &ov.orig[src]) == 0) ov.mod |= bit;
    if (ov.mod & bit) {
        if (!had || !IsEqualGUID(&ov.now[src], ov_list[v])) {
            ov.now[src] = *ov_list[v];
            jdirty = 1;
            journal_sync();
        }
        r = ov_set(src, ov_list[v]);
        if (!r) ph_watch_plan();
    }
    UL();
    return r;
}

static int mode_get(ph_ctl *c, int32_t *out)
{
    (void)c;
    GUID g;
    if (ov_get(!platform_on_ac(), &g)) return -1;
    for (int i = 0; i < PH_ARRAY(ov_list); i++)
        if (IsEqualGUID(&g, ov_list[i])) { *out = i; return 0; }
    *out = 1;
    return 0;
}

/* ---------- which power plan ----------
   Many handhelds have only Balanced: then there is no row. Saved by its name, since other
   programs add and remove plans. */

#define MAX_PLANS 16
static GUID plans[MAX_PLANS];
static wchar_t plan_name[MAX_PLANS][40];
static const wchar_t *plan_ch[MAX_PLANS + 1] = { L"" };
static int nplans;
static const GUID PLAN_BALANCED = { 0x381b4222, 0xf694, 0x41f0, { 0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e } };

static void plans_list(void)
{
    nplans = 0;
    for (ULONG i = 0; nplans < MAX_PLANS && i < 64; i++) {
        wchar_t w[256] = L"", *s = w;
        DWORD n = sizeof plans[0], sz = sizeof w - sizeof w[0];
        if (PowerEnumerate(NULL, NULL, NULL, ACCESS_SCHEME, i, (UCHAR *)&plans[nplans], &n) != ERROR_SUCCESS) break;
        if (PowerReadFriendlyName(NULL, &plans[nplans], NULL, NULL, (UCHAR *)w, &sz) != ERROR_SUCCESS) continue;
        while (*s == L' ') s++;
        lstrcpynW(plan_name[nplans], s, PH_ARRAY(plan_name[0]) - 3);
        int k = lstrlenW(plan_name[nplans]), same = 1;
        while (k > 0 && plan_name[nplans][k - 1] == L' ') plan_name[nplans][--k] = 0;
        if (!k) continue;
        for (int j = 0; j < nplans; j++) same += !lstrcmpiW(plan_name[j], plan_name[nplans]);
        if (same > 1) ph_swprintf(plan_name[nplans] + k, 4, L" %d", same);
        plan_ch[nplans] = plan_name[nplans];
        nplans++;
    }
    plan_ch[nplans] = NULL;
}

static int plan_get(ph_ctl *c, int32_t *out)
{
    GUID g;
    if (nplans < 2 || active_scheme(&g)) return -1;
    for (int i = 0; i < nplans; i++) if (IsEqualGUID(&g, &plans[i])) { *out = i; return 0; }
    return -1;
}

static int plan_set(ph_ctl *c, int32_t v)
{
    GUID g;
    int r = -1;
    if (v < 0 || v >= nplans) return -1;
    LK();
    if (!active_scheme(&g)) {
        int had = pl_mod && IsEqualGUID(&g, &pl.now);
        if (IsEqualGUID(&g, &plans[v])) r = 0;
        else {
            GUID was = pl.now;
            if (!had) pl.orig = g;
            pl.now = plans[v];
            pl_mod = 1;
            jdirty = 1;
            journal_sync();
            r = PowerSetActiveScheme(NULL, &plans[v]) == ERROR_SUCCESS ? 0 : -1;
            if (r) { pl.now = was; pl_mod = had; }
            else if (IsEqualGUID(&pl.orig, &pl.now)) pl_mod = 0;
            jdirty = 1;
            journal_sync();
            if (!r) ph_watch_plan();        /* the rows' values go along */
        }
    }
    UL();
    return r;
}

static int plan_sub(const ph_ctl *c, wchar_t *b, int n)
{
    GUID g;
    if (active_scheme(&g)) return TONE_DIM;
    if (c->active && c->val < nplans && !IsEqualGUID(&g, &plans[c->val])) {
        lstrcpynW(b, L"Another program switched it", n);
        return TONE_BAD;
    }
    lstrcpynW(b, IsEqualGUID(&g, &PLAN_BALANCED) ? L"Settings here go into this plan" :
              L"The power mode may not work in it", n);
    return TONE_DIM;
}

static void fmt_us(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    if (v <= 0) lstrcpynW(b, L"Auto", n);
    else if (v % 1000) ph_swprintf(b, n, L"%d us", v);
    else ph_swprintf(b, n, L"%d ms", v / 1000);
}

static void fmt_ms(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"%d ms", v);
}

static void fmt_checks(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    ph_swprintf(b, n, L"%d checks", v);
}

static void fmt_after(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    (void)c;
    int m = v / 60;
    if (v <= 0) lstrcpynW(b, L"Never", n);
    else if (m < 60) ph_swprintf(b, n, L"%d min", m);
    else if (m % 60) ph_swprintf(b, n, L"%d h %d min", m / 60, m % 60);
    else ph_swprintf(b, n, L"%d h", m / 60);
}

/* On Modern Standby 0 is not "never": Windows then hibernates when it thinks fit */
static void fmt_hiber(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    if (v <= 0 && ph_sleep_caps() & PC_MODERN) lstrcpynW(b, L"Windows decides", n);
    else fmt_after(c, v, b, n);
}
static int sub_hiber(const ph_ctl *c, wchar_t *b, int n) { lstrcpynW(b, L"Windows' own timer: it works in a bag", n); return TONE_DIM; }
static int sub_usb3(const ph_ctl *c, wchar_t *b, int n) { lstrcpynW(b, L"Some docks drop out", n); return TONE_DIM; }
static int sub_quiet(const ph_ctl *c, wchar_t *b, int n) { lstrcpynW(b, L"Windows does not say what it changes", n); return TONE_DIM; }

/* ---------- a calmer CPU ----------
   What makes Windows slow to raise the clocks and quick to lower them: settings that Microsoft
   documents for its processor power management. One that has a row of its own here follows that. */

static const struct { const GUID *g[2]; DWORD v; } calm[] = {
    { { &G_INCTHR, &G_INCTHR1 }, 90 },          /* % busy before a higher clock */
    { { &G_DECTHR, &G_DECTHR1 }, 70 },          /* % busy below which a lower one will do */
    { { &G_INCTIME, &G_INCTIME1 }, 3 },         /* checks in a row before going up */
    { { &G_DECTIME, &G_DECTIME1 }, 1 },
    { { &G_INCPOL, &G_INCPOL1 }, 0 },           /* to the clock the load needs, not to the top */
    { { &G_LATPERF, &G_LATPERF1 }, 0 },         /* no full speed for each input or app start */
    { { &G_LATUNPARK, &G_LATUNPARK1 }, 0 },
    { { &G_BOOSTMODE, NULL }, 3 },              /* efficient */
    { { &G_AUTOWINDOW, NULL }, 100000 },        /* us that the CPU looks back at when it picks clocks by itself */
};

static int own_row(const GUID *g, const ph_ctl *but);

static int calm_set(ph_ctl *c, int32_t on)
{
    GUID act;
    if (on) {
        for (int i = 0; i < PH_ARRAY(calm); i++)
            for (int j = 0; j < 2; j++)     /* a setting this Windows does not have is left out */
                if (calm[i].g[j] && !own_row(calm[i].g[j], c)) write_ex(SUBP, calm[i].g[j], calm[i].v, calm[i].v, c);
        return 0;
    }
    LK();
    int has = active_scheme(&act) == 0;
    for (int i = 0; i < ntt; i++) if (tt[i].owner == c) restore_touch(&tt[i], has ? &act : NULL);
    journal_sync();
    if (pending) arm_commit();
    UL();
    return 0;
}

static int calm_get(ph_ctl *c, int32_t *out) { *out = c->active && c->val; return 0; }

static int calm_sub(const ph_ctl *c, wchar_t *b, int n)
{
    lstrcpynW(b, L"Clocks go up late and come down early", n);
    return TONE_DIM;
}

static const wchar_t *const devidle_ch[] = { L"Stay ready", L"Save power", NULL };
static const wchar_t *const net_ch[] = { L"Off", L"On", L"Windows decides", NULL };
static const wchar_t *const timer_ch[] = { L"Off", L"On", L"Important only", NULL };
static const wchar_t *const usb3_ch[] = { L"Off", L"A little", L"Moderate", L"Maximum", NULL };
static const wchar_t *const aspm_ch[] = { L"Off", L"Moderate", L"Maximum", NULL };
static const wchar_t *const boost_ch[] = {
    L"Off", L"On", L"Aggressive", L"Efficient", L"Efficient, faster",
    L"Above base only", L"Efficient above base", NULL
};
static const wchar_t *const sched_ch[] = {
    L"All cores", L"P-cores only", L"Prefer P-cores", L"E-cores only", L"Prefer E-cores",
    L"Automatic", NULL
};
static const wchar_t *const mode_ch[] = { L"Best efficiency", L"Balanced", L"Best performance", NULL };

/* Default: Windows' own value again at once, or what another row sets the same value to (the
   EPP of all cores after that of the P-cores, the unparked minimum after the core count) */
void wp_release(ph_ctl *c)
{
    LK();
    restore_deactivated();
    if (pending) arm_commit();
    UL();
    reapply_shared(c);
}

#define OPT   (CF_OPTIONAL | CF_PROFILE)
#define OPTA  (CF_OPTIONAL | CF_PROFILE | CF_AUTOTDP)
#define ADV   (CF_OPTIONAL | CF_ADVANCED)
#define SL(k, l, pg, o, fl, lo, hi, st, dflt, u, f, m, a) \
    { .key = k, .label = l, .type = CT_SLIDER, .page = pg, .order = o, .flags = fl, .min = lo, .max = hi, \
      .step = st, .def = dflt, .unit = u, .fmt = f, .get = gen_get, .set = gen_set, .release = wp_release, .ctx = &m, .arg = a }
#define CH(k, l, pg, o, fl, ch, dflt, m, a) \
    { .key = k, .label = l, .type = CT_CHOICE, .page = pg, .order = o, .flags = fl, .choices = ch, .def = dflt, \
      .get = gen_get, .set = gen_set, .release = wp_release, .ctx = &m, .arg = a }
#define TG(k, l, pg, o, fl, dflt, m, a) \
    { .key = k, .label = l, .type = CT_TOGGLE, .page = pg, .order = o, .flags = fl, .def = dflt, \
      .fmt = fmt_onoff, .get = gen_get, .set = gen_set, .release = wp_release, .ctx = &m, .arg = a }
#define HD(l, pg, o, fl, a) { .key = NULL, .label = l, .type = CT_HEADER, .page = pg, .order = o, .flags = fl, .arg = a }
#define SLEEP (CF_OPTIONAL | CF_PROFILE)      /* and all_games, where they are registered */
#define CO(k, l, o, w, a) \
    { .key = k, .label = l, .type = CT_SLIDER, .page = PG_QUICK, .order = o, .flags = OPTA, .min = 1, .max = 1, \
      .step = 1, .def = 1, .fmt = fmt_cores, .get = cores_get, .set = cores_set, .release = wp_release, .ctx = &w, .arg = a }

static ph_ctl ctls[] = {
    SL("power.epp", L"Energy preference (EPP)", PG_QUICK, 50, OPTA, 0, 100, 5, 33, L"%", fmt_pct, M_EPP, A_EPP),
    /* cores Windows may keep unparked (CPMAXCORES), per kind of core */
    CO("cpu.cores_p", L"P-cores", 55, W_CORES1, A_HYB),
    CO("cpu.cores_e", L"E-cores", 56, W_CORES0, A_HYB),
    CO("cpu.cores", L"Cores", 55, W_CORES0, A_FLAT),
    CH("power.boost", L"Boost mode", PG_QUICK, 70, OPT, boost_ch, 2, M_BOOST, 0),
    { .key = "power.mode", .label = L"Power mode", .type = CT_CHOICE, .page = PG_QUICK, .order = 80, .flags = OPT,
      .choices = mode_ch, .def = 1, .get = mode_get, .set = mode_set, .release = wp_release, .arg = A_OV },

    SL("cpu.freqcap", L"CPU max clock (Windows)", PG_CPU, 302, OPTA, 0, 6000, 100, 0, L"MHz", fmt_mhz, M_FREQ0, 0),
    SL("cpu.freqcap_p", L"P-core max clock", PG_CPU, 301, OPTA, 0, 6000, 100, 0, L"MHz", fmt_mhz, M_FREQ1, A_HYB),

    HD(L"Windows core control", PG_CPU, 300, 0, 0),
    SL("cpu.epp_p", L"P-core EPP", PG_CPU, 303, OPTA, 0, 100, 5, 33, L"%", fmt_pct, M_EPP1, A_HYB | A_EPP),
    SL("cpu.epp_e", L"E-core EPP", PG_CPU, 304, OPTA, 0, 100, 5, 33, L"%", fmt_pct, M_EPP0, A_HYB | A_EPP),

    HD(L"Core parking", PG_CPU, 310, 0, 0),
    SL("cpu.parkmin_p", L"P-cores kept awake", PG_CPU, 312, OPTA | CF_ADVANCED, 0, 100, 5, 0, L"%", fmt_pct, M_CPMIN1, A_HYB),
    SL("cpu.parkmin", L"Cores kept awake", PG_CPU, 314, OPTA | CF_ADVANCED, 0, 100, 5, 0, L"%", fmt_pct, M_CPMIN0, 0),

    HD(L"Hybrid scheduling", PG_CPU, 320, 0, A_HYB),
    CH("cpu.sched", L"Cores for long tasks", PG_CPU, 321, OPT | CF_ADVANCED, sched_ch, 5, M_SCHED, A_HYB),
    CH("cpu.shortsched", L"Cores for short tasks", PG_CPU, 322, OPT | CF_ADVANCED, sched_ch, 5, M_SHORT, A_HYB),
    SL("cpu.heteropol", L"P- or E-core rules", PG_CPU, 323, ADV, 0, 4, 1, 0, NULL, NULL, M_HPOL, A_HYB),
    SL("cpu.het_up", L"P-core wake delay", PG_CPU, 324, ADV, 1, 100, 1, 3, NULL, fmt_checks, M_HINC, A_HYB),
    SL("cpu.het_down", L"P-core sleep delay", PG_CPU, 325, ADV, 1, 100, 1, 3, NULL, fmt_checks, M_HDEC, A_HYB),
    SL("cpu.het_pinit", L"P-core start speed", PG_CPU, 326, ADV, 0, 100, 5, 100, L"%", fmt_pct, M_HC1, A_HYB),
    SL("cpu.het_efloor", L"E-core lowest speed", PG_CPU, 327, ADV, 0, 100, 5, 0, L"%", fmt_pct, M_HC0, A_HYB),

    /* the first section of the System page */
    HD(L"Power", PG_SYSTEM, 10, CF_SECTION, 0),
    { .key = "power.plan", .label = L"Power plan", .type = CT_CHOICE, .page = PG_SYSTEM, .order = 11, .flags = OPT, .choices = plan_ch,
      .get = plan_get, .set = plan_set, .sub = plan_sub, .release = wp_release, .by_name = 1 },
    SL("power.minstate", L"Min processor state", PG_SYSTEM, 11, OPT, 0, 100, 5, 5, L"%", fmt_pct, M_THRMIN, 0),
    SL("power.maxstate", L"Max processor state", PG_SYSTEM, 12, OPT, 0, 100, 5, 100, L"%", fmt_pct, M_THRMAX, 0),

    { .key = "power.calm", .label = L"Calm CPU", .type = CT_TOGGLE, .page = PG_SYSTEM, .order = 12, .flags = OPT, .fmt = fmt_onoff,
      .get = calm_get, .set = calm_set, .sub = calm_sub, .release = wp_release },

    /* on the Sleep page, with the rows of sleep.c and wake.c */
    SL("power.hibernate", L"Hibernate after sleeping", PG_SLEEP, SO_WHILE + 1, SLEEP, 0, 43200, 900, 0, NULL, fmt_hiber, M_HIBER, A_TWO),
    SL("power.budget", L"Hibernate after battery loss", PG_SLEEP, SO_WHILE + 2, SLEEP, 0, 50, 1, 5, L"%", fmt_pct, M_BUDGET, A_OLD | A_TWO),
    CH("power.sleepnet", L"Network while asleep", PG_SLEEP, SO_WHILE + 3, SLEEP, net_ch, 1, M_SBNET, A_TWO | A_AOAC),
    CH("sleep.usb3", L"USB 3 power saving", PG_SLEEP, SO_WHILE + 5, SLEEP, usb3_ch, 2, M_USB3, A_TWO),
    TG("sleep.aggr", L"Save harder without a network", PG_SLEEP, SO_WHILE + 6, SLEEP | CF_ADVANCED, 0, M_QUIET, A_TWO | A_AOAC),
    CH("power.waketimer", L"Timers that wake the PC", PG_SLEEP, SO_WAKE + 2, SLEEP, timer_ch, 1, M_WAKET, A_TWO),
    SL("power.unattend", L"Sleep again if it woke by itself", PG_SLEEP, SO_OTHER + 1, SLEEP, 60, 1800, 60, 120, NULL, fmt_after, M_UNATT, A_TWO),
    TG("sleep.hybrid", L"Also save to disk when sleeping", PG_SLEEP, SO_OTHER + 2, SLEEP, 1, M_HYBRID, A_TWO | A_S3),

    HD(L"Devices", PG_SYSTEM, 18, 0, 0),
    CH("power.aspm", L"PCIe power saving", PG_SYSTEM, 19, OPT, aspm_ch, 1, M_ASPM, 0),
    CH("power.devidle", L"Idle devices", PG_SYSTEM, 19, OPT | CF_ADVANCED, devidle_ch, 0, M_DEVIDLE, 0),
    SL("power.nvmeidle", L"SSD idle after", PG_SYSTEM, 19, ADV, 0, 2000, 50, 100, NULL, fmt_ms, M_NVMEIDLE, 0),
    SL("power.nvmelat", L"SSD may take to wake", PG_SYSTEM, 19, ADV, 0, 500, 5, 50, NULL, fmt_ms, M_NVMELAT, 0),
    SL("power.nvmeidle2", L"SSD deep idle after", PG_SYSTEM, 19, ADV, 0, 10000, 250, 2000, NULL, fmt_ms, M_NVMEIDLE2, 0),
    SL("power.nvmelat2", L"SSD deep wake may take", PG_SYSTEM, 19, ADV, 0, 1000, 10, 100, NULL, fmt_ms, M_NVMELAT2, 0),
    SL("power.diskmax", L"SSD power limit", PG_SYSTEM, 19, OPT | CF_ADVANCED, 10, 100, 10, 100, L"%", fmt_pct, M_DISKMAX, 0),

    HD(L"Processor tuning", PG_SYSTEM, 20, CF_ADVANCED, 0),
    TG("power.autonomous", L"Autonomous mode", PG_SYSTEM, 21, ADV, 1, M_AUTO, 0),
    SL("power.autowindow", L"Autonomous window", PG_SYSTEM, 22, ADV, 0, 100000, 1000, 0, NULL, fmt_us, M_AWIN, 0),
    TG("power.dutycycle", L"Duty cycling", PG_SYSTEM, 23, ADV, 1, M_DUTY, 0),
    SL("power.boostpol", L"Boost policy", PG_SYSTEM, 24, ADV, 0, 100, 5, 60, L"%", fmt_pct, M_BOOSTPOL, 0),
    SL("power.lathint_perf", L"Latency hint perf", PG_SYSTEM, 25, ADV, 0, 100, 5, 99, L"%", fmt_pct, M_LATP, 0),
    SL("power.lathint_unpark", L"Latency hint unpark", PG_SYSTEM, 26, ADV, 0, 100, 5, 100, L"%", fmt_pct, M_LATU, 0),
    SL("power.perfcheck", L"Perf check interval", PG_SYSTEM, 27, ADV, 5, 100, 5, 30, NULL, fmt_ms, M_PCHK, 0),
};

static ph_clk winclk;

/* another row that is set has this processor setting */
static int own_row(const GUID *g, const ph_ctl *but)
{
    for (int i = 0; i < PH_ARRAY(ctls); i++) {
        const ph_ctl *k = &ctls[i];
        const GUID *const *h = k->ctx;
        if (k != but && h && k->active && !(k->flags & CF_HIDDEN) && (h[0] == g || h[1] == g)) return 1;
    }
    return 0;
}

/* Twice in a row, a minute apart: Windows' short profile for an app that starts is no answer */
void wp_epp_seen(int pct)
{
    static int times, asked;
    DWORD a, b;
    if (read_now(&G_PERFEPP, &a)) return;
    if (g_plat.hybrid && !read_now(&G_PERFEPP1, &b) && b < a) a = b;
    times = pct + 8 < (int)a ? times + 1 : 0;
    if (times == 1) return;
    if (times == 2) ph_log("winpower: the cores have EPP %d, the plan has %lu", pct, (unsigned long)a);
    InterlockedExchange(&seen_epp, pct);
    for (int i = 0; i < PH_ARRAY(ctls); i++) {
        ph_ctl *c = &ctls[i];
        if (c->ctx != &M_EPP && c->ctx != &M_EPP0 && c->ctx != &M_EPP1) continue;
        if (times && !c->sub) c->sub = sub_epp;
        else if (!times && c->sub == sub_epp) c->sub = NULL;
    }
    if (times && !asked++) ph_game_mode_epp(mode_epp);
}

/* ---------- less drain while asleep ----------
   What one switch on the Sleep page sets, in this plan, as if it were set by rows; a row that the user has
   set himself comes first, for either power source. Values that are lower already stay. */

static const struct { const wpm *m; uint8_t dc_only, low, need; DWORD v; } stby[] = {
    { &M_HIBER, 1, 1, PC_HIBER, 3600 },         /* an hour asleep costs 2 % at most; then nothing */
    { &M_SBNET, 0, 0, PC_MODERN, 0 },           /* programs of the user's do not run in it anyway */
    { &M_QUIET, 0, 0, PC_MODERN, 1 },
    { &M_WAKET, 0, 0, 0, 0 },
    { &M_UNATT, 0, 1, 0, 60 },
    { &M_USB3, 1, 0, 0, 3 },                    /* on the charger a dock may hang on it */
    { &M_HYBRID, 1, 0, PC_S3, 0 },
};
static ph_ctl *stby_row;

int wp_standby(ph_ctl *owner, int on)
{
    GUID act;
    int caps = ph_sleep_caps();
    stby_row = on ? owner : NULL;
    LK();
    int has = active_scheme(&act) == 0;
    for (int i = 0; on && has && i < PH_ARRAY(stby); i++) {
        const wpm *m = stby[i].m;
        DWORD ac, dc;
        int used = 0;
        for (int k = 0; k < PH_ARRAY(ctls); k++) used |= ctls[k].ctx == m && (ctls[k].active || ctls[k].dc);
        if (used || (stby[i].need && !(caps >= 0 && caps & stby[i].need)) || read_pair(&act, m->sub, m->g0, &ac, &dc)) continue;
        if (!stby[i].dc_only && !(stby[i].low && ac && ac < stby[i].v)) ac = stby[i].v;
        if (!(stby[i].low && dc && dc < stby[i].v)) dc = stby[i].v;
        write_ex(m->sub, m->g0, ac, dc, owner);
    }
    for (int i = 0; !on && i < ntt; i++) if (tt[i].owner == owner) restore_touch(&tt[i], has ? &act : NULL);
    journal_sync();
    if (pending) arm_commit();
    UL();
    return 0;
}

static ph_ctl *calm_row(void)
{
    ph_ctl *c = ctls;
    while (c->set != calm_set) c++;
    return c;
}

/* AutoTDP wants the clocks where it put them. Windows raises every core on a hint such as an
   input or an app that starts, which these settings size. The third one is an EPP, where 0 would
   ask for the most speed: it gets the one in force, so that a hint changes nothing. */
void wp_latency_hint(int off)
{
    static const GUID *const g[] = { &G_LATPERF, &G_LATPERF1, &G_LATUNPARK, &G_LATUNPARK1 };
    if (off == hint_off) return;
    hint_off = off;
    for (int i = 0; i < PH_ARRAY(g); i++) {
        if (own_row(g[i], NULL)) continue;
        if (off) wp_write_both(SUBP, g[i], 0);
        else restore_setting(g[i]);
    }
    for (int i = 0; i < 2; i++) {
        const GUID *h = i ? &G_LATEPP1 : &G_LATEPP;
        DWORD v;
        if (!off) restore_setting(h);
        else if (!read_now(i ? &G_PERFEPP1 : &G_PERFEPP, &v)) wp_write_both(SUBP, h, v);
    }
    ph_ctl *c = calm_row();
    if (!off && c->active && c->val) calm_set(c, 1);
}

/* Another plan or power mode is active. The rows' values go back to what they were where they
   are not used any more, and are written where they count now. What AutoTDP holds in the old
   plan it puts back itself (plan_check) to what it found there, so the last of it goes a little later. */
int wp_moved(void)
{
    static uint64_t moved;
    static GUID seen, seen_m[2];
    GUID act, m[2] = { OV_BALANCED, OV_BALANCED };
    ph_ctl *todo[PH_ARRAY(ctls) + 4];
    int n = 0, later = 0;
    LK();
    if (active_scheme(&act)) { UL(); return 0; }
    int nm = modes(m), other = !IsEqualGUID(&act, &seen);
    if (other) moved = ph_ms();
    int ripe = ph_ms() - moved >= 3500;
    if (nm < 2) m[1] = OV_BALANCED;
    if (!nm) m[0] = OV_BALANCED;
    /* Windows also calls after each write of ours: then there is nothing to do, or it would go on for ever */
    other |= memcmp(m, seen_m, sizeof m) != 0;
    seen = act;
    memcpy(seen_m, m, sizeof m);
    for (int i = 0; i < ntt; i++) {
        wtouch *t = &tt[i];
        ph_ctl *o = t->owner;
        int mode = is_mode(&t->r.scheme), here = IsEqualGUID(&t->r.scheme, &act), held = !o || autotdp_owns(o);
        for (int k = 0; k < nm; k++) here |= IsEqualGUID(&t->r.scheme, &m[k]);
        if (other && o && !held && !deactivated(o)) {
            int k = 0;
            while (k < n && todo[k] != o) k++;
            if (k == n && n < PH_ARRAY(todo)) todo[n++] = o;
        }
        if (here || !t->mod) continue;
        if (held && !mode && autotdp_running() && !ripe) { later = 1; continue; }
        restore_touch(t, &act);
    }
    /* a new mode has values of its own: what AutoTDP has set in the plan goes there too */
    for (int i = 0, k = ntt; other && nm && i < k; i++) {
        jrec r = tt[i].r;
        DWORD ac, dc;
        if (tt[i].mod && !tt[i].owner && IsEqualGUID(&r.scheme, &act) && !read_pair(&act, &r.sub, &r.set, &ac, &dc))
            write_ex(&r.sub, &r.set, ac, dc, NULL);
    }
    journal_sync();
    UL();
    for (int i = 0; i < n; i++) {
        if (todo[i]->two_src) wp_sources(todo[i]);
        else todo[i]->set(todo[i], todo[i]->val);
    }
    /* the CPU max clock where it works through the frequency caps */
    ph_ctl *x = ph_ctl_find("auto.cpumax"), *cap = ph_ctl_find("cpu.freqcap");
    if (other && cap && x && x->active && x->val > 0 && ph_cpu_clk() == &winclk && !autotdp_owns(x)) reapply_shared(cap);
    if (other && hint_off) { hint_off = 0; wp_latency_hint(1); }
    LK();
    if (pending) arm_commit();
    UL();
    return later;
}

static void reapply_shared(const ph_ctl *c)
{
    const GUID *hit[8], *const *g = c->ctx;     /* wpm and wcores both start with two settings */
    int n = 0;
    if (!g) return;
    hit[n++] = g[0];
    hit[n++] = g[1];
    /* the CPU max clock may work through both frequency caps (freq_low) */
    ph_ctl *x = g[0] == &G_FREQMAX || g[0] == &G_FREQMAX1 ? ph_ctl_find("auto.cpumax") : NULL;
    if (x && x->active && x->val > 0 && ph_cpu_clk() == &winclk && !autotdp_owns(x) && !x->set(x, x->val)) {
        hit[n++] = &G_FREQMAX;
        hit[n++] = &G_FREQMAX1;
    }
    /* in the order ph_apply_all has them: a row that is set again can cover a later one */
    for (int i = 0; i < PH_ARRAY(ctls); i++) {
        ph_ctl *k = &ctls[i];
        int m = 0;
        g = k->ctx;
        if (!k->active || !g || (k->flags & CF_HIDDEN) || autotdp_owns(k)) continue;
        for (int j = 0; j < n; j++) m |= hit[j] && (hit[j] == g[0] || hit[j] == g[1]);
        if (!m) continue;
        k->set(k, k->val);
        if (n + 2 <= PH_ARRAY(hit)) { hit[n++] = g[0]; hit[n++] = g[1]; }
    }
    if (calm_row()->active && calm_row()->val) calm_set(calm_row(), 1);
    if (stby_row && stby_row->active) wp_standby(stby_row, 1);
}

/* ---------- Windows frequency cap clock domain ---------- */

static int cpu_max_mhz(void)
{
    uint32_t r[4];
    DWORD base = 0;
    cpuidex(0, 0, r);
    if (g_plat.vendor == VENDOR_INTEL && r[0] >= 0x16) {
        cpuidex(0x16, 0, r);
        if ((r[1] & 0xFFFF) >= 800) return (int)(r[1] & 0xFFFF);
        base = r[0] & 0xFFFF;
    }
    if (!base) reg_get_dword(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", &base);
    int est = (int)base * 16 / 10;
    if (est < 5100) est = 5100;
    if (est > 6000) est = 6000;
    return (est + 99) / 100 * 100;
}

/* Where the CPU max clock on Quick works through these caps, it and the row of a kind of core set
   the same thing: the lower one counts, whichever came last. v is one of them, the other is looked
   up here. AutoTDP stays under the row of each kind of core; Test clocks has both put aside. */
static DWORD freq_low(const GUID *g, DWORD v, int quick)
{
    if (testclk_running() || (!quick && autotdp_running())) return v;
    ph_ctl *x = quick ? NULL : ph_ctl_find("auto.cpumax");
    for (int i = 0; quick && i < PH_ARRAY(ctls) && !x; i++) if (ctls[i].ctx == (g == &G_FREQMAX ? &M_FREQ0 : &M_FREQ1)) x = &ctls[i];
    if (!x || !x->active || x->val <= 0 || (x->flags & CF_HIDDEN) || (!quick && ph_cpu_clk() != &winclk)) return v;
    return v && v < (DWORD)x->val ? v : (DWORD)x->val;
}

static int clk_set_max(ph_clk *d, int mhz)
{
    (void)d;
    DWORD v = mhz > 0 ? (DWORD)mhz : 0, e = freq_low(&G_FREQMAX, v, 1), p = freq_low(&G_FREQMAX1, v, 1);
    return wp_write_both(SUBP, &G_FREQMAX, e) | wp_write_both(SUBP, &G_FREQMAX1, p) ? -1 : 0;
}

/* in every plan that was active meanwhile; what a row of its own set there stays */
static void restore_setting(const GUID *set)
{
    GUID act;
    LK();
    int has = active_scheme(&act) == 0;
    for (int i = 0; i < ntt; i++) {
        wtouch *t = &tt[i];
        if (IsEqualGUID(&t->r.set, set) && !(t->owner && t->owner->active)) restore_touch(t, has ? &act : NULL);
    }
    journal_sync();
    if (pending) arm_commit();
    UL();
}

static int clk_reset(ph_clk *d)
{
    (void)d;
    for (int i = 0; i < PH_ARRAY(ctls); i++) {
        ph_ctl *c = &ctls[i];
        const wpm *m = c->ctx;
        if (m != &M_FREQ0 && m != &M_FREQ1) continue;
        restore_setting(m->g0);
        if (c->active && !(c->flags & CF_HIDDEN)) gen_set(c, c->val);
    }
    return 0;
}

static int clk_util(ph_clk *d, int *pct)
{
    (void)d;
    static ULONGLONG li, lk, lu;
    FILETIME fi, fk, fu;
    if (!GetSystemTimes(&fi, &fk, &fu)) return -1;
    ULONGLONG i = ((ULONGLONG)fi.dwHighDateTime << 32) | fi.dwLowDateTime;
    ULONGLONG k = ((ULONGLONG)fk.dwHighDateTime << 32) | fk.dwLowDateTime;
    ULONGLONG u = ((ULONGLONG)fu.dwHighDateTime << 32) | fu.dwLowDateTime;
    ULONGLONG tot = (k - lk) + (u - lu), idle = i - li;
    int first = !lk;
    li = i; lk = k; lu = u;
    if (first || !tot) return -1;
    *pct = idle >= tot ? 0 : (int)((tot - idle) * 100 / tot);
    return 0;
}

static ph_clk winclk = {
    .name = L"Windows frequency cap",
    .min_mhz = 400, .max_mhz = 5100, .step_mhz = 100,
    .set_max = clk_set_max,
    .reset = clk_reset,
    .util = clk_util,
    .prio = 10, .costly = 1,
};

/* ---------- backend ---------- */

static int count_choices(const wchar_t *const *ch)
{
    int n = 0;
    while (ch && ch[n]) n++;
    return n;
}

/* Up to 1.5.0 the journal was under HKCU, where any program can write: taken over once, and
   only settings of this page within their range. */
static int known(const jrec *r)
{
    DWORD m = r->ac > r->dc ? r->ac : r->dc;
    if (IsEqualGUID(&r->sub, &GUID_SUB_IGFX_)) return m <= 2;
    for (int i = 0; i < PH_ARRAY(ctls) && IsEqualGUID(&r->sub, SUBP); i++) {
        const ph_ctl *c = &ctls[i];
        const GUID *const *g = c->ctx;
        if (!g || (!IsEqualGUID(&r->set, g[0]) && !(g[1] && IsEqualGUID(&r->set, g[1])))) continue;
        if (c->type == CT_CHOICE) return m < (DWORD)count_choices(c->choices);
        return m <= (c->type == CT_TOGGLE ? 1u : c->set == cores_set || (c->unit && c->unit[0] == L'%') ? 100u : 1270000000u);
    }
    return 0;
}

static int take_over(jrec *r)
{
    static const wchar_t *const old = L"Software\\PhawxON";
    BYTE b[MAX_TOUCH * offsetof(jrec, now_ac)];         /* it had no `now` */
    DWORD sz = sizeof b, g = sizeof ov.orig[0], n = 0;
    if (cfg_get_int("global", "app.hklm", 0)) return 0;
    cfg_set_int("global", "app.hklm", 1);
    if (RegGetValueW(HKEY_CURRENT_USER, old, JVAL, RRF_RT_REG_BINARY, NULL, b, &sz) == ERROR_SUCCESS)
        for (DWORD i = 0; i < sz / offsetof(jrec, now_ac); i++) {
            memcpy(&r[n], b + i * offsetof(jrec, now_ac), offsetof(jrec, now_ac));
            r[n].now_ac = r[n].now_dc = ANY;
            if (known(&r[n])) n++;
        }
    if (RegGetValueW(HKEY_CURRENT_USER, old, JOV, RRF_RT_REG_BINARY, NULL, &ov.orig[!g_plat.on_ac], &g) == ERROR_SUCCESS)
        for (int i = 0; i < PH_ARRAY(ov_list); i++)
            if (IsEqualGUID(&ov.orig[!g_plat.on_ac], ov_list[i]) && !ov_get(!g_plat.on_ac, &ov.now[!g_plat.on_ac]))
                ov.mod = 1u << !g_plat.on_ac;
    reg_del_value(HKEY_CURRENT_USER, old, JVAL);
    reg_del_value(HKEY_CURRENT_USER, old, JOV);
    RegDeleteKeyW(HKEY_CURRENT_USER, old);      /* nothing else was ever in it */
    return (int)n;
}

static void journal_recover(void)
{
    jrec r[MAX_TOUCH];
    GUID act;
    int has = active_scheme(&act) == 0, hit = 0;
    int n = jr_get(JR_ANY, JVAL, r, sizeof r) / (int)sizeof r[0];
    if (jr_get(JR_ANY, JOV, &ov, sizeof ov) != sizeof ov) ov.mod = 0;
    pl_mod = jr_get(JR_ANY, JPL, &pl, sizeof pl) == sizeof pl;
    if (!n && !ov.mod && !pl_mod) n = take_over(r);
    for (int i = 0; i < n; i++) {
        DWORD ac, dc;
        /* a value that somebody else has changed since is theirs */
        if (read_pair(&r[i].scheme, &r[i].sub, &r[i].set, &ac, &dc)) continue;
        write_pair(&r[i].scheme, &r[i].sub, &r[i].set, r[i].now_ac == ANY || ac == r[i].now_ac ? r[i].ac : ac,
                   r[i].now_dc == ANY || dc == r[i].now_dc ? r[i].dc : dc);
        if ((has && IsEqualGUID(&r[i].scheme, &act)) || is_mode(&r[i].scheme)) hit = 1;
    }
    if (n) ph_log("winpower: restored %d settings left by an unclean exit", n);
    for (int i = 0; i < 2; i++) if (ov_theirs(i)) ov.mod &= ~(1u << i);
    ov_back();
    if (!plan_back() && hit) PowerSetActiveScheme(NULL, &act);
    jdirty = 1;
    journal_sync();
}

/* 1.3 and before had "max unparked" in percent on the CPU page; it is now a count
   of cores on the Quick page. A saved global value is carried over once. */
static void migrate(const char *old, const char *key, int cls)
{
    int p = cfg_get_int("global", old, -1);
    if (p < 0) return;
    cfg_set_str("global", old, NULL);
    ph_ctl *c = ph_ctl_find(key);
    int n = class_cores(cls);
    if (!c || c->active || (c->flags & CF_HIDDEN) || p > 100 || n < 2) return;
    c->val = PH_CLAMP((p * n + 99) / 100, 1, n);
    c->active = 1;
}

void wp_cfg_loaded(void)
{
    migrate("cpu.parkmax_p", "cpu.cores_p", 1);
    migrate("cpu.parkmax", g_plat.hybrid ? "cpu.cores_e" : "cpu.cores", 0);
}

/* ---------- another plan or power mode ---------- */

typedef ULONG (CALLBACK *plan_cb)(PVOID, ULONG, PVOID);
typedef struct { plan_cb fn; PVOID ctx; } subscriber;       /* DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS */
typedef DWORD (WINAPI *notify_fn)(LPCGUID, DWORD, HANDLE, PHPOWERNOTIFY);
typedef DWORD (WINAPI *unnotify_fn)(HPOWERNOTIFY);
typedef void (WINAPI *mode_cb)(int, PVOID);
typedef HRESULT (WINAPI *mode_fn)(ULONG, mode_cb, PVOID, PVOID *);
typedef HRESULT (WINAPI *unmode_fn)(PVOID);

static ULONG CALLBACK on_plan(PVOID ctx, ULONG type, PVOID set) { ph_watch_plan(); return 0; }
static void WINAPI on_mode(int mode, PVOID ctx) { ph_watch_plan(); }

/* Windows calls when it happens: nothing to look at in between */
static void listen(int on)
{
    static HPOWERNOTIFY h;
    static PVOID hm;
    static subscriber p = { on_plan, NULL };
    HMODULE m = GetModuleHandleW(L"powrprof.dll");
    if (on) {
        notify_fn f = (notify_fn)(void *)GetProcAddress(m, "PowerSettingRegisterNotification");
        mode_fn g = (mode_fn)(void *)GetProcAddress(m, "PowerRegisterForEffectivePowerModeNotifications");
        if (f && !h && f(&G_PLAN, 2, &p, &h) != ERROR_SUCCESS) h = NULL;        /* DEVICE_NOTIFY_CALLBACK */
        if (g && !hm && g(1, on_mode, NULL, &hm)) hm = NULL;                    /* EFFECTIVE_POWER_MODE_V1 */
        return;
    }
    unnotify_fn f = (unnotify_fn)(void *)GetProcAddress(m, "PowerSettingUnregisterNotification");
    unmode_fn g = (unmode_fn)(void *)GetProcAddress(m, "PowerUnregisterFromEffectivePowerModeNotifications");
    if (f && h) f(h);
    if (g && hm) g(hm);
    h = NULL;
    hm = NULL;
}

static int wp_init(void)
{
    GUID sch;
    resolve_ov();
    journal_recover();
    if (active_scheme(&sch)) return -1;
    int maxmhz = cpu_max_mhz();
    int hyb = g_plat.hybrid, caps = ph_sleep_caps();
    plans_list();

    if (hyb) {
        for (int i = 0; i < PH_ARRAY(ctls); i++) {
            if (ctls[i].ctx == &M_FREQ0) ctls[i].label = L"E-core max clock";
            if (ctls[i].ctx == &M_CPMIN0) ctls[i].label = L"E-cores kept awake";
        }
    }
    for (int i = 0; i < PH_ARRAY(ctls); i++) {
        ph_ctl *c = &ctls[i];
        int hide = 0;
        if ((c->arg & A_HYB) && !hyb) hide = 1;
        if ((c->arg & A_FLAT) && hyb) hide = 1;
        if (c->get == cores_get) {
            c->max = class_cores(((const wcores *)c->ctx)->cls);
            if (c->max < 2) hide = 1;       /* one core: nothing to choose */
        }
        c->two_src = (c->arg & A_TWO) != 0;
        if ((c->arg & A_EPP) && !g_plat.epp) hide = 1;
        if ((c->arg & A_OLD) && ph_win_build() >= 26100) hide = 1;
        if (c->arg & A_OV) {
            ov_ctl = c;
            if (!p_set_ov && !p_set_src[0]) hide = 1;
        }
        if (c->set == plan_set) { pl_ctl = c; c->max = nplans - 1; }
        if (c->ctx == &M_FREQ0 || c->ctx == &M_FREQ1) c->max = maxmhz;
        /* a PC goes to sleep the same way whatever ran before */
        c->all_games = c->two_src;
        if (caps >= 0 && ((c->arg & A_AOAC && !(caps & PC_MODERN)) || (c->arg & A_S3 && !(caps & PC_S3)))) hide = 1;
        if (c->ctx == &M_HIBER) c->sub = sub_hiber;
        if (c->ctx == &M_USB3) c->sub = sub_usb3;
        if (c->ctx == &M_QUIET) c->sub = sub_quiet;
        if (!hide && c->type != CT_HEADER) {
            int32_t v;
            if (c->get(c, &v)) hide = 1;
            else {
                int hi = c->type == CT_CHOICE ? count_choices(c->choices) - 1 : c->type == CT_TOGGLE ? 1 : c->max;
                int lo = c->type == CT_SLIDER ? c->min : 0;
                c->def = PH_CLAMP(v, lo, hi);
            }
        }
        if (hide) c->flags |= CF_HIDDEN;
    }
    ph_register_ctls(ctls, PH_ARRAY(ctls));

    winclk.max_mhz = maxmhz;
    ph_register_cpu_clk(&winclk);
    listen(1);
    return 0;
}

static void wp_tick(void)
{
    int need = 0;
    /* a value for the battery only, from the settings or a profile that was loaded */
    for (int i = 0; i < PH_ARRAY(ctls); i++)
        if (ctls[i].two_src && ctls[i].dc && !(ctls[i].flags & CF_HIDDEN)) wp_sources(&ctls[i]);
    LK();
    for (int i = 0; i < ntt && !need; i++)
        if (tt[i].mod && deactivated(tt[i].owner)) need = 1;
    if ((ov.mod && deactivated(ov_ctl)) || (pl_mod && deactivated(pl_ctl))) need = 1;
    if (need) commit_locked();
    UL();
}

static void wp_shutdown(void)
{
    if (!ph_restoring()) listen(0);
    hint_off = 0;
    if (ctimer && !ph_restoring()) {    /* its callback may be what crashed, or wait for the thread that did */
        SetThreadpoolTimer(ctimer, NULL, 0, 0);
        WaitForThreadpoolTimerCallbacks(ctimer, TRUE);
        CloseThreadpoolTimer(ctimer);
        ctimer = NULL;
    }
    LK();
    armed = 0;
    GUID act;
    int has = active_scheme(&act) == 0;
    for (int i = 0; i < ntt; i++) restore_touch(&tt[i], has ? &act : NULL);
    ov_back();
    if (!plan_back() && pending && has) PowerSetActiveScheme(NULL, &act);
    pending = 0;
    jdirty = 1;
    journal_sync();
    UL();
}

ph_backend bk_winpower = {
    .id = "winpower",
    .name = L"Windows power",
    .kind = BK_POWER,
    .init = wp_init,
    .shutdown = wp_shutdown,
    .tick = wp_tick,
};
