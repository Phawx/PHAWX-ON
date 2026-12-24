# in a bag: one brush of a button only starts the count anew, also with a game that holds the screen on; signing in ends it
stay_up; set_hw onbat 1; set_hw lidshut 1; printf 'P 3 Games\\game.exe\n' >"$HW/req.txt"; hibs() { logged 'SLEEP 1$'; }
ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
ctl suspend; ctl wake; sleep 4; ctl touch; sleep 13; is "not yet" "$(hibs)" 0; sleep 33; is "hibernated" "$(hibs)" 1
ctl suspend; ctl wake; sleep 2; ctl unlock; sleep 48; is "signed in: not" "$(hibs)" 1; quit
