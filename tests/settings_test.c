/* What phawx.ini holds and when it is written, for the global set, game profiles and
   other monitors. Uses logic_test.c's ini in memory and made-up rows. */
#define main logic_main
#include "logic_test.c"
#undef main

static int32_t hw_mode = -1;
static int set_mode(ph_ctl *c, int32_t v) { (void)c; hw_mode = v; return 0; }
static const wchar_t *const panel[] = { L"60 Hz", L"120 Hz", L"144 Hz", NULL };
static const wchar_t *const tv[] = { L"30 Hz", L"60 Hz", NULL };
static ph_ctl hz = { .key = "display.refresh", .label = L"Refresh rate", .type = CT_CHOICE, .page = PG_QUICK, .order = 60,
                     .flags = CF_OPTIONAL | CF_PROFILE, .choices = panel, .set = set_mode, .by_text = 1 };

static void fresh(void)
{
    ctl_fresh();
    hz.active = hz.dc = hz.held = hz.dirty = hz.old_index = 0;
    hz.val = 0;
    hz.choices = panel; hz.max = 2; lstrcpyA(cfg_monitor, "PNL");
    g_plat.on_ac = 1;
}

static void test_writes(void)
{
    printf("writing what changed\n");
    ini_reset(); fresh(); cfg_load();
    cfg_save();
    CHECK(ini_writes == 0);                     /* everything at Default: nothing to say */
    ph_ctl_apply(tdp, 12000);
    cfg_save();
    CHECK(ini_writes == 1 && !wcscmp(ini_get(L"global", L"cpu.tdp"), L"12000"));
    cfg_save();
    CHECK(ini_writes == 1);
    ini_put(L"global", L"plugin.off", L"7");    /* a row that is not here now */
    ini_writes = 0;
    ph_ctl_apply(tdp, 13000); ph_ctl_apply(tgt, 1); ph_ctl_apply(uis, 150);
    cfg_dc_edit(tdp, 1, 9000);
    cfg_save();
    CHECK(ini_writes == 2);                     /* [global] and [dc] */
    CHECK(!wcscmp(ini_get(L"global", L"plugin.off"), L"7") && !wcscmp(ini_get(L"global", L"app.uiscale"), L"150"));
    ini_writes = 0;
    cfg_save_all(L"g.exe");
    CHECK(ini_writes == 2);                     /* the profile and its battery values */
    CHECK(!wcscmp(ini_get(L"game:g.exe", L"display.refresh@PNL"), L"d"));       /* Default is said, not left open */
    ph_ctl_reset(uis);
    ini_writes = 0;
    cfg_save_all(L"g.exe");
    CHECK(ini_writes == 1 && !wcscmp(ini_get(L"global", L"app.uiscale"), L"d"));
}

