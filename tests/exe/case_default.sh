# 1.5.0 critique, 1: leaving a game and plugging in put the TDP back
intel || return 0
echo "TDP of a game profile goes when the game is left"
ini "[global]" "app.migrated=1" "app.profiles=1" "[game:game1.exe]" "cpu.tdp=30000"
start; app game1; app browser; front game1; is "in the game" "$(pl1)" 30
front browser; is "TDP after leaving" "$(pl1)" 15; is "boost TDP after leaving" "$(pl2)" 25
quit; factory
echo "TDP set for battery only goes when plugged in"
set_hw onbat 1; ini "[global]" "app.migrated=1" "[dc]" "cpu.tdp=8000"
start; is "on battery" "$(pl1)" 8; set_hw onbat 0; ctl power; sleep 0.5; is "plugged in" "$(pl1)" 15
quit; is "after exit" "$(pl1)" 15; factory
