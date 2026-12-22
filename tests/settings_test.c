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
    /* Revert everything forgets the other monitors too */
    ini_put(L"global", L"display.refresh@TV", L"60 Hz");
    ph_ctl_reset(&hz);
    cfg_save_fresh();
    CHECK(!wcscmp(ini_get(L"global", L"display.refresh@TV"), L"<none>"));
}

static void test_kept(void)
{
    printf("the global set as it was before the game\n");
    for (int bat = 0; bat < 2; bat++) {
        ini_reset(); fresh();
        g_plat.on_ac = !bat;
        ini_put(L"global", L"cpu.tdp", L"21000");
        ini_put(L"dc", L"cpu.tdp", L"9000");
        cfg_load();
        ph_kept *k = cfg_keep(NULL);
        cfg_dc_edit(tdp, 0, 18000); cfg_dc_edit(tdp, 1, 7000); cfg_dc_edit(tgt, 0, 2);
        cfg_save();                             /* the 2 s save while the game is in front */
        CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"18000"));
        cfg_save_profile(L"g.exe");
        cfg_save_kept(k);
        CHECK(!wcscmp(ini_get(L"global", L"cpu.tdp"), L"21000") && !wcscmp(ini_get(L"dc", L"cpu.tdp"), L"9000"));
        CHECK(!wcscmp(ini_get(L"global", L"auto.target"), L"d"));
        CHECK(!wcscmp(ini_get(L"game:g.exe", L"cpu.tdp"), L"18000") && !wcscmp(ini_get(L"dc:game:g.exe", L"cpu.tdp"), L"7000"));
        CHECK(tdp->val == (bat ? 7000 : 18000) && tdp->active && cfg_dc_in() == bat);   /* the game keeps running on its own */
        free(k);
    }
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

int main(void)
{
    ph_register_ctls(t_ctls, PH_ARRAY(t_ctls));
    ph_register_ctl(&hz);
    bk_intel.init();
    test_writes();
    test_monitor();
    test_kept();
    test_ask();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
