# 1.7.0 critique, 30, 44, 49: the Intel driver's screen settings are written once, reach a screen that is plugged in
# later, and go back; a resolution that the screen does not list is added and removed
intel || return 0
intelgpu
igcl() { grep -c "IGCL $1" "$HW/log.txt" 2>/dev/null; }
echo "retro scaling blanks the screen: only once"
ini "[global]" "app.migrated=1" "intelgpu.retro=1" "intelgpu.scaling=1"; start
is "retro scaling" "$(get_hw igcl_retro 0)" 1; is "one flash" "$(igcl flash)" 1
set_hw onbat 1; ctl power; sleep 1; set_hw onbat 0; ctl power; sleep 1; ctl resume; sleep 1.5; is "none for a charger or a wake-up" "$(igcl flash)" 1
echo "a screen that is plugged in later"
is "the built-in one" "$(get_hw igcl1_fit 1)" 4; is "nothing there yet" "$(get_hw igcl2_fit 1)" 1
set_hw two 1; ctl display; sleep 3.2; is "it fills too" "$(get_hw igcl2_fit 1)" 4
is "and no flash for it" "$(igcl flash)" 1
echo "it is unplugged when the program ends"
set_hw two 0; quit; is "as it was" "$(get_hw igcl1_fit 1) $(get_hw igcl_retro 0)" "1 0"; is "noted for the other" "$(get_hw igcl2_fit 1) $(journal)" "4 1"
set_hw two 1; ini "[global]" "app.migrated=1"; start; is "back when it is there again" "$(get_hw igcl2_fit 1) $(journal)" "1 0"
quit; set_hw two 0
echo "killed"
ini "[global]" "app.migrated=1" "intelgpu.retro=2" "intelgpu.scaling=0"; start; is "set" "$(get_hw igcl1_fit 1) $(get_hw igcl_retro 0)" "8 2"; kill_app
ini "[global]" "app.migrated=1"; start; is "the next start puts it back" "$(get_hw igcl1_fit 1) $(get_hw igcl_retro 0) $(journal)" "1 0 0"
echo "a resolution of one's own"
ctl toggle; sleep 1; ctl nav 7; ctl nav 7; ctl nav 7; sleep 0.5; ctl nav 1; sleep 0.3; shot modes; ctl nav 1; ctl nav 4; sleep 0.7; shot ask; ctl nav 3; ctl nav 4; sleep 0.9; shot added
is "added on the screen in use" "$(igcl '1 mode add')" 1; is "noted" "$(initext | tr -d '\r' | grep -c '^[0-9a-f]*\.[0-9]*x[0-9]*=1$')" 1
ctl nav 1; ctl nav 4; sleep 0.7; is "and removed" "$(igcl '1 mode remove')" 1; is "not noted" "$(initext | tr -d '\r' | grep -c '^[0-9a-f]*\.[0-9]*x[0-9]*=1$')" 0
quit
