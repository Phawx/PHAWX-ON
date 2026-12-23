# GPD boards that Linux lists with the Win Mini's registers: nothing is taken for granted, the first use proves the fan
intel || return 0
one() { get_hw ec_7a 0; }; two() { get_hw ec_7b 0; }
S=("[global]" "app.migrated=1" "dev.fanmode=1" "dev.fanspeed=20")
echo "Pocket 4: one register"
gpd G1628-04; start; is "untouched at the start" "$(logged '^EC')" 0; quit
ini "${S[@]}"; start; sleep 1.5; is "the speed asked for" "$(one)" 49; is "not a second one" "$(two)" 0; quit; is "handed back" "$(one)" 0; factory
echo "Win 5: two"
gpd G1618-05; ini "${S[@]}"; start; sleep 1.5; is "both" "$(one)/$(two)" 49/49
reboot; gpd G1618-05; ini "[global]" "app.migrated=1" "dev.fanok=1"; start; is "both handed back after a restart" "$(one)/$(two)" 0/0; quit; factory
echo "Micro PC 2: the RPM is elsewhere"
gpd G1688-08; set_hw ec_rpm 76; ini "${S[@]}"; start; sleep 1.5; is "the speed asked for" "$(one)" 49; is "remembered" "$(cfg global dev.fanok)" 1; quit; factory
echo "the registers hold something else: they stay untouched"
gpd G1628-04; set_hw ec_78 ee; set_hw ec_79 ee; set_hw ec_7a fb; ini "${S[@]}"; start; sleep 2; is "no write" "$(logged '^EC')" 0; is "as it was" "$(one)" 251; is "not tried again" "$(cfg global dev.fanmode)" d; quit; is "after exit" "$(logged '^EC')" 0; factory
