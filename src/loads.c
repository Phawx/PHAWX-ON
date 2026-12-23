#define COBJMACROS
#include "phawx.h"
#include <immintrin.h>
#include <d3d11.h>
#include <d3dcompiler.h>

/* Loads for Test clocks: work that is done as fast as the CPU, the memory or the GPU can,
   and a counter that says how much of it is done. Nothing here changes a setting.

   For undervolts the same with every result checked (LD_V...): the work is a chaotic map, where
   one wrong bit changes everything after it, and all of it has to end at the same numbers each time.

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
static volatile DWORD tid[MAX_T];       /* of a thread whose faults are caught here */
static void *mem[MAX_T];                /* what it works on; freed once it has ended, however that was */
static int nth;
static volatile LONG stop, wrong;

/* A core with too little voltage does not only add wrongly: it can also jump to nowhere or read an
   instruction that is none. In a checked load that is a wrong result like any other, so the thread
   ends there and the program goes on. */
static LONG CALLBACK fault(EXCEPTION_POINTERS *ep)
{
    DWORD c = ep->ExceptionRecord->ExceptionCode, me = GetCurrentThreadId();
    if (c != EXCEPTION_ACCESS_VIOLATION && c != EXCEPTION_ILLEGAL_INSTRUCTION && c != EXCEPTION_PRIV_INSTRUCTION &&
        c != EXCEPTION_DATATYPE_MISALIGNMENT && c != EXCEPTION_INT_DIVIDE_BY_ZERO) return EXCEPTION_CONTINUE_SEARCH;
    for (int i = 0; i < MAX_T; i++) {
        if (tid[i] != me) continue;
        InterlockedIncrement(&wrong);
        ep->ContextRecord->Rcx = 1;
        ep->ContextRecord->Rsp = ((ep->ContextRecord->Rsp - 256) & ~15ull) - 8;     /* as after a call */
        ep->ContextRecord->Rip = (DWORD64)(void *)ExitThread;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void *own(int i, SIZE_T n) { return mem[i] = VirtualAlloc(NULL, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }

static HANDLE spawn(LPTHREAD_START_ROUTINE f, int i, int cpu, int checked)
{
    DWORD id = 0;
    HANDLE h = CreateThread(NULL, 0, f, (LPVOID)(intptr_t)i, CREATE_SUSPENDED, &id);
    if (!h) return NULL;
    if (checked) tid[i & (MAX_T - 1)] = id;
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

/* ---------- the cores, checked ----------
   Arithmetic as wide as the CPU has it, on data in its first cache, then a round through the
   second one, all folded into one number. A pause now and then, because a load that begins is
   when the voltage dips. */

#define VEC_D  4096                     /* doubles: 32 KB */
#define FAR_Q  49152                    /* 384 KB */
#define VEC_KB ((VEC_D + FAR_Q) * 8)
typedef uint64_t (*block_fn)(double *);

static uint64_t fold(double *buf)
{
    const uint64_t *b = (const uint64_t *)(void *)buf;
    uint64_t *f = (uint64_t *)(void *)(buf + VEC_D), h = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < VEC_D; i++) { h = (h ^ b[i]) * 0x100000001B3ull; h ^= h >> 29; }
    for (int i = 0; i < FAR_Q; i++) f[i] = h * (uint64_t)(i | 1) ^ (uint64_t)i;
    for (int i = FAR_Q - 1; i >= 0; i--) h = (h << 7 | h >> 57) + f[i];
    return h;
}

static void block_seed(double *b) { for (int i = 0; i < VEC_D; i++) b[i] = 0.05 + 0.9 * ((i * 2654435761u >> 8 & 0xFFFF) / 65536.0); }

/* by hand, since the exe is built for size: eight at a time keeps the multipliers busy */
#define ALL8(X) X(a, 0) X(b, 1) X(c, 2) X(d, 3) X(e, 4) X(f, 5) X(g, 6) X(h, 7)

static uint64_t block_sse(double *m)
{
    const __m128d r = _mm_set1_pd(3.99);
    block_seed(m);
    for (int p = 0; p < 300; p++)
        for (double *q = m; q < m + VEC_D; q += 16) {
#define X(v, k) __m128d v = _mm_load_pd(q + 2 * k);
            ALL8(X)
#undef X
#define X(v, k) v = _mm_mul_pd(r, _mm_sub_pd(v, _mm_mul_pd(v, v)));
            for (int j = 0; j < 4; j++) { ALL8(X) }
#undef X
#define X(v, k) _mm_store_pd(q + 2 * k, v);
            ALL8(X)
#undef X
        }
    return fold(m);
}

__attribute__((target("avx2,fma"))) static uint64_t block_avx(double *m)
{
    const __m256d r = _mm256_set1_pd(3.99);
    block_seed(m);
    for (int p = 0; p < 600; p++)
        for (double *q = m; q < m + VEC_D; q += 32) {
#define X(v, k) __m256d v = _mm256_load_pd(q + 4 * k);
            ALL8(X)
#undef X
#define X(v, k) v = _mm256_mul_pd(r, _mm256_fnmadd_pd(v, v, v));
            for (int j = 0; j < 4; j++) { ALL8(X) }
#undef X
#define X(v, k) _mm256_store_pd(q + 4 * k, v);
            ALL8(X)
#undef X
        }
    _mm256_zeroupper();
    return fold(m);
}

static block_fn block;
static uint64_t block_sum, sse_sum;     /* what comes out, from before anything was undervolted where a search asks */

static int block_ready(void)
{
    uint32_t a[4], b[4];
    if (block) return 0;
    cpuidex(1, 0, a);
    cpuidex(7, 0, b);
    /* 40: AVX2 that Windows saves too; from Windows 10 2004 on it says */
    block_fn f = IsProcessorFeaturePresent(40) && (a[2] >> 12 & 1) && (b[1] >> 5 & 1) ? block_avx : block_sse;
    double *m = VirtualAlloc(NULL, VEC_KB, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!m) return -1;
    uint64_t x = f(m), y = f(m), z = block_sse(m), w = block_sse(m);
    VirtualFree(m, 0, MEM_RELEASE);
    if (x != y || z != w) { InterlockedIncrement(&wrong); return 0; }
    block_sum = x;
    sse_sum = z;
    block = f;
    return 0;
}

static DWORD WINAPI check_thread(LPVOID p)
{
    slot *s = &slots[(intptr_t)p];
    double *m = own((int)(intptr_t)p, VEC_KB), n = 0;
    if (!m) return 1;
    for (int i = 1; !stop; i++) {
        if (!block || block(m) != block_sum) InterlockedIncrement(&wrong);
        s->done = n += 1.0;
        if (i % 16 == 0 || !block) Sleep(1);
    }
    return 0;
}

static uint64_t dice(uint64_t *x) { *x ^= *x << 13; *x ^= *x >> 7; *x ^= *x << 17; return *x >> 20; }

/* Short work with pauses, as a menu, a launcher or a light game does it: the chip is cool and far below
   its power limit, so a core goes to its highest clock, and it falls asleep and wakes up all the time.
   SSE, since its clocks go the highest. QUIET: hardly any work at all, one to three percent. */
#define QUIET MAX_T

static DWORD WINAPI light_thread(LPVOID p)
{
    const int at = (int)(intptr_t)p & (MAX_T - 1), quiet = (int)(intptr_t)p & QUIET;
    slot *s = &slots[at];
    double *m = own(at, VEC_KB), n = 0;
    uint64_t x = 88172645463325252ull + (uint64_t)at * 7919;
    if (!m) return 1;
    while (!stop) {
        double end = ph_qpc_ms() + (quiet ? 0 : 5 + (double)(dice(&x) % 16));
        do {
            if (block_sse(m) != sse_sum) InterlockedIncrement(&wrong);
            s->done = n += 1.0;
        } while (!stop && ph_qpc_ms() < end);
        Sleep((DWORD)(quiet ? 60 : 20) + (DWORD)(dice(&x) % (quiet ? 140 : 180)));
    }
    return 0;
}

/* memory: a pattern written past the caches, copied, and read again */
static DWORD WINAPI memory_thread(LPVOID p)
{
    slot *s = &slots[(intptr_t)p];
    const int half = COPY_MB << 16;                     /* 64 bit words */
    long long *m = own((int)(intptr_t)p, (SIZE_T)half * 16);
    if (!m) return 1;
    double n = 0;
    for (long long k = (intptr_t)p * 977 + 1; !stop; k += 2) {
        const long long mul = k * 0x5851F42D4C957F2Dll;
        for (int i = 0; i < half; i++) _mm_stream_si64(m + i, i * mul ^ k);
        _mm_sfence();
        for (int i = 0; i < half; i += 2) _mm_stream_si128((__m128i *)(void *)(m + half + i), _mm_load_si128((const __m128i *)(const void *)(m + i)));
        _mm_sfence();
        long long bad = 0;
        for (int i = 0; i < half; i++) bad |= m[half + i] ^ i * mul ^ k;
        if (bad) InterlockedIncrement(&wrong);
        s->done = n += (double)half * 32;
    }
    return 0;
}

/* ---------- the GPU: a compute shader that is nothing but arithmetic ---------- */

typedef HRESULT (WINAPI *create_fn)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                    ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *factory_fn)(REFIID, void **);
typedef HRESULT (WINAPI *compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT,
                                     ID3DBlob **, ID3DBlob **);

/* the chaotic map again: v = 3.99 v (1 - v), and whole numbers beside it */
static const char shader[] =
    "RWBuffer<float> o : register(u0);\n"
    "cbuffer c : register(b0) { uint n; uint3 pad; };\n"
    "[numthreads(64, 1, 1)] void main(uint3 id : SV_DispatchThreadID)\n"
    "{\n"
    "    float4 v = frac(float4(id.x, id.x + 1, id.x + 2, id.x + 3) * 0.0137 + 0.21) * 0.9 + 0.05;\n"
    "    uint2 s = uint2(id.x, id.x + 77) * 747796405 + 1;\n"
    "    for (uint i = 0; i < n; i++) { v = 3.99 * v * (1 - v); v = v.yzwx; s = s * 1664525 + 1013904223; }\n"
    "    o[id.x] = v.x + v.y + v.z + v.w + (float)((s.x ^ s.y) >> 16);\n"
    "}\n";

#define VRAM_MB 64
enum { INFLIGHT = 4, GROUPS = 256, OUT_N = GROUPS * 64 };

static struct {
    HMODULE dxgi, d3d, comp;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11ComputeShader *cs;
    ID3D11Buffer *buf[INFLIGHT], *back[INFLIGHT], *cb;
    ID3D11UnorderedAccessView *uav[INFLIGHT];
    ID3D11Query *q[INFLIGHT];
    int kind, light;                    /* LD_GPU, LD_VGPU or LD_GCOPY; in bursts */
} g;
static float *gpu_sum;                  /* what the shader gives, and for how much of it, on whose GPU */
static UINT gpu_n;
static int gpu_who;

#define DROP(iface, p) do { if (p) { iface##_Release(p); p = NULL; } } while (0)

static void gpu_free(void)
{
    for (int i = 0; i < INFLIGHT; i++) {
        DROP(ID3D11Query, g.q[i]);
        DROP(ID3D11UnorderedAccessView, g.uav[i]);
        DROP(ID3D11Buffer, g.buf[i]);
        DROP(ID3D11Buffer, g.back[i]);
    }
    DROP(ID3D11Buffer, g.cb);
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
    if (g.kind == LD_GCOPY) ID3D11DeviceContext_CopyResource(g.ctx, (ID3D11Resource *)g.buf[i & 1], (ID3D11Resource *)g.buf[~i & 1]);
    else {
        if (g.kind == LD_VGPU) ID3D11DeviceContext_CSSetUnorderedAccessViews(g.ctx, 0, 1, &g.uav[i], NULL);
        ID3D11DeviceContext_Dispatch(g.ctx, GROUPS, 1, 1);
        if (g.kind == LD_VGPU) ID3D11DeviceContext_CopyResource(g.ctx, (ID3D11Resource *)g.back[i], (ID3D11Resource *)g.buf[i]);
    }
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

/* the results of piece i against the first ones; -1 where the driver has gone */
static int gpu_check(int i)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ID3D11DeviceContext_Map(g.ctx, (ID3D11Resource *)g.back[i], 0, D3D11_MAP_READ, 0, &m))) return -1;
    if (!gpu_sum && (gpu_sum = ph_alloc(OUT_N * sizeof *gpu_sum))) memcpy(gpu_sum, m.pData, OUT_N * sizeof *gpu_sum);
    else if (gpu_sum && memcmp(gpu_sum, m.pData, OUT_N * sizeof *gpu_sum)) InterlockedIncrement(&wrong);
    ID3D11DeviceContext_Unmap(g.ctx, (ID3D11Resource *)g.back[i], 0);
    return 0;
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
        gpu_n = n;
        if (t >= 2.0) return 0;
        n = t < 0.5 ? n * 2 : (UINT)((double)n * 2.2 / t) + 1;
        if (n > 1u << 22) return 0;
        gpu_set_n(gpu_n = n);
    }
    return 0;
}

