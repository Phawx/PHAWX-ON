#include "phawx.h"
#include <string.h>

/* What a Fan mode row does. An owner (the GPD backend, the plugin host) registers a fan.
   In Curve mode fans_tick sets the duty from the CPU temperature: up at once, down in
   steps with a small dead band so the fan does not hunt. No temperature for a few seconds:
   the fan goes back to the firmware, and the curve takes over again when readings return.
   In Manual mode it only watches for a hot CPU, and gives the fan back too when it cannot see one.
   The timer runs only while a fan needs it. */

#define MAX_FANS   16
#define LOST_TICKS 5         /* seconds without a temperature before the firmware takes over */
#define DOWN_BAND  3         /* % the duty must drop by before the fan slows down */
#define DOWN_STEP  5         /* % per second at most when slowing down */
#define REMIND_MS  5000      /* some ECs go back to automatic unless the duty is written again */
#define HOT_C      95        /* at or above this the fan runs at 100 %, whatever the curve or the user says */
#define COOL_C     88        /* Manual: below this it goes back to the user's speed */
#define AWAKE_MS   60000     /* still running this long after the word that the PC sleeps: it did not */

enum { F_OFF, F_FIXED, F_CURVE, F_BACK };   /* ph_fan.on; F_BACK: still to be handed to the firmware */

static const uint8_t def_pts[FAN_PTS] = { 20, 25, 35, 50, 65, 85, 100 };

static ph_fan *fans[MAX_FANS];
static int nfans;
static volatile LONG stopped;
static uint64_t asleep;      /* since when the fans are the firmware's for the PC's sleep, 0 = they are not */
static int (*temp_fn)(int *);

int fan_point_temp(int i) { return 30 + 10 * i; }

void ph_set_cpu_temp_reader(int (*fn)(int *celsius)) { if (!temp_fn) temp_fn = fn; }

int ph_cpu_temp(int *c)
{
    int t = 0;
    if (!temp_fn || temp_fn(&t) || t <= 0 || t >= 125) return -1;
    *c = t;
    return 0;
}

int fan_curve_eval(const ph_fan *f, int t)
{
    int d;
    if (t >= HOT_C) d = 100;
    else if (t <= fan_point_temp(0)) d = f->pt[0];
    else if (t >= fan_point_temp(FAN_PTS - 1)) d = f->pt[FAN_PTS - 1];
    else {
        int i = (t - fan_point_temp(0)) / 10, t0 = fan_point_temp(i);
        d = f->pt[i] + (f->pt[i + 1] - f->pt[i]) * (t - t0) / 10;
    }
    return PH_CLAMP(d, f->min_pct, 100);
}

static int is_default(const ph_fan *f)
{
    for (int i = 0; i < FAN_PTS; i++)
        if (f->pt[i] != def_pts[i]) return 0;
    return 1;
}

static void save(ph_fan *f)
{
    char s[64];
    int n = 0;
    for (int i = 0; i < FAN_PTS; i++) n += ph_snprintf(s + n, (int)sizeof s - n, i ? ",%u" : "%u", f->pt[i]);
    cfg_set_str("global", f->cfg_key, is_default(f) ? NULL : s);
    f->row.active = !is_default(f);
}

static void load(ph_fan *f)
{
    char s[64];
    int v[FAN_PTS], n = 0;
    memcpy(f->pt, def_pts, sizeof f->pt);
    if (!cfg_get_str("global", f->cfg_key, s, sizeof s)) return;
    for (const char *p = s; *p && n < FAN_PTS;) {
        int x = 0, digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 4) { x = x * 10 + (*p++ - '0'); digits++; }
        if (!digits || x > 100) return;
        v[n++] = x;
        if (*p == ',') p++;
        else if (*p) return;
    }
    if (n != FAN_PTS) return;
    for (int i = 0; i < FAN_PTS; i++) f->pt[i] = (uint8_t)v[i];
}

/* keeps the curve rising: moving one point drags its neighbours along */
void fan_curve_point(ph_fan *f, int i, int pct, int save_now)
{
    if (i < 0 || i >= FAN_PTS) return;
    pct = PH_CLAMP(pct, 0, 100);
    f->pt[i] = (uint8_t)pct;
    for (int j = i + 1; j < FAN_PTS; j++) if (f->pt[j] < pct) f->pt[j] = (uint8_t)pct;
    for (int j = i - 1; j >= 0; j--) if (f->pt[j] > pct) f->pt[j] = (uint8_t)pct;
    f->row.active = !is_default(f);
    if (save_now) save(f);
}

static void write_duty(ph_fan *f, int d)
{
    if (stopped || f->duty(f, d)) return;
    f->cur = d;
    f->last_set = ph_ms();
}

/* Nobody sees how hot it gets: the firmware does. 1 = it has the fan */
static int lost_temp(ph_fan *f, int lost)
{
    if (!lost) {
        if (f->firmware) f->cur = -1;
        f->fails = f->firmware = 0;
    } else if (++f->fails >= LOST_TICKS && !f->firmware && f->autom(f) == 0) {
        f->firmware = 1;
        f->cur = -1;
        ph_log("fans: no CPU temperature, %ls is back on the firmware", f->name ? f->name : L"fan");
    }
    return f->firmware;
}

