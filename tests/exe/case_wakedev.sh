# which devices may wake the PC: all or none, and each by itself. 1.8.0 critique, 45: one that comes later or takes the right back
stay_up; handheld
w() { get_hw wake_$1 "$([ $1 -lt 2 -o $1 = 4 ] && echo 1 || echo 0)"; }
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep 1.5; }
echo "none"
ini "[global]" "app.migrated=1" "power.nowake=1"; start; is "keyboard, network card" "$(w 0) $(w 1)" "0 0"
echo "a driver takes the right back; a controller is plugged in"
set_hw wake_0 1; set_hw plugged 1; ctl devices; sleep 3.5; is "keyboard" "$(w 0)" 0; is "controller" "$(w 4)" 0
set_hw wake_1 1; ctl suspend; ctl wake; sleep 1.5; is "also at waking up" "$(w 1)" 0
quit; is "all back at the end" "$(w 0) $(w 1) $(w 4)" "1 1 1"; is "the others not" "$(w 2) $(w 3)" "0 0"; is "journal keys left" "$(journal)" 0
echo "a driver that does not let go"
set_hw wake_1 2; start; page; to_row "Realtek 2.5GbE"; shot stuck; is "keyboard" "$(w 0)" 0; quit; is "back" "$(w 0)" 1; set_hw wake_1 1
echo "one of them may"
start; page; to_row "HID Keyboard Device"; ctl nav 3; sleep 1.5; shot allowed; is "keyboard" "$(w 0) $(w 1)" "1 0"; is "written down" "$(cfg sleep dev.0)" '1|HID\VID_0B05|HID Keyboard Device'
quit; is "back" "$(w 0) $(w 1)" "1 1"; start; is "the next start knows" "$(w 0) $(w 1) $(w 4)" "1 0 0"; kill_app; ini "[global]" "app.migrated=1"; start; is "ended" "$(w 0) $(w 1) $(w 4)" "1 1 1"; quit
echo "only one of them not, and one that never could"
ini "[global]" "app.migrated=1" "[sleep]" 'dev.0=0|PCI\VEN_10EC|Realtek 2.5GbE' 'dev.1=1|HID\VID_046D|Mouse'; start; is "network card" "$(w 1)" 0; is "keyboard" "$(w 0)" 1; is "mouse" "$(w 3)" 1
kill_app; start; quit; is "as it was" "$(w 0) $(w 1) $(w 3)" "1 1 0"; is "journal keys left" "$(journal)" 0
echo "a new driver gave it another name"
ini "[global]" "app.migrated=1" "[sleep]" 'dev.0=0|PCI\VEN_10EC|Realtek Gaming 2.5GbE'; start; ctl devices; sleep 3.5; is "network card" "$(w 1)" 0; is "written down" "$(cfg sleep dev.0)" '0|PCI\VEN_10EC|Realtek 2.5GbE'; quit; is "as it was" "$(w 1)" 1
echo "the keyboard woke it, then it is blocked: only a sleep after that says that blocking was not enough"
ini "[global]" "app.migrated=1"; nap 1 60 45000 44900 false 31 95 true; start; page; press "No device may wake the PC"; sleep 2; to_row "HID Keyboard Device"
said() { ctl menu | grep -c "one like it woke"; }; is "blocked" "$(w 0)" 0; is "not blamed" "$(said)" 0; ctl toggle; sleep 6
rm "$HW/events.xml"; nap 0 1 45000 44900 false 31 95 true; sed -i "s/'DurationInUs'>60000000/'DurationInUs'>3000000/" "$HW/events.xml"; page; to_row "HID Keyboard Device"; is "blamed" "$(said)" 1; quit
