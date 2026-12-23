# 1.6.0 check: another monitor and Revert everything while a game without a profile is in front
intel || return 0
rm -f "$WINEPREFIX/drive_c/Program Files/Intel/PresentMon/PresentMonAPI2.dll"
hk() { for i in $(seq $2); do ctl hk $1; sleep 0.12; done; }
row() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; ctl nav 4; sleep 0.7; }      # A on the nth row of Settings
echo "another monitor, with the game in front, then its profile"
ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.tdp=17000" "power.boost=2" "display.res@PNL0001=1600x900"
start; app browser; app game1; front browser; front game1; hk 3 4; is "in the game" "$(pl1)" 13
set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; ctl display; sleep 0.7; row 7; ctl toggle; sleep 0.6
is "nothing saved for the TV" "$(cfg global display.res@TVX0002)" ""; is "its profile" "$(cfg game:game1.exe cpu.tdp)" 13000; is "global" "$(cfg global cpu.tdp)" 17000
echo "Revert everything, then another value and its profile"
app game2; front game2; is "global again" "$(pl1)" 17; row 10; ctl nav 3; ctl nav 4; sleep 0.8; is "reverted" "$(pl1)" 15; ctl toggle; sleep 0.6; hk 3 5; row 7; shot saved
is "its profile" "$(cfg game:game2.exe cpu.tdp)" 10000; is "global stays at Default" "$(cfg global cpu.tdp)$(cfg global power.boost)" dd; quit
echo "a profile's mode for a TV that is plugged in while its game runs stays the profile's"
factory; ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.tdp=20000" "[game:game2.exe]" "cpu.tdp=9000" "display.res@TVX0002=1280x720"
start; app game1; app game2; front game1; ctl hk 3; sleep .3; front game2
set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; ctl display; sleep 1; front game1; row 7; ctl toggle; sleep 0.6
is "game1's profile" "$(cfg game:game1.exe cpu.tdp)" 19000; is "no mode for the TV in the global set" "$(cfg global display.res@TVX0002 | tr -d d)" ""; quit
