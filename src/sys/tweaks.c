#include "phawx.h"
#include "sleep.h"
#include <powrprof.h>

#define DEL RV_NONE
#define UNK 0xFFFFFFFEu

typedef struct { HKEY root; const wchar_t *path, *name; } regval;

typedef struct tweak {
    const char    *key;
    const wchar_t *label;
    uint16_t       flags;
    uint8_t        reboot;
    regval         rv[2];
    const wchar_t *const *choices;   /* NULL = toggle */
    DWORD          vals[4];          /* per position; DEL = value removed */
    DWORD          absent;           /* value assumed when missing; UNK = unknown */
    int            build_min, build_max;
    int          (*avail)(void);
    DWORD          also;             /* with it, the second value holds this whenever the first one is there */
    const wchar_t *sub, *ask;        /* the second line; the question before it is turned on (CF_CONFIRM) */
    int16_t        order;            /* on the Sleep page; 0 = in the Windows section of System */
} tweak;

static int ms_avail(void);
static int smt_avail(void);
static int act_avail(void);
#define POWER L"SYSTEM\\CurrentControlSet\\Control\\Power"
#define MEMMAN L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management"

static const wchar_t *const kbd_ch[] = { L"Never", L"No keyboard", L"Always", NULL };

#define HKCU HKEY_CURRENT_USER
#define HKLM HKEY_LOCAL_MACHINE

