# Keep my limits in games: on battery by itself, against software that sets a higher TDP again and again
intel || return 0
hold() { local n=0; for i in $(seq 10); do set_hw msr_610 dd80f000dd80e0; sleep 2.6; [ "$(pl1)" = 9 ] && n=$((n + 1)); done; echo $n; }
for k in 2 0; do
    set_hw full 1 onbat 1; ini "[global]" "app.migrated=1" "cpu.tdp=9000" $([ $k = 0 ] && echo cpu.keep=0); start; app game1; front game1
    sleep 28; n=$(hold)                                                       # on battery the desktop is looked at every 30 s only
    [ $k = 2 ] && ok "28 W are put back by itself ($n of 10)" [ "$n" -ge 8 ]; [ $k = 0 ] && ok "switched off it rests after three tries ($n of 10)" [ "$n" -le 5 ]
    ctl close game1; quit; factory
done
