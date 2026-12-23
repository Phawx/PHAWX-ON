# 1.7.0 critique, 66: the list of profiles, and one for a program that is not in front
intel || return 0
settings() { ctl toggle; sleep 1; ctl nav 6; for i in $(seq $1); do ctl nav 1; done; }
ini "[global]" "app.migrated=1" "cpu.tdp=20000"
start; app game1; app browser; front game1; ctl hk 3; ctl hk 3; sleep 0.3; is "set up in the game" "$(pl1)" 18; front browser; is "still so elsewhere" "$(pl1)" 18
echo "from another program: the one seen before"
settings 10; ctl nav 3; sleep 0.4; shot new; ctl nav 1; ctl nav 4; sleep 1; shot made
is "saved" "$(cfg game:game1.exe cpu.tdp)" 18000; is "global without the game's changes" "$(cfg global cpu.tdp)" 20000; is "in force here" "$(pl1)" 20
is "profiles are on" "$(sleep 2.2; cfg global app.profiles)" 1
ctl toggle; sleep 0.7; front game1; is "in the game" "$(pl1)" 18; front browser
echo "the list, and delete"
settings 10; sleep 0.3; shot list; ctl nav 1; ctl nav 4; sleep 0.4; shot ask; ctl nav 3; ctl nav 4; sleep 0.6; shot gone
is "deleted" "$(initext | grep -c game1)" 0; ctl toggle; sleep 0.7; front game1; is "the game has the global value" "$(pl1)" 20; quit; factory
echo "for a program never seen, from a file dialog"
ini "[global]" "app.migrated=1" "cpu.tdp=11000"; start; settings 11; ctl nav 4; sleep 3; shot dialog; ctl pick "The game's program file" 'C:\games\game2.exe'; sleep 1.5
is "its profile" "$(cfg game:game2.exe cpu.tdp)" 11000; quit; factory
