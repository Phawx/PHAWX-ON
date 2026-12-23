# Test clocks on the running program: it asks, covers the screen, and leaves nothing behind
intel || return 0
stay_up
testclk() { ctl toggle; sleep 1; ctl nav 7; sleep 0.3; press "${1:-Test clocks}"; }   # to its row on the CPU page, and press it
log() { grep -c "$1" "$APP/phawx.log"; }
echo "Test clocks, stopped by the gamepad's B"
set_hw tune 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000"
start; testclk; shot ask; is "nothing before the yes" "$(log 'test clocks')" 0
ctl nav 3; ctl nav 4; sleep 4; shot run; is "it runs" "$(log 'test clocks: CPU')" 1
is "at the user's own TDP" "$(pl1)" 9; for i in $(seq 60); do [ "$(freqcap)" -gt 0 ] && break; sleep 0.25; done; ok "and the CPU's clock limit in use" [ "$(freqcap)" -gt 0 ]
ctl hk 3; sleep 0.3; is "hotkeys do nothing" "$(pl1)" 9
ctl nav 5; sleep 2; shot stopped; is "it ended" "$(log 'test clocks: ended')" 1; is "TDP" "$(pl1)" 9; is "clock limit" "$(freqcap)" 0
ctl nav 5; sleep 0.5; quit; is "no floor was saved" "$(cfg global auto.cpufloor)" ""; is "journal keys left" "$(journal)" 0
echo "killed in the middle"
start; testclk; ctl nav 3; ctl nav 4; sleep 4; for i in $(seq 40); do [ "$(freqcap)" -gt 0 ] && break; sleep 0.25; done; kill_app; ok "left behind" [ "$(freqcap)" -gt 0 ]
start; is "clock limit after the next start" "$(freqcap)" 0; is "TDP" "$(pl1)" 9; quit; is "TDP after exit" "$(pl1)" 15; is "journal keys left" "$(journal)" 0
echo "looking for an undervolt: a mailbox that takes anything, and a CPU that computes right with all of it"
uv() { local v; v=$(get_hw uv_0 0); [ "$v" -ge 1024 ] && v=$((v - 2048)); echo "$v"; }
factory; set_hw tune 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.uv=-5" "ask.cpu.uv=1"
start; is "its own undervolt" "$(uv)" -5; testclk "Find an undervolt"; shot uvask; ctl nav 3; ctl nav 4; sleep 7; shot uvrun
ok "one step down" [ "$(uv)" = -10 ]; ok "what it tries is on disk" [ -n "$(wine reg query 'HKLM\Software\PhawxON' /v UndervoltTest 2>/dev/null | grep BINARY)" ]
echo "Windows goes down in the middle"
kill_app; wineserver -k; sleep 1; for p in 0 1 2 3 4 5; do set_hw uv_$p 0; done; set_hw msr_610 "$(printf %x $(( (0xc8 << 32) | 0x78 | 0x8000 | (1 << 47) )))"; wineserver -p
start; is "its own undervolt is off: nothing as deep has held" "$(uv)" 0; is "and marked" "$(cfg global uv.bad.cpu.uv)" -10; ok "said in the log" [ "$(log 'Windows went down during the test of cpu.uv at -10')" -gt 0 ]; quit
echo "stopped"
ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.uv=-5" "ask.cpu.uv=1"; start; testclk "Find an undervolt"; ctl nav 3; ctl nav 4; sleep 6; ctl nav 5; sleep 3; shot uvstop; is "its own undervolt" "$(uv)" -5; is "TDP" "$(pl1)" 9; ctl nav 5; sleep 0.5; quit; is "after exit" "$(uv)" 0; is "journal keys left" "$(journal)" 0
echo "the clocks go round while the menu works"
cyc() { testclk "Cycle the clocks"; ctl nav 3; ctl nav 4; sleep 4; }
start; cyc; shot cycle; is "it runs" "$(log 'cycling: CPU')" 1; ok "a low clock limit" [ "$(freqcap)" -gt 0 ] ; f=$(freqcap); is "with its undervolt" "$(uv)" -5; is "and TDP" "$(pl1)" 9
ctl toggle; sleep 14; ok "the next clock" [ "$(freqcap)" -gt "$f" ]; ctl toggle; sleep 1; shot stoprow; ctl nav 4; sleep 2; shot cycled
is "stopped" "$(log 'cycling: ended')" 1; is "clock limit" "$(freqcap)" 0; is "undervolt" "$(uv)" -5; quit; is "journal keys left" "$(journal)" 0
echo "profiles and saving go on meanwhile"
ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=20000" "cpu.uv=-5" "ask.cpu.uv=1" "[game:game1.exe]" "cpu.tdp=8000"
start; cyc; ctl toggle; sleep 0.6; app game1; front game1; is "a game's profile" "$(pl1)" 8; ctl close game1; app browser; front browser; is "ends with the game" "$(pl1)" 20
ctl hk 3; sleep 3; is "a change is saved" "$(pl1) $(cfg global cpu.tdp)" "19 19000"; is "and it still runs" "$(log 'cycling: CPU') $(log 'cycling: ended')" "2 1"; quit
ini "[global]" "app.migrated=1" "cpu.tdp=9000" "cpu.uv=-5" "ask.cpu.uv=1"
start; cyc; kill_app; start; is "ended in the middle: the undervolt waits" "$(uv) $(cfg global uv.wait)" "0 2"; ctl toggle; sleep 1; shot ended; quit
echo "what the test of 1.7.0 left"
factory; ini "[global]" "app.migrated=1" "auto.cpuceil=2000" "auto.cpufloor=1400" "auto.uncfloor=900" "tc.result=2000 0 0 6400"
start; ctl toggle; sleep 1; ctl nav 7; sleep 0.5; to_row "Test clocks"; shot old; is "dropped" "$(log 'from 1.7.0 dropped')" 2; quit
is "ceiling and floor" "$(cfg global auto.cpuceil)$(cfg global auto.cpufloor)" ""; is "the user's own floor stays" "$(cfg global auto.uncfloor)" 900; is "it goes on saying so" "$(cfg global tc.result)" 1
