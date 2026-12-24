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
    CHECK(ini_writes == 1);                     /* [global] and [dc] */
    CHECK(!wcscmp(ini_get(L"global", L"plugin.off"), L"7") && !wcscmp(ini_get(L"global", L"app.uiscale"), L"150"));
    ini_writes = 0;
    cfg_save_profile(L"g.exe");
    CHECK(ini_writes == 1);                     /* the profile and its battery values */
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

/* the game's profile and the global set, plugged in or on battery: the TDP in force */
static int in_game(const wchar_t *exe, int bat)
{
    fresh();
    g_plat.on_ac = !bat;
    cfg_load();
    if (exe) cfg_load_profile(exe);
    return in_force();
}

static void test_no_line(void)
{
    printf("a profile without a line for a setting follows the global one\n");
    ini_reset();
    ini_put(L"global", L"cpu.tdp", L"20000");
    ini_put(L"dc", L"cpu.tdp", L"8000");
    ini_put(L"game:g.exe", L"auto.target", L"1");
    CHECK(in_game(NULL, 1) == 8 && in_game(L"g.exe", 1) == 8 && in_game(L"g.exe", 0) == 20);
    /* and leaving the game writes nothing into it */
    in_game(L"g.exe", 1);
    ini_writes = 0;
    cfg_save_all(L"g.exe");
    CHECK(!ini_writes && !wcscmp(ini_get(L"game:g.exe", L"cpu.tdp"), L"<none>") && !wcscmp(ini_get(L"dc:game:g.exe", L"cpu.tdp"), L"<none>"));
    CHECK(!wcscmp(ini_get(L"game:g.exe", L"display.refresh@PNL"), L"<none>"));
    ini_put(L"global", L"cpu.tdp", L"17000");
    CHECK(in_game(L"g.exe", 0) == 17);
    /* a change in the game is the profile's, the battery value of now with it */
    cfg_dc_edit(tdp, 0, 15000);
    cfg_save_all(L"g.exe");
    CHECK(in_ini(L"game:g.exe") == 15 && in_ini(L"dc:game:g.exe") == 8 && in_ini(L"global") == 17);
    CHECK(in_game(L"g.exe", 1) == 8 && in_game(L"g.exe", 0) == 15 && in_game(NULL, 0) == 17);
    /* a line alone still says "the same on battery" */
    ini_put(L"game:h.exe", L"cpu.tdp", L"12000");
    CHECK(in_game(L"h.exe", 1) == 12);
    ini_put(L"game:i.exe", L"cpu.tdp", L"d");
    CHECK(in_game(L"i.exe", 1) == 0 && in_game(L"i.exe", 0) == 0);
    /* one for battery alone */
    ini_put(L"dc:game:k.exe", L"cpu.tdp", L"6000");
    CHECK(in_game(L"k.exe", 1) == 6 && in_game(L"k.exe", 0) == 17);
    /* back to Default in the game is a word on it */
    in_game(L"j.exe", 0);
    ph_ctl_reset(tdp); cfg_dc_clear(tdp, 1);
    cfg_save_all(L"j.exe");
    CHECK(!wcscmp(ini_get(L"game:j.exe", L"cpu.tdp"), L"d") && in_game(L"j.exe", 0) == 0 && in_game(L"j.exe", 1) == 0);
    /* Save profile writes them all */
    in_game(NULL, 0);
    cfg_save_profile(L"l.exe");
    CHECK(in_ini(L"game:l.exe") == 17 && in_ini(L"dc:game:l.exe") == 8 && !wcscmp(ini_get(L"game:l.exe", L"display.refresh@PNL"), L"d"));
}

/* the plugged-in value in one game, the battery value in the other */
static void test_two_values(void)
{
    printf("two games, one value of a setting each\n");
    free(since); since = NULL; front_on = 0;        /* there are more rows than before */
    ini_reset(); fresh();
    ini_put(L"global", L"cpu.tdp", L"20000");
    ini_put(L"dc", L"cpu.tdp", L"12000");
    cfg_load(); cfg_front(NULL); cfg_front_sync(1);
    cfg_front(L"one.exe"); cfg_dc_edit(tdp, 1, 8000); cfg_save();
    cfg_front(L"two.exe"); cfg_dc_edit(tdp, 0, 15000);
    save_game(L"two.exe");
    CHECK(in_ini(L"game:two.exe") == 15);
    cfg_load();
    cfg_front(L"one.exe");
    save_game(L"one.exe");
    CHECK(in_ini(L"dc:game:one.exe") == 8 && in_ini(L"game:one.exe") == 20);
    CHECK(in_ini(L"global") == 20 && in_ini(L"dc") == 12);
}

