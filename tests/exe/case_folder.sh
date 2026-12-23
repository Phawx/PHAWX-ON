# 1.5.0 critique, 14 and 15: what runs elevated comes from files that only administrators can change
USER_OWNS='O:S-1-5-21-1-2-3-1001D:AI(A;ID;FA;;;SY)(A;ID;FA;;;BA)(A;ID;0x1200a9;;;BU)'; SD="$HW/sd.txt"
AWAY="$WINEPREFIX/drive_c/away"; mkdir -p "$AWAY"
PLUG="$WINEPREFIX/drive_c/fakes/plug.dll"; mkdir -p "$APP/plugins/good"; cp "$PLUG" "$APP/plugins/good/good.dll"
settings="[global] app.migrated=1 [plugins] good=1"
inits() { logged "PLUGIN init good"; }
echo "installed as the README says"
ini $settings; start; is "plugin started" "$(inits)" 1; ctl toggle; sleep 0.7; ctl nav 6; shot safe; quit
echo "the folder was moved in from Downloads: it still belongs to the user"
factory; ini $settings; echo "PhawxON $USER_OWNS" >"$SD"
start /open; shot first; quit; start; shot toast; is "plugin started" "$(inits)" 0; ctl toggle; sleep 0.7; ctl nav 6; sleep 0.2; ctl nav 1; shot moved; ctl nav 4; sleep 0.5; shot refused
ok "no startup task" [ ! -e "$HW/task.xml" ]; ctl nav 6; sleep 0.5; shot plugins; quit
echo "Make this folder safe"
factory; ini $settings; echo "PhawxON $USER_OWNS" >"$SD"; mkdir -p "$AWAY/outside"; ln -s "$AWAY/outside" "$APP/link"; stay_up
start; ctl toggle; sleep 0.7; ctl nav 6; sleep 0.2; ctl nav 1; ctl nav 1; sleep 0.3; shot row; ctl nav 4; sleep 0.5; shot ask
is "nothing before the answer" "$(logged SECURE)" 0; ctl nav 3; ctl nav 4; sleep 5
is "the folder and what is in it" "$(logged 'SECURE .*\\\(PhawxON\|PhawxON.exe\|plugins\|good\|good.dll\) si=20000005 aces=0')" 5
is "nothing through a link" "$(logged 'SECURE .*\(link\|outside\)')" 0; is "plugin started" "$(inits)" 1; shot done; quit; rm "$APP/link"
echo "only the plugins folder was moved in"
factory; ini $settings; echo "plugins $USER_OWNS" >"$SD"; start; is "plugin started" "$(inits)" 0
ctl toggle; sleep 0.7; ctl nav 6; sleep 0.2; ctl nav 1; ctl nav 1; sleep 0.3; ctl nav 4; sleep 0.5; ctl nav 3; ctl nav 4; sleep 5; is "after Make this folder safe" "$(inits)" 1; quit
echo "only a DLL beside the plugin's was moved in"
factory; ini $settings; cp "$PLUG" "$APP/plugins/good/helper.dll"; echo "helper.dll $USER_OWNS" >"$SD"
start; is "plugin started" "$(inits)" 0; ctl toggle; sleep 0.7; ctl nav 6; ctl nav 6; sleep 0.5; shot helper; quit
echo "the plugins folder is a link"
factory; ini $settings; mv "$SD" "$APP/plugins/good/helper.dll" "$AWAY/"; mv "$APP/plugins" "$AWAY/"; ln -s "$AWAY/plugins" "$APP/plugins"
start; is "plugin started" "$(inits)" 0; quit
echo "a PawnIOLib.dll next to the exe, PawnIO not installed"
factory; mv "$WINEPREFIX/drive_c/Program Files/PawnIO/PawnIOLib.dll" "$AWAY/"; cp "$PLUG" "$APP/PawnIOLib.dll"
start; is "it was loaded" "$(logged 'DLL loaded.*PawnIOLib.dll')" 0; quit
