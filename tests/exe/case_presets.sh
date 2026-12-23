# TDP presets and the user's hotkeys (ids 10 up, in the order of the rows)
intel || return 0
ini "[global]" "app.migrated=1" "tdp.p1=7000" "hk.preset=$((3 * 256 + 0x31))" "hk.p3=$((3 * 256 + 0x33))" "hk.mode=$((0x7C))"
start; ctl toggle; sleep 1; shot quick; for i in 1 2 3 4 5 6; do ctl nav 7; done; sleep 0.5; shot settings; ctl toggle
ctl hk 12; sleep 0.4; is "from 15 W to the next one, no higher than without a question" "$(pl1)" 20; ctl hk 12; sleep 0.4; is "round to the first" "$(pl1)" 7; ctl hk 12; sleep 0.4; is "and the second" "$(pl1)" 15
ctl hk 15; sleep 0.4; is "the high one" "$(pl1)" 20
ctl hk 17; sleep 0.4; ok "power mode" [ "$(get_hw ov_ac 0)" -gt 0 ]
is "TDP saved" "$(sleep 2; cfg global cpu.tdp)" 20000; ctl hk 11; sleep 0.3; is "FPS target" "$(sleep 2.2; cfg global auto.target)" 3
quit; is "TDP after exit" "$(pl1)" 15
ini "[global]" "app.migrated=1" "tdp.p3=28000"; start; ctl hk 15; sleep 0.4; is "as high as the user set it" "$(pl1)" 28; quit; factory
echo "a preset picked in the menu is a TDP once, not a setting that comes back (critique 1.7.0, 1 and 28)"
two() { ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=12000" "[dc]" "cpu.tdp=8000" "[game:game1.exe]" "cpu.tdp=9000"; }
pick() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 1; done; ctl nav 2; sleep 0.5; }       # one to the left on the preset row
two; start; pick; is "picked, from Other" "$(pl1)" 20; shot picked; ctl toggle; sleep 0.5
set_hw onbat 1; ctl power; sleep 0.7; is "on battery" "$(pl1)" 8; ctl resume; sleep 0.7; is "after sleep there" "$(pl1)" 8
set_hw onbat 0; ctl power; sleep 0.7; is "plugged in again" "$(pl1)" 20
app browser; app game1; front browser; front game1; is "in the game" "$(pl1)" 9; front browser; is "outside it" "$(pl1)" 20
ctl hk 3; ctl hk 3; sleep 0.3; front game1; front browser; is "a TDP chosen since stays" "$(pl1)" 18; quit
is "battery value" "$(cfg dc cpu.tdp)" 8000; is "the game's" "$(cfg game:game1.exe cpu.tdp)" 9000; is "global" "$(cfg global cpu.tdp)" 18000; factory
echo "on battery every way to change a setting gives the battery its value (27)"
set_hw onbat 1; ini "[global]" "app.migrated=1" "cpu.tdp=12000"; start; ctl hk 15; sleep 0.4; is "hotkey" "$(pl1)" 20; ctl hk 3; sleep 0.4; is "step key" "$(pl1)" 19
sleep 2.4; is "battery value" "$(cfg dc cpu.tdp)" 19000; is "plugged in" "$(cfg global cpu.tdp)" 12000
ctl hk 10; sleep 1; ctl hk 11; sleep 2.6; is "AutoTDP on battery" "$(cfg dc auto.on)" 1; is "its target there" "$(cfg dc auto.target)" 3; ok "not plugged in" [ "$(cfg global auto.on)" != 1 ]
set_hw onbat 0; ctl power; sleep 0.7; is "TDP plugged in" "$(pl1)" 12; quit; factory
echo "and in the battery view while plugged in"
two; start; ctl toggle; sleep 1; ctl nav 0; ctl nav 3; for i in 1 2 3 4 5; do ctl nav 1; done; sleep 0.3; shot battery; ctl nav 3; sleep 0.5; is "nothing now" "$(pl1)" 12; quit
is "the battery's" "$(cfg dc cpu.tdp)" 15000; is "plugged in" "$(cfg global cpu.tdp)" 12000; factory
