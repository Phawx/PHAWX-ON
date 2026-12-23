# what the chip can do (AutoTDP's floors and ceilings, undervolts) is the same in every game
intel || return 0
stay_up; set_hw tune 1
uv() { local v; v=$(get_hw uv_0 0); [ "$v" -ge 1024 ] && v=$((v - 2048)); echo "$v"; }
ini "[global]" "app.migrated=1" "app.profiles=1" "app.advanced=1" "cpu.uv=-50" "auto.cpuceil=3000" "tc.result=2 20000 20261222 1200 3000 0 0 0 0 0 0 -" \
    "[game:game1.exe]" "cpu.tdp=9000" "auto.cpuceil=d" "auto.gpuceil=d"
echo "an old profile that has the ceilings at Default"
start; app game1; front game1; is "its profile is in force" "$(pl1)" 9; is "undervolt" "$(uv)" -51
echo "changed there, and still there without the profile"
ctl toggle; sleep 1; ctl nav 7; sleep 0.5; shot result; ctl toggle; sleep 0.5; app browser; front browser; sleep 1; is "TDP" "$(pl1)" 15; is "undervolt" "$(uv)" -51
quit; is "the ceiling is still saved" "$(cfg global auto.cpuceil)" 3000; is "the undervolt too" "$(cfg global cpu.uv)" -50
# ... but 1.7.0 kept undervolts per game and on battery. The smallest of them is the one for all, so that no game gets more than it had
echo "undervolts of 1.7.0: -150 in general, -50 in a game, -30 on battery"
factory; set_hw tune 1; ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.uv=-150" "ask.cpu.uv=1" "gpu.uv=-60" "[dc]" "cpu.uv=-30" "[game:game1.exe]" "cpu.tdp=9000" "cpu.uv=-50" "gpu.uv=-60"
start; is "desktop" "$(uv)" -31; is "and said" "$(grep -c 'undervolt: cpu.uv is one for every game now: -30' "$APP/phawx.log")" 1; ok "not of one that was the same" [ "$(grep -c 'gpu.uv is one' "$APP/phawx.log")" = 0 ]
ctl toggle; sleep 1; ctl nav 7; sleep 0.5; shot merged; ctl toggle; app game1; front game1; is "the game" "$(uv) $(pl1)" "-31 9"
quit; is "saved" "$(cfg global cpu.uv) $(cfg dc cpu.uv) $(cfg game:game1.exe cpu.uv)" "-30  "; is "the rest of the profile" "$(cfg game:game1.exe cpu.tdp)" 9000
start; is "once only" "$(grep -c 'is one for every game now' "$APP/phawx.log")" 1; is "the same again" "$(uv)" -31; quit
echo "a game that ran without one"
factory; set_hw tune 1; ini "[global]" "app.migrated=1" "app.profiles=1" "cpu.uv=-50" "ask.cpu.uv=1" "[game:game1.exe]" "cpu.uv=d" "cpu.tdp=9000"
start; is "none anywhere" "$(uv)" 0; quit; is "nor saved" "$(cfg global cpu.uv | tr -d d)" ""
