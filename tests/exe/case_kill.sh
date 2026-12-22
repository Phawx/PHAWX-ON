# 1.5.0 critique, 17: ended in Task Manager, the next start still knows the originals
intel || return 0
stay_up; nvidia
echo "ended with TDP, GPU clock and GPU power limit set, then started with everything at Default"
ini "[global]" "app.migrated=1" "cpu.tdp=10000" "cpu.tdpboost=12000" "nvidia.maxclk=900" "nvidia.power=45000"
start; is "TDP" "$(pl1)" 10; is "GPU clock" "$(get_hw nv_max)" 900; is "GPU power" "$(get_hw nv_plim)" 45000
kill_app; is "still 10 W" "$(pl1)" 10
ini "[global]" "app.migrated=1"
start; is "TDP at the next start" "$(pl1)" 15; is "boost TDP" "$(pl2)" 25; is "GPU clock lock" "$(get_hw nv_max 0)" 0; is "GPU power" "$(get_hw nv_plim)" 80000
quit; is "journal keys left" "$(journal)" 0
echo "ended, and started with the same settings"
ini "[global]" "app.migrated=1" "cpu.tdp=10000" "nvidia.power=45000"
start; kill_app; start; is "TDP" "$(pl1)" 10; quit; is "TDP after exit" "$(pl1)" 15; is "GPU power after exit" "$(get_hw nv_plim)" 80000
echo "the chip got another value in the meantime: that one stays"
start; kill_app; set_hw msr_610 bb80c800bb8060; ini "[global]" "app.migrated=1"; start; is "TDP" "$(pl1)" 12; quit; is "after exit" "$(pl1)" 12
factory
