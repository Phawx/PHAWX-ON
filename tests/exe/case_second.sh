# 1.5.0 critique, L34: a second start says why nothing happens when the first copy does not answer
second() { (cd "$APP" && exec setsid wine PhawxON.exe >/dev/null 2>&1) & }
mkdir -p "$APP/plugins/hang"; cp "$WINEPREFIX/drive_c/fakes/plug.dll" "$APP/plugins/hang/hang.dll"
ini "[global]" "app.migrated=1" "[plugins]" "hang=1"
launch; second; sleep 14; ctl box; ctl box >"$HW/box.txt"; shot box
ok "names the plugin" grep -q "stuck in the plugin hang" "$HW/box.txt"; ctl box ok >/dev/null; kill_app
start; is "the plugin is off at the next start" "$(cfg plugins hang)" 0
second; sleep 3; shot menu; is "copies while one answers" "$(apppid | wc -l)" 1; is "no message" "$(ctl box)" ""
echo "started again while the first one is closing"
ctl quit; second; sleep 4; is "copies" "$(apppid | wc -l)" 1; quit
