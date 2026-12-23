/* svc.exe: a service that is not Windows' own and does nothing */
#include <windows.h>
static SERVICE_STATUS_HANDLE h;
static SERVICE_STATUS s = {SERVICE_WIN32_OWN_PROCESS, SERVICE_RUNNING, SERVICE_ACCEPT_STOP};
static void WINAPI ctl(DWORD c) { if (c == SERVICE_CONTROL_STOP) s.dwCurrentState = SERVICE_STOPPED; SetServiceStatus(h, &s); }
static void WINAPI run(DWORD n, LPWSTR *v) { h = RegisterServiceCtrlHandlerW(L"HandheldSvc", ctl); SetServiceStatus(h, &s); }
int main(void) { SERVICE_TABLE_ENTRYW t[] = {{L"HandheldSvc", run}, {NULL, NULL}}; return !StartServiceCtrlDispatcherW(t); }
