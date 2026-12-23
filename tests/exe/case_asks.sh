# who keeps the PC awake: seen, blocked, allowed again, given back
stay_up; handheld
ov() { reg_get "$OVR\\$1" "$2"; }
page() { ctl toggle; sleep 1; for i in 1 2 3 4; do ctl nav 7; done; sleep ${1-1.5}; }
printf 'P 1 Program Files (x86)\\Steam\\steamwebhelper.exe\nD 2 Realtek High Definition Audio\nS 2 wuauserv\n' >"$HW/req.txt"
set_hw onbat 1; ini "[global]" "app.migrated=1"; start; page; to_row steamwebhelper.exe; shot asks
is "remembered by name" "$(cfg sleep ask.0 | sed 's/|[0-9]*|0|/|/')" "1|1|steamwebhelper.exe"
echo "a program is blocked at once, a driver after a question"
ctl nav 2; sleep 1.5; is "program" "$(ov Process steamwebhelper.exe)" 0x3; is "by Windows' own tool" "$(logged 'POWERCFG /requestsoverride process steamwebhelper.exe display system')" 1; is "written down" "$(cfg sleep req.0)" "10steamwebhelper.exe"
ctl nav 1; ctl nav 2; sleep 0.5; shot question; is "asks" "$(ov Driver 'Realtek High Definition Audio')" ""; ctl nav 3; ctl nav 4; sleep 5; is "driver" "$(ov Driver 'Realtek High Definition Audio')" 0x3; shot blocked
echo "exit, start, end"
quit; is "after exit" "$(ov Process steamwebhelper.exe)$(ov Driver 'Realtek High Definition Audio')" ""; is "journal keys left" "$(journal)" 0
start; sleep 1; is "blocked again" "$(ov Process steamwebhelper.exe)" 0x3; kill_app; ini "[global]" "app.migrated=1"; start; sleep 1; is "ended, and no choice any more" "$(ov Process steamwebhelper.exe)" ""; quit
echo "Windows does not take it, or takes it and goes on listening"
set_hw overno 1; start; page; to_row steamwebhelper.exe; ctl nav 2; sleep 5; shot refused; is "nothing there" "$(ov Process steamwebhelper.exe)" ""; quit; set_hw overno 0
set_hw deaf 1; start; sleep 1; page 5; to_row steamwebhelper.exe; sleep 0.5; shot deaf; quit; set_hw deaf 0
echo "blocked by somebody else: allowed while Phawx ON runs, then as it was"
reg_set "$OVR\\Process" steamwebhelper.exe 3; ini "[global]" "app.migrated=1"; start; page; to_row steamwebhelper.exe; shot others; ctl nav 3; sleep 1.5; is "allowed" "$(ov Process steamwebhelper.exe)" ""; quit; is "as it was" "$(ov Process steamwebhelper.exe)" 0x3; is "journal keys left" "$(journal)" 0
echo "the kernel's list is not one we know: powercfg is asked"
set_hw noreq 1; ini "[global]" "app.migrated=1"; start; page 2.5; to_row steamwebhelper.exe; shot words; ctl toggle; sleep 1; n=$(logged 'POWERCFG /requests$'); ok "asked, every ten seconds" [ $n = 1 -o $n = 2 ]; sleep 12; is "not while the page is closed" "$(logged 'POWERCFG /requests$')" $n; quit
