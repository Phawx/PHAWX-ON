# 1.5.0 critique, 10 and 31: what a press on a slider, a fan curve and a list's arrow does
intel || return 0
curve() { cfg global dev.fancurve; }
B='HKLM\HARDWARE\DESCRIPTION\System\BIOS'; wine reg add "$B" /v SystemManufacturer /d GPD /f >/dev/null 2>&1; wine reg add "$B" /v SystemProductName /d G1617-01 /f >/dev/null 2>&1
echo "a slider"
C=20,25,35,45,65,85,100
ini "[global]" "app.migrated=1" "app.advanced=1" "app.started=1" "dev.fanmode=3" "dev.fancurve=$C" "power.boost=6"; start; ctl toggle; sleep 1
T="TDP (PL1)"
Y=$(at_y "$T" track); ctl mouse 250 $Y 252 $((Y-66)); sleep 0.8; is "a swipe that starts on the track" "$(pl1)" 15
Y=$(at_y "$T" track); ctl mouse 190 $Y; sleep 0.8; is "a tap on it" "$(pl1)" 19; ctl mouse 190 $Y 158 $((Y+2)); sleep 0.8; is "a drag along it" "$(pl1)" 16
echo "the arrow at the end of a list"; to_row "Boost mode"; Y=$(at_y "Boost mode")
ctl mouse 374 $Y; sleep 2.5; is "Boost mode stays on its last entry" "$(cfg global power.boost)" 6
ctl mouse 220 $Y; sleep 2.5; is "the one at its start" "$(cfg global power.boost)" 5
echo "a fan curve"      # Z: where its 0 % line is; 60 degrees is at x 217
ctl nav 7; ctl nav 7; ctl nav 7; to_row "Fan curve"; shot curve; Z=$(at_y "0%")
ctl mouse 240 $((Z-14)) 240 $((Z+20)); sleep 0.5; is "a swipe beside the points" "$(curve)" $C; to_row "Fan curve"; Z=$(at_y "0%")      # it scrolls
ctl mouse 240 $((Z-14)); sleep 0.5; is "a tap beside them" "$(curve)" $C
ctl mouse 217 $((Z-58)) 217 $((Z-13)); sleep 0.5; is "a point dragged down takes the lower ones along" "$(curve)" 10,10,10,10,65,85,100
ctl mouse 217 $((Z-13)) 217 $((Z-94)) 30 217 $((Z-13)); sleep 0.5; shot curve2; is "up and back in one drag" "$(curve)" 10,10,10,10,65,85,100
ctl mouse 240 $((Z-64)) 240 $((Z-64)) 800; sleep 0.5; is "holding the graph resets it" "$(curve)" ""; quit
