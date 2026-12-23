# the menu with a gamepad: where it opens, rows out of sight, the way in, refusals
intel || return 0
ini "[global]" "app.migrated=1"; start; ctl toggle; sleep 1; shot open
echo "it opens on AutoTDP, not on the switch to the other set of values"
ctl nav 4; sleep 2.6; is "A there" "$(cfg global auto.on)" 1; ctl nav 4; sleep 2.6; is "and again" "$(cfg global auto.on)" 0
echo "Get started: A goes to the next step, held it goes for good"
ctl nav 0; ctl nav 0; sleep 0.3; shot started; ctl hold 700; sleep 0.4; is "hidden" "$(cfg global app.started)" 1; ctl toggle; sleep 0.5
echo "past the last switch of System a press only shows it again"
quit; ini "[global]" "app.migrated=1" "app.started=1" "app.uiscale=200"; start
ctl toggle; sleep 1; for i in 1 2 3; do ctl nav 7; done; for i in $(seq 40); do ctl nav 1; done; sleep 0.3; shot table
ctl nav 4; sleep 2.6; shot back; is "the first A" "$(cfg global sys.touchkbd)" ""; ctl nav 4; sleep 2.6; is "the second" "$(cfg global sys.touchkbd)" 1; quit
echo "a refusal says who, and is in the log"
rm -f "$APP/phawx.log"; ini "[global]" "app.migrated=1" "app.started=1"; start; set_hw fail_msr 1; ctl hk 13; sleep 0.8; shot refused
is "in the log" "$(tr -d '\r' <"$APP/phawx.log" | grep -c 'refused: cpu.tdp')" 1; quit