static void test_monitor(void)
{
    printf("a choice saved by its text, for its monitor\n");
    ini_reset(); fresh(); cfg_load();
    ph_ctl_apply(&hz, 2);
    cfg_dc_edit(&hz, 1, 0);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"144 Hz") && !wcscmp(ini_get(L"dc", L"display.refresh@PNL"), L"60 Hz"));
    /* a TV: its own key, nothing chosen; the panel's stays */
    hz.choices = tv; hz.max = 1; lstrcpyA(cfg_monitor, "TV");
    cfg_load_row(&hz, NULL);
    CHECK(!hz.active && !hz.dc);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"144 Hz"));
    /* the panel again, with a list that lost 144 Hz: nothing is applied, nothing forgotten */
    lstrcpyA(cfg_monitor, "PNL");
    cfg_load_row(&hz, NULL);
    CHECK(!hz.active && hz.dc && hz.dc_val == 1);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"144 Hz"));
    ph_ctl_apply(&hz, 0);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"30 Hz"));
    /* one whose list is the PC's: its text under its own key, whatever the monitor and however it starts */
    static const wchar_t *const plans[] = { L"Balanced", L"dock", NULL }, *const more[] = { L"Balanced", L"Vendor", L"dock", NULL };
    ini_reset(); fresh();
    hz.by_text = 0; hz.by_name = 1; hz.choices = plans; hz.max = 1;
    cfg_load();
    ph_ctl_apply(&hz, 1);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh"), L"dock"));
    hz.choices = more; hz.max = 2; lstrcpyA(cfg_monitor, "TV");
    cfg_load();
    CHECK(hz.active && hz.val == 2);
    hz.choices = plans; hz.max = 0;
    cfg_load();
    CHECK(!hz.active);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh"), L"dock"));
    hz.max = 1;
    cfg_load();
    ph_ctl_reset(&hz);
    cfg_save();
    CHECK(!ini_get(L"global", L"display.refresh") || !wcscmp(ini_get(L"global", L"display.refresh"), L"d"));
    cfg_load();
    CHECK(!hz.active);
    hz.by_text = 1; hz.by_name = 0;
    /* a place in the list, from 1.5: read only when it is known to mean the same */
    ini_reset(); fresh();
    ini_put(L"global", L"display.refresh", L"1");
    cfg_load();
    CHECK(!hz.active);
    hz.old_index = 1;
    cfg_load_row(&hz, NULL);
    CHECK(hz.active && hz.val == 1);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"120 Hz") && !wcscmp(ini_get(L"global", L"display.refresh"), L"<none>"));
    /* a list that differs with the driver: by its text too, for every monitor, and a place saved by 1.7 counts */
    ini_reset(); fresh();
    hz.by_text = 2;
    ini_put(L"global", L"display.refresh", L"1");
    cfg_load();
    CHECK(hz.active && hz.val == 1);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh"), L"120 Hz") && !wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"<none>"));
    hz.choices = tv; hz.max = 1;
    cfg_load();
    CHECK(!hz.active && hz.held);
    cfg_save();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh"), L"120 Hz"));
    ini_put(L"global", L"display.refresh", L"2");
    cfg_load();
    CHECK(!hz.active);
    hz.by_text = 1; fresh();
    /* Revert everything forgets the other monitors too */
    ini_put(L"global", L"display.refresh@TV", L"60 Hz");
    ph_ctl_reset(&hz);
    cfg_save_fresh();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@TV"), L"<none>"));
}

static int32_t in_ini(const wchar_t *sec) { const wchar_t *v = ini_get(sec, L"cpu.tdp"); return v[0] == 'd' ? 0 : wcstol(v, NULL, 10) / 1000; }
static int in_force(void) { return tdp->active ? tdp->val / 1000 : 0; }

/* what main.c does when the program in front has no profile, and for Save profile there */
static void save_game(const wchar_t *exe)
{
    cfg_front(exe);
    cfg_save_profile(exe);
    cfg_front_saved();
}

static void global_20(void)
{
    ini_reset(); fresh();
    ini_put(L"global", L"cpu.tdp", L"20000");
    cfg_load();
    cfg_front(NULL);
    cfg_front_sync(1);
}

