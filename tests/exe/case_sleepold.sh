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
echo "a log that cannot be read"
factory; set_hw nolog 1; ini "[global]" "app.migrated=1"; start; page; shot nolog; quit
