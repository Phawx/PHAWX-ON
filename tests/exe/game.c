/* dummy game/app window: title from argv[1]; "in <title>" makes a child window inside that one, as a Store app
 * has in ApplicationFrameHost.exe */
#include <windows.h>
#include <string.h>
int WINAPI WinMain(HINSTANCE h, HINSTANCE p, LPSTR c, int s)
{
    HWND f = strncmp(c, "in ", 3) ? NULL : FindWindowA(NULL, c + 3);
    HWND w = CreateWindowA("STATIC", *c ? c : "game", (f ? WS_CHILD : WS_OVERLAPPEDWINDOW) | WS_VISIBLE, f ? 0 : 100,
                           f ? 0 : 100, 800, 600, f, 0, h, 0);
    if (!f) SetForegroundWindow(w);
    MSG m;
    while (IsWindow(w) && GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}
