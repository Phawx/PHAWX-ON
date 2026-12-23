# 1.5.0 critique, 18: a crash inside a library leaves nothing tuned
intel || return 0
nvidia; wine reg add "HKCU\Software\Wine\WineDbg" /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null 2>&1
tuned() { ini "[global]" "app.migrated=1" "app.profiles=1" "power.boost=0" "cpu.tdp=7000" "cpu.tdpboost=12000" "nvidia.power=60000" "[game:game1.exe]" "auto.on=1" "auto.target=2" "auto.fps=60" "cpu.tdp=7000" "cpu.tdpboost=12000" "nvidia.power=60000"; }
clean() { is "TDP" "$(pl1)" 15; is "boost TDP" "$(pl2)" 25; is "boost mode" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2; is "clock cap" "$(freqcap)" 0; }
echo "in PawnIO, during a TDP write"
tuned; start; is "tuned" "$(pl1)" 7; set_hw fault_msrw 1; ctl hk 2; ok "it ended" gone; is "the fault happened" "$(logged FAULT)" 1; clean; factory
echo "in NVIDIA's library while AutoTDP runs, which then hangs for every other thread"
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 14
tuned; start; app game1; app browser; front game1
for i in $(seq 60); do [ "$(get_hw nv_max 0)" -gt 0 ] && break; sleep 0.25; done; ok "AutoTDP holds the GPU's clock" [ "$(get_hw nv_max 0)" -gt 0 ]; sleep 3
set_hw hang_nv 1 fault_nv 1 gpubusy 60 fps 28; ok "it ended" gone; is "the fault happened" "$(logged FAULT)" 1; clean; is "GPU power" "$(get_hw nv_plim 80000)" 60000; factory
echo "an ordinary crash"
tuned; start; ctl crash; ok "it ended" gone; clean; is "GPU power" "$(get_hw nv_plim)" 80000; factory