static const tweak tweaks[] = {
    { "sys.gamemode", L"Game Mode", 0, 0,
      { { HKCU, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled" } },
      NULL, { 0, 1 }, 1, 0, 0, NULL, 0, L"May bring its own EPP and cores" },
    /* the switch "Allow your controller to open Game Bar" (Microsoft's list of Windows 11 settings); its
       default is not the same in every version, so a value that is not there shows none */
    { "sys.guidebar", L"Guide button opens Game Bar", 0, 0,
      { { HKCU, L"Software\\Microsoft\\GameBar", L"UseNexusForGameBarEnabled" } },
      NULL, { 0, 1 }, UNK, 0, 0, NULL, 0, L"Off: it opens Phawx ON alone" },
    { "sys.padkeys", L"Controller as keyboard in Windows", 0, 0,
      { { HKLM, L"SOFTWARE\\Microsoft\\Input\\Settings\\ControllerProcessor\\ControllerToVKMapping", L"Enabled" } },
      NULL, { 0, 1 }, 1, 22000, 0, NULL, 0, L"Off: no double presses with Steam" },
    { "sys.gamecapture", L"Game Bar capture", 0, 0,
      { { HKCU, L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled" },
        { HKCU, L"System\\GameConfigStore", L"GameDVR_Enabled" } },
      NULL, { 0, 1 }, UNK, 0, 0, NULL },
    { "sys.hags", L"GPU hardware scheduling", 0, 1,
      { { HKLM, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode" } },
      NULL, { 1, 2 }, UNK, 19041, 0, NULL },
    { "sys.touchkbd", L"Touch keyboard on tap", 0, 0,
      { { HKCU, L"Software\\Microsoft\\TabletTip\\1.7", L"TouchKeyboardTapInvoke" } },
      kbd_ch, { 0, 1, 2 }, 1, 22000, 0, NULL },
    { "sys.touchkbd", L"Touch keyboard on tap", 0, 0,
      { { HKCU, L"Software\\Microsoft\\TabletTip\\1.7", L"EnableDesktopModeAutoInvoke" } },
      NULL, { 0, 1 }, 0, 0, 21999, NULL },
    { "sys.nomodernstandby", L"Disable Modern Standby", CF_DANGER | CF_ADVANCED, 1,
      { { HKLM, POWER, L"PlatformAoAcOverride" } },
      NULL, { DEL, 0 }, DEL, 0, 0, ms_avail, 0, L"Stays after exit, needs a Windows restart",
      L"Most handhelds have no other kind of sleep. After a restart the power button may then only turn off the screen, or hibernate. "
      L"Some do not wake up from the old kind of sleep. Try it when you can do without this PC for a while. It stays until you turn "
      L"this off and restart again.", SO_OTHER + 9 },
    /* Dell documents it for administrators; the plan's own setting comes first (sleep.c shows this row when that did not do) */
    { "sleep.netforce", L"Force the network off asleep", CF_CONFIRM, 1,
      { { HKLM, POWER, L"EnforceDisconnectedStandby" } },
      NULL, { DEL, 1 }, DEL, 0, 0, ms_avail, 0, L"It stayed on last time. Needs a restart",
      L"The network was on in the last sleep although it is set to Off. This tells Windows to turn it off in every sleep. "
      L"Restart Windows afterwards. It stays until you turn this off and restart again.", SO_WHILE + 4 },
    /* a value that scripts set to 0. Windows writes it into its log as the actions it may take against drain in
       standby; it is not documented, and no reason was ever given for the 0 */
    { "sleep.actions", L"Let Windows act against drain", 0, 1,
      { { HKLM, POWER L"\\ModernSleep", L"EnabledActions" } },
      NULL, { 0, DEL }, DEL, 0, 0, act_avail, 0, L"A script turned it off. Needs a restart", NULL, SO_FIX + 3 },
    /* handhelds that start SteamOS or Bazzite too: Linux keeps the PC's clock in UTC */
    { "sys.utc", L"PC clock in UTC", CF_ADVANCED, 1,
      { { HKLM, L"SYSTEM\\CurrentControlSet\\Control\\TimeZoneInformation", L"RealTimeIsUniversal" } },
      NULL, { DEL, 1 }, DEL, 0, 0, NULL, 0, L"For Linux beside Windows. Needs a restart" },
    /* Microsoft's own switch, documented (KB4073119) for Intel's TSX, MDS and L1TF flaws "with
       Hyper-Threading disabled": it also turns on every protection of that list */
    { "sys.nosmt", L"One thread per core (no SMT)", CF_DANGER | CF_ADVANCED, 1,
      { { HKLM, MEMMAN, L"FeatureSettingsOverride" }, { HKLM, MEMMAN, L"FeatureSettingsOverrideMask" } },
      NULL, { DEL, 8264 }, DEL, 0, 0, smt_avail, 3, L"Slower protections too. Needs a restart",
      L"After a restart Windows uses one thread of each core: half as many threads, less power per core, and most programs that "
      L"use all cores get slower. The same Windows switch also turns on every protection against Spectre, Meltdown, MDS, L1TF "
      L"and Speculative Store Bypass, which costs speed too. It stays on until you turn it off and restart again." },
};

#define NT PH_ARRAY(tweaks)

static ph_ctl ctls[NT + 1];

static int ms_avail(void)
{
    SYSTEM_POWER_CAPABILITIES pc;
    DWORD v;
    if (!reg_get_dword(HKLM, POWER, L"PlatformAoAcOverride", &v)) return 1;
    return GetPwrCapabilities(&pc) && pc.spare2[2]; /* AoAc */
}

/* only where a script set it to 0, or Phawx ON took that away */
static int act_avail(void)
{
    DWORD v;
    ph_rv r = { HKLM, POWER L"\\ModernSleep", L"EnabledActions", 0, 0, NULL };
    return rv_held(&r) || (!reg_get_dword(HKLM, r.path, r.name, &v) && !v);
}

int ph_sleep_caps(void)
{
    SYSTEM_POWER_CAPABILITIES pc = { 0 };
    if (!GetPwrCapabilities(&pc)) return -1;
    /* HiberFileType, since Windows 10: 1 = HIBERFILE_TYPE_REDUCED, which Windows does not hibernate into */
    int small = pc.HiberFilePresent && pc.spare3[0] == 1;
    return (pc.spare2[2] ? PC_MODERN : 0) | (pc.SystemS3 ? PC_S3 : 0) | (pc.SystemS4 && pc.HiberFilePresent && !small ? PC_HIBER : 0) | (small ? PC_REDUCED : 0) |
           (pc.LidPresent ? PC_LID : 0) | (pc.SystemBatteriesPresent ? PC_BATTERY : 0);
}

/* for AMD, Microsoft does not say what the switch does; one that is there can still be taken back */
static int smt_avail(void)
{
    DWORD v;
    return (g_plat.vendor == VENDOR_INTEL && g_plat.nlogical > g_plat.ncores) || (!reg_get_dword(HKLM, MEMMAN, L"FeatureSettingsOverride", &v) && v == 8264);
}

int ph_win_build(void)
{
    wchar_t b[16];
    int n = 0;
    if (reg_get_str(HKLM, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber", b, PH_ARRAY(b)))
        return 0;
    for (const wchar_t *p = b; *p >= L'0' && *p <= L'9'; p++) n = n * 10 + (*p - L'0');
    return n;
}

static int npos(const tweak *t)
{
    int n = 0;
    if (!t->choices) return 2;
    while (t->choices[n]) n++;
    return n;
}

static int t_get(ph_ctl *c, int32_t *out)
{
    const tweak *t = c->ctx;
    DWORD v;
    if (reg_get_dword(t->rv[0].root, t->rv[0].path, t->rv[0].name, &v)) v = t->absent;
    if (v == UNK) return -1;
    for (int i = 0, n = npos(t); i < n; i++)
        if (t->vals[i] == v) { *out = i; return 0; }
    if (t->also) { *out = 0; return 0; }        /* a choice of protections, with SMT as it is */
    if (!t->choices && v != DEL) { *out = v != t->vals[0]; return 0; }
    return -1;
}

/* the originals are in the journal (restore.c), also across runs */
static int each(const tweak *t, int (*fn)(const ph_rv *r))
{
    int n = 0;
    for (int i = 0; i < 2 && t->rv[i].name; i++) {
        ph_rv r = { t->rv[i].root, t->rv[i].path, t->rv[i].name, 0, 0, NULL };
        int k = fn(&r);
        if (k < 0) return -1;
        n += k;
    }
    return n;
}

static int back(const ph_rv *r) { return rv_back(r, NULL); }

static DWORD to_set;
static int put(const ph_rv *r) { return rv_set(r, to_set); }

static int t_set(ph_ctl *c, int32_t pos)
{
    const tweak *t = c->ctx;
    if (pos < 0 || pos >= npos(t)) return -1;
    int32_t old = -1;
    t_get(c, &old);
    to_set = t->vals[pos];
    /* off means as it was: another value there is somebody else's choice of protections */
    if (t->also && !pos) { if (each(t, back) < 0) return -1; }
    else {
        ph_rv a = { t->rv[1].root, t->rv[1].path, t->rv[1].name, 0, 0, NULL };
        if (t->also) {
            ph_rv f = { t->rv[0].root, t->rv[0].path, t->rv[0].name, 0, 0, NULL };
            if (rv_set(&f, to_set) || rv_set(&a, t->also)) { each(t, back); return -1; }
        } else if (each(t, put)) return -1;
    }
    if (old != pos && t->reboot) ui_toast(L"Restart Windows to apply");
    return 0;
}

static void t_release(ph_ctl *c)
{
    const tweak *t = c->ctx;
    if (each(t, back) > 0 && t->reboot) ui_toast(L"Restart Windows to apply");
}

static int sub_text(const ph_ctl *c, wchar_t *b, int n)
{
    const tweak *t = c->ctx;
    int caps;
    if (t->avail == ms_avail && c->active && t->vals[1] == 0 && (caps = ph_sleep_caps()) >= 0 && !(caps & (PC_MODERN | PC_S3))) {
        lstrcpynW(b, L"This PC has no other sleep: turn it off", n);
        return TONE_BAD;
    }
    lstrcpynW(b, t->sub ? t->sub : L"Stays after exit, needs a Windows restart", n);
    return TONE_DIM;
}

static int t_probe(void) { return 1; }

static int t_init(void)
{
    int build = ph_win_build(), n = 0;
    ctls[n++] = (ph_ctl){ .key = NULL, .label = L"Windows", .type = CT_HEADER, .page = PG_SYSTEM, .order = 3000,
                          .flags = CF_SECTION };
    for (int i = 0; i < NT; i++) {
        const tweak *t = &tweaks[i];
        if (t->build_min && build && build < t->build_min) continue;
        if (t->build_max && (!build || build > t->build_max)) continue;
        if (t->avail && !t->avail()) continue;
        /* left by a run that was ended */
        if (!t->reboot) each(t, back);
        ctls[n] = (ph_ctl){
            .key = t->key, .label = t->label, .type = t->choices ? CT_CHOICE : CT_TOGGLE,
            .page = t->order ? PG_SLEEP : PG_SYSTEM, .order = (int16_t)(t->order ? t->order : 3001 + i),
            .flags = (uint16_t)(CF_OPTIONAL | (t->reboot ? CF_NOSAVE : 0) | t->flags), .sub = t->reboot || t->sub ? sub_text : NULL, .desc = t->ask, .acts = t->reboot != 0,
            .choices = t->choices, .get = t_get, .set = t_set, .release = t_release, .ctx = (void *)t,
        };
        /* it stays between runs, so an earlier run's change still is this row's: Default can undo it */
        if (t->reboot && each(t, rv_held) > 0 && t_get(&ctls[n], &ctls[n].val) == 0) ctls[n].active = 1;
        n++;
    }
    if (n > 1) ph_register_ctls(ctls, n);
    return 0;
}

/* what works at once goes back on exit and is set again at the next start; what needs a
   restart to work would never take effect that way, so it stays */
static void t_shutdown(void)
{
    for (int i = 0; i < NT + 1; i++) {
        const tweak *t = ctls[i].ctx;
        if (t && !t->reboot) each(t, back);
    }
}

ph_backend bk_tweaks = {
    "tweaks",
    L"Windows tweaks",
    BK_SYS,
    t_probe,
    t_init,
    t_shutdown,
    NULL,
    NULL,
    0
};
