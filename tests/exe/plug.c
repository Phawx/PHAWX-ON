/* a plugin that goes wrong the way its file name says:
 * late.dll  init fails, but a thread it started comes back into the DLL 3 seconds later
 * lost.dll  a thread it started ends up at an address with no code, 3 seconds after init
 * early.dll the same on one of Windows' own threads, while init is still running
 * hang.dll  init never returns
 * clock.dll a CPU clock, plug_max in state.txt, that refuses every change while clk_fail is 1
 * Under any other name it behaves. C:\hw\log.txt says when it is loaded and started. */
#include "hw.h"
#include "../../plugins/sdk/phawx_plugin.h"
static const phx_info info = {.size = sizeof(phx_info), .name = L"Broken", .version = L"1.0"};
static void lost(void)
{
    /* a stack that leads nowhere, like the one of a thread that returned into an unloaded DLL */
    __asm__ volatile("sub $512, %%rsp\n and $-16, %%rsp\n mov %%rsp, %%rdi\n mov $64, %%ecx\n xor %%eax, %%eax\n"
                     "rep stosq\n mov $0x10000, %%eax\n jmp *%%rax" ::: "rax", "rcx", "rdi", "memory");
}
static DWORD WINAPI th_late(void *p)
{
    Sleep(3000);
    hlog("PLUGIN late: back in the DLL");
    return 0;
}
static DWORD WINAPI th_lost(void *p)
{
    Sleep(3000);
    lost();
    return 0;
}
static DWORD WINAPI th_early(void *p)
{
    lost();
    return 0;
}
static int PHX_CALL set_max(phx_clock *c, int32_t mhz)
{
    unsigned long long v = 0;
    if (st_get("clk_fail", &v) && v) return PHX_ERROR;
    st_set("plug_max", mhz);
    return PHX_OK;
}
static int PHX_CALL reset(phx_clock *c) { return set_max(c, 0); }
static phx_clock clk = {.size = sizeof(phx_clock), .kind = PHX_CLOCK_CPU, .prio = 100, .name = L"Plugin CPU", .min_mhz = 400,
                        .max_mhz = 5000, .step_mhz = 100, .set_max = set_max, .reset = reset};
static char f[MAX_PATH];
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID p)
{
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    GetModuleFileNameA(h, f, MAX_PATH);
    hlog("DLL loaded %s", f);
    return TRUE;
}
PHX_EXPORT int PHX_CALL phx_plugin_init(const phx_host *h, phx_plugin *self, const phx_info **out)
{
    hlog("PLUGIN init %s", strrchr(f, '\\') + 1);
    *out = &info;
    if (strstr(f, "late")) {
        CreateThread(NULL, 0, th_late, NULL, 0, NULL);
        return PHX_ERROR;
    }
    if (strstr(f, "lost")) CreateThread(NULL, 0, th_lost, NULL, 0, NULL);
    if (strstr(f, "early")) {
        QueueUserWorkItem(th_early, NULL, 0);
        Sleep(4000);
    }
    if (strstr(f, "hang")) Sleep(INFINITE);
    if (strstr(f, "clock")) h->add_clock(self, &clk);
    return PHX_OK;
}