static void test_front(void)
{
    printf("what was changed in a game is its profile's alone\n");
    for (int bat = 0; bat < 2; bat++) {
        ini_reset(); fresh();
        g_plat.on_ac = !bat;
        ini_put(L"global", L"cpu.tdp", L"21000");
        ini_put(L"dc", L"cpu.tdp", L"9000");
        cfg_load();
        cfg_front(NULL);
        cfg_front(L"g.exe");
        cfg_dc_edit(tdp, 0, 18000); cfg_dc_edit(tdp, 1, 7000); cfg_dc_edit(tgt, 0, 2);
        cfg_save();                             /* the 2 s save while the game is in front */
        CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"18000"));
        save_game(L"g.exe");
        CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"21000") && !wcscmp(ini_get(L"dc", L"cpu.tdp"), L"9000"));
        CHECK(!wcscmp(ini_get(L"global", L"auto.target"), L"d"));
        CHECK(!wcscmp(ini_get(L"game:g.exe", L"cpu.tdp"), L"18000") && !wcscmp(ini_get(L"dc:game:g.exe", L"cpu.tdp"), L"7000"));
        CHECK(tdp->val == (bat ? 7000 : 18000) && tdp->active && cfg_dc_in() == bat);   /* the game keeps running on its own */
    }

    printf("... also after a look at other programs, or a restart of the game\n");
    global_20(); cfg_front(L"g.exe"); ph_ctl_apply(tdp, 14000);
    cfg_front(L"browser.exe"); cfg_save(); cfg_front(L""); cfg_front(L"G.exe");
    CHECK(in_ini(L"global") == 14);
    save_game(L"g.exe");
    CHECK(in_ini(L"game:g.exe") == 14 && in_ini(L"global") == 20 && in_force() == 14);

    printf("... but not what was changed on the desktop in between\n");
    global_20(); cfg_front(L"g.exe"); ph_ctl_apply(tdp, 14000);
    cfg_front(L""); ph_ctl_apply(tdp, 25000); ph_ctl_apply(tgt, 1);
    cfg_front(L"g.exe"); ph_ctl_apply(tdp, 12000); save_game(L"g.exe");
    CHECK(in_ini(L"game:g.exe") == 12 && in_ini(L"global") == 25 && !wcscmp(ini_get(L"global", L"auto.target"), L"1"));

    printf("two games without a profile\n");
    global_20(); cfg_front(L"a.exe"); ph_ctl_apply(tdp, 14000);
    cfg_front(L"b.exe"); ph_ctl_apply(tgt, 1);
    cfg_front(L"a.exe"); ph_ctl_apply(tdp, 12000); save_game(L"a.exe");
    CHECK(in_ini(L"game:a.exe") == 12 && in_ini(L"global") == 20 && !wcscmp(ini_get(L"global", L"auto.target"), L"1"));
    ph_ctl_apply(tdp, 20000);                   /* leaving a.exe loads the global set */
    save_game(L"b.exe");                        /* b.exe saw 14 W as global, before a.exe had it to itself */
    CHECK(in_ini(L"global") == 20 && in_ini(L"game:b.exe") == 20);
    CHECK(!wcscmp(ini_get(L"global", L"auto.target"), L"d") && !wcscmp(ini_get(L"game:b.exe", L"auto.target"), L"1"));

    printf("more programs than are remembered\n");
    global_20();
    for (int i = 0; i < 6; i++) {
        wchar_t e[] = L"0.exe"; e[0] += (wchar_t)i;
        cfg_front(e); ph_ctl_apply(tdp, 10000 + 1000 * i);
    }
    save_game(L"5.exe");
    CHECK(in_ini(L"game:5.exe") == 15 && in_ini(L"global") == 14);
    ph_ctl_apply(tdp, 14000);
    save_game(L"4.exe");                        /* the one before it still has its own */
    CHECK(in_ini(L"global") == 13);

    printf("Revert everything leaves nothing to bring back\n");
    global_20(); cfg_front(L"g.exe"); ph_ctl_apply(tdp, 14000); cfg_front(L""); cfg_front(L"g.exe");
    ph_ctl_reset(tdp); cfg_save_fresh(); cfg_front_sync(1);
    ph_ctl_apply(tdp, 10000); save_game(L"g.exe");
    CHECK(in_ini(L"game:g.exe") == 10 && in_ini(L"global") == 0);

    printf("another monitor while the game is in front\n");
    global_20(); ph_ctl_apply(&hz, 2); cfg_save();
    cfg_front(L"g.exe"); ph_ctl_apply(tdp, 14000); cfg_front(L"b.exe"); cfg_front(L"g.exe");
    cfg_save();
    hz.choices = tv; hz.max = 1; lstrcpyA(cfg_monitor, "TV");
    cfg_load_row(&hz, NULL); cfg_front_sync(0);
    save_game(L"g.exe");
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@TV"), L"<none>") && !wcscmp(ini_get(L"global", L"display.refresh@PNL"), L"144 Hz"));
    CHECK(in_ini(L"game:g.exe") == 14 && in_ini(L"global") == 20);
}

static void test_ask(void)
{
    printf("high limits ask once\n");
    CHECK(ph_ask_above(15000, 15000) == 20000 && ph_ask_above(28000, 15000) == 35000 && ph_ask_above(8000, 15000) == 15000);
    ini_reset(); fresh(); cfg_load();
    tdp->ask = 20000;
    CHECK(!cfg_ask(tdp, 20000) && cfg_ask(tdp, 21000) && cfg_ask(tdp, 21000));
    ph_ctl_apply(tdp, 25000);                   /* already there: chosen with an older version */
    CHECK(!cfg_ask(tdp, 26000));
    ph_ctl_apply(tdp, 10000);
    CHECK(cfg_ask(tdp, 21000));
    cfg_ask_yes(tdp);
    CHECK(!cfg_ask(tdp, 30000));
    tdp->ask = 20000;                           /* the next start */
    CHECK(!cfg_ask(tdp, 30000));
    tdp->ask = 0;
}

