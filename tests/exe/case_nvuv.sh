# the NVIDIA undervolt: the curve is moved only while the clock is held at the card's own highest
intel || return 0
nvidia; stay_up
off() { echo "$(get_hw nv_off 0)/$(get_hw nv_max 0)"; }
S=("[global]" "app.migrated=1" "nvidia.uv=90" "ask.nvidia.uv=1")
echo "in use"; ini "${S[@]}"; start; is "offset/highest clock" "$(off)" 90/2100; ok "the clock was held first" grep -q 'NV offset 90, lock 2100' "$HW/log.txt"
quit; is "after exit" "$(off)" 0/0; ok "the offset went first" grep -q 'NV offset 0, lock 2100' "$HW/log.txt"
echo "with a lower clock limit"; factory; ini "${S[@]}" "nvidia.maxclk=1500"; start; is "offset/highest clock" "$(off)" 90/1500; quit; is "after exit" "$(off)" 0/0
echo "ended"; factory; ini "${S[@]}"; start; kill_app; is "left behind" "$(off)" 90/2100; ini "[global]" "app.migrated=1"; start; is "put back at the start" "$(off)" 0/0; quit
echo "the driver refuses"; factory; set_hw off_fail 1; ini "${S[@]}"; start; is "nothing held" "$(off)" 0/0; quit
echo "tuned in another program"; factory; set_hw nv_off c8; ini "${S[@]}"; start; quit; is "left alone" "$(get_hw nv_off)" 200; factory
