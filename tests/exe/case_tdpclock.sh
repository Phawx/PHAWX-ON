# 1.7.0 critique, 2 and 51: AutoTDP without a GPU clock lowers the TDP, and the screen follows its target
intel || return 0
stay_up; set_hw full 1; set_hw cpubusy 1e; set_hw gpubusy 58; set_hw fps 5a
hz() { get_hw disp_hz 120; }
echo "a game far above the target"
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60" "cpu.tdp=20000"
start; is "the user's TDP" "$(pl1)" 20; app browser; app game1; front browser; front game1; 
sleep 17; t=$(pl1); ok "the TDP went down ($t W)" [ "$t" -lt 14 ]; is "and the boost limit with it" "$(pl2)" "$t"
echo "frames short: up at once"
set_hw fps 14; sleep 2.5; t2=$(pl1); ok "more than before ($t2 W)" [ "$t2" -gt "$t" ]; is "the TDP row keeps its value" "$(cfg global cpu.tdp)" 20000
front browser; sleep 1.5; is "the user's own without the game" "$(pl1)" 20
front game1; sleep 1; ctl toggle; sleep 1; shot nogpu; quit; is "after exit" "$(pl1)" 15; is "the boost limit" "$(pl2)" 25; is "journal keys left" "$(journal)" 0; factory
echo "TDP at Default: a step up starts from the firmware's 15 W, not from what AutoTDP holds"
set_hw full 1; set_hw cpubusy 1e; set_hw gpubusy 58; set_hw fps 5a
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60"
start; front browser; front game1; sleep 15; t=$(pl1); ok "held ($t W)" [ "$t" -lt 13 ]
ctl hk 2; sleep 1; t=$(pl1); ok "still held ($t W)" [ "$t" -lt 14 ]
echo "the chip refuses while AutoTDP lets go"
set_hw fail_msr 1; set_hw fps 0; front browser; sleep 3; ok "still low ($(pl1) W)" [ "$(pl1)" -lt 14 ]
set_hw fail_msr 0; sleep 7; is "the TDP" "$(pl1)" 16; is "the boost limit" "$(pl2)" 16
quit; is "saved" "$(cfg global cpu.tdp)" 16000; is "after exit" "$(pl1) $(pl2)" "15 25"; is "journal keys left" "$(journal)" 0; factory
echo "the screen follows the target while AutoTDP is on"
set_hw full 1; set_hw fps 5a
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60" "display.follow=1" "[modes]"
start; sleep 1.5; is "60 Hz for 60" "$(hz)" 60; sleep 16; is "nobody said Keep" "$(hz)" 120; quit; is "the user's rate after exit" "$(hz)" 120
