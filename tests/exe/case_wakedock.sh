# two devices of one name, one that is not there at the end, and the power button as a device
stay_up; handheld; dev '{4d36e96b-e325-11ce-bfc1-08002be10318}' 'HID\VID_17EF&PID_6099\7' 'HID Keyboard Device'; dev '{745a17a0-74d3-11d0-b6fe-00a0c90f57da}' 'ACPI\VEN_INT&DEV_33D5\2' 'Intel(R) HID Event Filter'
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep 1.5; }
one() { is "$1: the dock's may, the built-in one not" "$(get_hw wake_5 1) $(get_hw wake_0 1)" "1 0"; }
echo "the dock's keyboard may wake it, whatever name Windows gives it"
for d in 1 2; do
    n="HID Keyboard Device"; [ $d = 1 ] && n="$n (002)"
    set_hw dock $d; ini "[global]" "app.migrated=1" "power.nowake=1"; start; page; to_row "$n"; ctl nav 3; sleep 2.2; one "listed as $d"
    is "written down" "$(cfg sleep dev.0)" "1|HID\\VID_17EF&PID_6099|$n"
    set_hw dock 0; ctl devices; sleep 4; is "undocked" "$(get_hw wake_0 1)" 0; set_hw dock $((3 - d)); ctl devices; sleep 4; one "docked again, with the other name"
    quit; is "back" "$(get_hw wake_5 1) $(get_hw wake_0 1)" "1 1"
done; is "journal keys left" "$(journal)" 0
echo "the power button is a device on this PC"
set_hw dock 0; set_hw button 1; ini "[global]" "app.migrated=1" "sleep.fix=1"; start; is "it stays, the keyboard not" "$(get_hw wake_6 1) $(get_hw wake_0 1)" "1 0"; quit
echo "Windows says 1 for done"
set_hw wakeret 1; ini "[global]" "app.migrated=1" "power.nowake=1"; start; is "off" "$(get_hw wake_0 1)" 0; quit; is "back" "$(get_hw wake_0 1)" 1; is "journal keys left" "$(journal)" 0; set_hw wakeret 0
echo "the look at the devices takes three seconds: the menu does not wait for it"
start; set_hw slowdev bb8; ctl devices; sleep 2.6; a=$(date +%s%N); page; press "No device may wake the PC"; ctl display; b=$((($(date +%s%N) - a) / 1000000)); ok "$b ms" [ $b -lt 5500 ]; set_hw slowdev 0; quit
echo "a dock is gone when Phawx ON is uninstalled"
set_hw plugged 1; ini "[global]" "app.migrated=1" "sleep.fix=1"; start; is "off" "$(get_hw wake_4 1)" 0; set_hw plugged 0; quit; (cd "$APP" && exec setsid wine PhawxON.exe /uninstall >/dev/null 2>&1) & sleep 6; ctl box >"$HW/box.txt"; ok "it is named" grep -q "Xbox Controller" "$HW/box.txt"; ctl box ok >/dev/null; gone
