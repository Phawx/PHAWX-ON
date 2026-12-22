# 1.5.0 critique, L36: PhawxON.exe /uninstall puts back what a killed copy left and removes the task and registry keys
boost() { get_hw pw_ac_${PLAN}_be337238c7 2; }
key() { wine reg query 'HKCU\Software\PhawxON' >/dev/null 2>&1 && echo there || echo gone; }
ini "[global]" "app.migrated=1" "power.boost=1"
start; is "boost mode set" "$(boost)" 1; is "registry key" "$(key)" there; kill_app; echo "<Task/>" >"$HW/task.xml"
start /uninstall; ctl box; is "boost mode after /uninstall" "$(boost)" 2; ok "the startup task is gone" [ ! -e "$HW/task.xml" ]
is "registry key" "$(key)" gone; ctl box ok >/dev/null; sleep 1; is "still running" "$(apppid | wc -l)" 0; kill_app
echo "with a copy running"
start; is "boost mode set" "$(boost)" 1; start /uninstall; is "boost mode after /uninstall" "$(boost)" 2
is "registry key" "$(key)" gone; ctl box ok >/dev/null; sleep 1; is "still running" "$(apppid | wc -l)" 0
