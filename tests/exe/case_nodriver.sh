# 1.5.0 critique, 11: without PawnIO the Quick page says so, and it is noticed once it is there
intel || return 0
echo "without PawnIO"
P="$WINEPREFIX/drive_c/Program Files/PawnIO/PawnIOLib.dll"; mv "$P" "$P.off"
start; ctl hk 2; sleep 0.5; shot hotkey; ctl toggle; sleep 1; shot nodriver; for i in $(seq 12); do ctl nav 0; done; for i in 1 2 3 4; do ctl nav 1; done; ctl nav 4; sleep 0.7; shot plugins
mv "$P.off" "$P"; ctl nav 6; ctl nav 7; sleep 0.7; shot installed; for i in $(seq 12); do ctl nav 1; done; ctl nav 4; sleep 5; shot restarted
ctl hk 2; sleep 0.5; is "the restart row on the Plugins page brought it in" "$(pl1)" 16; quit
