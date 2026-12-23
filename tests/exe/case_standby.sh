# 1.8.0 critique, 2: with Modern Standby only a program that asks is told about sleep and waking
intel || return 0
stay_up; gpd; set_hw tune 1
volt() { local v; v=$(get_hw uv_$1 0); [ "$v" -ge 1024 ] && v=$((v - 2048)); echo "$v"; }
turbo() { printf %x "$(get_hw msr_1ad)"; }
forget() { for k in uv_0 uv_2 msr_1ad msr_610; do sed -i "/^$k /d" "$HW/state.txt"; done; }      # the chip, in sleep
ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.uv=-50" "ask.cpu.uv=1" "cpu.turbo_p=4000" "cpu.freqcap=2000" "dev.fanok=1" "dev.fanmode=1" "dev.fanspeed=20"
start; is "it asked" "$(logged 'NOTIFY on')" 1; is "undervolt" "$(volt 0)" -51; is "fan" "$(get_hw ec_7a 0)" 49; t=$(turbo)
echo "asleep: the fan is the firmware's; the chip forgets everything, a tool changes the plan"
ctl suspend; is "fan" "$(get_hw ec_7a 0)" 0; forget; set_hw pw_ac_${PLAN}_75b0ae3f00 0; is "undervolt" "$(volt 0)" 0
n=$(logged 'EC 7a'); ctl wake; sleep 0.8; is "undervolt" "$(volt 0)" -51; is "cache" "$(volt 2)" -51; is "turbo" "$(turbo)" "$t"; is "TDP" "$(pl1)" 9; is "clock limit" "$(freqcap)" 2000; is "fan" "$(get_hw ec_7a 0)" 49
echo "asleep again two seconds later: that counts too"
ctl suspend; forget; ctl wake; sleep 0.5; is "undervolt" "$(volt 0)" -51; is "TDP" "$(pl1)" 9
echo "Windows says nothing, but the screen was off for a while"
sleep 4; set_hw dark 1; sleep 1; forget; sleep 21; is "still gone" "$(volt 0)" 0; set_hw dark 0; sleep 1.5; is "undervolt" "$(volt 0)" -51; is "turbo" "$(turbo)" "$t"
echo "a short look away is no sleep"
sleep 3; set_hw dark 1; sleep 3; sed -i "/^uv_0 /d" "$HW/state.txt"; set_hw dark 0; sleep 1.5; is "nothing written" "$(volt 0)" 0
quit; is "over at the end" "$(logged 'NOTIFY off')" 1; is "journal keys left" "$(journal)" 0; factory
echo "AutoTDP goes on where it was"
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 50; set_hw full 1
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60"; app game1; start; front game1; for i in $(seq 25); do sleep 1; a=$(freqcap); [ "$a" -gt 0 -a "$a" -lt 4700 ] && break; done; sleep 3; a=$(freqcap); ok "it lowered the clock ($a MHz)" [ "$a" -gt 0 -a "$a" -lt 4700 ]
ctl suspend; ctl wake; sleep 1; b=$(freqcap); ok "still there ($b MHz)" [ "$b" -gt 0 -a "$b" -le $((a + 300)) ]; quit; is "after exit" "$(freqcap)" 0
