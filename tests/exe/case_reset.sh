# 1.5.0 critique, 1, 7 (low) and 30 (low): hold-to-reset on the running program
intel || return 0
echo "every row of the Quick page held to reset"
ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.tdpboost=12000" "cpu.cores=$((CORES / 2))"
start; is "TDP" "$(pl1)" 9; is "boost TDP" "$(pl2)" 12; is "cores" "$(coresmax)" 50
ctl toggle; sleep 1; reset_page 14
is "TDP after its reset" "$(pl1)" 15; is "boost TDP" "$(pl2)" 25; is "cores" "$(coresmax)" 100
is "raw register as at the start" "$(printf %x "$(get_hw msr_610)")" bb80c800bb8078
shot reset
quit; is "after exit" "$(pl1)" 15; is "saved as Default" "$(cfg global cpu.tdp)" d; is "journal keys left" "$(journal)" 0; factory
echo "firmware changes the limit a moment after plugging in"
set_hw onbat 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000"
start; set_hw onbat 0; ctl power; sleep 1; set_hw msr_610 bb80c800bb8080; is "firmware's" "$(pl1)" 16; sleep 5.5; is "set again" "$(pl1)" 9
quit; is "after exit, firmware's own" "$(pl1)" 16; factory
echo "a resume message after logging off"
ini "[global]" "app.migrated=1" "cpu.tdp=9000" "power.boost=0"; start; is "TDP" "$(pl1)" 9; ctl endsession; ctl resume; sleep 0.5; is "TDP" "$(pl1)" 15; is "boost mode" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2; kill_app; factory
