#include "phawx.h"

/* What putting things back needs: the originals written down before a change, and
   locks that the crash path can get past. */

/* ---------- the journal ----------
   Under HKLM, so only administrators can write what this elevated app restores from.
   JR_BOOT: hardware registers. The key is volatile: Windows drops it with the kernel
   session, which is when a restart resets the hardware. It lives on through hibernation
   and fast startup, where the firmware may have reset a register, so whoever reads it
   checks that the hardware still holds what was written. JR_ANY: registry and power plan
   values, which outlive a restart. A key with nothing left in it is removed. */

static const wchar_t *const jkey[] = { L"Software\\PhawxON", L"Software\\PhawxON.Boot" };

int jr_get(int boot, const wchar_t *name, void *d, DWORD n)
{
    DWORD sz = n;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, jkey[boot], name, RRF_RT_REG_BINARY, NULL, d, &sz) != ERROR_SUCCESS) return 0;
    return (int)sz;
}

void jr_put(int boot, const wchar_t *name, const void *d, DWORD n)
{
    HKEY k;
    DWORD subs = 1, vals = 1;
    if (n) {
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, jkey[boot], 0, NULL, boot ? REG_OPTION_VOLATILE : 0, KEY_SET_VALUE,
                            NULL, &k, NULL))
            return;
        RegSetValueExW(k, name, 0, REG_BINARY, d, n);
        RegCloseKey(k);
        return;
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, jkey[boot], 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &k)) return;
    RegDeleteValueW(k, name);
    RegQueryInfoKeyW(k, NULL, NULL, NULL, &subs, NULL, NULL, &vals, NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    if (!subs && !vals) RegDeleteKeyW(HKEY_LOCAL_MACHINE, jkey[boot]);
}

/* on disk now: what comes next may take Windows down */
void jr_flush(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software", 0, KEY_QUERY_VALUE, &k)) return;     /* the whole hive: also a key that went */
    RegFlushKey(k);
    RegCloseKey(k);
}

/* ---------- registry values of Windows and the graphics driver ----------
   The journal entry is named after the value and holds what it was and what Phawx ON
   made of it. Once somebody else has changed the value, it is theirs. */

static DWORD rv_read(const ph_rv *r)
{
    DWORD v = 0, sz = sizeof v;
    LONG e = RegGetValueW(r->root, r->path, r->name, r->bin ? RRF_RT_REG_BINARY : RRF_RT_REG_DWORD, NULL, &v, &sz);
    return e == ERROR_SUCCESS ? v : RV_NONE;
}

static int rv_write(const ph_rv *r, DWORD v)
{
    if (v == RV_NONE) return reg_del_value(r->root, r->path, r->name) && rv_read(r) != RV_NONE ? -1 : 0;
    return r->bin ? reg_set_bin(r->root, r->path, r->name, &v, sizeof v) : reg_set_dword(r->root, r->path, r->name, v);
}

static int rv_same(const ph_rv *r, DWORD a, DWORD b)
{
    return a == b || (r->same && a != RV_NONE && b != RV_NONE && r->same(r->id, a, b));
}

static int rv_entry(const ph_rv *r, wchar_t *name, DWORD e[2])
{
    ph_swprintf(name, RV_NAME, L"%s\\%s", r->path, r->name);
    return jr_get(JR_ANY, name, e, 2 * sizeof e[0]) == 2 * sizeof e[0];
}

int rv_set(const ph_rv *r, DWORD v)
{
    wchar_t n[RV_NAME];
    DWORD e[2], cur = rv_read(r);
    if (cur == v) return 0;
    int had = rv_entry(r, n, e);
    if (!had || !rv_same(r, cur, e[1])) e[0] = cur;
    e[1] = v;
    jr_put(JR_ANY, n, e, sizeof e);
    if (!rv_write(r, v)) return 0;
    e[1] = cur;
    jr_put(JR_ANY, n, e, had ? sizeof e : 0);
    return -1;
}

int rv_held(const ph_rv *r)
{
    wchar_t n[RV_NAME];
    DWORD e[2];
    if (!rv_entry(r, n, e)) return 0;
    if (rv_same(r, rv_read(r), e[1])) return 1;
    jr_put(JR_ANY, n, NULL, 0);
    return 0;
}

int rv_back(const ph_rv *r, DWORD *was)
{
    wchar_t n[RV_NAME];
    DWORD e[2];
    if (!rv_held(r) || !rv_entry(r, n, e)) return 0;
    if (rv_write(r, e[0])) return -1;
    jr_put(JR_ANY, n, NULL, 0);
    if (was) *was = e[0];
    return 1;
}

/* ---------- locks on the crash path ----------
   The thread that crashed waits in the crash filter and never gives back what it holds.
   The thread that restores the hardware waits briefly, for threads that still run, and
   then takes the lock over. */

volatile DWORD ph_restore_tid;
volatile LONG ph_force;

int ph_restoring(void) { return ph_restore_tid && GetCurrentThreadId() == ph_restore_tid; }

void ph_lock(CRITICAL_SECTION *c)
{
    if (ph_restoring()) {
        for (int i = 0; i < 20; i++) {
            if (TryEnterCriticalSection(c)) return;
            Sleep(10);
        }
        InitializeCriticalSection(c);
    }
    EnterCriticalSection(c);
}

int ph_take(HANDLE mutex)
{
    int force = ph_force || ph_restoring();
    DWORD w = WaitForSingleObject(mutex, force ? 20 : 500);
    return w == WAIT_OBJECT_0 || w == WAIT_ABANDONED || force ? 0 : -1;
}
