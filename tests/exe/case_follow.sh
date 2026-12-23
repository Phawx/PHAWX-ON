# 1.7.0 critique, 51: the screen that follows the FPS target, beside a resolution, and when nobody can answer its question;
# and what has no size or rate is always asked about
intel || return 0
m() { echo "$(get_hw disp_w 1920)x$(get_hw disp_h 1080)@$(get_hw disp_hz 120)"; }
switches() { logged DISPLAY; }
A=("[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60" "display.follow=1")
echo "with a resolution: no switch at a wake-up or with the charger"
ini "${A[@]}" "display.res@PNL0001=1280x720" "[modes]" "PNL0001_1280x720_60=1" "PNL0001_1280x720_120=1"
start; sleep 1.5; is "60 Hz" "$(m)" "1280x720@60"; n=$(switches)
ctl resume; sleep 2; set_hw onbat 1; ctl power; sleep 2; is "still" "$(m)" "1280x720@60"; is "switches" "$(($(switches) - n))" 0
quit; is "after exit" "$(m)" "1920x1080@120"; factory
echo "exit while it asks"
ini "${A[@]}"; start; sleep 1; is "on trial" "$(m)" "1920x1080@60"; quit; is "after exit" "$(m)" "1920x1080@120"; is "the row stays on" "$(cfg global display.follow)" 1; factory
echo "another screen while it asks"
ini "${A[@]}"; start; sleep 1; is "on trial" "$(m)" "1920x1080@60"; set_hw tv 1; for k in w h hz; do sed -i "/^disp_$k /d" "$HW/state.txt"; done; ctl display; sleep 1
set_hw tv 0; ctl display; sleep 1; is "asked again" "$(m)" "1920x1080@60"; sleep 1.5; ctl toggle; sleep 3; is "closed without a yes" "$(m) $(cfg global display.follow)" "1920x1080@120 0"; quit; factory
echo "how the picture is fitted"
intelgpu; ini "[global]" "app.migrated=1"; start; ctl toggle; sleep 1; ctl nav 7; ctl nav 7; ctl nav 7; sleep 0.5; for i in 1 2 3; do ctl nav 1; done; shot row; ctl nav 2; sleep 1.8
is "Centered, on trial" "$(get_hw igcl1_fit 1)" 2; shot ask; sleep 15; is "nobody said Keep" "$(get_hw igcl1_fit 1)" 1; quit
