# Helpers for the cases in tests/exe. A case runs in its own Wine prefix with the shipped
# exe, unchanged, on made-up hardware (fakes in this folder). "Hardware" is C:\hw\state.txt,
# every write to it is logged in C:\hw\log.txt. See README.md here.
FAILS=0; CHECKS=0
APP="$WINEPREFIX/drive_c/Program Files/PhawxON"; HW="$WINEPREFIX/drive_c/hw"; INI="$APP/phawx.ini"
ctl() { wine "$HW/ctl.exe" "$@" 2>/dev/null | tr -d '\r'; }
apppid() { for p in $(pgrep PhawxON.exe); do tr '\0' '\n' </proc/$p/environ 2>/dev/null | grep -qx "WINEPREFIX=$WINEPREFIX" && echo $p; done; }
kill_app() { for p in $(apppid); do kill -9 $p; done; sleep 0.5; }
factory() { rm -f "$HW/state.txt" "$HW/log.txt" "$INI"* "$APP/phawx.log"; }
# ini "[global]" "cpu.tdp=9000" ...
# The windows here are small ones, so a game's profile would be kept behind them: that has a case of its own (KEEP=1)
ini() { printf '%s\r\n' "$@" | { [ -n "$KEEP" ] && cat || sed 's/^\[global\]\r$/&\napp.keepprof=0\r/'; } >"$INI"; }
start() { (cd "$APP" && exec setsid wine PhawxON.exe ${1-/tray} >/dev/null 2>&1) & for i in $(seq 40); do [ -n "$(apppid)" ] && break; sleep 0.25; done; sleep 2.5; }
quit() { ctl quit; for i in $(seq 40); do [ -z "$(apppid)" ] && return 0; sleep 0.25; done; echo "  still running"; return 1; }
app() { (setsid wine "$WINEPREFIX/drive_c/games/$1.exe" "$1" >/dev/null 2>&1 &); sleep 1.5; }       # start game1 | game2 | browser
front() { ctl fg "$1"; ctl profile; sleep 0.7; }                                                 # bring it to the front
set_hw() { sed -i "/^$1 /d" "$HW/state.txt" 2>/dev/null; echo "$1 $2" >>"$HW/state.txt"; }       # set_hw onbat 1 (values are hex)
hw_val() { tr -d '\r' <"$HW/state.txt" 2>/dev/null | awk -v k="$1" '$1==k{print $2}' | tail -1; }
# a key that is not there is looked for twice: the fakes write the whole file anew for each change
get_hw() { local v; v=$(hw_val "$1"); [ -n "$v" ] || { sleep 0.05; v=$(hw_val "$1"); }; [ -n "$v" ] && echo $((16#$v)) || echo "${2-}"; }
pl1() { local v; v=$(get_hw msr_610); [ -z "$v" ] && echo 15 || echo $(((v & 0x7fff) / 8)); }
pl2() { local v; v=$(get_hw msr_610); [ -z "$v" ] && echo 25 || echo $((((v >> 32) & 0x7fff) / 8)); }
PLAN=381b4222
freqcap() { get_hw pw_ac_${PLAN}_75b0ae3f00 0; }      # MHz, 0 = none
CORES=$(lscpu -p=CORE,SOCKET | grep -v '#' | sort -u | wc -l)     # of the machine this runs on: 4, or 2 on some runners
coresmax() { get_hw pw_ac_${PLAN}_ea06203128 100; }   # %
coresmin() { get_hw pw_ac_${PLAN}_0cc5b64783 10; }
logged() { grep -c "$1" "$HW/log.txt" 2>/dev/null; }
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
