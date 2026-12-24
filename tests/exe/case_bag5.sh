# Windows sends no word of waking, but its log knows that it slept
stay_up; set_hw onbat 1; set_hw lidshut 1; ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
set_hw dark 1; sleep 22; nap 0 1 45000 45000 false 1 0 false; sed -i "s/<Data Name='EnergyDrain'>/<Data Name='SleepEntered'>true<\/Data>&/" "$HW/events.xml"; set_hw dark 0; sleep 50; is "hibernated" "$(logged 'SLEEP 1$')" 1; quit
echo "a film after waking: no notice before five minutes"
factory; rm -f "$HW/events.xml"; printf 'P 3 Films\\player.exe\n' >"$HW/req.txt"; set_hw nolid 1; set_hw onbat 1; ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start; ctl suspend; ctl wake; sleep 88; is "not hibernated" "$(logged 'SLEEP 1$')" 0; quit
