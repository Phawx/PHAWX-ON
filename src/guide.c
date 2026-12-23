#include "phawx.h"
#include <string.h>

/* What the menu says about its rows: one line for the selected one, which way saves power and what
   that costs, why a value was refused, and the Get started row. */

/* key, text; a key that ends in * stands for all that begin so, the first one that fits counts.
   One line of the footer: about 55 letters (tests/ui_test.c measures them). */
#define H(k, t) k "\0" t "\0"
static const char help[] =
    /* Quick */
    H("app.start", "A goes there. Hold X, or this row, to hide it for good")
    H("auto.on", "Holds the target FPS with the least clocks and watts")
    H("auto.target", "A low one saves the most: best a whole part of the Hz")
    H("auto.fps", "Lower saves the most power; motion is less smooth")
    H("uv.offer", "Less voltage saves power at the same speed")
    H("uv.allow", "Less voltage saves power; too little and Windows stops")
    H("cpu.tdp", "Lower saves power; too low and the frame rate drops")
    H("ryzenadj.stapm", "Lower saves power; too low and the frame rate drops")
    H("cpu.tdpboost", "Lower saves power; loading takes a little longer")
    H("tdp.preset", "The lowest that still holds your FPS saves the most")
    H("auto.keep", "AutoTDP still goes lower, never above these")
    H("auto.cpumax", "Lower saves power; too low and busy scenes stutter")
    H("auto.gpumax", "Lower saves power; too low and the frame rate drops")
    H("auto.gpudomain", "The GPU that AutoTDP and GPU max clock slow down")
    H("power.epp", "Higher saves power; clocks then rise more slowly")
    H("cpu.cores_e", "E-cores need the least power: turn P-cores down first")
    H("cpu.cores*", "Fewer saves power; too few and busy scenes stutter")
    H("display.refresh", "Lower saves screen and GPU power; less smooth")
    H("display.follow", "On saves power: no more refreshes than the FPS need")
    H("power.boost", "Off saves the most power; busy moments get slower")
    H("power.mode", "Best efficiency saves power; clocks rise more slowly")
    /* CPU */
    H("cpu.tcc", "Lower is cooler and saves power; full speed ends sooner")
    H("cpu.boostplus", "None saves the most: short bursts cost extra power")
    H("cpu.dcmax", "No game, preset or key goes above it on battery")
    H("cpu.keep", "Holds your limits against the maker's own software")
    H("cpu.tctl", "Lower is cooler and saves power; full speed ends sooner")
    H("cpu.slow", "Watts allowed for a few seconds. Lower saves power")
    H("cpu.apuslow", "Beside a graphics card. Lower saves power, costs speed")
    H("cpu.stapmtime", "Shorter saves power: bursts above the TDP end sooner")
    H("cpu.slowtime", "Shorter saves power: bursts above the TDP end sooner")
    H("cpu.pl*", "Shorter saves power: bursts above the TDP end sooner")
    H("cpu.smumode", "Power saving lets clocks rise later")
    H("tdp.p*", "What the preset sets. A lower TDP saves power")
    H("cpu.cpb", "Off saves a lot of power; busy scenes may stutter")
    H("cpu.cc6", "On saves power: idle cores switch off. Keep it on")
    H("cpu.fclk", "Lower saves power; many games then lose some FPS")
    H("cpu.uv*", "Less voltage saves power; too little and Windows stops")
    H("cpu.co*", "Further down saves power; too far and Windows stops")
    H("uv.part", "What the search below lowers the voltage of")
    H("uv.find", "Saves power at the same speed. The PC may crash in it")
    H("uv.test", "Full load, light load and idle, about 3 min for each")
    H("uv.cycle*", "Until you stop it. Play, or leave the PC alone")
    H("cpu.turbo_e", "Lower saves power; background work takes longer")
    H("cpu.turbo_p", "Lower saves power; too low and busy scenes stutter")
    H("cpu.turbo_*", "The top clock with so many cores busy. Lower saves")
    H("cpu.uncmax", "Lower saves power; too low and the memory gets slow")
    H("cpu.uncmin", "Lower saves power while little is going on")
    H("cpu.epp*", "Higher saves power; clocks then rise more slowly")
    H("cpu.freqcap*", "Lower saves power; too low and busy scenes stutter")
    H("cpu.parkmin*", "Lower saves power: more cores may sleep; slower to wake")
    H("cpu.sched", "Prefer E-cores saves power; games may lose some FPS")
    H("cpu.shortsched", "Prefer E-cores saves power; may cause short stutters")
    H("cpu.heteropol", "How Windows picks between P- and E-cores. Try and see")
    H("cpu.het_up", "Higher saves power: P-cores wake later, with a stutter")
    H("cpu.het_down", "Lower saves power: P-cores go to sleep sooner")
    H("cpu.het_pinit", "Lower saves power: P-cores wake up at a lower clock")
    H("cpu.het_efloor", "Lower saves power: E-cores slow down beside P-cores")
    H("auto.testclk", "Finds the clocks that waste power, for AutoTDP. 3 min")
    H("auto.testforget", "AutoTDP saves less until you test again")
    H("auto.sweet", "To play without AutoTDP. Above it speed costs much more")
    H("auto.tolerance", "Higher saves power; the FPS may fall this far short")
    H("auto.raise", "Lower saves power; a drop in FPS lasts longer")
    H("auto.lower", "Higher saves power sooner; too high can cause dips")
    H("auto.settle", "Shorter saves power sooner; too short can cause dips")
    H("auto.cpufloor", "Below the clock that Test clocks finds, less saves nothing")
    H("auto.gpufloor", "Below the clock that Test clocks finds, less saves nothing")
    H("auto.uncfloor", "Lower may save power; too low and the memory gets slow")
    H("auto.*ceil", "Lower saves power; too low and the target is out of reach")
    H("auto.cores", "On saves power: cores that the game can spare may sleep")
    H("auto.epp0", "Tune for power saves the most")
    H("auto.unc", "On saves power: memory paths run no faster than needed")
    /* GPU */
    H("gpu.igpufix", "On, AutoTDP can slow the GPU, which saves the most")
    H("gpu.igpucur", "Lower saves power; too low and the frame rate drops")
    H("*.co", "Further down saves power; too far and Windows stops")
    H("nvidia.uv", "Up means less voltage for a clock; too far and games crash")
    H("*.uv", "Less voltage saves power; too little and games crash")
    H("nvidia.memclk", "Lower saves power; games that need the memory lose FPS")
    H("*minclk", "Lower saves power while the GPU has little to do")
    H("gpu.igpumin", "Lower saves power while the GPU has little to do")
    H("gpu.igpu*", "Lower saves power; too low and the frame rate drops")
    H("*maxclk", "Lower saves power; too low and the frame rate drops")
    H("*gpu.power", "Lower saves power; too low and the frame rate drops")
    H("nvidia.power", "Lower saves power; too low and the frame rate drops")
    H("intelgpu.powerplan", "The battery one saves power; games may lose some FPS")
    H("radeon.frtc", "Off is best with AutoTDP: it holds the FPS with less power")
    H("radeon.varibright", "Saves screen power; colors look a little different")
    /* Display */
    H("display.res", "Lower saves a lot of GPU power; the picture gets softer")
    /* System */
    H("power.minstate", "Lower saves power: clocks can drop further when idle")
    H("power.maxstate", "Lower saves power; everything gets slower")
    H("power.calm", "On saves power; short bursts of work take longer")
    H("power.aspm", "Maximum saves power; the SSD answers a little later")
    H("power.devidle", "Save power lets devices that are not in use sleep")
    H("power.nvme*", "Shorter waits and longer wake times save power")
    H("power.diskmax", "Lower saves power; games load more slowly")
    H("sys.guidebar", "Off, the Guide button opens Phawx ON and not both")
    H("sys.gamecapture", "Off saves power: nothing is recorded in the background")
    H("sys.utc", "On, Linux or SteamOS on this PC shows the right time")
    H("dev.fan*", "Slower is quieter and saves a little; the chip gets hotter")
    /* Sleep */
    H("sleep.fix", "Saves the most battery asleep; waking up takes longer")
    H("sleep.hiberfile", "Hibernated, it uses next to nothing, even in a bag")
    H("sleep.actions", "On, Windows may calm devices that drain the battery")
    H("sleep.junk", "So that Windows listens again to what needs it awake")
    H("sleep.report", "Opens in your browser: look for the longest bars")
    H("power.hibernate", "Sooner saves battery; waking up then takes longer")
    H("power.budget", "Lower saves battery; waking up then takes longer")
    H("power.unattend", "Shorter saves battery when something wakes it")
    H("power.sleepnet", "Off saves battery; nothing downloads while it sleeps")
    H("sleep.netforce", "Saves battery where Windows ignores the row above")
    H("power.waketimer", "Off saves battery: no update or task wakes it")
    H("sleep.wifi", "Saves battery; the PC cannot be woken over Wi-Fi")
    H("power.nowake", "On saves battery. Rows below: allow one of them")
    H("power.resleep", "Saves the battery if it wakes up in a bag")
    H("sleep.usb3", "Maximum saves power, awake too; some docks drop out")
    H("sleep.aggr", "On may save battery. Windows does not say how")
    H("sleep.hybrid", "Off saves power: nothing is written at each sleep")
    H("sleep.more", "Left and Right: the next group. Its rows come below")
    H("sys.nomodernstandby", "Mostly no gain on a handheld: few have the old sleep")
    /* Settings */
    H("app.combo", "Guide may open Game Bar too: see System, Windows")
    H("app.swipe", "If Windows opens too: Settings, Bluetooth & devices, Touch")
    H("hk.file*", "A pad works there: arrows, LB / RB, A opens, B cancels")
    H("hk.*", "A, then press the new keys. Hold X for its own again")
    H("app.uiscale", "Bigger is easier to read; fewer rows fit")
    ;

