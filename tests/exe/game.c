/* dummy game/app window: title from argv[1] */
#include <windows.h>
int WINAPI WinMain(HINSTANCE h, HINSTANCE p, LPSTR c, int s)
{
    HWND w =
        CreateWindowA("STATIC", *c ? c : "game", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 800, 600, 0, 0, h, 0);
    SetForegroundWindow(w);
    MSG m;
    while (IsWindow(w) && GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}