static void test_numbers(void)
{
    static ph_ctl u = { .key = "cpu.uv", .type = CT_SLIDER, .min = -200, .max = 0, .step = 5, .flags = CF_OPTIONAL };
    printf("numbers that make no sense\n");
    ph_register_ctl(&u);
    static const struct { const wchar_t *v; int on, val; } t[] = { { L"-900", 0, 0 }, { L"-200", 1, -200 }, { L"-55", 1, -55 }, { L"40", 0, 0 },
        { L"-99999999999999999999", 0, 0 }, { L"0xFFFFFFFFFFFF", 0, 0 }, { L"d", 0, 0 } };
    for (int i = 0; i < PH_ARRAY(t); i++) {
        ini_reset(); fresh(); u.active = 0; u.val = 0;
        ini_put(L"global", L"cpu.uv", t[i].v);
        ini_put(L"global", L"cpu.tdp", L"99999999999999999999");
        cfg_load();
        CHECK(u.active == t[i].on && u.val == t[i].val && cfg_odd() == (!t[i].on && t[i].v[0] != 'd'));
        CHECK(tdp->active && tdp->val == tdp->max);     /* any other one is cut, as ever */
    }
    u.active = 0; u.flags |= CF_NOSAVE;
}

static void put_new(const wchar_t *name) { put_bytes(name, "x", 1); }
static int prof_is(const wchar_t *exe, const wchar_t *path, const wchar_t *want)
{
    wchar_t n[PROF_LEN];
    int r = cfg_profile_of(exe, path, n);
    return r == (want[0] != 0) && !wcscmp(n, want);
}

static void test_paths(void)
{
    wchar_t n[PROF_LEN];
    int k;
    printf("two games called Game.exe\n");
    ini_reset(); fresh();
    put_new(L"C:\\Hades\\Game.exe"); put_new(L"D:\\Old\\Game.exe");
    ini_put(L"game:Game.exe", L"cpu.tdp", L"9000");             /* from 1.8.0: for both */
    CHECK(prof_is(L"Game.exe", L"C:\\Hades\\Game.exe", L"Game.exe") && prof_is(L"game.EXE", L"D:\\Old\\Game.exe", L"Game.exe") && prof_is(L"Game.exe", L"", L"Game.exe"));
    CHECK(prof_is(L"Game", L"", L"") && prof_is(L"Game.exe2", L"", L""));
    cfg_load(); ph_ctl_apply(tdp, 11000);
    cfg_profile_name(L"Game.exe", L"C:\\Hades\\Game.exe", n);
    cfg_save_profile(n); cfg_profile_path(n, L"C:\\Hades\\Game.exe");
    CHECK(!wcscmp(n, L"Game.exe") && !wcscmp(ini_get(L"game:Game.exe", L"app.path"), L"C:\\Hades\\Game.exe"));
    CHECK(prof_is(L"Game.exe", L"c:\\hades\\game.exe", L"Game.exe") && prof_is(L"Game.exe", L"D:\\Old\\Game.exe", L"") && cfg_has_profile(L"Game.exe"));
    /* the other one gets its own */
    ph_ctl_apply(tdp, 7000);
    cfg_profile_name(L"Game.exe", L"D:\\Old\\Game.exe", n);
    CHECK(!wcscmp(n, L"Game.exe (Old)"));
    cfg_save_profile(n); cfg_profile_path(n, L"D:\\Old\\Game.exe");
    CHECK(prof_is(L"Game.exe", L"D:\\Old\\Game.exe", L"Game.exe (Old)") && prof_is(L"Game.exe", L"C:\\Hades\\Game.exe", L"Game.exe"));
    cfg_save_all(n);
    CHECK(!wcscmp(ini_get(L"game:Game.exe (Old)", L"app.path"), L"D:\\Old\\Game.exe"));
    put_new(L"E:\\Old\\Game.exe");
    cfg_profile_name(L"Game.exe", L"E:\\Old\\Game.exe", n);
    CHECK(!wcscmp(n, L"Game.exe (Old 2)"));
    /* moved: its old file is gone, so its profile goes along */
    DeleteFileW(L"C:\\Hades\\Game.exe");
    CHECK(prof_is(L"Game.exe", L"F:\\Hades\\Game.exe", L"Game.exe") && prof_is(L"Game.exe", L"D:\\Old\\Game.exe", L"Game.exe (Old)"));
    /* a copy: every line but the path */
    ini_put(L"dc:game:Game.exe", L"cpu.tdp", L"5000");
    ini_writes = 0;
    cfg_copy_profile(L"Game.exe", L"new.exe");
    CHECK(ini_writes == 1 && in_ini(L"game:new.exe") == 11 && in_ini(L"dc:game:new.exe") == 5 && !wcscmp(ini_get(L"game:new.exe", L"app.path"), L"<none>"));
    CHECK(in_ini(L"game:Game.exe") == 11 && prof_is(L"new.exe", L"Z:\\new.exe", L"new.exe"));
    ph_free(cfg_profiles(&k));
    CHECK(k == 3);
}

