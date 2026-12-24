/* fake taskschd.dll: one folder and the task PhawxON, whose XML is kept word for word in C:\hw\task.xml (UTF-8). Only
 * what Phawx ON calls; anything else is a null call and shows at once. "task_off 1": disabled in the Task Scheduler.
 * "lidtask 1": the scripts' task TDP\Sleep_Lid_Fix is there and on, 0 = off */
#define COBJMACROS
#include "hw.h"
#include <ole2.h>
#include <taskschd.h>
#define TASK "C:\\hw\\task.xml"
static HRESULT WINAPI qi(void *t, REFIID i, void **o) { *o = t; return S_OK; }
static ULONG WINAPI one(void *t) { return 1; }
static HRESULT WINAPI t_xml(IRegisteredTask *t, BSTR *x)
{
    static char b[8192];
    static wchar_t w[8192];
    FILE *f = fopen(TASK, "rb");
    if (!f) return E_FAIL;
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    fclose(f);
    MultiByteToWideChar(CP_UTF8, 0, b, -1, w, 8192);
    *x = SysAllocString(w);
    return S_OK;
}
static HRESULT WINAPI t_en(IRegisteredTask *t, VARIANT_BOOL *e)
{
    unsigned long long v = 0;
    st_get("task_off", &v);
    *e = v ? VARIANT_FALSE : VARIANT_TRUE;
    return S_OK;
}
static HRESULT WINAPI l_en(IRegisteredTask *t, VARIANT_BOOL *e)
{
    unsigned long long v = 0;
    st_get("lidtask", &v);
    *e = v ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;
}
static HRESULT WINAPI l_put(IRegisteredTask *t, VARIANT_BOOL e) { hlog("TASK lid %d", e != 0); st_set("lidtask", e != 0); return S_OK; }
static IRegisteredTaskVtbl lv = {.QueryInterface = (void *)qi, .AddRef = (void *)one, .Release = (void *)one,
                                 .get_Enabled = l_en, .put_Enabled = l_put};
static IRegisteredTask lid = {&lv};
static IRegisteredTaskVtbl tv = {.QueryInterface = (void *)qi, .AddRef = (void *)one, .Release = (void *)one,
                                 .get_Xml = t_xml, .get_Enabled = t_en};
static IRegisteredTask task = {&tv};
static HRESULT WINAPI f_get(ITaskFolder *f, BSTR p, IRegisteredTask **t)
{
    unsigned long long v;
    if (!lstrcmpiW(p, L"TDP\\Sleep_Lid_Fix")) {
        if (!st_get("lidtask", &v)) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        *t = &lid;
        return S_OK;
    }
    hlog("TASK read %ls", p);
    if (GetFileAttributesA(TASK) == INVALID_FILE_ATTRIBUTES) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    *t = &task;
    return S_OK;
}
static HRESULT WINAPI f_del(ITaskFolder *f, BSTR p, LONG fl)
{
    hlog("TASK delete %ls", p);
    return DeleteFileA(TASK) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}
static HRESULT WINAPI f_reg(ITaskFolder *f, BSTR p, BSTR x, LONG fl, VARIANT u, VARIANT pw, TASK_LOGON_TYPE l, VARIANT sd,
                            IRegisteredTask **t)
{
    static char b[8192];
    hlog("TASK write %ls flags %ld logon %d", p, fl, (int)l);
    WideCharToMultiByte(CP_UTF8, 0, x, -1, b, sizeof b, NULL, NULL);
    FILE *o = fopen(TASK, "wb");
    if (!o) return E_ACCESSDENIED;
    fputs(b, o);
    fclose(o);
    *t = &task;
    return S_OK;
}
static ITaskFolderVtbl fv = {.QueryInterface = (void *)qi, .AddRef = (void *)one, .Release = (void *)one,
                             .GetTask = f_get, .DeleteTask = f_del, .RegisterTask = f_reg};
static ITaskFolder folder = {&fv};
static HRESULT WINAPI s_con(ITaskService *s, VARIANT a, VARIANT b, VARIANT c, VARIANT d) { return S_OK; }
static HRESULT WINAPI s_get(ITaskService *s, BSTR p, ITaskFolder **f) { *f = &folder; return S_OK; }
static ITaskServiceVtbl sv = {.QueryInterface = (void *)qi, .AddRef = (void *)one, .Release = (void *)one,
                              .Connect = s_con, .GetFolder = s_get};
static ITaskService service = {&sv};
static HRESULT WINAPI c_new(IClassFactory *c, IUnknown *o, REFIID i, void **p) { *p = &service; return S_OK; }
static IClassFactoryVtbl cv = {(void *)qi, (void *)one, (void *)one, c_new, NULL};
static IClassFactory factory = {&cv};
__declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID i, void **p) { *p = &factory; return S_OK; }
