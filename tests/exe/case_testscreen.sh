# 1.8.0 critique, 33: a screen that comes or goes during Test clocks: the test's own TDP and limits are not saved as the user's
intel || return 0
set_hw tune 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000" "auto.cpumax=3000" "display.res@TV00001=1280x720"
start; ctl toggle; sleep 1; ctl nav 7; sleep 0.3; for i in $(seq 15); do ctl nav 1; done; ctl nav 4; sleep 0.5; ctl nav 3; ctl nav 4; sleep 4
is "the test has taken the user's limit off" "$(grep -c "test clocks: CPU" "$APP/phawx.log")" 1; set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; ctl display; sleep 1
is "in the file" "$(cfg global cpu.tdp) $(cfg global auto.cpumax)" "9000 3000"; is "the test goes on" "$(grep -c "test clocks: ended" "$APP/phawx.log")" 0
ctl nav 5; sleep 4.5; is "after it" "$(pl1) $(cfg global cpu.tdp) $(cfg global auto.cpumax)" "9 9000 3000"; ctl nav 5; ctl hk 3; sleep 2.6; is "saved again" "$(cfg global cpu.tdp)" 8000
is "the other screen's rows" "$(initext | grep -c '@PNL')" 0; quit
