# the power mode's own values, a plan that something else switches, and sleep rows with a value for the battery
bm() { get_hw pw_$1_$2_be337238c7 "$3"; }     # the boost mode: this machine may have no EPP
hib() { get_hw pw_$1_$2_9d7815a664 "$3"; }
EFF=961cc777
echo "boost mode and sleep under Best efficiency"
set_hw ov_ac 1; set_hw ov_dc 1
ini "[global]" "app.migrated=1" "power.boost=3" "[dc]" "power.hibernate=3600"
start; is "boost mode in the plan" "$(bm ac $PLAN 2)" 3; is "boost mode in the power mode" "$(bm ac $EFF 2)" 3; is "also for the battery" "$(bm dc $EFF 2)" 3
is "hibernate, on the charger as Windows had it" "$(hib ac $PLAN 0)" 0; is "on battery" "$(hib dc $PLAN 10800)" 3600
echo "a vendor's tool switches the plan"
set_hw planB 1; sleep 2
is "boost mode in the new plan" "$(bm ac bbbbbbbb 2)" 3; is "boost mode in the old plan" "$(bm ac $PLAN 2)" 2
is "hibernate in the new plan, battery" "$(hib dc bbbbbbbb 10800)" 3600; is "in the old plan" "$(hib dc $PLAN 10800)" 10800
set_hw planB 0; sleep 2; is "back again" "$(bm ac $PLAN 2)" 3; is "the other plan" "$(bm ac bbbbbbbb 2)" 2
quit; is "boost mode after exit" "$(bm ac $PLAN 2)" 2; is "in the power mode" "$(bm ac $EFF 2)" 2; is "hibernate" "$(hib dc $PLAN 10800)" 10800; is "journal keys left" "$(journal)" 0
echo "ended: the next start puts the power mode's values back"
ini "[global]" "app.migrated=1" "power.boost=3"; start; kill_app; is "left behind" "$(bm ac $EFF 2)" 3
ini "[global]" "app.migrated=1"; start; is "boost mode in the power mode" "$(bm dc $EFF 2)" 2; is "in the plan" "$(bm ac $PLAN 2)" 2; quit
echo "a calmer CPU"
inc() { get_hw pw_ac_${PLAN}_06cadf0e5d 30; }
ini "[global]" "app.migrated=1" "power.calm=1"; start; is "busy before a higher clock" "$(inc)" 90; is "boost mode" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 3
is "input hint" "$(get_hw pw_ac_${PLAN}_619b750571 99)" 0; ctl toggle; sleep 1; for i in 1 2 3; do ctl nav 7; done; sleep 0.5; shot system; ctl toggle
quit; is "after exit" "$(inc)" 30; is "boost mode" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2; is "journal keys left" "$(journal)" 0
echo "choosing the plan"
B=bbbbbbbb; cur() { get_hw planB 0; }
printf '\xef\xbb\xbf[global]\r\napp.migrated=1\r\npower.boost=3\r\npower.plan=dock \xe7\x9c\x81\xe9\x9b\xbb\r\n' | iconv -f UTF-8 -t UTF-16LE >"$INI"; set_hw plans 1
start; is "the other plan" "$(cur)" 1; is "boost mode in it" "$(bm ac $B 2)" 3; is "not in the old one" "$(bm ac $PLAN 2)" 2
ctl toggle; sleep 1; for i in 1 2 3; do ctl nav 7; done; ctl nav 1; sleep 0.5; shot plans; ctl toggle
quit; is "after exit" "$(cur)" 0; is "boost mode in it" "$(bm ac $B 2)" 2; is "journal keys left" "$(journal)" 0
set_hw plans 2; start; is "a third plan came: still the same one" "$(cur)" 1; kill_app; is "left behind" "$(cur)" 1
is "saved by its name" "$(cfg global power.plan)" "$(printf 'dock \xe7\x9c\x81\xe9\x9b\xbb')"
ini "[global]" "app.migrated=1"; start; is "the next start puts it back" "$(cur)" 0; quit; is "journal keys left" "$(journal)" 0
