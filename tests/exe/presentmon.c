/* fake PresentMonAPI2.dll. fps comes from state: fps_<pid's exe basename lowercase without .exe> else "fps" (hex
 * numbers!), 0 = no frames. cpu/gpu busy: cpubusy/gpubusy in percent of the frame */
#include "hw.h"
#include <stdint.h>
#define X __declspec(dllexport)
typedef struct {
    int metric, stat;
    uint32_t device, index;
    uint64_t offset, size;
} elem;
typedef struct {
    const char *data;
} str;
typedef struct {
    const void **data;
    size_t size;
} arr;
typedef struct {
    int e, value;
    str *symbol, *a, *b, *c;
} key;
typedef struct {
    int id;
    str *symbol, *desc;
    arr *keys;
} en;
typedef struct {
    int polled, frame, enum_id;
} ti;
typedef struct {
    int id, type, unit, pu;
    ti *t;
    arr *stats, *dev;
} met;
typedef struct {
    arr *metrics, *enums, *devices, *units;
} root;
static str s1 = {"PM_METRIC_CPU_START_QPC"}, s2 = {"PM_METRIC_CPU_BUSY"}, s3 = {"PM_METRIC_GPU_BUSY"},
           s4 = {"PM_STAT_NONE"};
static key k1 = {1, 1, &s1}, k2 = {1, 2, &s2}, k3 = {1, 3, &s3}, k4 = {2, 0, &s4};
static const void *ka[] = {&k1, &k2, &k3}, *kb[] = {&k4};
static arr A1 = {ka, 3}, A2 = {kb, 1};
static en e1 = {1, &s1, &s1, &A1}, e2 = {2, &s1, &s1, &A2};
static const void *ea[] = {&e1, &e2};
static arr EA = {ea, 2};
static ti t1 = {5, 5, 0}, t2 = {0, 0, 0};
static met m1 = {1, 2, 0, 0, &t1}, m2 = {2, 2, 0, 0, &t2}, m3 = {3, 2, 0, 0, &t2};
static const void *ma[] = {&m1, &m2, &m3};
static arr MA = {ma, 3};
static root R = {&MA, &EA};
static LARGE_INTEGER last, qf;
X int pmOpenSession(void **s)
{
    *s = (void *)1;
    return 0;
}
X int pmCloseSession(void *s) { return 0; }
X int pmStartTrackingProcess(void *s, uint32_t p)
{
    hlog("PM track %u", p);
    last.QuadPart = 0;
    return 0;
}
X int pmStopTrackingProcess(void *s, uint32_t p) { return 0; }
X int pmGetIntrospectionRoot(void *s, const root **r)
{
    *r = &R;
    return 0;
}
X int pmFreeIntrospectionRoot(const root *r) { return 0; }
X int pmRegisterFrameQuery(void *s, void **q, elem *e, uint64_t n, uint32_t *bs)
{
    for (uint64_t i = 0; i < n; i++) {
        e[i].offset = i * 8;
        e[i].size = 8;
    }
    *bs = n * 8;
    *q = (void *)1;
    return 0;
}
X int pmFreeFrameQuery(void *q) { return 0; }
X int pmSetEtwFlushPeriod(void *s, uint32_t m) { return 0; }
X int pmConsumeFrames(void *q, uint32_t pid, uint8_t *b, uint32_t *n)
{
    static DWORD t0;
    static unsigned long long fps = 60, cb = 50, gb = 90;
    uint32_t max = *n, k = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!qf.QuadPart) QueryPerformanceFrequency(&qf);
    if (GetTickCount() - t0 > 250) {
        t0 = GetTickCount();
        char p[MAX_PATH] = "", key2[300] = "fps_";
        DWORD c = MAX_PATH;
        HANDLE h = OpenProcess(0x1000, 0, pid);
        if (h) {
            QueryFullProcessImageNameA(h, 0, p, &c);
            CloseHandle(h);
        }
        char *bn = strrchr(p, '\\');
        bn = bn ? bn + 1 : p;
        strlwr(bn);
        char *dot = strrchr(bn, '.');
        if (dot) *dot = 0;
        strcat(key2, bn);
        fps = 0;
        if (!st_get(key2, &fps)) st_get("fps", &fps);
        cb = 50;
        gb = 90;
        st_get("cpubusy", &cb);
        st_get("gpubusy", &gb);
    }
    if (!fps) {
        *n = 0;
        last = now;
        return 0;
    }
    {
        unsigned long long hh = 0;
        if (st_get("hitch", &hh) && hh) {
            st_set("hitch", 0);
            last.QuadPart += qf.QuadPart * (long long)hh / 1000;
            hlog("HITCH %llu ms", hh);
        }
    }
    long long dt = qf.QuadPart / (long long)fps;
    if (!last.QuadPart || now.QuadPart - last.QuadPart > qf.QuadPart) last.QuadPart = now.QuadPart - dt;
    while (k < max && last.QuadPart + dt <= now.QuadPart) {
        last.QuadPart += dt;
        double ft = 1000.0 / fps, c = ft * cb / 100, g = ft * gb / 100;
        memcpy(b + k * 24, &last.QuadPart, 8);
        memcpy(b + k * 24 + 8, &c, 8);
        memcpy(b + k * 24 + 16, &g, 8);
        k++;
    }
    *n = k;
    return 0;
}