static void test_profile_list(void)
{
    int n = -1;
    printf("the list of profiles\n");
    cfg_clear("game:a.exe"); cfg_clear("game:B b.exe");
    wchar_t *l = cfg_profiles(&n);
    int before = n;
    ph_free(l);
    cfg_set_int("game:a.exe", "cpu.tdp", 9000); cfg_set_int("dc:game:a.exe", "cpu.tdp", 8000); cfg_set_int("game:B b.exe", "cpu.tdp", 9000);
    l = cfg_profiles(&n);
    int hit = 0;
    for (wchar_t *s = l; *s; s += lstrlenW(s) + 1) hit += !lstrcmpW(s, L"a.exe") + 10 * !lstrcmpW(s, L"B b.exe");
    CHECK(n == before + 2 && hit == 11);
    ph_free(l);
    cfg_del_profile(L"a.exe"); cfg_del_profile(L"B b.exe");
    ph_free(cfg_profiles(&n));
    CHECK(n == before && !cfg_get_int("dc:game:a.exe", "cpu.tdp", 0));
}

/* the notes about modes that were added to a screen: all of one screen go at once */
static void test_notes(void)
{
    ini_reset(); fresh();
    CHECK(!cfg_any("intel.modes"));
    cfg_set_str("intel.modes", "a1.1600x900", "1");
    cfg_set_str("intel.modes", "a1.1280x720", "1");
    cfg_set_str("intel.modes", "a12.1280x720", "1");
    CHECK(cfg_any("intel.modes"));
    cfg_del_like("intel.modes", "a1.");
    CHECK(!wcscmp(ini_get(L"intel.modes", L"a1.1600x900"), L"<none>") && !wcscmp(ini_get(L"intel.modes", L"a1.1280x720"), L"<none>"));
    CHECK(!wcscmp(ini_get(L"intel.modes", L"a12.1280x720"), L"1") && cfg_any("intel.modes"));
    cfg_set_str("intel.modes", "a12.1280x720", NULL);
    CHECK(!cfg_any("intel.modes"));
}

/* undervolts, that 1.7.0 kept per game and for battery: the smallest of all is the one for all */
static void test_one_set(void)
{
    static ph_ctl u = { .key = "cpu.uv", .type = CT_SLIDER, .min = -200, .max = 0, .step = 5, .flags = CF_OPTIONAL };
    static const struct { const wchar_t *all, *dc, *game, *game_dc, *other; int now, changed, most; } t[] = {
        { L"-150", NULL,   L"-50", NULL,   NULL,    -50,  1, -150 },
        { L"-150", L"-30", L"-50", NULL,   NULL,    -30,  1, -150 },
        { L"-50",  NULL,   L"-90", L"-20", L"-150", -20,  1, -150 },
        { L"-50",  NULL,   L"d",   NULL,   L"-50",  0,    1, -50 },     /* a game that ran without one */
        { NULL,    NULL,   L"-50", NULL,   NULL,    0,    1, -50 },     /* one game alone had it */
        { L"-50",  L"d",   L"-50", L"d",   NULL,    -50,  0, -50 },     /* d on battery: as plugged in */
        { L"-50",  NULL,   NULL,   NULL,   NULL,    -50,  0, -50 },
        { NULL,    L"-40", NULL,   NULL,   NULL,    0,    1, -40 },     /* only on battery */
        { L"d",    NULL,   L"d",   NULL,   L"d",    0,    0 },
    };
    printf("one value where there was one per game\n");
    for (int i = 0; i < PH_ARRAY(t); i++) for (int s = -1; s <= 1; s += 2) {
        const wchar_t *const sec[] = { L"global", L"dc", L"game:g.exe", L"dc:game:g.exe", L"game:G\x00E4me.exe" };
        const wchar_t *const v[] = { t[i].all, t[i].dc, t[i].game, t[i].game_dc, t[i].other };
        ini_reset(); fresh();
        for (int k = 0; k < 5; k++) {
            ini_put(sec[k], L"cpu.tdp", L"9000");
            if (v[k]) ini_put(sec[k], L"cpu.uv", s > 0 && v[k][0] == '-' ? v[k] + 1 : v[k]);        /* and the other way round, as on a card */
        }
        u.min = s < 0 ? -200 : 0; u.max = s < 0 ? 0 : 200;
        u.active = t[i].all && t[i].all[0] == '-'; u.val = u.active ? -s * (int)wcstol(t[i].all, NULL, 10) : 0;
        for (int go = 0; go < 2; go++) {
            int most = 0;
            CHECK(cfg_one_set(&u, s, &most) == (go ? 0 : t[i].changed) && (go || most == -s * t[i].most));
            CHECK(u.active == (t[i].now != 0) && u.val == -s * t[i].now && cfg_get_int("global", "cpu.uv", 0) == -s * t[i].now);
            for (int k = 1; k < 5; k++) CHECK(!wcscmp(ini_get(sec[k], L"cpu.uv"), L"<none>") && !wcscmp(ini_get(sec[k], L"cpu.tdp"), L"9000"));
        }
    }
}

