#define COBJMACROS
#include "phawx.h"
#include <emmintrin.h>
#include <d3d11.h>
#include <d3dcompiler.h>

/* Loads for Test clocks: work that is done as fast as the CPU, the memory or the GPU can,
   and a counter that says how much of it is done. Nothing here changes a setting.

   The Direct3D libraries are looked for at run time in System32, and what they load for a
   moment is let go again: Phawx ON holds no graphics device otherwise. */

#define MAX_T 64
#define RSMB  0x52534D42u        /* 'RSMB' */

typedef struct {
    volatile double done;
    char pad[56];                       /* a cache line of its own */
} slot;

static _Alignas(64) slot slots[MAX_T];
static HANDLE th[MAX_T];
static int nth;
static volatile LONG stop;

static HANDLE spawn(LPTHREAD_START_ROUTINE f, int i, int cpu)
{
    HANDLE h = CreateThread(NULL, 0, f, (LPVOID)(intptr_t)i, CREATE_SUSPENDED, NULL);
    if (!h) return NULL;
    SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL);         /* the window with the Stop button comes first */
    if (cpu >= 0 && cpu < 64) SetThreadAffinityMask(h, (DWORD_PTR)1 << cpu);
    ResumeThread(h);
    return h;
}

/* ---------- the cores: arithmetic that never leaves them ---------- */

static DWORD WINAPI core_thread(LPVOID p)
{
    slot *s = &slots[(intptr_t)p];
    __m128d a = _mm_set1_pd(1.0), b = _mm_set1_pd(1.1), c = _mm_set1_pd(1.2), d = _mm_set1_pd(1.3);
    const __m128d m = _mm_set1_pd(0.999999), k = _mm_set1_pd(0.000001);
    uint64_t x = 88172645463325252ull;
    double n = 0;
    while (!stop) {
        for (int i = 0; i < 20000; i++) {
            a = _mm_add_pd(_mm_mul_pd(a, m), k);
            b = _mm_add_pd(_mm_mul_pd(b, m), k);
            c = _mm_add_pd(_mm_mul_pd(c, m), k);
            d = _mm_add_pd(_mm_mul_pd(d, m), k);
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        }
        s->done = n += 1.0;
    }
    /* so that none of it can be left out */
    volatile double sink = _mm_cvtsd_f64(_mm_add_pd(_mm_add_pd(a, b), _mm_add_pd(c, d))) + (double)x;
    (void)sink;
    return 0;
}

/* ---------- memory: large copies, and a walk where each step waits for the one before ---------- */

#define COPY_MB 24
#define WALK_MB 64

static DWORD WINAPI copy_thread(LPVOID p)
{
    slot *s = &slots[(intptr_t)p];
    const SIZE_T half = (SIZE_T)COPY_MB << 19;
    char *m = VirtualAlloc(NULL, half * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!m) return 1;
    memset(m, 1, half * 2);
    double n = 0;
    while (!stop) {
        const SIZE_T block = 1 << 20;
        for (SIZE_T o = 0; o < half && !stop; o += block) {
            const __m128i *f = (const __m128i *)(void *)(m + o);
            __m128i *t = (__m128i *)(void *)(m + half + o);
            for (SIZE_T i = 0; i < block / 64; i++, f += 4, t += 4) {
                _mm_stream_si128(t, _mm_load_si128(f));
                _mm_stream_si128(t + 1, _mm_load_si128(f + 1));
                _mm_stream_si128(t + 2, _mm_load_si128(f + 2));
                _mm_stream_si128(t + 3, _mm_load_si128(f + 3));
            }
            _mm_sfence();
            s->done = n += (double)block * 2;           /* bytes read and written */
        }
    }
    VirtualFree(m, 0, MEM_RELEASE);
    return 0;
}

