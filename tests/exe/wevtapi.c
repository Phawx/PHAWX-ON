/* fake wevtapi.dll (Wine's is a stub): the System log is C:\hw\events.xml, an event a line, the newest first; "nolog 1": it
 * cannot be read. Only events whose number is in the query come */
#include "hw.h"
#include <string.h>
#define X __declspec(dllexport)
static FILE *f;
static char q[1024];
static wchar_t ev[64][4096];
static int at;
X void *WINAPI EvtQuery(void *s, LPCWSTR ch, LPCWSTR w, DWORD fl)
{
    unsigned long long v = 0;
    st_get("nolog", &v);
    hlog("EVENTS %ls flags %lx thread %s", ch, fl, GetCurrentThreadId() == GetWindowThreadProcessId(FindWindowW(L"PhawxON.main", NULL), NULL) ? "main" : "other");
    if (v) { SetLastError(5); return NULL; }
    WideCharToMultiByte(CP_ACP, 0, w, -1, q, sizeof q, NULL, NULL);
    f = fopen("C:\\hw\\events.xml", "r");
    at = 0;
    return (void *)1;
}
X BOOL WINAPI EvtNext(void *h, DWORD n, void **e, DWORD ms, DWORD fl, DWORD *got)
{
    static char l[4096];
    *got = 0;
    while (f && *got < n && fgets(l, sizeof l, f)) {
        char id[24] = "EventID=", *p = strstr(l, "<EventID>");
        if (!p) continue;
        sscanf(p + 9, "%7[0-9]", id + 8);
        p = strstr(q, id);
        if (!p || (p[strlen(id)] >= '0' && p[strlen(id)] <= '9')) continue;
        MultiByteToWideChar(CP_UTF8, 0, l, -1, ev[at % 64], 4096);
        e[(*got)++] = ev[at++ % 64];
    }
    if (*got) return TRUE;
    SetLastError(ERROR_NO_MORE_ITEMS);
    return FALSE;
}
X BOOL WINAPI EvtRender(void *c, void *e, DWORD fl, DWORD n, void *b, DWORD *used, DWORD *props)
{
    DWORD k = (lstrlenW(e) + 1) * 2;
    if (fl != 1 || k > n) return FALSE;
    memcpy(b, e, k);
    *used = k;
    return TRUE;
}
X BOOL WINAPI EvtClose(void *h) { if (h == (void *)1 && f) { fclose(f); f = NULL; } return TRUE; }
