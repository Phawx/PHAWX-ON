/* More of <windows.h> for tests/hw_test.c, which has a registry, power plans and an
   SMU in memory. */
#ifndef PH_TEST_WIN_HW_H
#define PH_TEST_WIN_HW_H

typedef uint8_t BYTE, BOOLEAN;
typedef uint16_t WORD;
typedef uint64_t ULONGLONG;
typedef uint32_t ULONG;
typedef LONG HRESULT;
typedef const GUID *LPCGUID;
typedef void *HPOWERNOTIFY, **PHPOWERNOTIFY;
typedef int64_t LONGLONG;
typedef void VOID, *HMODULE, *PTP_TIMER, *PTP_CALLBACK_INSTANCE;
typedef void (*FARPROC)(void);
typedef void (*PTP_TIMER_CALLBACK)(PTP_CALLBACK_INSTANCE, PVOID, PTP_TIMER);
typedef union { struct { DWORD LowPart, HighPart; }; ULONGLONG QuadPart; } ULARGE_INTEGER;
typedef struct { BYTE spare2[4], spare3[8], SystemS3, SystemS4, HiberFilePresent, LidPresent, SystemBatteriesPresent; } SYSTEM_POWER_CAPABILITIES;

#define ERROR_SUCCESS 0
#define HKEY_CURRENT_USER  ((HKEY)(intptr_t)1)
#define HKEY_LOCAL_MACHINE ((HKEY)(intptr_t)2)
#define KEY_SET_VALUE 2
#define KEY_QUERY_VALUE 1
#define REG_OPTION_VOLATILE 1
#define REG_BINARY 3
#define REG_DWORD 4
#define RRF_RT_REG_BINARY 8
#define RRF_RT_REG_DWORD 16
#define WAIT_OBJECT_0 0
#define WAIT_ABANDONED 0x80
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x800
#define ALL_PROCESSOR_GROUPS 0xFFFF

static inline int IsEqualGUID(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof *a); }
static inline BOOL TryEnterCriticalSection(CRITICAL_SECTION *c) { (void)c; return TRUE; }
static inline DWORD GetCurrentThreadId(void) { return 1; }
static inline void Sleep(DWORD ms) { (void)ms; }

/* watch.c: what is in front, the last input, the timer of the main window */
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { DWORD cbSize; RECT rcMonitor, rcWork; DWORD dwFlags; } MONITORINFO;
typedef struct { UINT cbSize; DWORD dwTime; } LASTINPUTINFO;
#define WM_TIMER 0x113
#define MONITOR_DEFAULTTONEAREST 2
HWND GetForegroundWindow(void);
BOOL GetWindowRect(HWND h, RECT *r);
HANDLE MonitorFromWindow(HWND h, DWORD f);
BOOL GetMonitorInfoW(HANDLE m, MONITORINFO *mi);
BOOL GetLastInputInfo(LASTINPUTINFO *li);
DWORD GetTickCount(void);
BOOL PostMessageW(HWND h, UINT m, WPARAM w, LPARAM l);
UINT SetCoalescableTimer(HWND h, UINT id, UINT ms, void *f, DWORD tol);

/* in hw_test.c */
LONG RegGetValueW(HKEY root, const wchar_t *path, const wchar_t *name, DWORD fl, DWORD *type, void *d, DWORD *sz);
LONG RegCreateKeyExW(HKEY root, const wchar_t *path, DWORD r, wchar_t *cls, DWORD opt, DWORD sam, void *sa, HKEY *k, DWORD *disp);
LONG RegOpenKeyExW(HKEY root, const wchar_t *path, DWORD opt, DWORD sam, HKEY *k);
LONG RegSetValueExW(HKEY k, const wchar_t *name, DWORD r, DWORD type, const BYTE *d, DWORD n);
LONG RegDeleteValueW(HKEY k, const wchar_t *name);
LONG RegQueryInfoKeyW(HKEY k, wchar_t *c, DWORD *cn, DWORD *r, DWORD *subs, DWORD *a, DWORD *b, DWORD *vals, DWORD *x, DWORD *y, DWORD *z, FILETIME *t);
LONG RegDeleteKeyW(HKEY root, const wchar_t *path);
LONG RegCloseKey(HKEY k);
LONG RegFlushKey(HKEY k);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD GetActiveProcessorCount(WORD group);
BOOL GetSystemTimes(FILETIME *a, FILETIME *b, FILETIME *c);
HANDLE LocalFree(HANDLE p);
UINT SetTimer(HWND h, UINT id, UINT ms, void *f);
BOOL KillTimer(HWND h, UINT id);
HMODULE GetModuleHandleW(const wchar_t *n);
HMODULE LoadLibraryExW(const wchar_t *n, HANDLE f, DWORD fl);
FARPROC GetProcAddress(HMODULE m, const char *n);
PTP_TIMER CreateThreadpoolTimer(PTP_TIMER_CALLBACK cb, PVOID ctx, void *env);
void SetThreadpoolTimer(PTP_TIMER t, FILETIME *due, DWORD period, DWORD window);
void WaitForThreadpoolTimerCallbacks(PTP_TIMER t, BOOL cancel);
void CloseThreadpoolTimer(PTP_TIMER t);
DWORD PowerGetActiveScheme(HKEY r, GUID **g);
typedef unsigned char UCHAR;
#define ACCESS_SCHEME 16
DWORD PowerEnumerate(HKEY r, const GUID *s, const GUID *u, int what, ULONG i, UCHAR *b, DWORD *n);
DWORD PowerReadFriendlyName(HKEY r, const GUID *s, const GUID *u, const GUID *g, UCHAR *b, DWORD *n);
DWORD PowerSetActiveScheme(HKEY r, const GUID *g);
DWORD PowerReadACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v);
DWORD PowerReadDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD *v);
DWORD PowerWriteACValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v);
DWORD PowerWriteDCValueIndex(HKEY r, const GUID *s, const GUID *u, const GUID *g, DWORD v);
BOOLEAN GetPwrCapabilities(SYSTEM_POWER_CAPABILITIES *c);
#endif
