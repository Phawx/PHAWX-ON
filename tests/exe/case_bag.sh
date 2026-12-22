# awake by itself on battery with the screen off: it hibernates, also on a handheld without a lid
set_hw nolid 1; set_hw onbat 1; set_hw dark 1
ini "[global]" "app.migrated=1" "power.resleep=1"; start
ctl resume; sleep 33; is "no lid, screen off" "$(logged 'SLEEP 1')" 1
echo "somebody is there"
set_hw dark 0; sleep 1; ctl resume; sleep 33; is "screen on" "$(logged 'SLEEP 1')" 1; quit
echo "a laptop"
set_hw nolid 0; set_hw dark 1; start; ctl resume; sleep 33; is "lid open" "$(logged 'SLEEP 1')" 1
set_hw lidshut 1; sleep 1; ctl resume; sleep 33; is "lid closed" "$(logged 'SLEEP 1')" 2; quit
