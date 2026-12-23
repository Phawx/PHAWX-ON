# the NVIDIA undervolt: the curve is moved only while the clock is held, at the card's highest less the offset
intel || return 0
nvidia; stay_up
off() { echo "$(get_hw nv_off 0)/$(get_hw nv_max 0)"; }
S=("[global]" "app.migrated=1" "nvidia.uv=90" "ask.nvidia.uv=1")
echo "in use"; ini "${S[@]}"; start; is "offset/highest clock" "$(off)" 90/2010; ok "the clock was held first" grep -q 'NV offset 90, lock 2010' "$HW/log.txt"
quit; is "after exit" "$(off)" 0/0; ok "the offset went first" grep -q 'NV offset 0, lock 2010' "$HW/log.txt"
echo "with a lower clock limit"; factory; ini "${S[@]}" "nvidia.maxclk=1500"; start; is "offset/highest clock" "$(off)" 90/1500; quit; is "after exit" "$(off)" 0/0
echo "ended"; factory; ini "${S[@]}"; start; kill_app; is "left behind" "$(off)" 90/2010; ini "[global]" "app.migrated=1"; start; is "put back at the start" "$(off)" 0/0; quit
echo "the driver was reset, or Afterburner's own reset button"; factory; ini "${S[@]}"; start; set_hw nv_off 0; set_hw nv_max 0; ctl power; ctl display; sleep 1
is "not set again" "$(off)" 0/0; is "and remembered, with the reason" "$(cfg global uv.bad.nvidia.uv)/$(cfg global uv.why.nvidia.uv)" 90/3; ctl toggle; sleep 1; shot reset; ctl toggle; quit; start; is "nor at the next start" "$(off)" 0/0; is "the value stays saved" "$(cfg global nvidia.uv)" 90; quit
echo "sleep drops it as well"; factory; ini "${S[@]}"; start; set_hw nv_off 0; ctl resume; sleep 1; is "set again" "$(get_hw nv_off 0)" 90; quit
echo "and the message about the screens comes before the one about waking up"; factory; ini "${S[@]}"; start; ctl msg $((0x218 - 0x8000)) 4 0; sleep 0.3; set_hw nv_off 0; set_hw nv_max 0; ctl display; sleep 1; is "no driver reset" "$(cfg global uv.bad.nvidia.uv)" ""; ctl resume; sleep 1; is "set again" "$(get_hw nv_off 0)" 90; quit
echo "the memory's clock"; factory; M=("[global]" "app.migrated=1" "nvidia.memclk=2"); ini "${M[@]}"; start; is "limit" "$(get_hw nv_mem 0)" 5001
quit; is "after exit" "$(get_hw nv_mem 0)" 0; start; kill_app; is "left behind" "$(get_hw nv_mem 0)" 5001; ini "[global]" "app.migrated=1"; start; is "put back at the start" "$(get_hw nv_mem 0)" 0; quit
factory; ini "[global]" "app.migrated=1"; start; is "untouched by default" "$(logged 'NV memory')" 0; quit
echo "the driver refuses"; factory; set_hw off_fail 1; ini "${S[@]}"; start; is "nothing held" "$(off)" 0/0; quit
echo "tuned in another program"; factory; set_hw nv_off c8; ini "${S[@]}"; start; quit; is "left alone" "$(get_hw nv_off)" 200; factory
