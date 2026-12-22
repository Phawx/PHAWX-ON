# 1.7.0 critique, 39, 42, 51, 53, 60 and 63: the keys, the refresh rate key, gamepad combinations, programs and sounds
intel || return 0
CA=3                                                        # Ctrl+Alt; an action's number is its row's
echo "the refresh rate key asks about a mode once"
ini "[global]" "app.migrated=1"; start; hz() { get_hw disp_hz 120; }
ctl hk 16; sleep 1; h1=$(hz); ok "another rate, on trial ($h1)" [ "$h1" != 120 ]; shot ask; ctl nav 3; ctl nav 4; sleep 0.5; ctl toggle; sleep 1
for i in 1 2 3 4 5 6; do ctl hk 16; sleep 0.8; [ "$(hz)" = 120 ] && break; ctl nav 3; ctl nav 4; sleep 0.4; ctl nav 5; sleep 0.5; done; is "round to the first" "$(hz)" 120
ctl hk 16; sleep 0.6; is "seen before" "$(hz)" "$h1"; shot known; sleep 16; is "and nobody had to answer" "$(hz)" "$h1"; quit
start; is "saved" "$(hz)" "$h1"; ctl hk 16; sleep 0.6; h2=$(hz); sleep 16; is "known after a restart too" "$(hz)" "$h2"; quit; is "after exit" "$(hz)" 120; factory
echo "Per-game profiles by hotkey, with the game in front"
ini "[global]" "app.migrated=1" "cpu.tdp=20000" "[game:game1.exe]" "cpu.tdp=8000"
start; app browser; app game1; front browser; front game1; is "off" "$(pl1)" 20; ctl hk 19; sleep 1; is "on" "$(pl1)" 8; ctl hk 19; sleep 0.6; is "off again" "$(pl1)" 20; quit; factory
echo "gamepad combinations and sounds"
ini "[global]" "app.migrated=1" "app.hksound=1" "pad.p1=33"; start; ctl msg 30 8 0; sleep 0.4; is "the low preset" "$(pl1)" 8; is "a sound" "$(logged BEEP)" 1
ctl msg 30 1 0; sleep 0.4; is "TDP up" "$(pl1)" 9; quit; factory
ini "[global]" "app.migrated=1" "app.stepkeys=0"; start; ctl hk 2; sleep 0.4; is "TDP and GPU hotkeys off" "$(pl1)" 15; is "no sound unless asked for" "$(logged BEEP)" 0; quit; factory
echo "a program of the user's is never started as administrator"
echo "@echo started > C:\\hw\\ran.txt" >"$WINEPREFIX/drive_c/games/my.bat"
ini "[global]" "app.migrated=1" 'hk.file1=C:\games\my.bat'; start; ctl hk 20; sleep 2; shot run
ok "handed to Explorer" grep -q 'run: C:.games.my.bat in C:.games: ' "$APP/phawx.log"
ok "no child of Phawx ON" [ -z "$(for p in $(apppid); do pgrep -P $p -f 'my.bat'; done)" ]
ctl toggle; sleep 1; ctl nav 6; for i in $(seq 32); do ctl nav 1; done; sleep 0.5; shot rows; quit; factory