static int left(const wchar_t *ext) { wchar_t p[300]; swprintf(p, 300, L"%ls%ls", INI, ext); return fs_find(p) != NULL; }

static void test_file(void)
{
    printf("the settings file: comments, and what somebody else writes\n");
    ini_reset(); fresh();
    ini_text(L"; mine\r\n[global]\r\ncpu.tdp = 9000 \r\n; a word\r\n\r\nx.y=\"z\"\r\n[GAME:a.exe]\nauto.target=1");
    CHECK(in_game(L"A.EXE", 0) == 9 && tgt->val == 1);
    char v[8];
    CHECK(cfg_get_str("Global", "X.Y", v, sizeof v) && !strcmp(v, "z"));
    in_game(NULL, 0); ph_ctl_apply(tdp, 10000); ph_ctl_apply(tgt, 2); cfg_save();
    CHECK(wcsstr(ini_all(), L"; Settings of Phawx ON") == ini_all() && !wcscmp(wcsstr(ini_all(), L"\n[end]"), L"\n[end]\r\n"));
    CHECK(wcsstr(ini_all(), L"; mine\r\n[global]\r\ncpu.tdp = 10000 \r\n; a word\r\n\r\nx.y=\"z\"\r\nauto.target=2\r\n[GAME:a.exe]\nauto.target=1") != NULL);
    ini_put(L"global", L"cpu.tdp", L"6000");        /* by hand, while Phawx ON runs */
    CHECK(in_game(NULL, 0) == 6);
    /* 1.8.0 was started in between, and wrote below [end]; so did a user */
    ini_put(L"game:b.exe", L"cpu.tdp", L"5000");
    CHECK(in_game(L"b.exe", 0) == 5);
    cfg_set_int("global", "k", 1);
    CHECK(!wcscmp(wcsstr(ini_all(), L"\n[end]"), L"\n[end]\r\n") && in_ini(L"game:b.exe") == 5);
    /* one line for a key, no line breaks, nothing left of an empty section */
    cfg_set_str("s", "a", "1\r\n[global]"); cfg_set_str("s", "a", "2"); cfg_set_str("s", "A", "3");
    CHECK(!wcscmp(ini_get(L"s", L"a"), L"3"));
    cfg_set_str("s", "a", NULL);
    CHECK(!sec_find(L"s", 0) && in_ini(L"global") == 6);

    printf("... held open by another program\n");
    in_game(NULL, 0);
    mfile *f = fs_find(INI);
    f->held = 1; marked = 0;
    ph_ctl_apply(tdp, 14000); cfg_save_profile(L"g.exe"); cfg_save();
    CHECK(cfg_unsaved() == 2 && marked == 1 && wcsstr(cfg_why(), L"in use") && !sec_find(L"game:g.exe", 0));
    CHECK(in_game(L"b.exe", 0) == 5 && in_game(L"g.exe", 0) == 14 && in_game(NULL, 0) == 14);     /* nothing is lost meanwhile */
    f->cant = 1;
    CHECK(in_game(L"g.exe", 0) == 14 && cfg_flush() == 3);
    f->held = f->cant = 0;
    CHECK(!cfg_flush() && !cfg_unsaved() && in_ini(L"game:g.exe") == 14 && in_ini(L"global") == 14 && !left(L".new"));
    /* until the end: the next start has it all the same */
    f = fs_find(INI); f->held = 1;
    cfg_set_int("game:g.exe", "cpu.tdp", 16000);
    CHECK(cfg_unsaved() && left(L".new") && in_ini(L"game:g.exe") == 14);
    ini_forget(); f->held = 0;
    CHECK(in_game(L"g.exe", 0) == 16 && in_ini(L"game:g.exe") == 16 && !left(L".new"));
    /* unless the file was changed after that */
    f = fs_find(INI); f->held = 1;
    cfg_set_int("game:g.exe", "cpu.tdp", 17000);
    f->held = 0; ini_forget();
    ini_put(L"game:g.exe", L"cpu.tdp", L"4000");
    CHECK(in_game(L"g.exe", 0) == 4 && !left(L".new"));

    printf("... read-only, no new files, no room\n");
    fs_find(INI)->ro = 1;
    cfg_set_int("game:g.exe", "cpu.tdp", 18000);
    CHECK(cfg_unsaved() && wcsstr(cfg_why(), L"read-only") && !left(L".new") && in_game(L"g.exe", 0) == 18);
    fs_find(INI)->ro = 0; fs_full = 10;
    CHECK(cfg_flush() && in_ini(L"game:g.exe") == 4 && !left(L".new"));
    fs_full = 0; fs_nocreate = 1;
    CHECK(cfg_flush() && in_ini(L"game:g.exe") == 4);
    fs_nocreate = 0;
    CHECK(!cfg_flush() && in_ini(L"game:g.exe") == 18);

    printf("... not to be read at the start: it is never written over\n");
    cfg_backup();
    f = fs_find(INI); f->cant = 1; ini_forget();
    CHECK(in_game(L"g.exe", 0) == 18 && cfg_found() == CFG_IN_USE);
    cfg_set_int("game:g.exe", "cpu.tdp", 3000);
    f->cant = 0;
    CHECK(cfg_flush() && in_ini(L"game:g.exe") == 18);
}

