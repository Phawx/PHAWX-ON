#include "phawx.h"

/* The EPP that Windows' Game Mode profile holds, if any: "powercfg /qp" is Microsoft's documented way to read it.
   Its words are in the user's language, so only its numbers count: after the setting's GUID two values as 0x...,
   plugged in and on battery. Not seen on a real PC yet: whatever does not look like that is no answer. */

static int two_hex(const char *t, const char *guid, LONG v[2])
{
    const char *p = t;
    int n = 0, k = lstrlenA(guid);
    for (; *p; p++) {
        int i = 0;
        while (i < k && (p[i] | 32) == (guid[i] | 32)) i++;
        if (i == k) break;
    }
    while (*p) {
        LONG x = 0;
        if (p[0] != '0' || p[1] != 'x') { p++; continue; }
        for (p += 2; (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'); p++) x = x << 4 | (*p <= '9' ? *p - '0' : *p - 'a' + 10);
        v[0] = v[1];
        v[1] = x;
        n++;
    }
    return n >= 2 && v[0] >= 0 && v[0] <= 100 && v[1] >= 0 && v[1] <= 100 ? 0 : -1;
}

static DWORD WINAPI ask(LPVOID out)
{
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr;
    wchar_t exe[MAX_PATH], cmd[] = L"powercfg.exe /qp SCHEME_CURRENT PROFILE_GAMEMODE PERFEPP";
    char t[4096];
    DWORD n = 0, k;
    LONG v[2] = { -1, -1 };
    volatile LONG *o = out;
    UINT m = GetSystemDirectoryW(exe, MAX_PATH);
    if (!m || m > MAX_PATH - 16 || !CreatePipe(&rd, &wr, &sa, 0)) return 0;
    lstrcatW(exe, L"\\powercfg.exe");
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = wr, .hStdError = wr };
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (ok) {
        while (n < sizeof t - 1 && ReadFile(rd, t + n, (DWORD)sizeof t - 1 - n, &k, NULL) && k) n += k;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(rd);
    t[n] = 0;
    if (!ok || two_hex(t, "36687f9e-e3a5-4dbf-b1dc-15eb381c6863", v)) { ph_log("Game Mode's EPP is not to be had"); return 0; }
    ph_log("Game Mode's EPP: %ld, on battery %ld", (long)v[0], (long)v[1]);
    InterlockedExchange(&o[0], v[0]);
    InterlockedExchange(&o[1], v[1]);
    return 0;
}

void ph_game_mode_epp(volatile LONG v[2])
{
    HANDLE h = CreateThread(NULL, 0, ask, (LPVOID)v, 0, NULL);
    if (h) CloseHandle(h);
}
