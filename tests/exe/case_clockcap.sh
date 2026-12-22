# 1.5.0 critique, 2: the CPU clock cap goes when AutoTDP stops, and the core settings stay right
intel || return 0
echo "the CPU clock cap goes when AutoTDP is turned off"
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 50
ini "[global]" "app.migrated=1" "app.profiles=1" "auto.target=2" "auto.fps=60" "cpu.cores=$((CORES - 1))" "[game:game1.exe]" "auto.on=1" "auto.target=2" "auto.fps=60" "cpu.cores=$((CORES - 1))"
start; app game1; app browser; front game1; sleep 14; ok "AutoTDP lowered the clock ($(freqcap) MHz)" [ "$(freqcap)" -gt 0 -a "$(freqcap)" -lt 5000 ]
front browser; sleep 1; is "clock cap after it stopped" "$(freqcap)" 0; is "cores as the user set them" "$(coresmax)" $((((CORES - 1) * 100 + CORES - 1) / CORES))
quit; is "clock cap after exit" "$(freqcap)" 0; is "cores after exit" "$(coresmax)" 100
