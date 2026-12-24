# 1.5.0 critique, 16: a plugin whose thread outlives it does not take Phawx ON down, and one that crashes where no
# code is gets the blame, with the hardware put back
intel || return 0
plug() {
    factory; mkdir -p "$APP/plugins/$1"; cp "$WINEPREFIX/drive_c/fakes/plug.dll" "$APP/plugins/$1/$1.dll"
    ini "[global]" "app.migrated=1" "cpu.tdp=21000" "[plugins]" "$1=1"; launch
}
off() { kill_app; start; is "$1 is off at the next start" "$(cfg plugins $1)" 0; quit; }
echo "init fails with a thread still running"
plug late; sleep 3; is "the thread came back" "$(logged 'back in the DLL')" 1; is "TDP still set" "$(pl1)" 21; quit; kill_app
echo "a thread of the plugin ends up nowhere"
plug lost; sleep 3; is "TDP after the crash" "$(pl1)" 15; off lost
echo "the same on one of Windows' threads while the plugin starts"
plug early; sleep 1; off early
echo "a slider whose range comes later gets its saved value then"
factory; mkdir -p "$APP/plugins/range"; cp "$WINEPREFIX/drive_c/fakes/plug.dll" "$APP/plugins/range/range.dll"; ini "[global]" "app.migrated=1" "range.lvl=40" "[plugins]" "range=1"
start; sleep 2.5; is "set" "$(logged 'level 40')" 1; quit; is "and kept" "$(cfg global range.lvl)" 40
echo "one that AutoTDP has gets it once AutoTDP stops, not while it runs"
factory; mkdir -p "$APP/plugins/owned"; cp "$WINEPREFIX/drive_c/fakes/plug.dll" "$APP/plugins/owned/owned.dll"; ini "[global]" "app.migrated=1" "auto.on=1" "owned.lvl=40" "[plugins]" "owned=1"
start; sleep 2.5; is "AutoTDP runs" "$(grep -c 'autotdp: started' "$APP/phawx.log")" 1; is "not set yet" "$(logged 'level 40')" 0
ctl hk 10; sleep 1; is "AutoTDP is off" "$(grep -c 'autotdp: stopped' "$APP/phawx.log")" 1; is "set now" "$(logged 'level 40')" 1; quit
