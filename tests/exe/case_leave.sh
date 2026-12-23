# 1.8.0 critique, 44, 81 and 82: a copy of another Windows user, the uninstall row, a restart into the BIOS
echo "another user's copy has this PC"
(setsid wine "$HW/ctl.exe" mutex 'Global\PhawxON.single' 14000 >/dev/null 2>&1 &); sleep 1.5
ini "[global]" "app.migrated=1" "power.boost=1"; (cd "$APP" && exec setsid wine PhawxON.exe >/dev/null 2>&1) & sleep 6; ctl box >"$HW/box.txt"; cat "$HW/box.txt"; shot other
ok "says so" grep -q "another Windows user" "$HW/box.txt"; is "nothing was changed" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2; ctl box ok >/dev/null; gone; is "copies" "$(apppid | wc -l)" 0
start; ok "at sign-in it waits" [ -n "$(apppid)" ]; sleep 8; is "until the other one has gone" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 1; quit
echo "restart into the BIOS"
start; settings "Exit Phawx"; ctl nav 1; sleep 0.3; shot nobios; is "not offered without UEFI" "$(ctl menu | grep -c "Restart into the BIOS")" 0; press "Exit Phawx"; gone; is "Exit is there" "$(apppid | wc -l) $(logged RESTART)" "0 0"
set_hw uefi 1; set_hw noexit 1; start; settings; press "Restart into the BIOS"; shot bios; is "nothing before the answer" "$(logged RESTART) $(get_hw fw_ind)" "0 "
ctl nav 3; ctl nav 4; sleep 0.8; shot refused; is "Windows refuses: the request is taken back" "$(logged RESTART) $(get_hw fw_ind)" "1 0"
set_hw noexit 0; set_hw fw_ind 4; ctl nav 4; sleep 0.6; ctl nav 3; ctl nav 4; sleep 2; is "asked for, and Windows restarts" "$(logged 'RESTART 2 ') $(get_hw fw_ind)" "2 5"
is "everything is back" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2; kill_app; factory
echo "uninstall"
echo "<Task/>" >"$HW/task.xml"; ini "[global]" "app.migrated=1" "power.boost=1"; start; settings "Uninstall Phawx ON"; shot row; ctl nav 4; sleep 0.6; shot ask
ok "nothing before the answer" [ -e "$HW/task.xml" ]; ctl nav 3; ctl nav 4; sleep 5; ctl box; shot done
ok "the startup task is gone" [ ! -e "$HW/task.xml" ]; is "boost mode" "$(get_hw pw_ac_${PLAN}_be337238c7 2)" 2
ok "the settings are still there" [ -s "$INI" ]; ctl box ok >/dev/null; gone; is "still running" "$(apppid | wc -l)" 0
