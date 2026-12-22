# the TDP is a cap, and it holds while the menu is closed
intel || return 0
raw() { printf '%x' $(((0xdd8000 | $2 * 8) << 32 | 0xdd8000 | $1 * 8)); }     # PL1 and PL2 as firmware or a vendor's tool would write them
echo "low TDP preset"
ini "[global]" "app.migrated=1" "cpu.tdp=8000"
set_hw full 1; app game1; start; is "TDP" "$(pl1)" 8; is "boost, at Default" "$(pl2)" 8
echo "something else sets 25 W, menu closed, a game in front"
set_hw msr_610 "$(raw 25 30)"; is "TDP" "$(pl1)" 25
sleep 7; is "TDP a few seconds later" "$(pl1)" 8; is "boost" "$(pl2)" 8
echo "it insists"
for i in 1 2 3 4; do set_hw msr_610 "$(raw 25 30)"; sleep 6; done
is "left alone after three tries" "$(pl1)" 25
quit; is "TDP after exit" "$(pl1)" 25; factory
echo "bursts where the user asks for them"
ini "[global]" "app.migrated=1" "cpu.tdp=8000" "cpu.tdpboost=20000"
start; is "TDP" "$(pl1)" 8; is "boost" "$(pl2)" 20; quit; is "TDP after exit" "$(pl1)" 15; is "boost after exit" "$(pl2)" 25
