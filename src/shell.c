#define COBJMACROS
#include "phawx.h"
#include <ole2.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <shlobj.h>
#include <sddl.h>
#include <taskschd.h>
#undef ShellExecute   /* the ANSI/Unicode macro would rename IShellDispatch2's method */

/* Phawx ON runs elevated, and ShellExecute from here would start the browser (and
   whatever it downloads) elevated too. Ask the desktop's Explorer to run it instead,
   which gives the user's normal token (Raymond Chen's IShellDispatch2 method). */
static int via_explorer(const wchar_t *target, const wchar_t *folder)
{
    IShellWindows *sw = NULL;
    IDispatch *disp = NULL, *bg = NULL, *app = NULL;
    IServiceProvider *sp = NULL;
    IShellBrowser *br = NULL;
    IShellView *sv = NULL;
    IShellFolderViewDual *fv = NULL;
    IShellDispatch2 *sd = NULL;
    VARIANT loc, empty, args, dir, op, show;
    BSTR file = NULL;
    long hwnd = 0;
    int ok = 0;

    VariantInit(&loc); VariantInit(&empty); VariantInit(&args);
    VariantInit(&dir); VariantInit(&op); VariantInit(&show);
    loc.vt = VT_I4;
    loc.lVal = CSIDL_DESKTOP;
    if (FAILED(CoCreateInstance(&CLSID_ShellWindows, NULL, CLSCTX_ALL, &IID_IShellWindows, (void **)&sw)) || !sw) goto out;
    if (IShellWindows_FindWindowSW(sw, &loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp) != S_OK || !disp) goto out;
    if (FAILED(IDispatch_QueryInterface(disp, &IID_IServiceProvider, (void **)&sp))) goto out;
    if (FAILED(IServiceProvider_QueryService(sp, &SID_STopLevelBrowser, &IID_IShellBrowser, (void **)&br))) goto out;
    if (FAILED(IShellBrowser_QueryActiveShellView(br, &sv)) || !sv) goto out;
    if (FAILED(IShellView_GetItemObject(sv, SVGIO_BACKGROUND, &IID_IDispatch, (void **)&bg)) || !bg) goto out;
    if (FAILED(IDispatch_QueryInterface(bg, &IID_IShellFolderViewDual, (void **)&fv))) goto out;
    if (FAILED(IShellFolderViewDual_get_Application(fv, &app)) || !app) goto out;
    if (FAILED(IDispatch_QueryInterface(app, &IID_IShellDispatch2, (void **)&sd))) goto out;
    file = SysAllocString(target);
    args.vt = dir.vt = op.vt = VT_BSTR;
    args.bstrVal = SysAllocString(L"");
    dir.bstrVal = SysAllocString(folder);
    op.bstrVal = SysAllocString(L"open");
    show.vt = VT_I4;
    show.lVal = SW_SHOWNORMAL;
    ok = file && args.bstrVal && dir.bstrVal && op.bstrVal &&
         SUCCEEDED(IShellDispatch2_ShellExecute(sd, file, args, dir, op, show));
out:
    if (file) SysFreeString(file);
    VariantClear(&args); VariantClear(&dir); VariantClear(&op);
    if (sd) IShellDispatch2_Release(sd);
    if (app) IDispatch_Release(app);
    if (fv) IShellFolderViewDual_Release(fv);
    if (bg) IDispatch_Release(bg);
    if (sv) IShellView_Release(sv);
    if (br) IShellBrowser_Release(br);
    if (sp) IServiceProvider_Release(sp);
    if (disp) IDispatch_Release(disp);
    if (sw) IShellWindows_Release(sw);
    return ok;
}

static int on_thread(LPTHREAD_START_ROUTINE fn, const wchar_t *s);

static int to_clipboard(const wchar_t *s)
{
    size_t n = ((size_t)lstrlenW(s) + 1) * sizeof(wchar_t);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!g) return -1;
    void *d = GlobalLock(g);
    if (!d) { GlobalFree(g); return -1; }
    CopyMemory(d, s, n);
    GlobalUnlock(g);
    if (!OpenClipboard(NULL)) { GlobalFree(g); return -1; }
    EmptyClipboard();
    int ok = SetClipboardData(CF_UNICODETEXT, g) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(g);
    return ok ? 0 : -1;
}