static DWORD WINAPI walk_thread(LPVOID p)
{
    slot *s = &slots[(intptr_t)p];
    const uint32_t lines = (uint32_t)WALK_MB << 14;     /* of 64 bytes */
    uint32_t *m = VirtualAlloc(NULL, (SIZE_T)lines * 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!m) return 1;
    /* one ring through all lines, in no order a CPU could guess (Sattolo) */
    for (uint32_t i = 0; i < lines; i++) m[i * 16] = i;
    uint64_t x = 88172645463325252ull;
    for (uint32_t i = lines - 1; i > 0; i--) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        uint32_t j = (uint32_t)(x % i), t = m[i * 16];
        m[i * 16] = m[j * 16];
        m[j * 16] = t;
    }
    double n = 0;
    uint32_t at = 0;
    while (!stop) {
        for (int i = 0; i < 20000; i++) at = ((volatile uint32_t *)m)[(SIZE_T)at * 16];
        s->done = n += 20000.0;
    }
    VirtualFree(m, 0, MEM_RELEASE);
    return at == 0xFFFFFFFFu;
}

/* ---------- the GPU: a compute shader that is nothing but arithmetic ---------- */

typedef HRESULT (WINAPI *create_fn)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                    ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *factory_fn)(REFIID, void **);
typedef HRESULT (WINAPI *compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT,
                                     ID3DBlob **, ID3DBlob **);

static const char shader[] =
    "RWBuffer<float> o : register(u0);\n"
    "cbuffer c : register(b0) { uint n; uint3 pad; };\n"
    "[numthreads(64, 1, 1)] void main(uint3 id : SV_DispatchThreadID)\n"
    "{\n"
    "    float4 v = float4(id.x, id.x + 1, id.x + 2, id.x + 3) * 0.001;\n"
    "    for (uint i = 0; i < n; i++) { v = v * 0.999 + v.wxyz * 0.0007; v = v.yzwx * 1.0007 - 0.0003; }\n"
    "    o[id.x & 4095] = v.x + v.y + v.z + v.w;\n"
    "}\n";

enum { INFLIGHT = 4, GROUPS = 256 };

static struct {
    HMODULE dxgi, d3d, comp;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11ComputeShader *cs;
    ID3D11Buffer *buf, *cb;
    ID3D11UnorderedAccessView *uav;
    ID3D11Query *q[INFLIGHT];
} g;

#define DROP(iface, p) do { if (p) { iface##_Release(p); p = NULL; } } while (0)

static void gpu_free(void)
{
    for (int i = 0; i < INFLIGHT; i++) DROP(ID3D11Query, g.q[i]);
    DROP(ID3D11UnorderedAccessView, g.uav);
    DROP(ID3D11Buffer, g.cb);
    DROP(ID3D11Buffer, g.buf);
    DROP(ID3D11ComputeShader, g.cs);
    if (g.ctx) { ID3D11DeviceContext_ClearState(g.ctx); ID3D11DeviceContext_Flush(g.ctx); }
    DROP(ID3D11DeviceContext, g.ctx);
    DROP(ID3D11Device, g.dev);
    if (g.comp) FreeLibrary(g.comp);
    if (g.d3d) FreeLibrary(g.d3d);
    if (g.dxgi) FreeLibrary(g.dxgi);
    ZeroMemory(&g, sizeof g);
}

