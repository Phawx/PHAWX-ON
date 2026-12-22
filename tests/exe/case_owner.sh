# 1.6.0 check: whose a changed value is, when a game without a profile gets one
intel || return 0
G="$WINEPREFIX/drive_c/games"; cp "$G/game1.exe" "$G/explorer.exe"
rm -f "$WINEPREFIX/drive_c/Program Files/Intel/PresentMon/PresentMonAPI2.dll"
hk() { for i in $(seq $2); do ctl hk $1; sleep 0.12; done; }
row() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; ctl nav 4; sleep 0.7; }      # A on the nth row of Settings
echo "tuned, a look at a browser, a change on the desktop, the game started again, then saved"
ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.tdp=20000"
start; app browser; app game1; app explorer; front browser; front game1; hk 3 6; is "in the game" "$(pl1)" 14
front browser; ctl close game1; sleep 0.7; app game1; front game1; row 6; ctl toggle; sleep 0.6
is "its profile" "$(cfg game:game1.exe cpu.tdp)" 14000; is "global" "$(cfg global cpu.tdp)" 20000
front browser; is "outside the game" "$(pl1)" 20; app game2; front game2; hk 3 2
front explorer; hk 3 1; is "changed on the desktop" "$(pl1)" 17; front game2; hk 3 2; row 6; is "the second game" "$(cfg game:game2.exe cpu.tdp)" 15000; is "global" "$(cfg global cpu.tdp)" 17000
echo "an open question is not asked about the next game"
ctl toggle; sleep 0.6; front game1; row 7; shot asked; front game2; shot gone; ctl nav 3; ctl nav 4; sleep 0.7
is "both profiles are still there" "$(cfg game:game1.exe cpu.tdp) $(cfg game:game2.exe cpu.tdp)" "14000 15000"; ctl toggle; sleep 0.6; quit
