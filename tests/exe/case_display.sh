# 1.5.0 critique, 13 and 20: a screen mode is saved by value for its monitor, and only once it was kept
intel || return 0
mode() { echo "$(get_hw disp_w 1920)x$(get_hw disp_h 1080)@$(get_hw disp_hz 120)"; }
res() { ctl toggle; sleep 1; ctl nav 7; ctl nav 7; sleep 0.3; }      # the Resolution row of the Display page
echo "a mode goes back unless it is kept"
ini "[global]" "app.migrated=1"; start; res; ctl nav 3; ctl nav 3; ctl nav 3; ctl nav 3; ctl nav 2; sleep 2; shot trial
is "one switch for four steps" "$(logged 'DISPLAY set')" 1; is "on trial" "$(mode)" "1366x768@60"; sleep 1
is "not saved yet" "$(initext | grep -c display.res)" 0
ctl nav 4; sleep 0.7; is "A alone goes back" "$(mode)" "1920x1080@120"
ctl nav 3; sleep 1.6; ctl toggle; sleep 0.7; is "so does closing the menu" "$(mode)" "1920x1080@120"
res; ctl nav 3; sleep 1.6; ctl nav 3; ctl nav 4; sleep 2.7; is "kept" "$(mode)" "1680x1050@60"
is "saved by value" "$(cfg global display.res@PNL0001)" "1680x1050"; ctl toggle; sleep 0.5
echo "another monitor does not get it"
set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; n=$(logged 'DISPLAY set'); ctl display; sleep 0.5
is "nothing switched on the TV" "$(logged 'DISPLAY set')" "$n"; quit
is "the panel's choice is still saved" "$(cfg global display.res@PNL0001)" "1680x1050"
sed -i '/^disp_/d' "$HW/state.txt"; start; is "nothing at a start on the TV" "$(mode)" "1920x1080@120"
set_hw tv 0; ctl display; sleep 0.7; is "back on the panel" "$(mode)" "1680x1050@60"; quit; is "after exit" "$(mode)" "1920x1080@120"
factory; echo "a place in the list, saved by 1.5"
ini "[global]" "app.migrated=1" "display.refresh=0" "display.res=2"; start; is "still means the same on the panel" "$(mode)" "1600x900@60"; quit
is "saved by value from now on" "$(cfg global display.res@PNL0001) $(cfg global display.refresh@PNL0001)$(cfg global display.res)" "1600x900 60 Hz"
rm -f "$HW/state.txt"; ini "[global]" "app.migrated=1" "display.res=2"; set_hw tv 1; start; is "says nothing about a TV" "$(mode)" "1920x1080@120"; quit
