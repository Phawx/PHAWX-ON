# sleep, device and thread rows: what each writes, and that all of it goes back
stay_up
hib() { get_hw pw_$1_${PLAN}_9d7815a664 "$2"; }
MM='HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Memory Management'
echo "Windows' own values and ours"
ini "[global]" "app.migrated=1" "power.hibernate=7200" "power.sleepnet=0" "power.waketimer=0" "power.aspm=2" "power.nvmeidle=50" "power.nowake=1" "app.hwinfo=1" "cpu.tdp=9000"
wine reg add "HKCU\\Software\\HWiNFO64" /f >/dev/null 2>&1; start; is "hibernate, plugged in" "$(hib ac 0)" 7200; is "on battery" "$(hib dc 10800)" 7200
is "network asleep" "$(get_hw pw_ac_${PLAN}_f15576e8d9 1)" 0; is "timers" "$(get_hw pw_ac_${PLAN}_bd3b718a6d 1)" 0; is "PCI Express" "$(get_hw pw_ac_${PLAN}_ee12f906f5 1)" 2
is "keyboard" "$(get_hw wake_0 1)" 0; is "network card" "$(get_hw wake_1 1)" 0; is "one that never could" "$(get_hw wake_2 none)" none
intel && is "TDP for HWiNFO" "$(reg_get 'HKCU\Software\HWiNFO64\Sensors\Custom\Phawx ON\Power0' Value)" 9.0
ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep 0.5; shot sleep; ctl toggle
quit; is "hibernate after exit" "$(hib ac 0)" 0; is "on battery" "$(hib dc 10800)" 10800; is "keyboard" "$(get_hw wake_0 1)" 1; is "network card" "$(get_hw wake_1 1)" 1
is "nothing left for HWiNFO" "$(reg_get 'HKCU\Software\HWiNFO64\Sensors\Custom\Phawx ON\Power0' Value)" ""; is "journal keys left" "$(journal)" 0
echo "ended, and the next start without them"
start; kill_app; is "keyboard, left behind" "$(get_hw wake_0 1)" 0; ini "[global]" "app.migrated=1"
start; is "keyboard" "$(get_hw wake_0 1)" 1; is "hibernate" "$(hib dc 10800)" 10800; quit; is "journal keys left" "$(journal)" 0
