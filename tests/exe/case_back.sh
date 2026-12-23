# check of 1.6.0: what was there before comes back, and nothing else
intel || return 0
stay_up; gpd; mode() { echo "$(get_hw disp_w 1920)x$(get_hw disp_h 1080)@$(get_hw disp_hz 120)"; }; B=${PLAN}_be337238c7
echo "ended with a fan speed, a screen mode and plan values; the user changes one, and another program holds the fan controller"
ini "[global]" "app.migrated=1" "dev.fanok=1" "dev.fanmode=1" "dev.fanspeed=20" "display.res@PNL0001=1280x720" "power.boost=1" "power.maxstate=50"
start; is "set" "$(get_hw ec_7a) $(mode) $(get_hw pw_ac_$B)" "49 1280x720@120 1"; kill_app; set_hw pw_ac_$B 4
(ctl holdec 12000 &); ini "[global]" "app.migrated=1" "dev.fanok=1"; start; sleep 5
is "fan, while the controller is still held" "$(get_hw ec_7a)" 0; is "screen mode" "$(mode)" "1920x1080@120"
is "boost mode as the user set it, plugged in" "$(get_hw pw_ac_$B)" 4; is "on battery" "$(get_hw pw_dc_$B)" 2
is "max state" "$(get_hw pw_ac_${PLAN}_bc5038f7ec)" 100; quit; is "journal keys left" "$(journal)" 0; factory
echo "a mode and a rate were set: both come back after a mode on trial that has only 60 Hz"
ini "[global]" "app.migrated=1" "display.res@PNL0001=1920x1080" "display.refresh@PNL0001=144 Hz" "auto.cpumax=3000" "cpu.freqcap=2000"
start; ctl toggle; sleep 1; ctl nav 7; ctl nav 7; ctl nav 3; sleep 1.6; is "on trial" "$(mode)" "1680x1050@60"; ctl nav 4; sleep 0.7; is "no" "$(mode)" "1920x1080@144"
echo "Max clock (Windows) held to Default: the CPU max clock is still in force"
is "both set, the lower one counts" "$(freqcap)" 2000; ctl nav 6; sleep 0.5; for i in $(seq 14); do ctl hold 700; sleep 0.1; ctl nav 1; done; is "one reset" "$(freqcap)" 3000; quit; is "after exit" "$(freqcap)" 0
