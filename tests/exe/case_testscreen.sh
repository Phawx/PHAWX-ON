# 1.8.0 critique, 33: a screen that comes or goes during Test clocks: the test's own TDP and limits are not saved as the user's
intel || return 0
set_hw tune 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000" "display.res@TV00001=1280x720"
start; ctl toggle; sleep 1; ctl nav 7; sleep 0.3; for i in $(seq 14); do ctl nav 1; done; ctl nav 4; sleep 0.5; ctl nav 3; ctl nav 4; sleep 4
ok "the test has the TDP" [ "$(pl1)" -gt 9 ]; set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; ctl display; sleep 1
is "the TDP in the file" "$(cfg global cpu.tdp)" 9000; ok "the test goes on" [ "$(pl1)" -gt 9 ]
ctl nav 5; sleep 4.5; is "after it" "$(pl1) $(cfg global cpu.tdp)" "9 9000"; ctl nav 5; ctl hk 3; sleep 2.6; is "saved again" "$(cfg global cpu.tdp)" 8000
is "the other screen's rows" "$(initext | grep -c '@PNL')" 0; quit
