# 1.5.0 critique, 7, 8 and 12: which settings are in force, and which ones an edit goes to
intel || return 0
G="$WINEPREFIX/drive_c/games"; cp "$G/game1.exe" "$G/explorer.exe"
rm -f "$WINEPREFIX/drive_c/Program Files/Intel/PresentMon/PresentMonAPI2.dll"      # none of this needs it
tdp_down() { for i in $(seq $1); do ctl hk 3; sleep 0.15; done; }
settings() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; ctl nav 4; sleep 0.7; }      # A on the nth row of Settings
echo "a profile saved in the game keeps its settings away from the global ones"
ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.tdp=21000" "[dc]" "cpu.tdp=12000"
start; app browser; app game1; front browser; front game1; tdp_down 3; sleep 2.5; is "edited in the game" "$(pl1)" 18
settings 7; shot saved
is "in the profile" "$(cfg game:game1.exe cpu.tdp)" 18000; is "its battery value" "$(cfg dc:game:game1.exe cpu.tdp)" 12000
is "global value" "$(cfg global cpu.tdp)" 21000; ctl toggle; sleep 0.7
front browser; is "after leaving the game" "$(pl1)" 21; front game1; is "back in it" "$(pl1)" 18
echo "the desktop ends it only once the game has gone"
app explorer; front explorer; is "a look at the desktop" "$(pl1)" 18
ctl close game1; sleep 1.5; is "the game was closed" "$(pl1)" 21
quit
echo "Per-game profiles are turned off while a game's profile is in force"
factory; ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.tdp=22000" "[game:game1.exe]" "cpu.tdp=10000"
start; app game1; front game1; is "game's profile" "$(pl1)" 10; ctl toggle; sleep 1; ctl nav 6; for i in 1 2 3 4 5 6; do ctl nav 1; done; ctl nav 4; sleep 0.8
is "the global value at once" "$(pl1)" 22; quit; is "saved" "$(cfg global app.profiles)" 0
