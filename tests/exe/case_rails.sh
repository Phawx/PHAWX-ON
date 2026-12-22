# what the chip can do (AutoTDP's floors and ceilings, undervolts) is the same in every game
intel || return 0
stay_up; set_hw tune 1
uv() { local v; v=$(get_hw uv_0 0); [ "$v" -ge 1024 ] && v=$((v - 2048)); echo "$v"; }
ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.uv=-50" "auto.cpuceil=3000" "tc.result=2 20000 20261222 1200 3000 0 0 0 0 0 0 -" \
    "[game:game1.exe]" "cpu.tdp=9000" "cpu.uv=d" "auto.cpuceil=d" "auto.gpuceil=d" "[dc:game:game1.exe]" "cpu.uv=-150"
echo "an old profile that has them at Default"
start; app game1; front game1; is "its profile is in force" "$(pl1)" 9; is "undervolt" "$(uv)" -51
echo "changed there, and still there without the profile"
ctl toggle; sleep 1; ctl nav 7; sleep 0.5; shot result; ctl toggle; sleep 0.5; app browser; front browser; sleep 1; is "TDP" "$(pl1)" 15; is "undervolt" "$(uv)" -51
quit; is "the ceiling is still saved" "$(cfg global auto.cpuceil)" 3000; is "the undervolt too" "$(cfg global cpu.uv)" -50
