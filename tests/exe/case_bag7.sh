# a test of the clocks was started after waking: then the PC is to be left alone, and nobody touches it
intel || return 0
stay_up; set_hw onbat 1; set_hw lidshut 1; set_hw tune 1; ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
ctl suspend; ctl wake; ctl toggle; sleep 1; ctl nav 7; sleep 0.3; press "Test clocks"; ctl nav 3; ctl nav 4; sleep 46; is "not hibernated" "$(logged 'SLEEP 1$')" 0; is "it still runs" "$(grep -c 'test clocks: ended' "$APP/phawx.log")" 0; ctl nav 5; sleep 2; quit