static int fits(const char *pat, const char *key)
{
    for (; *pat && *pat != '*'; pat++, key++) if (*pat != *key) return 0;
    if (!*pat) return !*key;
    int n = lstrlenA(pat + 1), k = lstrlenA(key);
    return k >= n && !lstrcmpA(key + k - n, pat + 1);
}

/* the selected row's line; 0 = none */
int ph_help(const ph_ctl *c, wchar_t *b, int n)
{
    if (n > 0) b[0] = 0;
    if (c->page == PG_SLEEP && sleep_help(c, b, n)) return 1;
    for (const char *p = help; c->key && *p; p += lstrlenA(p) + 1) {
        const char *t = p + lstrlenA(p) + 1;
        if (fits(p, c->key)) return MultiByteToWideChar(CP_UTF8, 0, t, -1, b, n);
        p = t;
    }
    return 0;
}

/* who said no to a value, and what to do about it */
void ph_why_not(const ph_ctl *c, wchar_t *b, int n)
{
    static const char msr[] = "cpu.tdp\0cpu.pl\0cpu.slow\0cpu.apu\0cpu.stapm\0cpu.tctl\0cpu.smu\0cpu.cpb\0cpu.cc6\0cpu.fclk\0"
                              "cpu.turbo\0cpu.unc\0cpu.uv\0cpu.co\0gpu.ig\0gpu.co\0gpu.uv\0ryzenadj\0auto.\0tdp.\0";
    static const struct { const char *head; const wchar_t *why; } w[] = {
        { "cpu.cores", L"Windows refused it" },
        { "cpu.", L"Windows refused it" }, { "power.", L"Windows refused it" }, { "sys.", L"Windows refused it" },
        { "display.", L"The graphics driver refused it" }, { "gpu.", L"The graphics driver refused it" },
        { "nvidia.", L"The graphics driver refused it" }, { "radeon.", L"The graphics driver refused it" },
        { "amdgpu.", L"The graphics driver refused it" }, { "intelgpu.", L"The graphics driver refused it" },
        { "arc.", L"The graphics driver refused it" }, { "dev.", L"The fan controller does not answer" },
    };
    const char *k = c->key ? c->key : "";
    lstrcpynW(b, L"It was refused", n);
    if (!strncmp(k, "cpu.cores", 9)) { lstrcpynW(b, w[0].why, n); return; }
    for (const char *p = msr; *p; p += lstrlenA(p) + 1)
        if (!strncmp(k, p, strlen(p))) {
            lstrcpynW(b, drv_ok() ? L"The firmware refused it: locked in the BIOS?" : L"PawnIO is not running: see Plugins", n);
            return;
        }
    for (int i = 0; i < PH_ARRAY(w); i++)
        if (!strncmp(k, w[i].head, strlen(w[i].head))) { lstrcpynW(b, w[i].why, n); return; }
}

