#include "phawx.h"
#include <wctype.h>

/* ---------- embedded controller access (through drv_io_*) ---------- */

enum { EC_ACPI, EC_ITE };

typedef struct ec_bus { uint8_t kind; uint16_t idx, dat; } ec_bus;

static HANDLE mx_ec, mx_isa;

static HANDLE ec_mutex(const ec_bus *b)
{
    HANDLE *h = b->kind == EC_ACPI ? &mx_ec : &mx_isa;
    if (!*h) {
        const wchar_t *n = b->kind == EC_ACPI ? L"Global\\Access_EC" : L"Global\\Access_ISABUS.HTP.Method";
        *h = CreateMutexW(NULL, FALSE, n);
        if (!*h) *h = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, n);
    }
    return *h;
}

static int ec_lock(const ec_bus *b)
{
    HANDLE h = ec_mutex(b);
    if (!h) return 0;
    return ph_take(h);
}

static void ec_unlock(const ec_bus *b)
{
    HANDLE h = b->kind == EC_ACPI ? mx_ec : mx_isa;
    if (h) ReleaseMutex(h);
}

#define ACPI_DATA 0x62
#define ACPI_CMD  0x66
#define OBF 0x01
#define IBF 0x02

static int acpi_wait(uint8_t mask, uint8_t want)
{
    for (int i = 0; i < 5000; i++) {
        uint8_t s;
        if (drv_io_rd8(ACPI_CMD, &s)) return -1;
        if ((s & mask) == want) return 0;
        if (i > 100) Sleep(0);
    }
    return -1;
}

/* Windows' own EC driver does not take the mutex. A byte still waiting is most likely its
   answer: give it time to fetch that, and only then clear it out of the way of ours. */
static int acpi_cmd(uint8_t cmd)
{
    uint8_t stale;
    if (acpi_wait(OBF | IBF, 0) && drv_io_rd8(ACPI_DATA, &stale)) return -1;
    return acpi_wait(IBF, 0) || drv_io_wr8(ACPI_CMD, cmd) || acpi_wait(IBF, 0) ? -1 : 0;
}

static int acpi_rd(uint8_t addr, uint8_t *v)
{
    if (acpi_cmd(0x80) || drv_io_wr8(ACPI_DATA, addr) || acpi_wait(OBF, OBF))
        return -1;
    return drv_io_rd8(ACPI_DATA, v);
}

static int acpi_wr(uint8_t addr, uint8_t v)
{
    if (acpi_cmd(0x81) || drv_io_wr8(ACPI_DATA, addr) || acpi_wait(IBF, 0) || drv_io_wr8(ACPI_DATA, v))
        return -1;
    return acpi_wait(IBF, 0);
}

static int ite_sel(const ec_bus *b, uint16_t off)
{
    return drv_io_wr8(b->idx, 0x2E) || drv_io_wr8(b->dat, 0x11) ||
           drv_io_wr8(b->idx, 0x2F) || drv_io_wr8(b->dat, (uint8_t)(off >> 8)) ||
           drv_io_wr8(b->idx, 0x2E) || drv_io_wr8(b->dat, 0x10) ||
           drv_io_wr8(b->idx, 0x2F) || drv_io_wr8(b->dat, (uint8_t)off) ||
           drv_io_wr8(b->idx, 0x2E) || drv_io_wr8(b->dat, 0x12) ||
           drv_io_wr8(b->idx, 0x2F) ? -1 : 0;
}

static int ec_rd(const ec_bus *b, uint16_t off, uint8_t *v)
{
    if (ec_lock(b)) return -1;
    int rc = b->kind == EC_ACPI ? (off > 0xFF ? -1 : acpi_rd((uint8_t)off, v))
                                : (ite_sel(b, off) ? -1 : drv_io_rd8(b->dat, v));
    ec_unlock(b);
    return rc;
}

static int ec_wr(const ec_bus *b, uint16_t off, uint8_t v)
{
    if (ec_lock(b)) return -1;
    int rc = b->kind == EC_ACPI ? (off > 0xFF ? -1 : acpi_wr((uint8_t)off, v))
                                : (ite_sel(b, off) ? -1 : drv_io_wr8(b->dat, v));
    ec_unlock(b);
    return rc;
}

/* shared with plugins: the ACPI EC through the same lock and protocol as the fan code */
static const ec_bus acpi_ec = { EC_ACPI, ACPI_CMD, ACPI_DATA };

