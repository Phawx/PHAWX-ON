# 1.5.0 critique, 23, L23, L24, L25, L27, L29 and L41: the settings file, and what is said once
intel || return 0
export LC_ALL=C.UTF-8
sets() { grep -c "INI" "$HW/log.txt"; }
writes() { sed -n 's/calls \([0-9]*\) .*/\1/p' "$HW/ini.txt" 2>/dev/null || echo 0; }
G="$WINEPREFIX/drive_c/games"; cp "$G/game1.exe" "$G/ゲーム.exe"
echo "the settings file"
printf '[global]\r\napp.migrated=1\r\napp.profiles=1\r\ncpu.tdp=14000\r\ninput.combo=768\r\n; by hand\r\n[game:Pok\xe9mon.exe]\r\ncpu.tdp=8000\r\n' >"$INI"
start; is "an older file is converted" "$(head -c2 "$INI" | od -An -tx1 | tr -d ' ')" fffe; is "with its values" "$(cfg global cpu.tdp)" 14000
ok "nothing of the conversion is left" [ ! -e "$INI.new" ]
n=$(writes); ctl hk 3; sleep 2.6; is "one changed value, one write" "$(($(writes) - n))" 1; is "and the comment stays" "$(initext | grep -c 'by hand')" 1
echo "a game with a Japanese name"
(setsid wine "$G/ゲーム.exe" jp >/dev/null 2>&1 &); app browser; front jp; ctl hk 3; sleep 0.3; is "set up" "$(pl1)" 12
ctl toggle; sleep 1; ctl nav 6; for i in 1 2 3 4 5 6 7; do ctl nav 1; done; ctl nav 4; sleep 0.7; is "saved under its name" "$(cfg 'game:ゲーム.exe' cpu.tdp)" 12000
echo "a combo of your own goes back to the default"
for i in $(seq 9); do ctl nav 0; done; sleep 0.3; shot combo; ctl hold 800; sleep 0.5; is "hold X on its row" "$(cfg global input.combo)" 0; ctl toggle; sleep 0.5
front browser; is "outside the game" "$(pl1)" 13; front jp; is "in it" "$(pl1)" 12; sleep 2.5; n=$(writes); quit; is "nothing to write at exit" "$(writes)" "$n"; factory
{ printf '\xfe\xff'; printf '[global]\r\napp.migrated=1\r\ncpu.tdp=14000\r\n' | iconv -t UTF-16BE; } >"$INI"; start; is "a UTF-16 big-endian file" "$(pl1) $(head -c2 "$INI" | od -An -tx1 | tr -d ' ')" "14 fffe"; quit; factory
echo "said once"
P="$WINEPREFIX/drive_c/Program Files/Intel/PresentMon/PresentMonAPI2.dll"; mv "$P" "$P.off"; set_hw fullscreen 1
(wine "$HW/ctl.exe" grab 12 >/dev/null 2>&1 &); sleep 1; start; ctl msg 2 1 0; sleep 1; ctl msg 2 1 0; sleep 1; is "a sound each time over a game that owns the screen" "$(logged BEEP)" 2
is "and no menu" "$(cfg global app.padhint)" ""; set_hw fullscreen 2; sleep 1.6; shot why; ctl msg 2 1 0; sleep 1; shot pad; is "over the others it opens" "$(logged BEEP)" 2
is "the hint about the controller" "$(cfg global app.padhint)" 1; ctl nav 4; sleep 0.7; shot nopm; sleep 2; is "AutoTDP needs PresentMon" "$(cfg global auto.on)" ""
ctl nav 6; sleep 0.5; shot taken; quit
