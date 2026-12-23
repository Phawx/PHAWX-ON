# 1.5.0 critique, 20 and 1, 2, 3 (low): the GPD Win Mini fan. Byte 7a of the controller: 0 = automatic, 244 = full speed
intel || return 0
gpd; fan() { get_hw ec_7a 0; }
ini "[global]" "app.migrated=1" "dev.fanmode=1" "dev.fanspeed=20"
echo "the first use checks that the fan follows"
start; is "full speed first" "$(logged "EC 7a = 244")" 1; sleep 1.5; is "then the speed asked for" "$(fan)" 49; is "remembered" "$(cfg global dev.fanok)" 1
echo "a manual speed gives way when the CPU is hot"
set_hw cputemp 63; sleep 1.7; is "at 99 C" "$(fan)" 244; set_hw cputemp 5a; sleep 1.7; is "at 90 C" "$(fan)" 244; set_hw cputemp 50; sleep 1.7; is "at 80 C" "$(fan)" 49
echo "another program holds the fan controller at exit"
(ctl holdec 9000 &) ; sleep 0.5; quit; is "handed back" "$(fan)" 0; sleep 6
echo "ended, then started with the fan at Default"
ini "[global]" "app.migrated=1" "dev.fanok=1" "dev.fanmode=1" "dev.fanspeed=20"; start; is "slow" "$(fan)" 49; kill_app; ini "[global]" "app.migrated=1" "dev.fanok=1"; start; is "handed back" "$(fan)" 0; quit
echo "the byte is not the fan's"
factory; set_hw fan_dead 1; set_hw ec_7a 37; ini "[global]" "app.migrated=1" "dev.fanmode=1" "dev.fanspeed=20"
start; is "tried" "$(fan)" 244; sleep 9; is "what was in it is back" "$(fan)" 55; is "not tried again" "$(cfg global dev.fanmode)" d; quit; is "after exit" "$(fan)" 55; factory
echo "Windows restarts in the middle: the controller keeps the slow speed, the next start hands it back"
ini "[global]" "app.migrated=1" "dev.fanok=1" "dev.fanmode=1" "dev.fanspeed=20"; start; is "slow" "$(fan)" 49
reboot; gpd; ini "[global]" "app.migrated=1" "dev.fanok=1"; start; is "handed back" "$(fan)" 0; quit
echo "nobody sees how hot it gets"
ini "[global]" "app.migrated=1" "dev.fanok=1" "dev.fanmode=1" "dev.fanspeed=20"; start; is "slow" "$(fan)" 49
set_hw fail_temp 1; set_hw fail_msr 0; sed -i '/^cputemp /d' "$HW/state.txt"; sleep 12; is "the firmware has it" "$(fan)" 0; set_hw fail_temp 0; sleep 4; is "and gives it back" "$(fan)" 49; quit; factory
