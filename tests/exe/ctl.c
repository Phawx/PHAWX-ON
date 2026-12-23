/* ctl.exe <command>: does to a running Phawx ON what Windows, a pad or a user would.
   suspend | wake: as Windows tells of them, and only if the program asked for it; twice each. touch: somebody touches the PC
   devices: a device came or went
   power | resume | endsession | profile | toggle | quit | hk <2..5> | nav <IN_*> | hold <ms> | fg <title> | box [ok] | msg <n> <w> <l>
   crash: a thread of it that runs into a bad address | holdec <ms>: another program holds the fan controller's mutex | mutex <name> <ms>
   close <title> | display | grab <s> (another app that holds Ctrl+Alt+P) | mouse <x> <y> [<x2> <y2> [hold ms [<x3> <y3>]]]
   pick <title> <path>: types a path into the file dialog and presses Open
   (mouse, in the open overlay: press, move there in steps, wait, maybe move on, release) */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw.h"

static BOOL CALLBACK edit_of(HWND w, LPARAM l)
{
    char n[32];
    GetClassNameA(w, n, sizeof n);
    if (lstrcmpiA(n, "Edit") || !IsWindowVisible(w)) return TRUE;
    *(HWND *)l = w;
    return FALSE;
}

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
    if (IS("touch")) { st_set("touched", GetTickCount()); return 0; }
    if (IS("mutex")) {                                                  /* mutex <name> <ms>: another copy has it */
        CreateMutexA(NULL, TRUE, v[2]);
        Sleep(ARG(3));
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
    if (IS("pick")) {
        HWND d = FindWindowA("#32770", v[2]), e = NULL;
        if (!d) return 1;
        EnumChildWindows(d, edit_of, (LPARAM)&e);
        if (!e) return 1;
        SendMessageA(e, WM_SETTEXT, 0, (LPARAM)v[3]);
        PostMessageA(d, WM_COMMAND, IDOK, 0);
        return 0;
    }
    if (IS("close")) return !PostMessageA(FindWindowA(NULL, v[2]), WM_CLOSE, 0, 0);
    if (IS("grab")) {
        int ok = RegisterHotKey(NULL, 1, MOD_CONTROL | MOD_ALT, 'P');
        Sleep(ARG(2) * 1000);
        return !ok;
    }
    if (!w) { puts("not running"); return 1; }
    if (IS("crash")) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
        return CreateRemoteThread(p, NULL, 0, (LPTHREAD_START_ROUTINE)(ULONG_PTR)16, NULL, 0, NULL) ? 0 : 1;
    }
    if (IS("mouse")) {
        HWND p = FindWindowW(L"PhawxON.panel", NULL);
        int x = ARG(2), y = ARG(3), x2 = c > 4 ? ARG(4) : x, y2 = c > 5 ? ARG(5) : y;
        PostMessageW(p, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        for (int i = 1; i <= 10 && (x2 != x || y2 != y); i++) {
            Sleep(20);
            PostMessageW(p, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + (x2 - x) * i / 10, y + (y2 - y) * i / 10));
        }
        Sleep(c > 6 ? ARG(6) : 30);
        for (int i = 1; i <= 10 && c > 8; i++) {
            Sleep(20);
            PostMessageW(p, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x2 + (ARG(7) - x2) * i / 10, y2 + (ARG(8) - y2) * i / 10));
        }
        if (c > 8) { x2 = ARG(7); y2 = ARG(8); }
        PostMessageW(p, WM_LBUTTONUP, 0, MAKELPARAM(x2, y2));
        return 0;
    }
    if (IS("suspend") || IS("wake")) {
        unsigned long long on = 0;
        if (!st_get("notify", &on) || !on) { puts("nobody asked"); return 1; }
        for (int i = 0; i < 2; i++) SendMessageW(w, WM_POWERBROADCAST, IS("wake") ? PBT_APMRESUMEAUTOMATIC : PBT_APMSUSPEND, 0);
        for (int i = 0; i < 2 && IS("wake"); i++) SendMessageW(w, WM_POWERBROADCAST, PBT_APMRESUMESUSPEND, 0);
        return 0;
    }
    if (IS("devices")) SendMessageW(w, WM_DEVICECHANGE, 7, 0);
    else if (IS("display")) SendMessageW(w, WM_DISPLAYCHANGE, 32, 0);
    else if (IS("power")) SendMessageW(w, WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0);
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
