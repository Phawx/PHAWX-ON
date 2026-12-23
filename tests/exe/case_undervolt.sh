# undervolts: in force only while Phawx ON runs, and not again by themselves after Windows went down with one
intel || return 0
volt() { local v; v=$(get_hw uv_$1 0); [ "$v" -ge 1024 ] && v=$((v - 2048)); echo "$v"; }
log() { grep -c "$1" "$APP/phawx.log"; }
set_hw tune 1
INI1=("[global]" "app.migrated=1" "cpu.uv=-50" "ask.cpu.uv=1" "cpu.turbo_p=4000" "cpu.uncmax=2000")
echo "a clean run"
wineserver -p; ini "${INI1[@]}"; start
is "cores" "$(volt 0)" -51; is "cache" "$(volt 2)" -51; is "turbo" "$(printf %x $(get_hw msr_1ad))" 2828282828282828; is "uncore" "$(printf %x $(get_hw msr_620))" 814
quit; is "cores after exit" "$(volt 0)" 0; is "turbo" "$(printf %x $(get_hw msr_1ad))" 2a2a2c2e2e303030; is "uncore" "$(printf %x $(get_hw msr_620))" 828
is "journal keys left" "$(journal)" 0
echo "Phawx ON alone was ended"
start; kill_app; is "left behind" "$(volt 0)" -51
start; is "in use again" "$(volt 0)" -51; is "nothing asked" "$(cfg global uv.wait)" ""
echo "Windows went down with it"
kill_app; wineserver -k; sleep 1; for p in 0 1 2 3 4; do set_hw uv_$p 0; done; set_hw msr_1ad 2a2a2c2e2e303030; set_hw msr_620 828; wineserver -p
start; is "not in use" "$(volt 0)" 0; ok "and noted" [ "$(log 'Windows went down with cpu.uv')" -gt 0 ]; is "the rest is" "$(printf %x $(get_hw msr_1ad))" 2828282828282828
ctl toggle; sleep 1; shot waits; quit
start; is "nor at the start after that" "$(volt 0)" 0; is "the value stays saved" "$(cfg global cpu.uv)" -50; quit
echo "locked by the firmware"
factory; set_hw tune 1; set_hw uv_lock 1; ini "${INI1[@]}"; start; is "voltage" "$(volt 0)" 0; ok "said in the log" [ "$(log 'locked by the firmware')" -gt 0 ]; quit; factory
echo "a yes to one value is for that value alone"
down=("[global]" "app.migrated=1" "uv.wait=1" "uv.down.cpu.uv=-90" "uv.down.gpu.uv=-100" "cpu.uv=-90" "gpu.uv=-100" "ask.cpu.uv=1")
set_hw tune 1; ini "${down[@]}" "uv.found=cpu.uv -45 -70 -80 3500"; start; ctl toggle; sleep 1; n=$(wc -l <"$HW/log.txt")
for i in 1 2 3 4; do ctl nav 1; done; ctl nav 4; sleep 0.5; shot offer; ctl nav 3; ctl nav 4; sleep 1; shot after
is "cores" "$(volt 0)" -46; is "the iGPU's stays off" "$(volt 1)" 0; is "nothing deeper on the way" "$(tail -n +$((n + 1)) "$HW/log.txt" | grep -c 'voltage.*-9[0-9]\|voltage.*-10[0-9]')" 0; is "it still waits" "$(cfg global uv.wait)" 1; quit
start; is "at the next start" "$(volt 0) $(volt 1)" "-46 0"; quit; factory
echo "while they wait, none goes deeper"
set_hw tune 1; ini "[global]" "app.migrated=1" "uv.wait=1" "uv.down.cpu.uv=-30" "cpu.uv=-30" "ask.cpu.uv=1"; start; ctl toggle; sleep 1; ctl nav 7; sleep 0.3; for i in 1 2 3 4 5; do ctl nav 1; done
for i in 1 2 3; do ctl nav 2; done; sleep 0.8; shot refused; sleep 2; is "refused" "$(cfg global cpu.uv) $(volt 0)" "-30 0"
for i in 1 2; do ctl nav 3; done; sleep 3; is "less is taken, and still off" "$(cfg global cpu.uv) $(volt 0)" "-20 0"; quit; factory
