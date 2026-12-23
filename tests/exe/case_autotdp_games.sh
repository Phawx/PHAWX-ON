# 1.5.0 critique, 5 and 22: what AutoTDP counts as a game, and what one stutter does to it
intel || return 0
epp() { get_hw pw_ac_${PLAN}_36687f9e63 33; }
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 50
ini "[global]" "app.migrated=1" "auto.on=1" "auto.target=2" "auto.fps=60"
echo "a program in a window is left alone"
start; app browser; front browser; sleep 5
c=$(freqcap); ok "no clock cap ($c MHz)" [ "$c" = 0 -o "$c" -ge 5100 ]; is "EPP" "$(epp)" 33
echo "a full-screen game is tuned, soon after it comes to the front"
set_hw full 1; app game1; front browser; sleep 2; is "EPP back in the window" "$(epp)" 33
t=$(date +%s%N); ctl fg game1; while [ "$(epp)" != 50 ] && [ $(($(date +%s%N) - t)) -lt 5000000000 ]; do sleep 0.1; done
ms=$((($(date +%s%N) - t) / 1000000)); ok "tuned within 2 s, with the time to switch ($ms ms)" [ $ms -lt 2000 ]
sleep 14; c=$(freqcap); ok "clock lowered ($c MHz)" [ "$c" -gt 0 -a "$c" -lt 4700 ]
echo "one stutter"
set_hw fps 3e; sleep 2; c=$(freqcap)
set_hw hitch 78; top=0; for i in $(seq 12); do v=$(freqcap); [ "$v" -gt $top ] && top=$v; sleep 0.15; done
[ "$(freqcap)" = 0 ] && top=9999
ok "clock stays down (at most $top MHz)" [ $top -le $c ]
quit; is "clock cap after exit" "$(freqcap)" 0; is "EPP after exit" "$(epp)" 33
