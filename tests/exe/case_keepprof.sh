# 1.8.0 critique, 42 and 43: a small window over a game leaves its profile in force, a program that takes the screen
# does not; two games of one name; a copy of a profile
intel || return 0
KEEP=1; G="$WINEPREFIX/drive_c/games"
row() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; ctl nav 4; sleep 0.8; }      # A on the nth row of Settings
echo "a chat over the game"
ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=20000" "[game:game1.exe]" "cpu.tdp=9000" "[game:game2.exe]" "cpu.tdp=12000"
start; app game1; app browser; front game1; is "in the game" "$(pl1)" 9; front browser; is "a small window in front" "$(pl1)" 9
ctl hk 3; sleep 2.6; is "what is changed there is the game's" "$(cfg game:game1.exe cpu.tdp) $(cfg global cpu.tdp)" "8000 20000"
row 6; is "Save profile there is the game's too" "$(initext | grep -c browser)" 0; ctl toggle; sleep 0.7
app game2; front game2; is "another game with a profile" "$(pl1)" 12; front browser; is "... which is kept as well" "$(pl1)" 12
ctl close game2; sleep 1.5; is "until it ends" "$(pl1)" 20
cp "$G/browser.exe" "$G/full.exe"; front game1; set_hw full 1; app full; front full; is "a program that takes the whole screen" "$(pl1)" 20
front game1; is "back in the game" "$(pl1)" 8; ctl close full; front browser; is "kept" "$(pl1)" 8
row 8; is "switched off" "$(pl1)" 20; front game1; front browser; is "ends with any other program" "$(pl1)" 20; quit; factory; ctl close game1; ctl close browser
echo "two games of one name"
mkdir -p "$G/One" "$G/Two"; cp "$G/game1.exe" "$G/One/Game.exe"; cp "$G/game1.exe" "$G/Two/Game.exe"; set_hw full 0
ini "[global]" "app.migrated=1" "app.profiles=1" "app.keepprof=0" "cpu.tdp=20000" "[game:Game.exe]" "cpu.tdp=9000"
start; app One/Game; app Two/Game; front One/Game; is "a profile of 1.8.0 is for both" "$(pl1)" 9; front Two/Game; is "the other one" "$(pl1)" 9
front One/Game; row 6; is "whose it is" "$(cfg game:Game.exe app.path)" 'C:\games\One\Game.exe'; ctl toggle; sleep 0.7
front Two/Game; sleep 0.3; shot another; is "now the other one has none" "$(pl1)" 20; ctl hk 3; row 6; ctl toggle; sleep 0.7
is "it gets its own" "$(cfg 'game:Game.exe (Two)' cpu.tdp) $(cfg game:Game.exe cpu.tdp)" "19000 9000"
front One/Game; is "in the first" "$(pl1)" 9; front Two/Game; is "in the second" "$(pl1)" 19
echo "a copy for another program"
app browser; front browser; sleep 1.6; ctl toggle; sleep 1; ctl nav 6; for i in $(seq 12); do ctl nav 1; done; sleep 0.3; shot copy; ctl nav 4; sleep 0.8; shot copied
is "copied" "$(cfg game:browser.exe cpu.tdp)$(cfg game:browser.exe app.path)" '9000C:\games\browser.exe'; ctl toggle; sleep 0.7; is "in force there" "$(pl1)" 9; quit
