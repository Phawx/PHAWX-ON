# 1.8.0 critique, 10, 11 and 16: phawx.ini that is held, damaged or lacks a line
intel || return 0
echo "a profile without a TDP line, on battery"
ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.tdp=20000" "[dc]" "cpu.tdp=8000" "[game:game1.exe]" "display.vsync=1"
set_hw onbat 1; start; app game1; app browser; front game1; is "in the game" "$(pl1)" 8; front browser; front game1; is "again" "$(pl1)" 8
is "nothing was written into the profile" "$(cfg game:game1.exe cpu.tdp)" ""
echo "phawx.ini is held by another program"
set_hw inilock 1; ctl hk 3; settings; press "Save profile for current game"; shot held; is "the profile is not in the file" "$(cfg game:game1.exe cpu.tdp)" ""
ctl toggle; sleep 0.6; front browser; is "global values" "$(pl1)" 8; front game1; is "and the profile is there all the same" "$(pl1)" 7
sleep 4; shot told; n=$(logged "INI refused"); ok "tried again, not all the time" [ "$n" -lt 40 ]
set_hw inilock 0; sleep 5; is "in the file as soon as it can be" "$(cfg dc:game:game1.exe cpu.tdp)" 7000; shot again
set_hw inilock 1; ctl hk 3; quit; is "ended while it was held" "$(cfg dc:game:game1.exe cpu.tdp)" 7000; ok "it waits beside it" [ -e "$INI.new" ]
set_hw inilock 0; start; is "the next start has it" "$(cfg dc:game:game1.exe cpu.tdp)" 6000; quit; ok "and tidies up" [ ! -e "$INI.new" ]
echo "a damaged file"
set_hw onbat 0; ok "a copy of the last good start" [ -s "$INI.bak" ]; s=$(stat -c %s "$INI"); truncate -s $((s / 3)) "$INI"; start /open; shot damaged
is "the copy is used" "$(cfg global cpu.tdp) $(cfg dc:game:game1.exe cpu.tdp)" "20000 6000"; ok "the damaged one is kept" [ -s "$INI.damaged" ]; quit
rm "$INI.bak"; head -c 200 /dev/zero >"$INI"; start; is "zeros and no copy: like new" "$(pl1)" 15; quit
factory; ini "[global]" "app.migrated=1" "cpu.tdp=9000"; start; quit; ini "[global]" "app.migrated=1" "cpu.tdp=7000"; start; is "a file written by hand is no damaged one" "$(pl1)" 7; quit
echo "one start in which the chip offers a limit no more, as after a BIOS update"
factory; set_hw tune 1 msr_ce 40000000; ini "[global]" "app.migrated=1" "cpu.tcc=85" "cpu.turbo_p=4000" "cpu.uncmax=3000" "[dc]" "cpu.tcc=80"
all() { echo "$(cfg global cpu.tcc) $(cfg dc cpu.tcc) $(cfg global cpu.turbo_p) $(cfg global cpu.uncmax)"; }; hot() { echo $((100 - ($(get_hw msr_1a2 6553600) >> 24 & 63))); }
set_hw tune 0 msr_ce -; start; ctl hk 2; quit; is "what is saved stays" "$(all)" "85 80 4000 3000"
set_hw tune 1 msr_ce 40000000; start; is "and counts again" "$(hot) $(($(get_hw msr_1ad 0) & 255)) $(($(get_hw msr_620 0) & 127))" "85 40 30"; quit
echo "an undervolt that cannot be"
factory; set_hw tune 1; ini "[global]" "app.migrated=1" "ask.cpu.uv=1" "cpu.uv=-900"; start /open; shot odd; is "is left out" "$(get_hw uv_0 0)" 0; quit
