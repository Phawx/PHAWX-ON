# 1.5.0 critique, L36: PhawxON.exe /uninstall puts back what a killed copy left and removes the task and registry keys
boost() { get_hw pw_ac_${PLAN}_be337238c7 2; }
key() { for k in 'HKCU\Software\PhawxON' 'HKLM\Software\PhawxON' 'HKLM\Software\PhawxON.Boot'; do wine reg query "$k" >/dev/null 2>&1 && { echo there; return; }; done; echo gone; }
ini "[global]" "app.migrated=1" "power.boost=1" "display.res@PNL0001=1280x720"
start; is "screen mode set" "$(get_hw disp_w)" 1280; is "boost mode set" "$(boost)" 1; is "registry key" "$(key)" there; kill_app; echo "<Task/>" >"$HW/task.xml"
start /uninstall; ctl box; is "boost mode after /uninstall" "$(boost)" 2; is "screen mode" "$(get_hw disp_w)x$(get_hw disp_hz)" 1920x120; ok "the startup task is gone" [ ! -e "$HW/task.xml" ]
is "registry key" "$(key)" gone; ctl box ok >/dev/null; sleep 1; is "still running" "$(apppid | wc -l)" 0; kill_app
echo "with a copy running"
start; is "boost mode set" "$(boost)" 1; start /uninstall; is "boost mode after /uninstall" "$(boost)" 2
is "registry key" "$(key)" gone; ctl box ok >/dev/null; sleep 1; is "still running" "$(apppid | wc -l)" 0
