# Helpers for the cases in tests/exe. A case runs in its own Wine prefix with the shipped
# exe, unchanged, on made-up hardware (fakes in this folder). "Hardware" is C:\hw\state.txt,
# every write to it is logged in C:\hw\log.txt. See README.md here.
FAILS=0; CHECKS=0
APP="$WINEPREFIX/drive_c/Program Files/PhawxON"; HW="$WINEPREFIX/drive_c/hw"; INI="$APP/phawx.ini"
ctl() { wine "$HW/ctl.exe" "$@" 2>/dev/null | tr -d '\r'; }
apppid() { for p in $(pgrep PhawxON.exe); do { tr '\0' '\n' </proc/$p/environ; } 2>/dev/null | grep -qx "WINEPREFIX=$WINEPREFIX" && echo $p; done; }
kill_app() { for p in $(apppid); do kill -9 $p; done; sleep 0.5; }
factory() { rm -f "$HW/state.txt" "$HW/log.txt" "$INI"* "$APP/phawx.log"; }
# ini "[global]" "cpu.tdp=9000" ...
# The windows here are small ones, so a game's profile would be kept behind them: that has a case of its own (KEEP=1)
ini() { printf '%s\r\n' "$@" | { [ -n "$KEEP" ] && cat || sed 's/^\[global\]\r$/&\napp.keepprof=0\r/'; } >"$INI"; }
launch() { (cd "$APP" && exec setsid wine PhawxON.exe ${1-/tray} >/dev/null 2>&1) & for i in $(seq 40); do [ -n "$(apppid)" ] && break; sleep 0.25; done; sleep 2.5; }      # and no more: where the start is meant to hang or to crash
start() { launch "$@"; up; }
# On a machine that has just been set up the first start can take much longer. One that does not come at all is a failure, with what it wrote
up() {
    local i; for i in $(seq 30); do wine "$HW/ctl.exe" up >/dev/null 2>&1 && { [ $i = 1 ] || sleep 1; return 0; }; sleep 1; done
    FAILS=$((FAILS + 1)); echo "  FAIL it does not start (process '$(apppid)')"; tail -n 20 "$APP/phawx.log" 2>/dev/null
}
quit() { ctl quit; for i in $(seq 40); do [ -z "$(apppid)" ] && return 0; sleep 0.25; done; echo "  still running"; return 1; }
app() { (setsid wine "$WINEPREFIX/drive_c/games/$1.exe" "$1" >/dev/null 2>&1 &); sleep 1.5; }       # start game1 | game2 | browser
settings() { ctl toggle; sleep 1; ctl nav 6; sleep 0.3; [ -z "$1" ] || to_row "$1"; }                # the menu's Settings page, and a row there
to_row() { local e; e=$(ctl row "$1"); [ -z "$e" ] || { FAILS=$((FAILS + 1)); echo "  FAIL $e"; }; sleep 0.2; }     # select the row of that name on the page shown
press() { to_row "$1"; ctl nav 4; sleep 0.8; }                                                   # ... and A on it
at_y() { local p; p=$(ctl at "$@"); echo ${p#* }; }                                              # how far down a text of the menu is, or with "track" the slider under it
front() { ctl fg "$1"; ctl profile; sleep 0.7; }                                                 # bring it to the front
# set_hw onbat 1 (values are hex, - forgets it), or more at once. The fakes write the whole file anew, so while the app runs it takes their lock
set_hw() {
    if [ -n "$(apppid)" ]; then ctl set "$@"; return; fi
    while [ $# -gt 1 ]; do sed -i "/^$1 /d" "$HW/state.txt" 2>/dev/null; [ "$2" = - ] || echo "$1 $2" >>"$HW/state.txt"; shift 2; done
}
hw_val() { tr -d '\r' 2>/dev/null <"$HW/state.txt" | awk -v k="$1" '$1==k{print $2}' | tail -1; }
# a key that is not there is looked for twice: the fakes write the whole file anew for each change
get_hw() { local v; v=$(hw_val "$1"); [ -n "$v" ] || { sleep 0.05; v=$(hw_val "$1"); }; [ -n "$v" ] && echo $((16#$v)) || echo "${2-}"; }
pl1() { local v; v=$(get_hw msr_610); [ -z "$v" ] && echo 15 || echo $(((v & 0x7fff) / 8)); }
pl2() { local v; v=$(get_hw msr_610); [ -z "$v" ] && echo 25 || echo $((((v >> 32) & 0x7fff) / 8)); }
PLAN=381b4222
freqcap() { get_hw pw_ac_${PLAN}_75b0ae3f00 0; }      # MHz, 0 = none
CORES=$(lscpu -p=CORE,SOCKET | grep -v '#' | sort -u | wc -l)     # of the machine this runs on: 4, or 2 on some runners
coresmax() { get_hw pw_ac_${PLAN}_ea06203128 100; }   # %
coresmin() { get_hw pw_ac_${PLAN}_0cc5b64783 10; }
logged() { tr -d '\r' 2>/dev/null <"$HW/log.txt" | grep -c "$1"; }
# phawx.ini as plain text: it is UTF-16 once the app has run
initext() { if [ "$(head -c2 "$INI" | od -An -tx1 | tr -d ' ')" = fffe ]; then iconv -f UTF-16 -t UTF-8 "$INI"; else cat "$INI"; fi; }
cfg() { initext | awk -v s="[$1]" -v k="$2" -F= '{sub(/\r$/,"")} $0==s{f=1;next} /^\[/{f=0} f&&$1==k{print $2}'; }
is() { CHECKS=$((CHECKS + 1)); if [ "$2" = "$3" ]; then echo "  ok   $1 ($2)"; else FAILS=$((FAILS + 1)); echo "  FAIL $1: is $2, should be $3"; fi; }
ok() { CHECKS=$((CHECKS + 1)); local n="$1"; shift; if "$@"; then echo "  ok   $n"; else FAILS=$((FAILS + 1)); echo "  FAIL $n"; fi; }
shot() { import -window root "${SHOTS:-$HW}/$CASE-$1.png" 2>/dev/null; }
intel() { grep -qi genuineintel /proc/cpuinfo; }
stay_up() { wineserver -p; sleep 0.3; }   # one Windows session for the whole case: volatile registry keys live as long
intelgpu() { cp "$WINEPREFIX/drive_c/fakes/ControlLib.dll" "$WINEPREFIX/drive_c/windows/system32/"; }   # an Intel GPU whose driver has IGCL
nvidia() { cp "$WINEPREFIX/drive_c/fakes/nvml.dll" "$WINEPREFIX/drive_c/windows/system32/"; }   # an NVIDIA card in this machine
radeon() {   # a Radeon driver's key ($R) and, with "card", a graphics card
    R='HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0007'
    wine reg add "$R" /v MatchingDeviceId /d 'PCI\VEN_1002&DEV_15BF' /f >/dev/null 2>&1
    [ "$1" = card ] && cp "$WINEPREFIX/drive_c/fakes/atiadlxx.dll" "$WINEPREFIX/drive_c/windows/system32/"
}
gpd() { stay_up; for k in "SystemManufacturer GPD" "SystemProductName ${1-G1617-01}"; do wine reg add 'HKLM\HARDWARE\DESCRIPTION\System\BIOS' /v ${k% *} /d ${k#* } /f >/dev/null 2>&1; done; }   # a GPD Win Mini, or gpd G1618-05
reboot() { kill_app; wineserver -k; sleep 1; }   # Windows restarts: volatile registry keys are gone, the hardware keeps what it has
reg_get() { wine reg query "$1" /v "$2" 2>/dev/null | tr -d '\r' | awk 'NF>=3 && /REG_/{print $NF}'; }   # reg_get 'HKLM\...' name, empty if not there
reg_set() { wine reg add "$1" /v "$2" /t REG_DWORD /d "$3" /f >/dev/null 2>&1; }
journal() { { wine reg query 'HKLM\Software\PhawxON'; wine reg query 'HKLM\Software\PhawxON.Boot'; } 2>/dev/null | grep -c HKEY; }   # journal keys left
reset_page() { for i in $(seq ${1:-14}); do ctl hold 700; sleep 0.1; ctl nav 1; done; }   # hold-to-reset on every row of the page shown
gone() { for i in $(seq 60); do [ -z "$(apppid)" ] && return 0; sleep 0.25; done; return 1; }   # wait until it has ended
# the sleep page: nap <hours ago it ended> <minutes> <mWh before> <mWh after> <plugged in> <reason> <deepest state, %> <network off>: the
# events of one sleep into Windows' log; the newest first, so call it in that order
nap() {
    local end=$(($(date +%s) - $1 * 3600)) us=$(($2 * 60000000)) k="<Provider Name='Microsoft-Windows-Kernel-Power' Guid='{331c3b3a}'/>"
    local at="<TimeCreated SystemTime='$(date -u -d @$end +%FT%T).1234567Z'/>" from="<TimeCreated SystemTime='$(date -u -d @$((end - $2 * 60)) +%FT%T).1234567Z'/>"
    { echo "<Event><System>$k<EventID>507</EventID><Version>12</Version>$at</System><EventData><Data Name='EnergyDrain'>1</Data><Data Name='DripsResidencyInUs'>$((us / 100 * $7))</Data><Data Name='DurationInUs'>$us</Data><Data Name='Reason'>$6</Data><Data Name='PowerStateAc'>$5</Data><Data Name='HwDripsResidencyInUs'>0</Data><Data Name='DisconnectedStandby'>$8</Data><Data Name='BatteryRemainingCapacityOnExit'>$4</Data><Data Name='BatteryFullChargeCapacityOnExit'>50000</Data></EventData></Event>"
      echo "<Event><System>$k<EventID>506</EventID><Version>3</Version>$from</System><EventData><Data Name='Reason'>12</Data><Data Name='BatteryRemainingCapacityOnEnter'>$3</Data><Data Name='BatteryFullChargeCapacityOnEnter'>50000</Data></EventData></Event>"; } >>"$HW/events.xml"
}
dev() { local k="HKLM\\SYSTEM\\CurrentControlSet\\Enum\\$2"; wine reg add "$k" /v ClassGUID /d "$1" /f >/dev/null 2>&1; wine reg add "$k" /v DeviceDesc /d "$3" /f >/dev/null 2>&1
    wine reg add "$k" /v HardwareID /t REG_MULTI_SZ /d "${4-${2%\\*}}" /f >/dev/null 2>&1; [ -z "$5" ] || wine reg add "$k" /v Driver /d "$5" /f >/dev/null 2>&1; }   # dev <class> <id> <description> [hardware id] [driver key]
handheld() {   # the devices of one, as Windows lists them
    dev '{4d36e96b-e325-11ce-bfc1-08002be10318}' 'HID\VID_0B05\1' 'HID Keyboard Device'; dev '{4d36e96f-e325-11ce-bfc1-08002be10318}' 'HID\VID_046D\1' 'Mouse'
    dev '{36fc9e60-c465-11cf-8056-444553540000}' 'USB\ROOT_HUB30\1' 'USB Root Hub'; dev '{4d36e96c-e325-11ce-bfc1-08002be10318}' 'HDAUDIO\FUNC_01\1' 'Realtek High Definition Audio'
    dev '{4d36e96c-e325-11ce-bfc1-08002be10318}' 'HDAUDIO\FUNC_02\1' 'AMD High Definition Audio Device'; dev '{4d36e972-e325-11ce-bfc1-08002be10318}' 'PCI\VEN_10EC\1' 'Realtek 2.5GbE' 'PCI\VEN_10EC' '{4d36e972-e325-11ce-bfc1-08002be10318}\0001'
    dev '{4d36e972-e325-11ce-bfc1-08002be10318}' 'PCI\VEN_14C3\1' 'AMD RZ616 Wi-Fi 6E 160MHz' 'PCI\VEN_14C3' '{4d36e972-e325-11ce-bfc1-08002be10318}\0002'
    dev '{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}' 'USB\VID_0E8D\1' 'MediaTek Bluetooth Adapter'
}
OVR='HKLM\SYSTEM\CurrentControlSet\Control\Power\PowerRequestOverride'
