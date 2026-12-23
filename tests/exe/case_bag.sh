# awake on battery, and nobody there: it hibernates, whatever woke it. The screen is on then, the lid may be missing
stay_up
hibs() { logged 'SLEEP 1$'; }
set_hw nolid 1; set_hw onbat 1
ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start; is "one minute" "$(cfg global power.resleep)" 1
echo "the button was pressed in the bag"
ctl touch; ctl suspend; ctl wake; sleep 57; is "not yet" "$(hibs)" 0; sleep 9; shot notice; is "it says so first" "$(hibs)" 0; sleep 17; is "hibernates" "$(hibs)" 1
quit