/* the vendor's adapter: of two, the integrated one has the least memory of its own */
static IDXGIAdapter1 *find_adapter(int vendor, int igpu)
{
    IDXGIFactory1 *f = NULL;
    IDXGIAdapter1 *a, *best = NULL;
    SIZE_T mem = 0;
    factory_fn mk = (factory_fn)(void *)GetProcAddress(g.dxgi, "CreateDXGIFactory1");
    if (!mk || FAILED(mk(&IID_IDXGIFactory1, (void **)&f))) return NULL;
    for (UINT i = 0; IDXGIFactory1_EnumAdapters1(f, i, &a) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (FAILED(IDXGIAdapter1_GetDesc1(a, &d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || (vendor && (int)d.VendorId != vendor) ||
            (best && (igpu ? d.DedicatedVideoMemory >= mem : d.DedicatedVideoMemory <= mem))) {
            IDXGIAdapter1_Release(a);
            continue;
        }
        if (best) IDXGIAdapter1_Release(best);
        best = a;
        mem = d.DedicatedVideoMemory;
    }
    IDXGIFactory1_Release(f);
    return best;
}

static int gpu_set_n(UINT n)
{
    UINT v[4] = { n };
    ID3D11DeviceContext_UpdateSubresource(g.ctx, (ID3D11Resource *)g.cb, 0, NULL, v, 0, 0);
    return 0;
}

static void gpu_kick(int i)
{
    ID3D11DeviceContext_Dispatch(g.ctx, GROUPS, 1, 1);
    ID3D11DeviceContext_End(g.ctx, (ID3D11Asynchronous *)g.q[i]);
    ID3D11DeviceContext_Flush(g.ctx);
}

/* 1 done, 0 not yet, -1 the device is lost */
static int gpu_done(int i)
{
    BOOL b = FALSE;
    HRESULT r = ID3D11DeviceContext_GetData(g.ctx, (ID3D11Asynchronous *)g.q[i], &b, sizeof b, 0);
    return FAILED(r) ? -1 : r == S_OK && b;
}

static int gpu_wait(int i)
{
    int r;
    while (!(r = gpu_done(i))) {
        if (stop) return -1;
        Sleep(0);
    }
    return r < 0 ? -1 : 0;
}

/* a piece takes about 2 ms at full speed: nothing the user would see stall, and nothing
   Windows takes for a hung driver, at a tenth of the clock either */
static int gpu_size(void)
{
    UINT n = 64;
    gpu_set_n(n);
    gpu_kick(0);
    if (gpu_wait(0)) return -1;
    for (int k = 0; k < 24; k++) {
        double t = ph_qpc_ms();
        for (int j = 0; j < 4; j++) { gpu_kick(0); if (gpu_wait(0)) return -1; }
        t = (ph_qpc_ms() - t) / 4;
        if (t >= 2.0) return 0;
        n = t < 0.5 ? n * 2 : (UINT)((double)n * 2.2 / t) + 1;
        if (n > 1u << 22) return 0;
        gpu_set_n(n);
    }
    return 0;
}

static int gpu_open(int vendor, int igpu)
{
    const DWORD sys = LOAD_LIBRARY_SEARCH_SYSTEM32;
    ID3DBlob *code = NULL, *err = NULL;
    g.dxgi = LoadLibraryExW(L"dxgi.dll", NULL, sys);
    g.d3d = LoadLibraryExW(L"d3d11.dll", NULL, sys);
    g.comp = LoadLibraryExW(L"d3dcompiler_47.dll", NULL, sys);
    if (!g.dxgi || !g.d3d || !g.comp) return -1;
    create_fn mk = (create_fn)(void *)GetProcAddress(g.d3d, "D3D11CreateDevice");
    compile_fn cc = (compile_fn)(void *)GetProcAddress(g.comp, "D3DCompile");
    IDXGIAdapter1 *a = find_adapter(vendor, igpu);
    if (!mk || !cc || !a) { if (a) IDXGIAdapter1_Release(a); return -1; }
    static const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT r = mk((IDXGIAdapter *)a, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &g.dev, NULL, &g.ctx);
    IDXGIAdapter1_Release(a);
    if (FAILED(r)) return -1;
    r = cc(shader, sizeof shader - 1, NULL, NULL, NULL, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (err) ID3D10Blob_Release(err);
    if (FAILED(r) || !code) return -1;
    r = ID3D11Device_CreateComputeShader(g.dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &g.cs);
    ID3D10Blob_Release(code);
    if (FAILED(r)) return -1;
    D3D11_BUFFER_DESC bd = { .ByteWidth = 4096 * 4, .BindFlags = D3D11_BIND_UNORDERED_ACCESS };
    if (FAILED(ID3D11Device_CreateBuffer(g.dev, &bd, NULL, &g.buf))) return -1;
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { .Format = DXGI_FORMAT_R32_FLOAT, .ViewDimension = D3D11_UAV_DIMENSION_BUFFER };
    ud.Buffer.NumElements = 4096;
    if (FAILED(ID3D11Device_CreateUnorderedAccessView(g.dev, (ID3D11Resource *)g.buf, &ud, &g.uav))) return -1;
    D3D11_BUFFER_DESC cd = { .ByteWidth = 16, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
    if (FAILED(ID3D11Device_CreateBuffer(g.dev, &cd, NULL, &g.cb))) return -1;
    D3D11_QUERY_DESC qd = { .Query = D3D11_QUERY_EVENT };
    for (int i = 0; i < INFLIGHT; i++) if (FAILED(ID3D11Device_CreateQuery(g.dev, &qd, &g.q[i]))) return -1;
    ID3D11DeviceContext_CSSetShader(g.ctx, g.cs, NULL, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(g.ctx, 0, 1, &g.uav, NULL);
    ID3D11DeviceContext_CSSetConstantBuffers(g.ctx, 0, 1, &g.cb);
    return gpu_size();
}

static DWORD WINAPI gpu_thread(LPVOID p)
{
    (void)p;
    double n = 0;
    int at = 0;
    /* Sleep(1) can take 16 ms, longer than all that is queued: the GPU would wait for the CPU */
    HANDLE tm = CreateWaitableTimerExW(NULL, NULL, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    for (int i = 0; i < INFLIGHT; i++) gpu_kick(i);
    while (!stop) {
        int r = gpu_done(at);
        if (r < 0) break;
        if (!r) {
            LARGE_INTEGER due = { .QuadPart = -5000 };              /* 0.5 ms */
            if (!tm || !SetWaitableTimer(tm, &due, 0, NULL, NULL, FALSE)) Sleep(0);
            else WaitForSingleObject(tm, 20);
            continue;
        }
        slots[0].done = n += 1.0;
        gpu_kick(at);
        at = (at + 1) % INFLIGHT;
    }
    if (tm) CloseHandle(tm);
    return 0;
}

/* ---------- ---------- */

int ld_begin(int kind, int vendor, int igpu)
{
    ld_end();
    stop = 0;
    for (int i = 0; i < MAX_T; i++) slots[i].done = 0;
    if (kind == LD_GPU) {
        if (gpu_open(vendor, igpu)) { gpu_free(); return -1; }
        th[0] = spawn(gpu_thread, 0, -1);
        nth = th[0] != NULL;
        if (!nth) gpu_free();
        return nth ? 0 : -1;
    }
    int n = kind == LD_CORES ? g_plat.ncores : kind == LD_COPY ? PH_CLAMP(g_plat.ncores, 1, 8) : 1;
    n = PH_CLAMP(n, 1, MAX_T);
    for (int i = 0; i < n; i++) {
        /* all cores: one thread on each. One core: Windows knows which is the fastest. */
        int cpu = kind == LD_CORES ? ph_core_cpu(i) : -1;
        HANDLE h = spawn(kind == LD_COPY ? copy_thread : kind == LD_WALK ? walk_thread : core_thread, nth, cpu);
        if (h) th[nth++] = h;
    }
    return nth ? 0 : -1;
}

double ld_done(void)
{
    double s = 0;
    for (int i = 0; i < nth; i++) s += slots[i].done;
    return s;
}

void ld_end(void)
{
    InterlockedExchange(&stop, 1);
    for (int i = 0; i < nth; i++) {
        WaitForSingleObject(th[i], INFINITE);
        CloseHandle(th[i]);
        th[i] = NULL;
    }
    nth = 0;
    gpu_free();
}

/* the crash path: the cores are needed for something else */
void ld_abandon(void) { InterlockedExchange(&stop, 1); }

/* ---------- memory modules, from the firmware's tables (SMBIOS type 17) ---------- */

/* the speed they run at in MT/s, 0 = not told */
int ld_ram_speed(void)
{
    UINT n = GetSystemFirmwareTable(RSMB, 0, NULL, 0);
    BYTE *b = n > 8 && n < 1u << 20 ? ph_alloc(n) : NULL;
    int best = 0;
    if (!b) return 0;
    if (GetSystemFirmwareTable(RSMB, 0, b, n) == n) {
        const BYTE *p = b + 8, *e = b + n;
        while (p + 4 <= e && p[1] >= 4 && p + p[1] <= e) {
            const BYTE *s = p;
            int len = p[1];
            if (p[0] == 127) break;
            for (p += len; p + 1 < e && (p[0] || p[1]); p++) { }        /* its strings, up to two zeros */
            p += 2;
            if (s[0] != 17 || len < 0x17) continue;
            int size = s[0x0C] | s[0x0D] << 8, v = s[0x15] | s[0x16] << 8;
            if (len >= 0x22 && (s[0x20] | s[0x21])) v = s[0x20] | s[0x21] << 8;
            if (v == 0xFFFF && len >= 0x5C) v = s[0x58] | s[0x59] << 8 | (s[0x5A] | s[0x5B] << 8) << 16;
            if (size && v > best && v < 100000) best = v;
        }
    }
    ph_free(b);
    return best;
}
