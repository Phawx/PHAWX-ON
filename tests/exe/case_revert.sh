# 1.5.0 critique, 9 and 12: "Revert everything" in a game's profile, and a Store app's profile
intel || return 0
G="$WINEPREFIX/drive_c/games"; for n in ApplicationFrameHost storegame; do cp "$G/game1.exe" "$G/$n.exe"; done
rm -f "$WINEPREFIX/drive_c/Program Files/Intel/PresentMon/PresentMonAPI2.dll"      # none of this needs it
settings() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; ctl nav 4; sleep 0.7; }      # A on the nth row of Settings
echo "Revert everything does not bring the global settings back"
ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=21000" "[dc]" "cpu.tdp=12000" "[game:game1.exe]" "cpu.tdp=18000"
start; app game1; front game1; is "in the game" "$(pl1)" 18
settings 8; shot revert; ctl nav 3; ctl nav 4; sleep 1; shot reverted
is "global value" "$(cfg global cpu.tdp)" d; is "battery value" "$(cfg dc cpu.tdp)" ""; is "the profile stays" "$(cfg game:game1.exe cpu.tdp)" 18000
quit
factory
echo "a Store app is the same program when saving and when switching"
ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=21000" "[game:storegame.exe]" "cpu.tdp=9000"
start; app browser; app ApplicationFrameHost; (setsid wine "$G/storegame.exe" in ApplicationFrameHost >/dev/null 2>&1 &); sleep 1.5
front ApplicationFrameHost; is "in the Store app" "$(pl1)" 9; front browser; is "after it" "$(pl1)" 21; quit