/* the sleep rows: a battery value, but the same in every game */
static void test_all_games(void)
{
    static ph_ctl sl = { .key = "power.hibernate", .type = CT_SLIDER, .max = 9999, .step = 1, .flags = CF_OPTIONAL | CF_PROFILE, .all_games = 1, .set = set_mode };
    printf("one that may differ on battery but not per game\n");
    ph_register_ctl(&sl);
    ini_reset(); fresh(); cfg_load();
    ph_ctl_apply(&sl, 3600);
    cfg_dc_edit(&sl, 1, 900);
    ph_ctl_apply(tdp, 12000);
    cfg_save_all(L"g.exe");
    CHECK(!wcscmp(ini_get(L"game:g.exe", L"cpu.tdp"), L"12000") && !wcscmp(ini_get(L"game:g.exe", L"power.hibernate"), L"<none>"));
    CHECK(!wcscmp(ini_get(L"dc:game:g.exe", L"power.hibernate"), L"<none>"));
    CHECK(!wcscmp(ini_get(L"global", L"power.hibernate"), L"3600") && !wcscmp(ini_get(L"dc", L"power.hibernate"), L"900"));
    /* loaded with the game's profile over it; a line there means nothing */
    ini_put(L"game:g.exe", L"power.hibernate", L"d");
    ini_put(L"dc:game:g.exe", L"power.hibernate", L"5");
    fresh(); cfg_load(); cfg_load_profile(L"g.exe");
    CHECK(sl.active && sl.val == 3600 && sl.dc && sl.dc_val == 900 && tdp->val == 12000);
    cfg_load_row(&sl, L"g.exe");
    CHECK(sl.active && sl.val == 3600 && sl.dc && sl.dc_val == 900);
    /* and floors of games go for good, counted where they said something else */
    ini_reset();
    ini_put(L"global", L"auto.cpuceil", L"3000");
    ini_put(L"game:a.exe", L"auto.cpuceil", L"2500");
    ini_put(L"dc", L"auto.cpuceil", L"3000");
    ini_put(L"dc:game:b.exe", L"auto.cpuceil", L"d");
    CHECK(cfg_drop_sets("auto.cpuceil") == 1 && cfg_drop_sets("auto.cpuceil") == 0);
    CHECK(!wcscmp(ini_get(L"global", L"auto.cpuceil"), L"3000") && !wcscmp(ini_get(L"game:a.exe", L"auto.cpuceil"), L"<none>") &&
          !wcscmp(ini_get(L"dc", L"auto.cpuceil"), L"<none>"));
}

int main(void)
{
    ph_register_ctls(t_ctls, PH_ARRAY(t_ctls));
    ph_register_ctl(&hz);
    bk_intel.init();
    test_writes();
    test_monitor();
    test_front();
    test_ask();
    test_profile_list();
    test_notes();
    test_one_set();
    test_all_games();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
