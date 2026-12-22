# 1.5.0 critique, 4 and 33 (low): Windows switches and Radeon settings go back, and what the journal is trusted with
stay_up
GB='HKCU\Software\Microsoft\GameBar'; DVR='HKCU\Software\Microsoft\Windows\CurrentVersion\GameDVR'
radeon; reg_set "$R" KMD_FRTEnabled 0; reg_set "$R" KMD_MaxFrameRateRequested 144
wine reg delete "$GB" /v AutoGameModeEnabled /f >/dev/null 2>&1; reg_set "$DVR" AppCaptureEnabled 1
echo "Windows switches"
ini "[global]" "app.migrated=1" "sys.gamemode=0" "sys.gamecapture=0"
start; is "Game Mode" "$(reg_get "$GB" AutoGameModeEnabled)" 0x0; is "Game Bar capture" "$(reg_get "$DVR" AppCaptureEnabled)" 0x0
quit; is "Game Mode after exit" "$(reg_get "$GB" AutoGameModeEnabled)" ""; is "Game Bar capture after exit" "$(reg_get "$DVR" AppCaptureEnabled)" 0x1
is "still saved" "$(cfg global sys.gamemode)" 0
start; kill_app; ini "[global]" "app.migrated=1"; start; is "Game Mode after a kill" "$(reg_get "$GB" AutoGameModeEnabled)" ""; quit; is "journal keys left" "$(journal)" 0
echo "Radeon settings of a game profile"
ini "[global]" "app.migrated=1" "app.profiles=1" "[game:game1.exe]" "radeon.chill=1" "radeon.frtc=1" "radeon.frtcfps=40"
start; app game1; app browser; front game1; is "Chill" "$(reg_get "$R" KMD_ChillEnabled)" 0x1; is "frame rate target" "$(reg_get "$R" KMD_MaxFrameRateRequested)" 0x28
front browser; is "Chill outside the game" "$(reg_get "$R" KMD_ChillEnabled)" ""; is "target off" "$(reg_get "$R" KMD_FRTEnabled)" 0x0; is "target" "$(reg_get "$R" KMD_MaxFrameRateRequested)" 0x90
front game1; quit; is "Chill after exit in the game" "$(reg_get "$R" KMD_ChillEnabled)" ""; is "target" "$(reg_get "$R" KMD_MaxFrameRateRequested)" 0x90; is "helper value" "$(reg_get "$R" KMD_FRTCInitialStatus)" ""
is "journal keys left" "$(journal)" 0
echo "a Radeon card tuned in Adrenalin: 600-2000 MHz, +10 %"
radeon card; card() { echo "$(get_hw adl_1 600)-$(get_hw adl_0 2000) $(get_hw adl_9 10)"; }
ini "[global]" "app.migrated=1" "amdgpu.maxclk=1500" "amdgpu.power=5"
start; is "set" "$(card)" "600-1500 5"; quit; is "after exit" "$(card)" "600-2000 10"
start; kill_app; is "ended" "$(card)" "600-1500 5"; ini "[global]" "app.migrated=1"; start; is "at the next start" "$(card)" "600-2000 10"; quit; is "journal keys left" "$(journal)" 0
echo "tuned anew after a kill"
ini "[global]" "app.migrated=1" "amdgpu.maxclk=1500"; start; kill_app; set_hw adl_0 708; set_hw adl_1 2bc; ini "[global]" "app.migrated=1"
start; is "the user's new tuning" "$(card)" "700-1800 10"; quit; is "after exit" "$(card)" "700-1800 10"; is "journal keys left" "$(journal)" 0