static void tick_one(ph_fan *f)
{
    int t = 0, want, d;
    if (stopped || !f->on || asleep) return;
    if (f->on == F_BACK) {
        if (f->autom(f) == 0) f->on = F_OFF;
        return;
    }
    /* the owner is still finding out whether the fan follows */
    if (f->busy && f->busy(f)) { f->cur = -1; return; }
    int lost = ph_cpu_temp(&t);
    if (f->on == F_FIXED) {
        if (f->fixed < 100 && lost_temp(f, lost)) return;
        if (!lost) f->hot = t >= HOT_C || (f->hot && t >= COOL_C);
        want = f->hot ? 100 : f->fixed;
        if (want != f->cur) write_duty(f, want);
        return;
    }
    lost_temp(f, lost);
    f->temp = lost ? -1 : t;
    if (lost) return;
    want = fan_curve_eval(f, t);
    if (f->cur < 0 || want > f->cur) d = want;
    else if (f->cur - want >= DOWN_BAND) d = f->cur - want > DOWN_STEP ? f->cur - DOWN_STEP : want;
    else d = f->cur;
    if (d != f->cur || ph_ms() - f->last_set >= REMIND_MS) write_duty(f, d);
}

/* at full speed there is nothing to watch for */
static void timer_sync(void)
{
    static int ticking;
    int need = 0;
    for (int i = 0; i < nfans; i++) {
        const ph_fan *f = fans[i];
        need |= f->on && !(f->on == F_FIXED && f->fixed >= 100 && f->cur >= 100 && !f->busy);
    }
    if (need == ticking || !g_main) return;
    ticking = need;
    if (need) SetTimer(g_main, TM_FANS, 1000, NULL);
    else KillTimer(g_main, TM_FANS);
}

static int row_set(ph_ctl *c, int32_t v)
{
    ph_fan *f = c->ctx;
    if (v == c->def) {
        memcpy(f->pt, def_pts, sizeof f->pt);
        save(f);
        f->cur = -1;
        tick_one(f);
    }
    return 0;
}

void fan_curve_add(ph_fan *f, const char *cfg_key, int16_t order, uint16_t flags)
{
    if (!f || nfans >= MAX_FANS) return;
    lstrcpynA(f->cfg_key, cfg_key, (int)sizeof f->cfg_key);
    load(f);
    f->on = F_OFF;
    f->cur = f->temp = -1;
    f->row = (ph_ctl){ .label = L"Fan curve", .type = CT_CURVE, .page = PG_SYSTEM, .order = order,
                       .flags = (uint16_t)(flags | CF_HIDDEN | CF_NOSAVE | CF_NOPIN), .set = row_set, .ctx = f };
    f->row.active = !is_default(f);
    fans[nfans++] = f;
    ph_register_ctl(&f->row);
}

/* Nothing changes when the first write fails, so the row and the fan still agree. */
int fan_use(ph_fan *f, int mode, int pct)
{
    asleep = 0;
    if (mode == FM_AUTO && f->autom(f)) return -1;
    if (mode == FM_MANUAL || mode == FM_FULL) {
        if (mode == FM_FULL) pct = 100;
        if (f->on == F_FIXED && f->hot && pct < 100) {    /* the tick writes it, once it is cooler */
            f->fixed = pct;
            f->cur = -1;
            return 0;
        }
        if (f->duty(f, pct)) return -1;
        f->fixed = f->cur = pct;
        f->hot = f->fails = f->firmware = 0;
    }
    int on = mode == FM_CURVE ? F_CURVE : mode == FM_AUTO ? F_OFF : F_FIXED;
    if (on == F_CURVE) f->row.flags &= (uint16_t)~CF_HIDDEN;
    else f->row.flags |= CF_HIDDEN;
    int was = f->on;
    f->on = on;
    if (on == F_CURVE && was != on) {
        f->cur = -1;
        f->fails = f->firmware = 0;
        tick_one(f);
    }
    timer_sync();
    return f->on == on ? 0 : -1;
}

/* Default: a fan that was never used is left alone, one that cannot be handed back now is
   tried again every second */
void fan_release(ph_fan *f)
{
    if (!f->on || !fan_use(f, FM_AUTO, 0)) return;
    f->row.flags |= CF_HIDDEN;
    f->on = F_BACK;
    timer_sync();
}

void fans_tick(void)
{
    if (asleep && ph_ms() - asleep >= AWAKE_MS) asleep = 0;
    for (int i = 0; i < nfans; i++) tick_one(fans[i]);
    timer_sync();
}

/* The controller keeps the last speed while nothing here runs: a hot PC would sleep with a slow
   fan. The rows set it again after waking, or the next tick does where the PC did not sleep. */
void fans_sleep(void)
{
    if (asleep) return;
    for (int i = 0; i < nfans; i++) {
        ph_fan *f = fans[i];
        if (!f->on || f->on == F_BACK) continue;
        for (int k = 0; k < 3 && f->autom(f); k++) {}
        f->cur = -1;
        f->hot = 0;
        asleep = ph_ms();
    }
    timer_sync();
}

void fans_stop(void) { InterlockedExchange(&stopped, 1); }
