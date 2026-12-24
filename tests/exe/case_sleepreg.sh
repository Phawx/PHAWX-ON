# the report, and what stays set in Windows: Wi-Fi's wake values, the network by force, a value that scripts turn off
stay_up; handheld
P='HKLM\SYSTEM\CurrentControlSet\Control\Power'; NIC='HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0002'
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep ${1-1.5}; }
reg_set "$NIC" '*MediaType' 16; wine reg add "$NIC" /v '*WakeOnPattern' /d 1 /f >/dev/null 2>&1; wine reg add "$NIC" /v '*WakeOnMagicPacket' /d 1 /f >/dev/null 2>&1; wine reg add "$NIC" /v '*PMARPOffload' /d 1 /f >/dev/null 2>&1
reg_set "$P\\ModernSleep" EnabledActions 0
v() { reg_get "$NIC" "$1"; }
nap 3 432 45000 40500 false 32 94 false
ini "[global]" "app.migrated=1"; start; page; shot top
echo "a script turned Windows' own help off"
to_row "Let Windows act against drain"; ctl nav 3; sleep 0.8; is "the value is gone" "$(reg_get "$P\\ModernSleep" EnabledActions)" ""
echo "the report"
press "Windows' sleep report"; sleep 1.7; is "made" "$(logged 'POWERCFG /sleepstudy /duration 7 /output')" 1; ok "in Phawx ON's folder" [ -s "$APP/sleep-report.html" ]; shot report
set_hw nostudy 1; ctl nav 4; sleep 2; shot noreport; ok "an old one is not shown again" [ ! -e "$APP/sleep-report.html" ]
echo "Wi-Fi, whoever made it"
to_row "Wi-Fi does not wake the PC"; shot wifi; ctl nav 4; sleep 0.4; shot askwifi; is "asks" "$(v '*WakeOnPattern')" 1; ctl nav 3; ctl nav 4; sleep 2; is "off" "$(v '*WakeOnPattern') $(v '*WakeOnMagicPacket')" "0 0"; is "the offload stays" "$(v '*PMARPOffload')" 1; is "a value the driver does not have" "$(v '*ModernStandbyWoLMagicPacket')" ""
quit; is "stays after exit" "$(v '*WakeOnPattern')" 0
echo "the network stayed on although it is set to off"
ini "[global]" "app.migrated=1" "power.sleepnet=0" "[sleep]" "netoff=100"; start; page; to_row "Force the network off asleep"; shot netforce; ctl nav 4; sleep 0.4; ctl nav 3; ctl nav 4; sleep 0.8; is "by force" "$(reg_get "$P" EnforceDisconnectedStandby)" 0x1; quit; is "stays after exit" "$(reg_get "$P" EnforceDisconnectedStandby)" 0x1; ini "[global]" "app.migrated=1"
echo "uninstall puts all of it back"
(cd "$APP" && exec setsid wine PhawxON.exe /uninstall >/dev/null 2>&1) & sleep 7; ctl box ok >/dev/null; gone
is "Wi-Fi" "$(v '*WakeOnPattern') $(v '*WakeOnMagicPacket')" "1 1"; is "the force" "$(reg_get "$P" EnforceDisconnectedStandby)" ""; is "the script's value" "$(reg_get "$P\\ModernSleep" EnabledActions)" 0x0; is "journal keys left" "$(journal)" 0
echo "a script had forced the network off: there is a row for it"
reg_set "$P" EnforceDisconnectedStandby 1; ini "[global]" "app.migrated=1"; start; page; to_row "Force the network off asleep"; shot byscript; ctl nav 2; sleep 0.8; is "off" "$(reg_get "$P" EnforceDisconnectedStandby)" ""; ctl hold 700; sleep 0.6; is "held: as it was" "$(reg_get "$P" EnforceDisconnectedStandby)" 0x1; quit
