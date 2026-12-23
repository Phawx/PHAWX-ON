# 1.5.0 critique, L4 and L21: high limits ask once, and a refused value says so (picture only)
intel || return 0
echo "a TDP far above the start value"
start; for i in 1 2 3 4 5 6 7 8; do ctl hk 2; sleep 0.15; done; is "the hotkey stops at" "$(pl1)" 20
ctl toggle; sleep 1; Y=$(at_y "TDP (PL1)" track); ctl mouse 250 $Y; sleep 0.7; shot ask; is "a tap at 25 W asks first" "$(pl1)" 20
ctl nav 4; sleep 0.5; is "no" "$(pl1)" 20; ctl mouse 250 $Y; sleep 0.7; ctl nav 3; ctl nav 4; sleep 0.7; is "yes" "$(pl1)" 25
ctl mouse 190 $Y; sleep 0.7; ctl mouse 280 $Y; sleep 0.7; is "asked only once" "$(pl1)" 28; ctl toggle; ctl hk 2; sleep 0.3; is "the hotkey after that" "$(pl1)" 29
quit; start; ctl hk 3; sleep 0.3; ctl hk 2; ctl hk 2; sleep 0.3; is "after a restart" "$(pl1)" 30; quit; factory
echo "a value refused at the start"
set_hw fail_msr 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.tdpboost=20000"; start; ctl toggle; sleep 1; shot refused; quit