static int gpu_open(int vendor, int igpu, int kind)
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
    D3D11_BUFFER_DESC bd = { .ByteWidth = OUT_N * 4, .BindFlags = D3D11_BIND_UNORDERED_ACCESS };
    D3D11_BUFFER_DESC sd = { .ByteWidth = OUT_N * 4, .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ };
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud = { .Format = DXGI_FORMAT_R32_FLOAT, .ViewDimension = D3D11_UAV_DIMENSION_BUFFER };
    ud.Buffer.NumElements = OUT_N;
    const int check = kind == LD_VGPU;
    g.kind = kind;
    for (int i = 0; i < (check ? INFLIGHT : 1); i++)
        if (FAILED(ID3D11Device_CreateBuffer(g.dev, &bd, NULL, &g.buf[i])) ||
            FAILED(ID3D11Device_CreateUnorderedAccessView(g.dev, (ID3D11Resource *)g.buf[i], &ud, &g.uav[i])) ||
            (check && FAILED(ID3D11Device_CreateBuffer(g.dev, &sd, NULL, &g.back[i])))) return -1;
    D3D11_BUFFER_DESC cd = { .ByteWidth = 16, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
    if (FAILED(ID3D11Device_CreateBuffer(g.dev, &cd, NULL, &g.cb))) return -1;
    D3D11_QUERY_DESC qd = { .Query = D3D11_QUERY_EVENT };
    for (int i = 0; i < INFLIGHT; i++) if (FAILED(ID3D11Device_CreateQuery(g.dev, &qd, &g.q[i]))) return -1;
    ID3D11DeviceContext_CSSetShader(g.ctx, g.cs, NULL, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(g.ctx, 0, 1, &g.uav[0], NULL);
    ID3D11DeviceContext_CSSetConstantBuffers(g.ctx, 0, 1, &g.cb);
    if (kind == LD_GCOPY) {
        for (int i = 0; i < 2; i++) DROP(ID3D11Buffer, g.buf[i]);
        bd.ByteWidth = VRAM_MB << 20;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        for (int i = 0; i < 2; i++) if (FAILED(ID3D11Device_CreateBuffer(g.dev, &bd, NULL, &g.buf[i]))) return -1;
        return 0;
    }
    /* later results can only be compared for the same amount of work */
    int who = vendor << 1 | igpu;
    if (check && gpu_sum && gpu_who == who) return gpu_set_n(gpu_n);
    ph_free(gpu_sum);
    gpu_sum = NULL;
    gpu_who = who;
    return gpu_size();
}

static DWORD WINAPI gpu_thread(LPVOID p)
{
    (void)p;
    double n = 0, end = ph_qpc_ms() + 10;
    int at = 0, busy = INFLIGHT;
    uint64_t x = 88172645463325252ull;
    /* Sleep(1) can take 16 ms, longer than all that is queued: the GPU would wait for the CPU */
    HANDLE tm = CreateWaitableTimerExW(NULL, NULL, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    for (int i = 0; i < INFLIGHT; i++) gpu_kick(i);
    while (!stop) {
        int r = gpu_done(at);
        if (r < 0 || (r && g.kind == LD_VGPU && gpu_check(at))) { InterlockedIncrement(&wrong); break; }
        if (!r) {
            LARGE_INTEGER due = { .QuadPart = -5000 };              /* 0.5 ms */
            if (!tm || !SetWaitableTimer(tm, &due, 0, NULL, NULL, FALSE)) Sleep(0);
            else WaitForSingleObject(tm, 20);
            continue;
        }
        slots[0].done = n += g.kind == LD_GCOPY ? 2.0 * (VRAM_MB << 20) : 1.0;
        if (!g.light || ph_qpc_ms() < end) gpu_kick(at);
        else busy--;
        at = (at + 1) % INFLIGHT;
        if (busy) continue;
        Sleep(20 + (DWORD)(dice(&x) % 180));                        /* between two bursts the GPU goes to sleep */
        end = ph_qpc_ms() + 5 + (double)(dice(&x) % 16);
        for (at = 0; busy < INFLIGHT; busy++) gpu_kick(busy);
    }
    if (tm) CloseHandle(tm);
    return 0;
}

/* ---------- ---------- */

int ld_begin(int kind, int vendor, int igpu)
{
    static void *guard;
    ld_end();
    stop = 0;
    wrong = 0;
    for (int i = 0; i < MAX_T; i++) slots[i].done = 0;
    const int both = kind == LD_VBOTH, light = kind == LD_VLIGHT || kind == LD_VQUIET;
    if (kind == LD_GPU || kind == LD_VGPU || kind == LD_VGLIGHT || kind == LD_GCOPY || both) {
        if (gpu_open(vendor, igpu, kind == LD_VGLIGHT || both ? LD_VGPU : kind)) { gpu_free(); return -1; }
        g.light = kind == LD_VGLIGHT;
        th[0] = spawn(gpu_thread, 0, -1, 0);
        nth = th[0] != NULL;
        if (!nth) gpu_free();
        if (!both || !nth) return nth ? 0 : -1;
    }
    const int checked = kind >= LD_VCORE && kind != LD_GCOPY;
    if (checked && kind != LD_VMEM && block_ready()) { ld_end(); return -1; }
    if (checked && !guard) guard = AddVectoredExceptionHandler(1, fault);
    int all = kind == LD_CORES || kind == LD_VCORES || both || (kind == LD_VQUIET && vendor < 0);
    int n = all ? g_plat.ncores : kind == LD_COPY || kind == LD_VMEM ? PH_CLAMP(g_plat.ncores, 1, 8) : 1;
    n = PH_CLAMP(n, 1, MAX_T - nth);
    for (int i = 0; i < n; i++) {
        /* all cores: one thread on each. One core: Windows knows which is the fastest. */
        int cpu = all ? ph_core_cpu(i) : kind == LD_VCORE || light ? ph_core_cpu(vendor) : -1;
        static const LPTHREAD_START_ROUTINE f[] = { [LD_CORE] = core_thread, [LD_CORES] = core_thread, [LD_COPY] = copy_thread,
            [LD_WALK] = walk_thread, [LD_VCORE] = check_thread, [LD_VCORES] = check_thread, [LD_VMEM] = memory_thread, [LD_VLIGHT] = light_thread,
            [LD_VQUIET] = light_thread, [LD_VBOTH] = check_thread };
        HANDLE h = spawn(f[kind], nth | (kind == LD_VQUIET ? QUIET : 0), cpu, checked);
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
        tid[i] = 0;
        if (mem[i]) VirtualFree(mem[i], 0, MEM_RELEASE);
        mem[i] = NULL;
    }
    nth = 0;
    gpu_free();
}

int ld_errors(void) { return wrong; }

void ld_forget(void)
{
    ph_free(gpu_sum);
    gpu_sum = NULL;
    block = NULL;
}

/* how many processors the rest of the PC kept busy since the last call */
double ld_others(void)
{
    static uint64_t last[4];
    FILETIME f[4], x, no;
    uint64_t t[4];
    if (!GetSystemTimes(&f[0], &f[1], &f[2]) || !GetProcessTimes(GetCurrentProcess(), &no, &no, &f[3], &x)) return -1;
    for (int i = 0; i < 3; i++) t[i] = (uint64_t)f[i].dwHighDateTime << 32 | f[i].dwLowDateTime;
    t[3] = ((uint64_t)f[3].dwHighDateTime << 32 | f[3].dwLowDateTime) + ((uint64_t)x.dwHighDateTime << 32 | x.dwLowDateTime);
    /* the kernel's time has the idle time in it, and all of them are sums over the processors */
    double idle = (double)(t[0] - last[0]), all = (double)(t[1] - last[1] + t[2] - last[2]), own = (double)(t[3] - last[3]);
    int first = !last[1];
    memcpy(last, t, sizeof last);
    if (first || all <= 0) return -1;
    double o = (all - idle - own) / all * g_plat.nlogical;
    return o > 0 ? o : 0;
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