int ph_ec_read(uint8_t reg, uint8_t *v)
{
    if (!v || !drv_ok()) return -1;
    return ec_rd(&acpi_ec, reg, v);
}

int ph_ec_write(uint8_t reg, uint8_t v)
{
    if (!drv_ok()) return -1;
    return ec_wr(&acpi_ec, reg, v);
}

/* ---------- device plugin table ---------- */

typedef struct dev_def dev_def;
typedef struct dev_ops {
    int  (*init)(const dev_def *d);
    void (*shutdown)(void);
    void (*resume)(void);
    void (*tick)(void);
} dev_ops;

struct dev_def {
    const wchar_t *maker;    /* substring of SystemManufacturer, NULL = any */
    const wchar_t *product;  /* prefix of SystemProductName, NULL = any */
    const wchar_t *board;    /* prefix of BaseBoardProduct, NULL = any */
    const wchar_t *name;
    const dev_ops *ops;
    const void    *cfg;
    uint16_t       flags;    /* extra CF_* for this device's controls */
};

/* ---------- generic EC fan plugin ---------- */

typedef struct fan_def {
    ec_bus   bus;
    uint16_t reg_pwm;                 /* and the next one with `two` */
    uint16_t reg_rpm_hi, reg_rpm_lo;  /* 0 = no tachometer */
    uint16_t reg_en;                  /* 0 = pwm value 0 means automatic */
    uint8_t  en_manual, en_auto;
    uint8_t  pwm_max;
    uint8_t  unproven;                /* a guess: see fan_check */
    uint8_t  two;                     /* a second fan, by the register after the first one's */
} fan_def;

static const fan_def fan_gpd_mini_ite = {
    { EC_ITE, 0x4E, 0x4F }, 0x047A, 0x0478, 0x0479, 0, 0, 0, 244
};

static const fan_def fan_gpd_mini_acpi = {
    { EC_ACPI, ACPI_CMD, ACPI_DATA }, 0x7A, 0x78, 0x79, 0, 0, 0, 244, 1
};

/* The Linux kernel (drivers/hwmon/gpd-fan.c) has these boards with the Win Mini's registers, read
   through ports 4E/4F, which no module here may use. On the Win Mini the same byte is there in the
   ACPI controller too, 400h lower. That it is on the others is a guess, so the first use proves it.
   Win 4 and Win Max 2 have their fan where the ACPI controller does not reach (1809h, C311h). */
static const fan_def fan_gpd_two = {
    { EC_ACPI, ACPI_CMD, ACPI_DATA }, 0x7A, 0x78, 0x79, 0, 0, 0, 244, 1, 1
};

static const fan_def fan_gpd_mpc2 = {
    { EC_ACPI, ACPI_CMD, ACPI_DATA }, 0x7A, 0x76, 0x77, 0, 0, 0, 244, 1
};

static const fan_def *fan;
static int fan_touched, fan_ok;       /* fan_ok: the register is known to drive the fan */

static const wchar_t *const fan_modes[] = { L"Auto", L"Manual", L"Full speed", L"Curve", NULL };
static ph_fan curve;

enum { F_HDR, F_MODE, F_SPEED, F_RPM, F_N };
static ph_ctl fan_ctls[F_N];

static uint64_t chk_ms;               /* checking since */
static int chk_rpm;                   /* the fan before */
static uint8_t chk_old[2];            /* the registers before */

#define CHECK_MS 8000

static int read_rpm(void)
{
    uint8_t hi, lo;
    if (!fan->reg_rpm_hi || ec_rd(&fan->bus, fan->reg_rpm_hi, &hi) || ec_rd(&fan->bus, fan->reg_rpm_lo, &lo)) return -1;
    return (hi << 8) | lo;
}

/* The next run hands the fan back if this one is ended. The controller keeps its registers when
   Windows restarts, so the note has to outlive that. */
static void fan_took(void)
{
    uint8_t j[3] = { chk_old[0], (uint8_t)fan_ok, chk_old[1] };
    if (fan_touched) return;
    fan_touched = 1;
    jr_put(JR_ANY, L"Fan", j, sizeof j);
    jr_flush();
}