static DWORD WINAPI open_thread(LPVOID p)
{
    wchar_t *target = p;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!(SUCCEEDED(co) && via_explorer(target, L""))) {
        /* No Explorer desktop (e.g. a custom handheld shell). Starting the browser
           from here would run it as administrator, so hand over the link instead. */
        ph_log("shell: no explorer desktop to open %ls", target);
        wchar_t m[160];
        ph_swprintf(m, PH_ARRAY(m), to_clipboard(target) == 0 ? L"Copied to the clipboard: %s" : L"Open %s", target);
        ui_toast(m);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    ph_free(target);
    return 0;
}

int ph_open_url(const wchar_t *target)
{
    return target && target[0] ? on_thread(open_thread, target) : -1;
}

/* The user's own program or script. Phawx ON runs as administrator, and what it starts itself
   would too: anybody who can change that file, or the path in phawx.ini, would then own the PC.
   So the desktop's Explorer starts it (via_explorer): it runs with the user's normal rights, as
   after a double click, in its own folder, and is no child of Phawx ON. */
static DWORD WINAPI run_thread(LPVOID p)
{
    wchar_t *file = p, dir[MAX_PATH];
    int n = lstrlenW(file);
    while (n > 0 && file[n - 1] != L'\\') n--;
    lstrcpynW(dir, file, n > 3 ? PH_CLAMP(n, 1, MAX_PATH) : PH_CLAMP(n + 1, 1, MAX_PATH));      /* "C:\" keeps its end */
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int ok = SUCCEEDED(co) && via_explorer(file, dir);
    ph_log("run: %ls in %ls: %s", file, dir, ok ? "started by Explorer" : "no Explorer desktop, not started");
    wchar_t m[160];
    ph_swprintf(m, PH_ARRAY(m), ok ? L"Started %s" : L"Explorer is not running: %s not started", file + n);
    ui_toast(m);
    if (SUCCEEDED(co)) CoUninitialize();
    ph_free(file);
    return 0;
}

static int on_thread(LPTHREAD_START_ROUTINE fn, const wchar_t *s)
{
    wchar_t *copy = ph_alloc(((size_t)lstrlenW(s) + 1) * sizeof *copy);
    if (!copy) return -1;
    lstrcpyW(copy, s);
    HANDLE t = CreateThread(NULL, 0, fn, copy, 0, NULL);
    if (!t) { ph_free(copy); return -1; }
    CloseHandle(t);
    return 0;
}

int ph_run_user(const wchar_t *file) { return on_thread(run_thread, file); }

/* ---------- a file dialog ----------
   On a thread of its own: its message loop must not swallow what the main one waits for. */

typedef struct { int what; const wchar_t *title, *kinds; } pick;
static pick asked;
static volatile LONG picking;

static DWORD WINAPI pick_thread(LPVOID p)
{
    const pick *a = p;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog *d = NULL;
    IShellItem *it = NULL;
    wchar_t *s = NULL, *copy;
    if (SUCCEEDED(co) && SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d)) && d) {
        COMDLG_FILTERSPEC f[] = { { L"Programs", a->kinds }, { L"All files", L"*.*" } };
        IFileOpenDialog_SetOptions(d, FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NODEREFERENCELINKS | FOS_DONTADDTORECENT | FOS_NOCHANGEDIR);
        IFileOpenDialog_SetFileTypes(d, PH_ARRAY(f), f);
        IFileOpenDialog_SetTitle(d, a->title);
        if (SUCCEEDED(IFileOpenDialog_Show(d, NULL)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &it)) && it &&
            SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &s)) && s && (copy = ph_alloc(((size_t)lstrlenW(s) + 1) * sizeof *copy))) {
            lstrcpyW(copy, s);
            if (!PostMessageW(g_main, WM_PH_PICKED, (WPARAM)a->what, (LPARAM)copy)) ph_free(copy);
        }
        CoTaskMemFree(s);
        if (it) IShellItem_Release(it);
        IFileOpenDialog_Release(d);
    } else ui_toast(L"Could not open the file dialog");
    if (SUCCEEDED(co)) CoUninitialize();
    InterlockedExchange(&picking, 0);
    return 0;
}

void ph_pick_file(int what, const wchar_t *title, const wchar_t *kinds)
{
    if (InterlockedExchange(&picking, 1)) return;
    asked = (pick){ what, title, kinds };
    ui_show(0);             /* the menu stays above every other window */
    if (input_has_pad()) ui_toast(L"LB / RB: next part of the window  \x00B7  A: open  \x00B7  B: cancel");
    HANDLE t = CreateThread(NULL, 0, pick_thread, &asked, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&picking, 0);
}

/* ---------- "Start with Windows" ----------
   A task made by schtasks.exe gets the Task Scheduler's defaults: not started on
   battery, closed when the charger is pulled and after 72 hours. schtasks can only
   change those through an XML file, so the task is registered over COM instead. */