/* cut at every place, filled with zeros or garbage */
static void test_damage(void)
{
    static wchar_t good[8192], cut[8192];
    printf("a damaged file\n");
    for (int copy = 0; copy < 2; copy++) {
        ini_reset(); fresh(); cfg_load();
        ph_ctl_apply(tdp, 20000); cfg_dc_edit(tdp, 1, 8000); cfg_save(); cfg_save_profile(L"a.exe");
        ph_ctl_apply(tdp, 11000); cfg_save_profile(L"b.exe");
        wcscpy(good, ini_all());
        int n = (int)wcslen(good), told = 0, wrong = 0, lost = 0;
        for (int i = 0; i <= n; i++) {
            ini_reset();
            ini_text(good);
            if (copy) { ini_forget(); cfg_file(); cfg_backup(); }
            wcscpy(cut, good); cut[i] = 0;
            ini_text(cut);
            ini_forget();
            int a = in_game(L"a.exe", 0), b = in_game(L"b.exe", 1);
            told += cfg_found() >= CFG_COPY;
            wrong += (a != 20 && a) || (b != 8 && b != 11 && b != 20 && b);
            lost += a != 20 || b != 8;
        }
        printf("  %s: of %d cuts %d were noticed, %d lost something, %d gave a value nobody chose\n", copy ? "with a copy" : "without", n, told, lost, wrong);
        /* whole but for the last line break; an empty one without a copy is a new one */
        CHECK(!wrong && told >= n - 2 - !copy && (copy ? !lost : lost));
    }
    for (int k = 0; k < 3; k++) {
        ini_reset(); fresh(); cfg_load(); ph_ctl_apply(tdp, 20000); cfg_save();
        ini_forget(); cfg_file(); cfg_backup();
        mfile *f = fs_find(INI);
        if (k == 0) memset(f->d, 0, f->n);
        else if (k == 1) for (DWORD i = 0; i < f->n; i++) f->d[i] = (char)(i * 7919 >> 3 ^ i);
        else f->n = 0;
        f->t++;
        ini_forget();
        CHECK(in_game(NULL, 0) == 20 && cfg_found() == CFG_COPY && in_ini(L"global") == 20 && left(L".damaged"));
    }
    /* deleted by the user: a new start, whatever lies beside it */
    DeleteFileW(INI); ini_forget();
    CHECK(in_game(NULL, 0) == 0 && cfg_found() == CFG_NEW);
    cfg_backup();
    CHECK(left(L".bak"));
    /* the copy is written when something changed only */
    ini_reset(); ini_put(L"global", L"cpu.tdp", L"9000"); ini_forget(); cfg_file();
    cfg_backup();
    int out = bytes_out;
    ini_forget(); cfg_file(); cfg_backup();
    CHECK(out && bytes_out == out);
    /* the folder cannot be written: the user's own */
    ini_reset();
    DeleteFileW(INI); ini_forget(); fs_nocreate = 1;
    cfg_set_int("global", "k", 1);
    CHECK(cfg_unsaved() && cfg_get_int("global", "k", 0) == 1 && wcsstr(cfg_file(), L"AppData"));
    ini_reset();
}

