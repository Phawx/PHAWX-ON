/* dummy game/app window: title from argv[1]; it covers the screen when state.txt has "full 1" as it starts.
 * "in <title>" makes a child window inside that one, as a Store app has in ApplicationFrameHost.exe */
#include "hw.h"
#include <string.h>
int WINAPI WinMain(HINSTANCE h, HINSTANCE p, LPSTR c, int s)
{
    unsigned long long full = 0;
    st_get("full", &full);
    HWND f = strncmp(c, "in ", 3) ? NULL : FindWindowA(NULL, c + 3);
    HWND w = full && !f ? CreateWindowA("STATIC", *c ? c : "game", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                                        GetSystemMetrics(SM_CYSCREEN), 0, 0, h, 0)
                        : CreateWindowA("STATIC", *c ? c : "game", (f ? WS_CHILD : WS_OVERLAPPEDWINDOW) | WS_VISIBLE, f ? 0 : 100,
                                        f ? 0 : 100, 800, 600, f, 0, h, 0);
    if (!f) SetForegroundWindow(w);
    MSG m;
    while (IsWindow(w) && GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}
