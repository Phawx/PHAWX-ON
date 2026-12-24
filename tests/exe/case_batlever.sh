# AutoTDP with the TDP as its lever, Highest TDP on battery, the charger and other software that sets more, all at once
intel || return 0
stay_up; set_hw full 1 onbat 1 cpubusy 1e gpubusy 58 fps 14
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60" "cpu.tdp=20000" "cpu.dcmax=12000"
start; is "on battery" "$(pl1) $(pl2)" "12 12"; app browser; app game1; front browser; front game1; sleep 8
is "a game that needs more gets all there may be on battery" "$(pl1) $(pl2)" "12 12"
n=0; for i in $(seq 8); do set_hw msr_610 dd80f000dd80e0; sleep 2.6; [ "$(pl1)" = 12 ] && n=$((n + 1)); done
ok "28 W from other software do not stay ($n of 8)" [ $n -ge 6 ]
echo "the charger comes while the target is out of reach"
set_hw onbat 0; ctl power; sleep 6; is "all of the user's TDP" "$(pl1)" 20
set_hw onbat 1; ctl power; sleep 3; is "and back" "$(pl1) $(pl2)" "12 12"
echo "a light scene, the desktop and the game again"
set_hw fps 5a; sleep 15; t=$(pl1); ok "lower ($t W)" [ "$t" -lt 11 ]
front browser; sleep 1; is "the cap without the game" "$(pl1)" 12
front game1; sleep 3; ok "back at about where it was ($(pl1) W)" [ "$(pl1)" -lt 12 ]
quit; is "after exit what the other software had set" "$(pl1) $(pl2)" "28 30"; is "journal keys left" "$(journal)" 0; is "saved" "$(cfg global cpu.tdp) $(cfg global cpu.dcmax)" "20000 12000"
