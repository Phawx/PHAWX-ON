/* Tests of the parts of Phawx ON that decide what may run as administrator, built for
   Windows and run under Wine off it: the owner and permission check of util.c on
   hand-made security descriptors, and the task helpers of shell.c.

   make wintest (part of make test) */
#include "../src/shell.c"      /* first: it sets COBJMACROS for the Windows headers */
#include "../src/util.c"
#include <stdio.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* what they need from the rest of Phawx ON */
const wchar_t *cfg_dir(void) { return L"."; }
void ui_toast(const wchar_t *m) { (void)m; }
int input_has_pad(void) { return 0; }
HWND g_main;
void ui_show(int s) { (void)s; }

static int safe(const char *sddl)
{
    PSECURITY_DESCRIPTOR sd;
    PSID owner = NULL;
    PACL acl = NULL;
    BOOL b, has = FALSE;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl, SDDL_REVISION_1, &sd, NULL)) {
        printf("  bad SDDL %s\n", sddl);
        return -1;
    }
    GetSecurityDescriptorOwner(sd, &owner, &b);
    GetSecurityDescriptorDacl(sd, &has, &acl, &b);
    int r = acl_safe(owner, has ? acl : NULL);
    LocalFree(sd);
    return r;
}

#define TI "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464"
#define ME "S-1-5-21-1004336348-1177238915-682003330-1001"
/* a folder made in C:\Program Files by an elevated program, with what it inherits */
#define PF_DACL "D:AI(A;ID;FA;;;" TI ")(A;CIIOID;GA;;;" TI ")(A;ID;FA;;;SY)(A;OICIIOID;GA;;;SY)(A;ID;FA;;;BA)" \
                "(A;OICIIOID;GA;;;BA)(A;ID;0x1200a9;;;BU)(A;OICIIOID;GXGR;;;BU)(A;OICIIOID;GA;;;CO)" \
                "(A;ID;0x1200a9;;;AC)(A;OICIIOID;GXGR;;;AC)(A;ID;0x1200a9;;;S-1-15-2-2)(A;OICIIOID;GXGR;;;S-1-15-2-2)"
#define FILE_DACL "D:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)(A;ID;0x1200a9;;;BU)(A;ID;0x1200a9;;;AC)(A;ID;0x1200a9;;;S-1-15-2-2)"

static void t_acl(void)
{
    /* an ordinary install */
    CHECK(safe("O:BA" PF_DACL) == 1);
    CHECK(safe("O:BAG:S-1-5-21-1004336348-1177238915-682003330-513" PF_DACL) == 1);
    CHECK(safe("O:BA" FILE_DACL) == 1);
    CHECK(safe("O:SY" FILE_DACL) == 1);
    CHECK(safe("O:" TI PF_DACL) == 1);
    CHECK(safe("O:BAD:(A;;FA;;;BA)(A;;0x1200a9;;;WD)") == 1);
    CHECK(safe("O:BAD:(A;;FA;;;BA)(A;;FA;;;OW)") == 1);              /* OWNER RIGHTS: the owner is Administrators */
    CHECK(safe("O:BAD:(D;;FA;;;" ME ")(A;;FA;;;BA)") == 1);
    CHECK(safe("O:BAD:") == 1);                                      /* empty: nobody */
    /* moved in from Downloads: still the user's */
    CHECK(safe("O:" ME PF_DACL) == 0);
    CHECK(safe("O:" ME FILE_DACL) == 0);
    CHECK(safe("O:BUD:(A;;FA;;;BA)") == 0);
    CHECK(safe("O:BAD:(A;;FA;;;BA)(A;ID;FA;;;" ME ")") == 0);
    /* each right that is enough to change or replace it */
    static const char *const rights[] = { "FA", "GA", "GW", "FW", "0x2", "0x4", "0x10", "0x40", "0x100", "SD", "WD", "WO", "0x1301bf" };
    static const char *const who[] = { "BU", "AU", "WD", "IU", "AC", ME };
    for (int i = 0; i < PH_ARRAY(rights); i++)
        for (int k = 0; k < PH_ARRAY(who); k++) {
            char s[256];
            snprintf(s, sizeof s, "O:BAD:(A;;FA;;;BA)(A;;%s;;;%s)", rights[i], who[k]);
            CHECK(safe(s) == 0);
        }
    CHECK(safe("O:BA") == 0);                                       /* no DACL at all: everyone */
    /* names that only look alike */
    CHECK(safe("O:S-1-5-32-545D:(A;;FA;;;BA)") == 0);
    CHECK(safe("O:S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478465D:(A;;FA;;;BA)") == 0);
    CHECK(safe("O:S-1-3-0D:(A;;FA;;;BA)") == 0);
}

static void t_path(void)
{
    CHECK(ph_path_protected(L"C:\\Program Files\\PhawxON\\PhawxON.exe"));
    CHECK(!ph_path_protected(L"C:\\Program Files (x64)\\PhawxON.exe"));
    CHECK(!ph_path_protected(L"C:\\Program Files"));
    CHECK(!ph_path_protected(L"C:\\Users\\u\\Downloads\\PhawxON.exe"));
    CHECK(!ph_path_safe(L"C:\\Users\\u\\Downloads\\PhawxON.exe"));
    CHECK(!ph_path_safe(L"C:\\Program Files\\not there\\PhawxON.exe"));
}

static void t_task(void)
{
    wchar_t b[MAX_PATH + 32];
    CHECK(!task_exe(L"<Exec><Command>\"C:\\a b\\PhawxON.exe\"</Command><Arguments>/tray</Arguments>", b, PH_ARRAY(b)) &&
          !lstrcmpW(b, L"C:\\a b\\PhawxON.exe"));
    CHECK(!task_exe(L"<Command>C:\\x\\PhawxON.exe</Command>", b, PH_ARRAY(b)) && !lstrcmpW(b, L"C:\\x\\PhawxON.exe"));
    CHECK(!task_exe(L"<Command></Command>", b, PH_ARRAY(b)) && !b[0]);
    CHECK(task_exe(L"<Actions/>", b, PH_ARRAY(b)) == -1);
    CHECK(!task_exe(L"<Command>C:\\long</Command>", b, 4) && !lstrcmpW(b, L"C:\\"));
    xml_path(L"C:\\Tom & Co\\PhawxON.exe", b, PH_ARRAY(b));
    CHECK(!lstrcmpW(b, L"C:\\Tom &amp; Co\\PhawxON.exe"));

    /* the real Task Scheduler interface, for this program. Wine's reads the XML and hands
       back the settings it understood, without triggers and actions; those are checked in
       tests/exe/case_autostart.sh */
    wchar_t me[MAX_PATH];
    GetModuleFileNameW(NULL, me, MAX_PATH);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ITaskFolder *f = task_root();
    CHECK(f != NULL);
    if (f) {
        CHECK(task_delete(f) == 0);
        CHECK(task_read(f, me) == TASK_NONE);
        CHECK(task_write(f, me) == 0);
        BSTR name = SysAllocString(PH_TASK), xml = NULL;
        IRegisteredTask *t = NULL;
        CHECK(SUCCEEDED(ITaskFolder_GetTask(f, name, &t)) && SUCCEEDED(IRegisteredTask_get_Xml(t, &xml)));
        for (int i = 0; i < PH_ARRAY(run_always); i++) CHECK(xml && wcsstr(xml, run_always[i]));
        CHECK(task_delete(f) == 0);
        CHECK(task_read(f, me) == TASK_NONE);
        ITaskFolder_Release(f);
    }
    CoUninitialize();
}

int main(void)
{
    t_acl();
    t_path();
    t_task();
    printf("win_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