/* written only when it does not hold the value already, and once more if the write got lost */
static int reg_put(uint16_t reg, uint8_t d)
{
    uint8_t v;
    for (int i = 0; i < 2; i++) {
        if (ec_rd(&fan->bus, reg, &v) == 0 && v == d) return 0;
        if (ec_wr(&fan->bus, reg, d)) return -1;
    }
    return ec_rd(&fan->bus, reg, &v) || v == d ? 0 : 1;
}

static int fan_put(uint8_t d)
{
    int r = 0;
    for (int i = 0; i <= fan->two && !r; i++) r = reg_put((uint16_t)(fan->reg_pwm + i), d);
    return r;
}

/* the speed that is set for the first or second fan, 0 = automatic, -1 = not known */
static int fan_set_to(int i)
{
    uint8_t v;
    return ec_rd(&fan->bus, (uint16_t)(fan->reg_pwm + i), &v) ? -1 : v;
}

static void fan_over(void)
{
    fan_touched = 0;
    chk_ms = 0;
    jr_put(JR_BOOT, L"Fan", NULL, 0);
    jr_put(JR_ANY, L"Fan", NULL, 0);
}

/* To the firmware; a register that may not be the fan's gets back what was in it. A known one is
   looked at even if nothing here has touched it: a speed may be left from before Windows was
   restarted, or from another program, and "Auto" has to mean it. */
static int fan_write_auto(void)
{
    int bad = 0;
    if (!fan_touched && (!fan_ok || fan->reg_en || (fan_set_to(0) <= 0 && (!fan->two || fan_set_to(1) <= 0)))) return 0;
    if (fan->reg_en) bad = ec_wr(&fan->bus, fan->reg_en, fan->en_auto);
    else for (int i = 0; i <= fan->two; i++) bad |= ec_wr(&fan->bus, (uint16_t)(fan->reg_pwm + i), fan_ok ? 0 : chk_old[i]);
    if (bad) return -1;
    fan_over();
    return 0;
}

/* what an ended run left: 0 = nothing, 1 = a fan, 2 = a byte that was being tried */
static int fan_left(uint8_t old[2])
{
    uint8_t j[3] = { 0 };
    int n = jr_get(JR_ANY, L"Fan", j, sizeof j) ? 3 : jr_get(JR_BOOT, L"Fan", j, sizeof j);   /* 1.8.0: two bytes, there only */
    if (n < 2) return 0;
    old[0] = j[0];
    old[1] = j[2];
    return j[1] ? 1 : 2;
}

static void fan_refuted(const char *why)
{
    ph_log("device: the fan does not follow (%s), fan control is off", why);
    for (int i = 0; i < 4 && fan_write_auto(); i++) {}
    for (int i = 0; i < F_N; i++) fan_ctls[i].flags |= CF_HIDDEN;
    curve.row.flags |= CF_HIDDEN;
    curve.on = 0;
    fan_ctls[F_MODE].active = 0;
    cfg_mark_dirty();
    ui_toast(L"Fan control does not work on this device");
    ui_refresh();
}

/* The first use of a register that is only believed to be the fan's: full speed for a few
   seconds, never slower, and the fan must speed up. Then it gets the speed asked for. */
static int fan_check(void)
{
    if (chk_ms) return 0;
    chk_rpm = read_rpm();
    int a = fan_set_to(0), b = fan->two ? fan_set_to(1) : 0;
    if (chk_rpm < 0 || a < 0 || b < 0) return -1;
    /* no fan turns that fast and none is set that high: this is something else, and stays untouched */
    if (chk_rpm > 12000 || a > fan->pwm_max || b > fan->pwm_max) { fan_refuted("the registers hold something else"); return -1; }
    chk_old[0] = (uint8_t)a;
    chk_old[1] = (uint8_t)b;
    fan_took();
    int r = fan_put(fan->pwm_max);
    if (r > 0) fan_refuted("the register does not keep the value");
    if (r) { fan_write_auto(); return -1; }
    chk_ms = ph_ms();
    return 0;
}

static int fan_checking(ph_fan *f)
{
    if (!chk_ms) return 0;
    int rpm = read_rpm();
    if (rpm >= chk_rpm + chk_rpm / 4 && rpm >= chk_rpm + 300) {
        ph_log("device: the fan follows, %d to %d RPM", chk_rpm, rpm);
        chk_ms = 0;
        chk_old[0] = chk_old[1] = 0;
        fan_ok = 1;
        fan_touched = 0;
        fan_took();
        cfg_set_int("global", "dev.fanok", 1);
        fan_ctls[F_MODE].sub = NULL;
        f->busy = NULL;
        f->cur = -1;
        ui_refresh();
        return 0;
    }
    if (ph_ms() - chk_ms >= CHECK_MS) {
        fan_refuted("its speed did not rise");
        return 1;
    }
    return 1;
}