static const GUID clsid_tasks = { 0x0f87369f, 0xa4e5, 0x4cfc, { 0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd } };
static const GUID iid_tasks = { 0x2faba4c7, 0x4da9, 0x4013, { 0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85 } };

static const wchar_t *const run_always[] = {
    L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>",
    L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>",
    L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>",
};

#define PH_TASK L"PhawxON"

static ITaskFolder *task_root(void)
{
    ITaskService *ts = NULL;
    ITaskFolder *f = NULL;
    VARIANT none;
    VariantInit(&none);
    if (FAILED(CoCreateInstance(&clsid_tasks, NULL, CLSCTX_INPROC_SERVER, &iid_tasks, (void **)&ts)) || !ts) return NULL;
    BSTR root = SysAllocString(L"\\");
    if (!root || FAILED(ITaskService_Connect(ts, none, none, none, none)) || FAILED(ITaskService_GetFolder(ts, root, &f)))
        f = NULL;
    SysFreeString(root);
    ITaskService_Release(ts);
    return f;
}

/* a path as XML text; in a path only & needs it */
static void xml_path(const wchar_t *s, wchar_t *out, int n)
{
    int k = 0;
    for (; *s && k < n - 6; s++) {
        out[k++] = *s;
        if (*s == L'&') { lstrcpyW(out + k, L"amp;"); k += 4; }
    }
    out[k] = 0;
}

/* the program a task's XML starts, without quotes, as XML text */
static int task_exe(const wchar_t *xml, wchar_t *out, int n)
{
    const wchar_t *s = wcsstr(xml, L"<Command>"), *e = s ? wcsstr(s, L"</Command>") : NULL;
    if (!e) return -1;
    s += 9;
    if (*s == L'"') s++;
    if (e > s && e[-1] == L'"') e--;
    lstrcpynW(out, s, e - s + 1 < n ? (int)(e - s) + 1 : n);
    return 0;
}

static int task_read(ITaskFolder *f, const wchar_t *exe)
{
    IRegisteredTask *t = NULL;
    BSTR name = SysAllocString(PH_TASK), xml = NULL;
    wchar_t cmd[MAX_PATH + 32], me[MAX_PATH + 32];
    VARIANT_BOOL en = VARIANT_FALSE;
    int st = -1;
    HRESULT hr = name ? ITaskFolder_GetTask(f, name, &t) : E_OUTOFMEMORY;
    SysFreeString(name);
    if (FAILED(hr) || !t) return hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? TASK_NONE : -1;
    if (SUCCEEDED(IRegisteredTask_get_Xml(t, &xml)) && xml && SUCCEEDED(IRegisteredTask_get_Enabled(t, &en))) {
        xml_path(exe, me, PH_ARRAY(me));
        if (!en || task_exe(xml, cmd, PH_ARRAY(cmd))) {
            st = TASK_NONE;                 /* switched off in the Task Scheduler, or not ours: left as it is */
        } else if (lstrcmpiW(cmd, me)) {
            st = GetFileAttributesW(cmd) == INVALID_FILE_ATTRIBUTES && !wcschr(cmd, L'&') ? TASK_MOVED : TASK_OTHER;
        } else {
            st = TASK_ON;
            for (int i = 0; i < PH_ARRAY(run_always); i++)
                if (!wcsstr(xml, run_always[i])) st = TASK_OLD;
        }
    }
    SysFreeString(xml);
    IRegisteredTask_Release(t);
    return st;
}

static wchar_t *user_sid(void)
{
    HANDLE tok;
    wchar_t *s = NULL;
    union { TOKEN_USER u; BYTE b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } tu;
    DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return NULL;
    if (!GetTokenInformation(tok, TokenUser, &tu, sizeof tu, &n) || !ConvertSidToStringSidW(tu.u.User.Sid, &s)) s = NULL;
    CloseHandle(tok);
    return s;
}

