# awake on battery: somebody touches it while the notice is there; Windows does not hibernate
stay_up
set_hw nolid 1; set_hw onbat 1
ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
echo "somebody touches it in time"
ctl suspend; ctl wake; sleep 66; ctl touch; sleep 1.2; shot staying; sleep 18; is "stays awake" "$(logged 'SLEEP 1$')" 0; quit
echo "Windows refuses: the screen goes off, which is how Modern Standby begins"
factory; set_hw onbat 1; set_hw lidshut 1; set_hw nohiber 0; ini "[global]" "app.migrated=1" "sleep.fix=1"; start; set_hw nohiber 1; ctl suspend; ctl wake; sleep 42; is "tried" "$(logged 'SLEEP 1 refused')" 1; is "not the old way" "$(logged 'SLEEP 0')" 0; quit