/* ---------- Get started ----------
   What stands between the download and a game that runs on less power, in order. The row goes
   when all of it is done, or for good when it is held. */

static int shown(const char *key) { ph_ctl *c = ph_ctl_find(key); return c && !(c->flags & CF_HIDDEN); }
static int used(const char *key) { ph_ctl *c = ph_ctl_find(key); return c && (c->active || c->dc); }

static int no_drv(void) { return !drv_ok(); }
static int no_pm(void) { return !fps_status(); }
static int no_parts(void) { return no_drv() || no_pm(); }
static int no_auto(void) { return !used("auto.on"); }
static int no_target(void) { return !used("auto.target") && !used("auto.fps"); }
static int no_follow(void) { return shown("display.follow") && !used("display.follow") && display_follow_saves(); }
static int no_cap(void)
{
    static int bat = -1;
    SYSTEM_POWER_STATUS ps;
    if (bat < 0) bat = !GetSystemPowerStatus(&ps) || ps.BatteryFlag != 128;
    return bat && shown("cpu.dcmax") && !used("cpu.dcmax");
}
static int no_gpu(void) { return shown("gpu.igpufix") && !used("gpu.igpufix"); }
static int no_test(void) { return shown("auto.testclk") && !shown("auto.testforget"); }
static int no_uv(void)
{
    int left = 0;
    for (int i = 0; i < uv_count(); i++) if (used(uv_at(i)->key)) return 0; else left |= !uv_at(i)->none;
    return left && shown("uv.find") && !shown("uv.offer");
}