static int sub_check(const ph_ctl *c, wchar_t *b, int n)
{
    (void)c;
    lstrcpynW(b, L"First use runs the fan up briefly", n);
    return TONE_DIM;
}

static int fan_duty(ph_fan *f, int pct)
{
    (void)f;
    if (!fan_ok) return fan_check();
    int d = (pct * fan->pwm_max + 50) / 100;
    if (fan->reg_en && ec_wr(&fan->bus, fan->reg_en, fan->en_manual)) return -1;
    fan_took();
    return fan_put((uint8_t)PH_CLAMP(d, 1, fan->pwm_max)) < 0 ? -1 : 0;
}

static int fan_auto(ph_fan *f) { (void)f; return fan_write_auto(); }

static int set_mode(ph_ctl *c, int32_t v) { (void)c; return fan_use(&curve, v, fan_ctls[F_SPEED].val); }
static void release_mode(ph_ctl *c) { (void)c; fan_release(&curve); }

static int set_speed(ph_ctl *c, int32_t v)
{
    (void)c;
    ph_ctl *m = &fan_ctls[F_MODE];
    return m->active && m->val == FM_MANUAL ? fan_use(&curve, FM_MANUAL, v) : 0;
}

static int get_rpm(ph_ctl *c, int32_t *out)
{
    (void)c;
    *out = read_rpm();
    return *out < 0 ? -1 : 0;
}

static int fan_init(const dev_def *d)
{
    fan = d->cfg;
    uint8_t a, b;
    if (ec_rd(&fan->bus, fan->reg_pwm, &a)) return -1;
    if (fan->reg_rpm_hi) {
        if (ec_rd(&fan->bus, fan->reg_rpm_hi, &a) || ec_rd(&fan->bus, fan->reg_rpm_lo, &b)) return -1;
        if (a == 0xFF && b == 0xFF) return -1;
    }
    int left = fan_left(chk_old);
    if (left) {
        fan_ok = left == 1;
        fan_touched = 1;
        /* a byte that was only tried, and no longer holds what was tried, is somebody else's */
        if (left == 2 && fan_set_to(0) != fan->pwm_max) fan_over();
        else if (fan_write_auto()) return -1;
        ph_log("device: handed back the fan that an unclean exit left");
    }
    fan_ok = !fan->unproven || cfg_get_int("global", "dev.fanok", 0) == 1;
    /* set by hand, and nobody watches the temperature for it: from before a restart, or another program's */
    if (fan_ok && !fan->reg_en && fan_set_to(0) > 0 && !fan_write_auto()) ph_log("device: a fan speed was left in the controller, automatic again");
    uint16_t fl = CF_OPTIONAL | CF_REAPPLY | CF_PROFILE | d->flags;
    /* the first fan of the Fan control section (100) */
    fan_ctls[F_HDR] = (ph_ctl){ .key = NULL, .label = d->name, .type = CT_HEADER, .page = PG_SYSTEM, .order = 110, .flags = d->flags };
    fan_ctls[F_MODE] = (ph_ctl){ .key = "dev.fanmode", .label = L"Fan mode", .type = CT_CHOICE, .page = PG_SYSTEM,
                                 .order = 111, .flags = fl, .choices = fan_modes, .set = set_mode, .release = release_mode,
                                 .sub = fan_ok ? NULL : sub_check };
    fan_ctls[F_SPEED] = (ph_ctl){ .key = "dev.fanspeed", .label = L"Manual fan speed", .type = CT_SLIDER, .page = PG_SYSTEM,
                                  .order = 112, .flags = (uint16_t)(CF_PROFILE | d->flags), .min = 10, .max = 100, .step = 5,
                                  .def = 50, .unit = L"%", .fmt = fmt_pct, .set = set_speed };
    fan_ctls[F_RPM] = (ph_ctl){ .key = NULL, .label = L"Fan speed", .type = CT_INFO, .page = PG_SYSTEM, .order = 114,
                                .flags = d->flags, .unit = L"RPM", .get = get_rpm };
    if (!fan->reg_rpm_hi) fan_ctls[F_RPM].flags |= CF_HIDDEN;
    ph_register_ctls(fan_ctls, F_N);
    curve = (ph_fan){ .name = d->name, .min_pct = 10, .duty = fan_duty, .autom = fan_auto,
                      .busy = fan_ok ? NULL : fan_checking };
    fan_curve_add(&curve, "dev.fancurve", 113, d->flags);
    return 0;
}

