# only the screen went dark, while a download ran on: a look at it is no waking up
stay_up; set_hw nolid 1; set_hw onbat 1; ini "[global]" "app.migrated=1" "power.resleep=1" "[sleep]" "seen=1"; start
set_hw dark 1; sleep 22; nap 0 1 45000 45000 false 1 0 false; sed -i "s/<Data Name='EnergyDrain'>/<Data Name='SleepEntered'>false<\/Data>&/" "$HW/events.xml"; ctl touch; set_hw dark 0; sleep 88; is "Windows' log was asked" "$(logged 'EVENTS System')" 1; is "never asleep, so not hibernated" "$(logged 'SLEEP 1$')" 0; quit