static const struct { int (*open)(void); const wchar_t *next; const char *key; uint8_t page; } steps[] = {
    { no_parts, L"Next: get PawnIO and PresentMon", NULL, PG_PLUGINS },
    { no_auto, L"Next: turn on AutoTDP", "auto.on", PG_QUICK },
    { no_target, L"Next: pick a target, 30 to 60 FPS", "auto.target", PG_QUICK },
    { no_follow, L"Next: a screen that follows the target", "display.follow", PG_QUICK },
    { no_cap, L"Next: the highest TDP on battery", "cpu.dcmax", PG_CPU },
    { no_gpu, L"Next: let AutoTDP slow the GPU", "gpu.igpufix", PG_GPU },
    { no_test, L"Next: run Test clocks", "auto.testclk", PG_CPU },
    { no_uv, L"Next, if you like: an undervolt", "uv.find", PG_CPU },
};

static int back;                        /* PawnIO is there now, which a new start would use */

static int next_step(int *left)
{
    int k = -1;
    *left = 0;
    for (int i = 0; i < PH_ARRAY(steps); i++) if (steps[i].open()) { if (k < 0) k = i; ++*left; }
    return k;
}

static int go(ph_ctl *c, int32_t v)
{
    int n, k = next_step(&n);
    (void)c; (void)v;
    if (k >= 0) ui_goto(steps[k].page, steps[k].key);
    return 0;
}

static void f_left(const ph_ctl *c, int32_t v, wchar_t *b, int n)
{
    int left;
    (void)c; (void)v;
    next_step(&left);
    ph_swprintf(b, n, L"%d of %d", PH_ARRAY(steps) - left, PH_ARRAY(steps));
}

static int f_next(const ph_ctl *c, wchar_t *b, int n)
{
    int left, k = next_step(&left);
    (void)c;
    lstrcpynW(b, k < 0 ? L"All done" : k ? steps[k].next : back ? L"Next: restart Phawx ON" : !no_pm() ? L"Next: get PawnIO, for the TDP" :
                 !no_drv() ? L"Next: get PresentMon, for the FPS" : steps[0].next, n);
    return TONE_DIM;
}

ph_ctl guide_row = { .key = "app.start", .label = L"Get started", .type = CT_ACTION, .page = PG_QUICK, .order = -1,
                     .flags = CF_NOSAVE | CF_NOPIN | CF_HIDDEN, .set = go, .fmt = f_left, .sub = f_next };

/* each time the menu looks at its rows */
void guide_update(void)
{
    uv_hint_show();
    int n, k = cfg_get_int("global", "app.started", 0) ? -1 : next_step(&n);
    back = k == 0 && no_drv() && drv_came_back();
    if (k < 0) guide_row.flags |= CF_HIDDEN;
    else guide_row.flags &= (uint16_t)~CF_HIDDEN;
}

void guide_hide(void)
{
    cfg_set_int("global", "app.started", 1);
    ui_toast(L"Get started is hidden");
}