static int task_write(ITaskFolder *f, const wchar_t *exe)
{
    wchar_t cmd[MAX_PATH + 32], x[1600], *sid = user_sid();
    IRegisteredTask *t = NULL;
    VARIANT none;
    VariantInit(&none);
    if (!sid) return -1;
    xml_path(exe, cmd, PH_ARRAY(cmd));
    /* five seconds after this user signs in, with the full administrator token */
    ph_swprintf(x, PH_ARRAY(x),
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
        L"<Triggers><LogonTrigger><UserId>%s</UserId><Delay>PT5S</Delay></LogonTrigger></Triggers>"
        L"<Principals><Principal id=\"Author\"><UserId>%s</UserId><LogonType>InteractiveToken</LogonType>"
        L"<RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
        L"<Settings>%s%s%s</Settings>"
        L"<Actions Context=\"Author\"><Exec><Command>\"%s\"</Command><Arguments>/tray</Arguments></Exec></Actions></Task>",
        sid, sid, run_always[0], run_always[1], run_always[2], cmd);
    LocalFree(sid);
    BSTR name = SysAllocString(PH_TASK), xml = SysAllocString(x);
    HRESULT hr = name && xml ? ITaskFolder_RegisterTask(f, name, xml, TASK_CREATE_OR_UPDATE, none, none,
                                                        TASK_LOGON_INTERACTIVE_TOKEN, none, &t) : E_OUTOFMEMORY;
    if (t) IRegisteredTask_Release(t);
    SysFreeString(name);
    SysFreeString(xml);
    if (FAILED(hr)) ph_log("task: not registered (%lx)", hr);
    return FAILED(hr) ? -1 : 0;
}

static int task_delete(ITaskFolder *f)
{
    BSTR name = SysAllocString(PH_TASK);
    HRESULT hr = name ? ITaskFolder_DeleteTask(f, name, 0) : E_OUTOFMEMORY;
    SysFreeString(name);
    return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? 0 : -1;
}

enum { T_READ, T_WRITE, T_DELETE };

static int task_do(int what)
{
    wchar_t exe[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    int r = -1;
    if (!len || len >= MAX_PATH) return -1;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ITaskFolder *f = task_root();
    if (f) {
        r = what == T_READ ? task_read(f, exe) : what == T_WRITE ? task_write(f, exe) : task_delete(f);
        ITaskFolder_Release(f);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return r;
}

/* TDP\Sleep_Lid_Fix, which the scripts for handhelds register: at every waking it looks and hibernates, beside
   the app's own rule. Only switched off, never deleted: it is theirs */
int task_script(int on)
{
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ITaskFolder *f = task_root();
    IRegisteredTask *t = NULL;
    BSTR name = SysAllocString(L"TDP\\Sleep_Lid_Fix");
    VARIANT_BOOL en;
    int r = -1;
    if (f && name && SUCCEEDED(ITaskFolder_GetTask(f, name, &t)) && t) {
        if (on >= 0) IRegisteredTask_put_Enabled(t, on ? VARIANT_TRUE : VARIANT_FALSE);
        if (SUCCEEDED(IRegisteredTask_get_Enabled(t, &en))) r = en != VARIANT_FALSE;
        IRegisteredTask_Release(t);
    }
    SysFreeString(name);
    if (f) ITaskFolder_Release(f);
    if (SUCCEEDED(co)) CoUninitialize();
    return r;
}

int task_state(void) { return task_do(T_READ); }
int task_set(int on) { return task_do(on ? T_WRITE : T_DELETE); }

/* ---------- restart into the BIOS ----------
   UEFI firmware says in OsIndicationsSupported that it can open its setup at the next start,
   and OsIndications asks it to: bit 0 in both (UEFI specification, 8.5.4). The firmware clears
   the request itself. */

static int privilege(const wchar_t *name)
{
    HANDLE t;
    TOKEN_PRIVILEGES p = { 1, { { { 0, 0 }, SE_PRIVILEGE_ENABLED } } };
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) return 0;
    int ok = LookupPrivilegeValueW(NULL, name, &p.Privileges[0].Luid) && AdjustTokenPrivileges(t, FALSE, &p, 0, NULL, NULL) &&
             GetLastError() == ERROR_SUCCESS;
    CloseHandle(t);
    return ok;
}

int ph_firmware(int go)
{
    static const wchar_t uefi[] = L"{8BE4DF61-93CA-11D2-AA0D-00E098032B8C}", name[] = L"OsIndications";
    uint64_t can = 0, on = 0;
    if (!privilege(SE_SYSTEM_ENVIRONMENT_NAME) ||
        GetFirmwareEnvironmentVariableW(L"OsIndicationsSupported", uefi, &can, sizeof can) != sizeof can || !(can & 1)) return -1;
    if (!go) return 0;
    if (GetFirmwareEnvironmentVariableW(name, uefi, &on, sizeof on) != sizeof on) on = 0;
    on |= 1;
    if (!SetFirmwareEnvironmentVariableW(name, uefi, &on, sizeof on)) return -1;
    if (privilege(SE_SHUTDOWN_NAME) &&
        ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED)) return 0;
    on &= ~1ull;
    SetFirmwareEnvironmentVariableW(name, uefi, &on, sizeof on);
    return -1;
}
