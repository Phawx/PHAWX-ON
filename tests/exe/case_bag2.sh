# the same with a lid, on the charger, and the switch of 1.8.0
stay_up
hibs() { logged 'SLEEP 1$'; }
set_hw onbat 1; set_hw lidshut 1
ini "[global]" "app.migrated=1" "power.resleep=1"; start; is "1.8.0's switch is 2 minutes now" "$(cfg global power.resleep)" 2; ctl devices
echo "the lid is closed"
ctl suspend; ctl wake; sleep 14; is "not yet" "$(hibs)" 0; sleep 26; is "hibernates soon" "$(hibs)" 1
echo "a television is on: a closed lid says nothing"
set_hw tv 1; ctl suspend; ctl wake; sleep 40; is "waits the full time" "$(hibs)" 1; ctl suspend; set_hw tv 0
echo "on the charger, or plugged in meanwhile"
ctl wake; sleep 3; set_hw onbat 0; ctl power; sleep 40; is "no" "$(hibs)" 1; ctl suspend; ctl wake; set_hw onbat 1; quit
