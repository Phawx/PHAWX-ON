# the Sleep page on other PCs: hibernation is off, the old kind of sleep, a log that cannot be read
stay_up
pw() { get_hw "pw_$1_${PLAN}_$2" "$3"; }
net() { pw $1 f15576e8d9 1; }; quiet() { pw $1 68afb2d9b1 0; }
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep ${1-1.5}; }
echo "without hibernation the page says so and offers it"
set_hw nohiber 1; set_hw onbat 1; ini "[global]" "app.migrated=1"; start; page; shot nohiber; ctl nav 1; sleep 0.2; ctl nav 4; sleep 0.4; shot askhiber; is "asks" "$(logged 'POWERCFG /hibernate')" 0; ctl nav 3; ctl nav 4; sleep 2
is "turned on" "$(logged 'POWERCFG /hibernate on')" 1; shot hiberon; quit; is "stays" "$(get_hw nohiber)" 0; start; page; ctl nav 1; ctl hold 700; sleep 1.5; shot held; is "held: off again" "$(get_hw nohiber)" 1; quit; factory
echo "the old kind of sleep"
set_hw s3 1; set_hw onbat 1; set_hw mwh 9c40; ini "[global]" "app.migrated=1" "sleep.fix=1"; start; is "hybrid sleep off" "$(pw dc 94ac6d297e 1)" 0; is "no rows for the network" "$(net dc) $(quiet dc)" "1 0"; page; shot s3; quit; is "back" "$(pw dc 94ac6d297e 1)" 1
echo "its battery: Phawx ON looks before and after"
factory; set_hw s3 1; set_hw onbat 1; set_hw mwh 9c40; ini "[global]" "app.migrated=1"; start; t=$(date +%s); ctl suspend; sleep 62; set_hw mwh 9858; ctl wake; sleep 0.5; is "used 2 % in a minute" "$(cfg sleep nap | cut -d'|' -f3,5)" "20|0"
iso() { date -u -d @$1 +%FT%T.5Z; }; echo "<Event><System><Provider Name='Microsoft-Windows-Power-Troubleshooter'/><EventID>1</EventID><TimeCreated SystemTime='$(iso $((t + 63)))'/></System><EventData><Data Name='SleepTime'>$(iso $t)</Data><Data Name='WakeTime'>$(iso $((t + 62)))</Data><Data Name='WakeSourceType'>5</Data><Data Name='WakeSourceText'>USB xHCI Controller</Data></EventData></Event>" >"$HW/events.xml"
page; shot s3nap; quit
echo "a log that cannot be read"
factory; set_hw nolog 1; ini "[global]" "app.migrated=1"; start; page; shot nolog; quit
echo "a hibernation file that is only good for a fast start"
factory; set_hw reduced 1; set_hw onbat 1; ini "[global]" "app.migrated=1" "power.resleep=1"; start; page; ctl menu >"$HW/m.txt"; ok "nothing is promised" eval '! grep -q "Hibernate if nobody" "$HW/m.txt"'
press "Turn on hibernation"; ctl nav 3; ctl nav 4; sleep 2; is "a whole one now" "$(get_hw reduced)" 0; ctl hold 700; sleep 1.5; is "held: as it was" "$(get_hw reduced) $(get_hw nohiber 0)" "1 0"; quit; is "journal keys left" "$(journal)" 0
