#include "phawx.h"

/* Windows' event logs, through wevtapi.dll: looked for at run time in System32, and only when somebody asks.
   What an event says is text from other programs. Whoever reads it here takes numbers and names from it, and
   never does what it says. */

typedef HANDLE EVT;
typedef EVT  (WINAPI *query_fn)(EVT, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL (WINAPI *next_fn)(EVT, DWORD, EVT *, DWORD, DWORD, PDWORD);
typedef BOOL (WINAPI *render_fn)(EVT, EVT, DWORD, DWORD, PVOID, PDWORD, PDWORD);
typedef BOOL (WINAPI *close_fn)(EVT);

#define BY_NAME_NEWEST_FIRST (1 | 0x200)        /* EvtQueryChannelPath, EvtQueryReverseDirection */
#define AS_XML 1                                /* EvtRenderEventXml */

int ph_winlog(const wchar_t *channel, const wchar_t *query, int max, int (*got)(void *ctx, const wchar_t *xml), void *ctx)
{
    HMODULE m = LoadLibraryExW(L"wevtapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    query_fn ask = m ? (query_fn)(void *)GetProcAddress(m, "EvtQuery") : NULL;
    next_fn next = m ? (next_fn)(void *)GetProcAddress(m, "EvtNext") : NULL;
    render_fn render = m ? (render_fn)(void *)GetProcAddress(m, "EvtRender") : NULL;
    close_fn done = m ? (close_fn)(void *)GetProcAddress(m, "EvtClose") : NULL;
    int n = -1, end = 0;
    EVT q = ask && next && render && done ? ask(NULL, channel, query, BY_NAME_NEWEST_FIRST) : NULL, e;
    DWORD k;
    if (q) n = 0;
    while (q && n < max && !end && next(q, 1, &e, 2000, 0, &k) && k) {
        DWORD need = 0, parts;
        render(NULL, e, AS_XML, 0, NULL, &need, &parts);
        wchar_t *x = need && need < 1u << 20 ? ph_alloc(need + sizeof *x) : NULL;
        if (x && render(NULL, e, AS_XML, need, x, &need, &parts)) { n++; end = got(ctx, x); }
        ph_free(x);
        done(e);
    }
    if (q) done(q);
    if (m) FreeLibrary(m);
    return n;
}