/* what is in memory is what a plain model says, after any mix of changes, by us and by hand */
static void test_random(void)
{
    static const char *const sec[] = { "global", "dc", "game:x.exe", "dc:game:x.exe" }, *const key[] = { "a", "bb", "cpu.tdp", "z.z" };
    int m[4][4] = { { 0 } }, wrong = 0;
    unsigned x = 12345;
    printf("random changes\n");
    ini_reset();
    for (int i = 0; i < 20000; i++) {
        x = x * 1103515245 + 12345;
        int s = x >> 16 & 3, k = x >> 18 & 3, op = x >> 20 & 7, v = 1 + (x >> 23 & 255);
        mfile *f = fs_find(INI);
        if (op < 4) { cfg_set_int(sec[s], key[k], v); m[s][k] = v; }
        else if (op == 4) { cfg_set_str(sec[s], key[k], NULL); m[s][k] = 0; }
        else if (op == 5) { cfg_clear(sec[s]); memset(m[s], 0, sizeof m[s]); }
        else if (op == 6 && f) f->held = v & 1;
        else if (op == 7 && v < 40) { f->held = 0; if (v < 20) cfg_flush(); ini_forget(); }
        for (int a = 0; a < 16; a++) wrong += cfg_get_int(sec[a / 4], key[a % 4], 0) != m[a / 4][a % 4];
    }
    CHECK(!wrong);
    ini_reset();
}

/* one start in which the chip or the driver offers a row no range: 0 there would be the lowest limit in the next one */
static void test_no_range(void)
{
    static const wchar_t *const sec[] = { L"global", L"dc", L"game:g.exe", L"dc:game:g.exe" }, *const was[] = { L"12000", L"8000", L"11000", L"7000" };
    int top = tdp->max;
    printf("a row without a range keeps what is saved\n");
    ini_reset(); fresh();
    for (int i = 0; i < 4; i++) ini_put(sec[i], L"cpu.tdp", was[i]);
    tdp->max = 0;
    cfg_load();
    CHECK(!tdp->active && !tdp->dc);
    ph_ctl_apply(uis, 125);
    cfg_save();
    cfg_load_profile(L"g.exe"); cfg_save_profile(L"g.exe"); cfg_load_profile(NULL);
    for (int i = 0; i < 4; i++) CHECK(!wcscmp(ini_get(sec[i], L"cpu.tdp"), was[i]));
    tdp->max = top;
    cfg_load();
    CHECK(tdp->active && tdp->val == 12000 && tdp->dc && tdp->dc_val == 8000);
    /* Revert everything takes it out all the same */
    tdp->max = 0; cfg_load(); ph_ctl_reset(tdp); cfg_save_fresh();
    tdp->max = top; cfg_load();
    CHECK(!tdp->active);
    /* what 1.8.0 made of it in such a run: 0 is no wish for the lowest */
    ini_reset(); fresh(); ini_put(L"global", L"cpu.tdp", L"0"); ini_put(L"dc", L"cpu.tdp", L"9000"); cfg_load();
    CHECK(tdp->min > 0 && !tdp->active && tdp->dc && tdp->dc_val == 9000);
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
    test_no_line();
    test_no_range();
    test_two_values();
    test_numbers();
    test_paths();
    test_file();
    test_damage();
    test_random();
    printf("%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
