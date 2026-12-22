# 1.5.0 critique, 2: a driver that refuses clock changes just then does not leave AutoTDP's limits on, whether it
# is a graphics driver (NVIDIA) or a plugin (the CPU clock here)
intel || return 0
nvidia; mkdir -p "$APP/plugins/clock"; cp "$WINEPREFIX/drive_c/fakes/plug.dll" "$APP/plugins/clock/clock.dll"
caps() { echo "$(get_hw plug_max 0)/$(get_hw nv_max 0)"; }
capped() { local g=$(get_hw nv_max 0); [ "$(get_hw plug_max 0)" -gt 0 -a "$g" -gt 0 -a "$g" -lt 2100 ]; }
until_capped() { for i in $(seq 40); do capped && return 0; sleep 0.25; done; return 1; }
free() { for i in $(seq 32); do [ "$(caps)" = 0/0 ] && break; sleep 0.25; done; is "limits left (CPU/GPU)" "$(caps)" 0/0; }
off() { ctl toggle; sleep 1; ctl nav 1; ctl nav 4; sleep 1; ctl toggle; }     # the AutoTDP row of the Quick page
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 14; set_hw full 1
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60" "[plugins]" "clock=1"
start; app game1; set_hw full 0; app browser; front game1
echo "the game leaves the front while the drivers refuse"
ok "both clocks limited" until_capped; set_hw clk_fail 1; ctl fg browser; sleep 3; ok "still limited ($(caps))" capped
set_hw clk_fail 0; free
echo "AutoTDP is turned off while they refuse"
ctl fg game1; ok "both clocks limited" until_capped; set_hw clk_fail 1; off; sleep 1; ok "still limited ($(caps))" capped
set_hw clk_fail 0; free
quit; is "after exit" "$(caps)" 0/0
