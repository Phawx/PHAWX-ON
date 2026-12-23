#include "phawx.h"
#include <winevt.h>

/* Windows' event log: nothing of it is needed at the start, so its library is loaded when somebody asks */

typedef EVT_HANDLE (WINAPI *query_fn)(EVT_HANDLE, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL (WINAPI *next_fn)(EVT_HANDLE, DWORD, EVT_HANDLE *, DWORD, DWORD, PDWORD);
typedef BOOL (WINAPI *render_fn)(EVT_HANDLE, EVT_HANDLE, DWORD, DWORD, PVOID, PDWORD, PDWORD);
typedef BOOL (WINAPI *close_fn)(EVT_HANDLE);

#define XML_MAX 65536       /* bytes; an event that is longer is left out */

int ph_winlog(const wchar_t *channel, const wchar_t *query, int max, int (*got)(void *ctx, const wchar_t *xml), void *ctx)
{
    HMODULE m = LoadLibraryExW(L"wevtapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    query_fn ask = m ? (query_fn)(void *)GetProcAddress(m, "EvtQuery") : NULL;
    next_fn next = m ? (next_fn)(void *)GetProcAddress(m, "EvtNext") : NULL;
    render_fn render = m ? (render_fn)(void *)GetProcAddress(m, "EvtRender") : NULL;
    close_fn shut = m ? (close_fn)(void *)GetProcAddress(m, "EvtClose") : NULL;
    wchar_t *x = ph_alloc(XML_MAX + sizeof *x);
    EVT_HANDLE q = x && ask && next && render && shut ? ask(NULL, channel, query, EvtQueryChannelPath | EvtQueryReverseDirection) : NULL, e[16];
    DWORD n = 0, used, props, err = 0;
    int k = q ? 0 : -1, stop = 0;
    if (!q) ph_log("winlog: %ls cannot be read (%lu)", channel, GetLastError());
    while (q && !stop && k < max) {
        if (!next(q, PH_ARRAY(e), e, 5000, 0, &n)) { err = GetLastError(); break; }
        for (DWORD i = 0; i < n; i++) {
            if (!stop && k < max && render(NULL, e[i], EvtRenderEventXml, XML_MAX, x, &used, &props)) {
                x[XML_MAX / sizeof *x] = 0;
                k++;
                stop = got(ctx, x);
            }
            shut(e[i]);
        }
    }
    if (err && err != ERROR_NO_MORE_ITEMS) ph_log("winlog: %ls ended after %d events (%lu)", channel, k, err);
    if (q) shut(q);
    ph_free(x);
    if (m) FreeLibrary(m);
    return k;
}
