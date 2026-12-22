/* ctl.exe <command>: does to a running Phawx ON what Windows, a pad or a user would.
   power | resume | endsession | profile | toggle | quit | hk <2..5> | nav <IN_*> | hold <ms> | fg <title> | box [ok] | msg <n> <w> <l>
   crash: a thread of it that runs into a bad address | holdec <ms>: another program holds the fan controller's mutex */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int c, char **v)
{
    HWND w = FindWindowW(L"PhawxON.main", NULL);
    if (c < 2) return 2;
#define IS(s) (!strcmp(v[1], s))
#define ARG(i) (c > (i) ? atoi(v[i]) : 0)
    if (IS("fg")) {
        HWND g = FindWindowA(NULL, v[2]);
        SetForegroundWindow(g);
        BringWindowToTop(g);
        Sleep(200);
        return GetForegroundWindow() == g ? 0 : 1;
    }
    if (IS("holdec")) {
        HANDLE m = CreateMutexW(NULL, FALSE, L"Global\\Access_EC");
        WaitForSingleObject(m, 5000);
        Sleep(ARG(2));
        ReleaseMutex(m);
        return 0;
    }
    if (IS("box")) {                                                    /* the text of a message box; "box ok" closes it */
        HWND b = FindWindowW(L"#32770", L"Phawx ON"), t = NULL;
        char m[600];
        if (!b) return 1;
        while ((t = FindWindowExW(b, t, L"Static", NULL)))
            if (GetWindowTextA(t, m, sizeof m)) puts(m);
        if (c > 2) PostMessageW(b, WM_COMMAND, IDOK, 0);
        return 0;
    }
    if (!w) { puts("not running"); return 1; }
    if (IS("crash")) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
        return CreateRemoteThread(p, NULL, 0, (LPTHREAD_START_ROUTINE)(ULONG_PTR)16, NULL, 0, NULL) ? 0 : 1;
    }
    if (IS("power")) SendMessageW(w, WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0);
    else if (IS("resume")) SendMessageW(w, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    else if (IS("endsession")) SendMessageW(w, WM_ENDSESSION, 1, 0);
    else if (IS("profile")) PostMessageW(w, WM_TIMER, 11, 0);          /* TM_PROFILE: Wine sends no foreground event */
    else if (IS("toggle")) PostMessageW(w, WM_APP + 2, 0, 0);          /* WM_PH_TOGGLE */
    else if (IS("nav")) PostMessageW(w, WM_APP + 3, ARG(2), 0);        /* WM_PH_NAV */
    else if (IS("hold")) {                                             /* WM_PH_HOLD, as the pad's X */
        PostMessageW(w, WM_APP + 6, 1, 1);
        Sleep(c > 2 ? ARG(2) : 700);
        PostMessageW(w, WM_APP + 6, 1, 0);
    }
    else if (IS("hk")) PostMessageW(w, WM_HOTKEY, ARG(2), 0);
    else if (IS("msg")) PostMessageW(w, WM_APP + ARG(2), ARG(3), ARG(4));
    else if (IS("quit")) PostMessageW(w, WM_CLOSE, 0, 0);
    else return 2;
    return 0;
}
