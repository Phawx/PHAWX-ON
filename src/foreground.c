#include "phawx.h"

/* Which program is in front: the one place that decides it, for saving a profile and
   for switching to one. It needs no PresentMon. */

void ph_proc_path(DWORD pid, wchar_t *out, int n)
{
    DWORD cch = (DWORD)n;
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    if (!QueryFullProcessImageNameW(h, 0, out, &cch)) out[0] = 0;
    CloseHandle(h);
}

static void exe_of(DWORD pid, wchar_t *out, int n)
{
    wchar_t p[512];
    ph_proc_path(pid, p, PH_ARRAY(p));
    wchar_t *s = p + lstrlenW(p);
    while (s > p && s[-1] != L'\\') s--;
    lstrcpynW(out, s, n);
}

/* a Store app's window belongs to ApplicationFrameHost.exe, the app is inside it */
static BOOL CALLBACK store_app(HWND w, LPARAM l)
{
    DWORD *p = (DWORD *)l, pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == p[1]) return TRUE;
    p[0] = pid;
    return FALSE;
}

int ph_fg_app(DWORD *pid, wchar_t *exe, int n)
{
    static const wchar_t *const shell[] = {
        L"explorer.exe", L"dwm.exe", L"csrss.exe", L"ShellExperienceHost.exe", L"StartMenuExperienceHost.exe",
        L"SearchHost.exe", L"SearchApp.exe", L"TextInputHost.exe", L"LockApp.exe", L"ShellHost.exe"
    };
    HWND w = GetForegroundWindow();
    DWORD p[2] = { 0, 0 };
    exe[0] = 0;
    *pid = 0;
    if (w) GetWindowThreadProcessId(w, &p[0]);
    if (!p[0] || p[0] == GetCurrentProcessId()) return FG_NONE;
    exe_of(p[0], exe, n);
    if (!lstrcmpiW(exe, L"ApplicationFrameHost.exe")) {
        p[1] = p[0];
        p[0] = 0;
        exe[0] = 0;
        EnumChildWindows(w, store_app, (LPARAM)p);
        if (p[0]) exe_of(p[0], exe, n);
    }
    if (!exe[0]) return FG_NONE;
    for (int i = 0; i < PH_ARRAY(shell); i++)
        if (!lstrcmpiW(exe, shell[i])) return FG_SHELL;
    *pid = p[0];
    return FG_APP;
}