/* Left in manual nothing controls the fan any more, so this one insists. Whoever holds the
   shared mutex for two seconds is stuck and not in the middle of a transaction. */
static void fan_shutdown(void)
{
    for (int i = 0; i < 4 && fan_touched; i++) fan_write_auto();
    if (!fan_touched) return;
    InterlockedExchange(&ph_force, 1);
    fan_write_auto();
    InterlockedExchange(&ph_force, 0);
    ph_log("device: the fan controller was busy, the fan is %s", fan_touched ? "NOT handed back" : "handed back now");
}

static const dev_ops ec_fan_ops = { fan_init, fan_shutdown, NULL, NULL };

static const dev_def devs[] = {
    { L"GPD", L"G1617-", NULL, L"GPD Win Mini", &ec_fan_ops, &fan_gpd_mini_ite, 0 },
    { L"GPD", L"G1617-", NULL, L"GPD Win Mini (ACPI EC)", &ec_fan_ops, &fan_gpd_mini_acpi, CF_ADVANCED },
    { L"GPD", L"G1628-04", NULL, L"GPD Pocket 4", &ec_fan_ops, &fan_gpd_mini_acpi, CF_ADVANCED },
    { L"GPD", L"G1618-05", NULL, L"GPD Win 5", &ec_fan_ops, &fan_gpd_two, CF_ADVANCED },
    { L"GPD", L"G1622-01", NULL, L"GPD Duo", &ec_fan_ops, &fan_gpd_two, CF_ADVANCED },
    { L"GPD", L"G1688-08", NULL, L"GPD Micro PC 2", &ec_fan_ops, &fan_gpd_mpc2, CF_ADVANCED },
};

/* ---------- backend ---------- */

static const dev_def *active;

static int ieq_prefix(const wchar_t *s, const wchar_t *p)
{
    for (; *p; s++, p++)
        if (!*s || towupper(*s) != towupper(*p)) return 0;
    return 1;
}

static int icontains(const wchar_t *s, const wchar_t *p)
{
    for (; *s; s++)
        if (ieq_prefix(s, p)) return 1;
    return !*p;
}

static int matches(const dev_def *d)
{
    return (!d->maker || icontains(g_plat.maker, d->maker)) &&
           (!d->product || ieq_prefix(g_plat.product, d->product)) &&
           (!d->board || ieq_prefix(g_plat.board, d->board));
}

static int dv_probe(void)
{
    for (int i = 0; i < PH_ARRAY(devs); i++)
        if (matches(&devs[i])) return 1;
    return 0;
}

static int dv_find(void)
{
    for (int i = 0; i < PH_ARRAY(devs) && !active; i++) {
        const dev_def *d = &devs[i];
        if (matches(d) && d->ops->init && d->ops->init(d) == 0) active = d;
    }
    if (!active) return -1;
    ph_log("device: %ls", active->name);
    return 0;
}

/* A fan that an ended run left in manual has to be handed back also while another program holds
   the controller: as on exit, whoever does so for two seconds is stuck. */
static int dv_init(void)
{
    uint8_t old[2];
    for (int i = 0; i < 4; i++) {
        if (!dv_find()) return 0;
        if (!fan_left(old)) return -1;
    }
    InterlockedExchange(&ph_force, 1);
    int r = dv_find();
    InterlockedExchange(&ph_force, 0);
    return r;
}

static void dv_shutdown(void)
{
    if (active && active->ops->shutdown) active->ops->shutdown();
    if (mx_ec) { CloseHandle(mx_ec); mx_ec = NULL; }
    if (mx_isa) { CloseHandle(mx_isa); mx_isa = NULL; }
}

static void dv_resume(void)
{
    if (active && active->ops->resume) active->ops->resume();
}

static void dv_tick(void)
{
    if (active && active->ops->tick) active->ops->tick();
}

ph_backend bk_devices = {
    "devices",
    L"Device plugins",
    BK_DEVICE,
    dv_probe,
    dv_init,
    dv_shutdown,
    dv_resume,
    dv_tick,
    0
};
