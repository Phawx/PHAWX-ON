# every driver, service and program can be blocked; what a script left there is found and taken out, and comes back
stay_up; handheld
ov() { reg_get "$OVR\\$1" "$2"; }
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep ${1-1.5}; }
wine sc create HandheldSvc binPath= '"C:\fakes\svc.exe" -x' >/dev/null 2>&1; wine sc start HandheldSvc >/dev/null 2>&1
ini "[global]" "app.migrated=1"; app game1; start; page; to_row More; shot more
echo "sound"
ctl nav 3; sleep 1.2; shot audio; ctl nav 1; ctl nav 2; sleep 0.4; is "asks" "$(ov Driver 'AMD High Definition Audio Device')" ""; ctl nav 3; ctl nav 4; sleep 1.5; is "blocked" "$(ov Driver 'AMD High Definition Audio Device')" 0x3
echo "the other groups"
ctl nav 0; for g in network bluetooth input other services programs; do ctl nav 3; sleep 1.2; shot $g; [ $g = services ] && { ctl nav 1; ctl nav 2; sleep 0.4; ctl nav 3; ctl nav 4; sleep 1.2; is "a service" "$(ov Service HandheldSvc)" 0x3; ctl nav 0; }; done
ctl nav 1; ctl nav 2; sleep 1.2; shot program; is "a program" "$(ov Process game1.exe)" 0x3; is "written down" "$(cfg sleep req.2)" "10game1.exe"; ctl nav 3; sleep 1.2; is "allowed again" "$(ov Process game1.exe)" ""
quit; is "after exit" "$(ov Driver 'AMD High Definition Audio Device')" ""; is "journal keys left" "$(journal)" 0
ini "[global]" "app.migrated=1"
echo "a script's entries"
{ echo 'Windows Registry Editor Version 5.00'; echo; for t in Driver Service Process; do echo "[HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Power\\PowerRequestOverride\\$t]"
  for i in $(seq 70); do case $t in Driver) echo "\"PCI\\\\VEN_8086&DEV_A$i\\\\3&1&0\"=dword:00000002";; Service) echo "\"Service$i\"=dword:00000002";; *) echo "\"program$i.exe\"=dword:00000008";; esac; done; echo; done; } >"$HW/junk.reg"
wine reg import 'C:\hw\junk.reg' >/dev/null 2>&1; reg_set "$OVR\\Process" wmplayer.exe 3; set_hw lidtask 1
count() { wine reg query "$OVR" /s 2>/dev/null | grep -c REG_DWORD; }
is "in the registry" "$(count)" 211; start; page; shot junk; ctl nav 1; ctl nav 4; sleep 0.5; shot askjunk; is "asks" "$(count)" 211; ctl nav 3; ctl nav 4; sleep 1.5; shot clean; is "one was the user's own" "$(count)" 1; is "the script's task" "$(get_hw lidtask)" 0
quit; is "stays after exit" "$(count)" 1; start; page; ctl nav 1; ctl hold 700; sleep 1.5; is "held: back" "$(count) $(ov Service Service7) $(ov Process program7.exe)" "211 0x2 0x8"; is "the task too" "$(get_hw lidtask)" 1; quit; is "journal keys left" "$(journal)" 0
echo "one entry of the user's own that looks like a script's, and the task alone"
wine reg delete "$OVR" /f >/dev/null 2>&1; reg_set "$OVR\\Service" MyBackup 2; ini "[global]" "app.migrated=1"; start; page; to_row MyBackup; press "Clean up a script's entries"; ctl nav 3; ctl nav 4; sleep 1.5; shot task
is "the task is off" "$(get_hw lidtask)" 0; is "the user's entry stays" "$(ov Service MyBackup)" 0x2; quit
(cd "$APP" && exec setsid wine PhawxON.exe /uninstall >/dev/null 2>&1) & sleep 6; ctl box ok >/dev/null; gone; is "uninstall turns it on again" "$(get_hw lidtask)" 1
