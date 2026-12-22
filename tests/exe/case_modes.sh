# 1.5.0 critique, 19: Windows' power mode, one for each power source (0 balanced, 1 efficiency, 2 performance)
intel || return 0
stay_up
both() { is "$1, plugged in" "$(get_hw ov_ac 0)" 0; is "$1, on battery" "$(get_hw ov_dc)" 1; }
for w in 0 1; do
    echo "set while plugged in, unplugged, exit ($([ $w = 1 ] && echo Windows 10 || echo Windows 11))"
    set_hw win10 $w; set_hw ov_dc 1; ini "[global]" "app.migrated=1" "power.mode=2"
    start; is "set" "$(get_hw ov_ac)" 2; set_hw onbat 1; ctl power; sleep 0.5; is "set on battery" "$(get_hw ov_dc)" 2; quit
    # Windows 10 can only change the source in use: the other one waits for the next run on the charger
    if [ $w = 1 ]; then is "on battery" "$(get_hw ov_dc)" 1; set_hw onbat 0; ini "[global]" "app.migrated=1"; start; quit; fi
    both "after exit"; is "journal keys left" "$(journal)" 0; factory
done
echo "Windows 10, and the user picks another plugged-in mode before that next run"
set_hw win10 1; set_hw ov_dc 1; ini "[global]" "app.migrated=1" "power.mode=2"
start; set_hw onbat 1; ctl power; sleep 0.5; quit; set_hw onbat 0; set_hw ov_ac 1; ini "[global]" "app.migrated=1"
start; is "plugged in" "$(get_hw ov_ac)" 1; quit; is "after exit" "$(get_hw ov_ac)" 1; is "journal keys left" "$(journal)" 0
