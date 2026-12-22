# 1.5.0 critique, 20: "Keep this mode?" with nobody there to answer, and the exit in the middle of it
intel || return 0
echo "no answer, and an exit, both bring the old mode back"
ini "[global]" "app.migrated=1"; start; ctl toggle; sleep 1; ctl nav 7; ctl nav 7; ctl nav 3; sleep 1.6
is "on trial" "$(get_hw disp_w)" 1680; sleep 15.5; is "after 15 s" "$(get_hw disp_w)" 1920
ctl nav 3; sleep 1.6; is "on trial again" "$(get_hw disp_w)" 1680; quit; is "after exit" "$(get_hw disp_w)" 1920
is "saved" "$(initext | grep -c 'display.res')" 0
echo "Default brings it back at once"
start; ctl toggle; sleep 1; ctl nav 7; ctl nav 7; ctl nav 3; sleep 1.6; ctl nav 3; ctl nav 4; sleep 0.5; is "kept" "$(get_hw disp_w)" 1680
ctl hold 700; sleep 0.3; is "held to Default" "$(get_hw disp_w)" 1920; quit
