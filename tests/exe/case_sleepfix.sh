# the Sleep page: what the last sleeps cost, and one switch against drain
stay_up
pw() { get_hw "pw_$1_${PLAN}_$2" "$3"; }
hib() { pw $1 9d7815a664 "$2"; }; net() { pw $1 f15576e8d9 1; }; quiet() { pw $1 68afb2d9b1 0; }; timers() { pw $1 bd3b718a6d "$2"; }; again() { pw $1 7bc4a2f9a0 120; }; usb() { pw $1 d4e98f3109 2; }
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep ${1-1.5}; }
nap 3 432 45000 29500 false 32 60 true; nap 20 1260 40000 38500 false 1 95 true
set_hw onbat 1; ini "[global]" "app.migrated=1"; start
echo "nothing is read before the page is open"
sleep 1; is "the log" "$(logged EVENTS)" 0; page; is "once" "$(logged 'EVENTS System')" 1; is "not by the window's own thread" "$(logged 'thread main')" 0; shot facts
echo "the switch asks once"
ctl nav 4; sleep 0.4; shot ask; is "nothing yet" "$(hib dc 10800)" 10800; ctl nav 3; ctl nav 4; sleep 0.8; shot fixed
is "hibernate on battery" "$(hib dc 10800)" 3600; is "on the charger as it was" "$(hib ac 0)" 0; is "network" "$(net ac) $(net dc)" "0 0"; is "quiet" "$(quiet ac) $(quiet dc)" "1 1"
is "timers" "$(timers ac 1) $(timers dc 0)" "0 0"; is "sleeps again" "$(again ac) $(again dc)" "60 60"; is "USB 3" "$(usb ac) $(usb dc)" "2 3"; is "S3's own not" "$(pw dc 94ac6d297e 1)" 1
is "keyboard" "$(get_hw wake_0 1)" 0; is "network card" "$(get_hw wake_1 1)" 0
sleep 2.3; is "saved" "$(cfg global sleep.fix)" 1
echo "a row of the user's own comes first, and comes back under the switch"
ctl nav 1; ctl nav 1; ctl nav 3; sleep 1; is "one step up from an hour, on battery" "$(hib dc) $(hib ac 0)" "4500 0"; ctl hold 700; sleep 0.5; is "at Default the switch has it" "$(hib dc 10800) $(hib ac 0)" "3600 0"
echo "exit, start, end"
quit; is "hibernate" "$(hib dc 10800)" 10800; is "network" "$(net ac) $(net dc)" "1 1"; is "USB 3" "$(usb dc)" 2; is "keyboard" "$(get_hw wake_0 1)" 1; is "journal keys left" "$(journal)" 0
start; is "in force again" "$(hib dc 10800) $(net dc) $(get_hw wake_0 1)" "3600 0 0"; kill_app; ini "[global]" "app.migrated=1"; start; is "ended: the next start puts it back" "$(hib dc 10800) $(net dc) $(quiet dc) $(again dc) $(get_hw wake_0 1)" "10800 1 0 120 1"; quit
echo "values of the user's own stay, also one for the battery alone; what is lower already stays"
set_hw pw_dc_${PLAN}_9d7815a664 708; ini "[global]" "app.migrated=1" "sleep.fix=1" "[dc]" "power.sleepnet=2"; start
is "hibernates after 30 min already" "$(hib dc)" 1800; is "network" "$(net dc) $(net ac)" "2 1"; quit; is "back" "$(hib dc) $(net dc)" "1800 1"; factory
echo "switched off, one row changed by hand meanwhile"
set_hw onbat 1; ini "[global]" "app.migrated=1" "sleep.fix=1"; start; is "on" "$(hib dc 10800) $(net dc)" "3600 0"; page; ctl nav 1; ctl nav 1; ctl nav 1; ctl nav 1; ctl nav 3; sleep 0.8; n=$(net dc); is "the user's" "$n" 1
for i in 1 2 3 4; do ctl nav 0; done; ctl nav 2; sleep 0.8; is "hibernate" "$(hib dc 10800)" 10800; is "the user's stays" "$(net dc)" 1; is "keyboard" "$(get_hw wake_0 1)" 1; quit; factory
