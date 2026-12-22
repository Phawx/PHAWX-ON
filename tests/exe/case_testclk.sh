# Test clocks on the running program: it asks, covers the screen, and leaves nothing behind
intel || return 0
stay_up
testclk() { ctl toggle; sleep 1; ctl nav 7; sleep 0.3; for i in $(seq 12); do ctl nav 1; done; ctl nav 4; sleep 0.5; }   # to its row on the CPU page, and press it
log() { grep -c "$1" "$APP/phawx.log"; }
echo "Test clocks, stopped by the gamepad's B"
set_hw tune 1; ini "[global]" "app.migrated=1" "app.advanced=1" "cpu.tdp=9000"
start; testclk; shot ask; is "nothing before the yes" "$(log 'test clocks')" 0
ctl nav 3; ctl nav 4; sleep 4; shot run; is "it runs" "$(log 'test clocks: CPU')" 1
ok "with the TDP out of the way" [ "$(pl1)" -gt 9 ]; ok "and the CPU's clock limit in use" [ "$(freqcap)" -gt 0 ]
ctl hk 3; sleep 0.3; ok "hotkeys do nothing" [ "$(pl1)" -gt 9 ]
ctl nav 5; sleep 2; shot stopped; is "it ended" "$(log 'test clocks: ended')" 1; is "TDP" "$(pl1)" 9; is "clock limit" "$(freqcap)" 0
ctl nav 5; sleep 0.5; quit; is "no floor was saved" "$(cfg global auto.cpufloor)" ""; is "journal keys left" "$(journal)" 0
echo "killed in the middle"
start; testclk; ctl nav 3; ctl nav 4; sleep 4; kill_app; ok "left behind" [ "$(pl1)" -gt 9 ]
start; is "clock limit after the next start" "$(freqcap)" 0; is "TDP" "$(pl1)" 9; quit; is "TDP after exit" "$(pl1)" 15; is "journal keys left" "$(journal)" 0
