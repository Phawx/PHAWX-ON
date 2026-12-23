# 1.7.0 was ended in Task Manager, then this version was started: the values are put back from the journal as 1.7.0 wrote
# it (NVIDIA 1500 MHz, +90 MHz and 60 W; -30 mV; a filled screen and integer scaling), and its choices mean the same
intel || return 0
stay_up; nvidia; intelgpu
bin() { wine reg add "HKLM\\Software\\PhawxON$1" /v $2 /t REG_BINARY /d $3 /f >/dev/null 2>&1; }
z() { printf '0%.0s' $(seq $((2 * $1))); }
set_hw tune 1; ini "[global]" "app.migrated=1"; start; quit; is "nothing noted at first" "$(journal)" 0
set_hw nv_max 5dc; set_hw nv_off 5a; set_hw nv_plim ea60; set_hw uv_0 7e1; set_hw uv_2 7e1; set_hw igcl1_fit 4; set_hw igcl_retro 1
bin .Boot Nvidia 010000008038010060EA00000100000000000000
bin .Boot IntelVolts 000000000000000000000000000000000000000005000000
bin "" IntelDisplay 010101$(z 23)01001C0000000001$(z 2)01$(z 19)$(z 644)0C0000000001$(z 2)01$(z 15)
ini "[global]" "app.migrated=1"; start
is "NVIDIA clock, offset and power" "$(get_hw nv_max 0) $(get_hw nv_off 0) $(get_hw nv_plim)" "0 0 80000"
is "voltage of cores and cache" "$(get_hw uv_0 0) $(get_hw uv_2 0)" "0 0"
is "scaling and retro scaling" "$(get_hw igcl1_fit 1) $(get_hw igcl_retro 0)" "1 0"
quit; is "journal keys left" "$(journal)" 0; factory
echo "a choice of 1.7.0 was a place in the list, and is saved by its text now"
ini "[global]" "app.migrated=1" "intelgpu.scaling=1" "[game:game1.exe]" "intelgpu.scaling=0"; start; is "the second one" "$(get_hw igcl1_fit 1)" 4
quit
is "saved" "$(cfg global intelgpu.scaling) / $(cfg game:game1.exe intelgpu.scaling)" "Fill the screen / 0"; is "after exit" "$(get_hw igcl1_fit 1)" 1
