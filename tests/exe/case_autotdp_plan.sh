# 1.5.0 critique, L12 and L13: a power plan switch and a profile's core limit while AutoTDP runs
intel || return 0
cap() { get_hw pw_ac_$1_75b0ae3f00 0; }
epp() { get_hw pw_ac_$1_36687f9e63 33; }
set_hw fps 5a; set_hw cpubusy 1e; set_hw gpubusy 50; set_hw full 1
ini "[global]" "app.migrated=1" "app.profiles=1" "auto.on=1" "auto.target=2" "auto.fps=60" "[game:game2.exe]" "cpu.cores=$((CORES / 2))"
start; app game1; front game1; sleep 2
echo "a profile with a core limit is loaded while AutoTDP runs"
ok "as many cores as it likes in the first game ($(coresmax) %)" [ "$(coresmax)" -ge 50 ]
app game2; front game2; sleep 2; ok "at most half of the cores in the second ($(coresmax) %)" [ "$(coresmax)" -le 50 ]
front game1; sleep 2; ok "its own again in the first ($(coresmax) %)" [ "$(coresmax)" -ge 50 ]
echo "the power plan is switched"
is "EPP in the old plan" "$(epp $PLAN)" 50; ok "a clock cap in the old plan ($(cap $PLAN) MHz)" [ "$(cap $PLAN)" -gt 0 ]
set_hw planB 1; sleep 4
is "EPP in the old plan is Windows' own again" "$(epp $PLAN)" 33; is "EPP in the new plan" "$(epp bbbbbbbb)" 50
ctl toggle; sleep 1.5; ctl nav 4; sleep 1.5
is "old plan after AutoTDP stopped" "$(epp $PLAN)" 33; is "new plan after AutoTDP stopped" "$(epp bbbbbbbb)" 33
is "clock cap in the old plan" "$(cap $PLAN)" 0; is "in the new plan" "$(cap bbbbbbbb)" 0
shot off; quit
