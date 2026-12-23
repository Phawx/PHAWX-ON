# awake on battery: somebody touches it while the notice is there
stay_up
set_hw nolid 1; set_hw onbat 1
ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
echo "somebody touches it in time"
ctl suspend; ctl wake; sleep 66; ctl touch; sleep 1.2; shot staying; sleep 18; is "stays awake" "$(logged 'SLEEP 1$')" 0; quit
