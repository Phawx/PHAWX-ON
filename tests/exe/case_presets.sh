# TDP presets and the user's hotkeys (ids 10 up, in the order of the rows)
intel || return 0
ini "[global]" "app.migrated=1" "tdp.p1=7000" "hk.preset=$((3 * 256 + 0x31))" "hk.p3=$((3 * 256 + 0x33))" "hk.mode=$((0x7C))"
start; ctl toggle; sleep 1; shot quick; for i in 1 2 3 4 5; do ctl nav 7; done; sleep 0.5; shot settings; ctl toggle
ctl hk 12; sleep 0.4; is "from 15 W to the next one, no higher than without a question" "$(pl1)" 20; ctl hk 12; sleep 0.4; is "round to the first" "$(pl1)" 7; ctl hk 12; sleep 0.4; is "and the second" "$(pl1)" 15
ctl hk 15; sleep 0.4; is "the high one" "$(pl1)" 20
ctl hk 17; sleep 0.4; ok "power mode" [ "$(get_hw ov_ac 0)" -gt 0 ]
is "TDP saved" "$(sleep 2; cfg global cpu.tdp)" 20000; ctl hk 11; sleep 0.3; is "FPS target" "$(sleep 2.2; cfg global auto.fps)" 30
quit; is "TDP after exit" "$(pl1)" 15
ini "[global]" "app.migrated=1" "tdp.p3=28000"; start; ctl hk 15; sleep 0.4; is "as high as the user set it" "$(pl1)" 28; quit; factory
