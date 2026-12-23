# the firmware's own power limit moves while Phawx ON runs: the lower one counts, and is not mistaken for a tool that insists
intel || return 0
raw() { printf '%x' $((0xdd8000 | $1 * 8)); }
set_hw mch_pl1 "$(raw 20)"; set_hw mch_pl2 "$(raw 30)"
ini "[global]" "app.migrated=1" "cpu.tdp=15000"; start; is "TDP" "$(pl1)" 15; ctl toggle; sleep 1; shot above
echo "it comes down to 9 W"; set_hw mch_pl1 "$(raw 9)"; sleep 3; shot below
is "ours stays" "$(pl1)" 15; quit; is "after exit" "$(pl1)" 15; ok "the log is quiet" test "$(grep -c insist "$APP/phawx.log")" = 0; factory
echo "the temperature limit, on a chip that takes one"
set_hw msr_ce 40000000; tcc() { echo $((100 - ($(get_hw msr_1a2 6553600) >> 24 & 63))); }
start; is "as it was" "$(tcc)" 100; quit
ini "[global]" "app.migrated=1" "cpu.tcc=75"; start; is "in use" "$(tcc)" 75; kill_app; is "left behind" "$(tcc)" 75
ini "[global]" "app.migrated=1"; start; is "put back at the start" "$(tcc)" 100; quit; factory
