/* dummy game/app window: title from argv[1]; it covers the screen when state.txt has "full 1" as it starts */
#include "hw.h"
int WINAPI WinMain(HINSTANCE h, HINSTANCE p, LPSTR c, int s)
{
    unsigned long long full = 0;
    st_get("full", &full);
    HWND w = full ? CreateWindowA("STATIC", *c ? c : "game", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                                  GetSystemMetrics(SM_CYSCREEN), 0, 0, h, 0)
                  : CreateWindowA("STATIC", *c ? c : "game", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 800, 600, 0, 0, h, 0);
    SetForegroundWindow(w);
    MSG m;
    while (IsWindow(w) && GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}
