# the Intel extras plugin: the second power limit follows the TDP, and all of it goes back
intel || return 0
P="$APP/plugins/intelextra"; M="$HW/mchbar.bin"; F="$WINEPREFIX/drive_c/fakes"
u64() { od -An -tu8 -j$(($1)) -N8 "$M" | tr -d ' '; }
u64le() { local v=$1 i; for i in 1 2 3 4 5 6 7 8; do printf "\\x$(printf %02x $((v & 255)))"; v=$((v >> 8)); done; }
put() { u64le "$2" | dd of="$M" bs=1 seek=$(($1)) conv=notrunc 2>/dev/null; }
a() { echo $((($(u64 0x9a0) & 0x7fff) / 8)); }; b() { echo $((($(u64 0x9a0) >> 32 & 0x7fff) / 8)); }
fresh() { factory; dd if=/dev/zero of="$M" bs=4096 count=1 2>/dev/null; put 0x938 $((0xA0E03)); put 0x9a0 $(((0xD8000 | 17 * 8) | (0xD8000 | 20 * 8) << 32)); }     # 17 and 20 W
log() { grep -c "$1" "$APP/phawx.log"; }
S=("[global]" "app.migrated=1" "cpu.tdp=28000" "[plugins]" "intelextra=1")
stay_up
echo "with neither driver"; fresh; ini "${S[@]}"; start; is "nothing is mapped" "$(logged MAP)" 0; quit
cp "$F/inpoutx64.dll" "$F/WinRing0x64.dll" "$P/"
echo "nothing by itself"; fresh; is "PL1" "$(a)" 17; ini "${S[@]}"; start; is "mapped" "$(logged MAP)" 1; is "PL1" "$(a)" 17; is "no MSR written" "$(logged WRMSR)" 0; quit
echo "turned on"
fresh; before=$(u64 0x9a0); ini "[global]" "app.migrated=1" "cpu.tdp=28000" "intelextra.limit2=1" "intelextra.cpufirst=20" "intelextra.gpufirst=25" "intelextra.halt=0" "intelextra.eeturbo=0" "[plugins]" "intelextra=1"; start
is "PL1 as far as the TDP" "$(a)" 28; ok "PL2 no lower" [ "$(b)" -ge 28 ]; is "MSR 63a" "$(get_hw wr_63a)" 20; is "MSR 642" "$(get_hw wr_642)" 25; is "MSR 1fc" "$(printf %x $(get_hw wr_1fc))" 1c005b
put 0x9a0 "$before"; sleep 1.2; is "the firmware wrote again, and it follows" "$(a)" 28
ctl toggle; sleep 0.7; ctl nav 7; sleep 0.5; shot cpu; ctl toggle
echo "ended, and started again"
kill_app; is "left behind" "$(a)" 28; start; is "in use again" "$(a)" 28; quit
is "after exit" "$(u64 0x9a0)" "$before"; is "MSR 63a" "$(get_hw wr_63a)" 9; is "MSR 642" "$(get_hw wr_642)" 13; is "MSR 1fc" "$(printf %x $(get_hw wr_1fc))" 4005b
echo "each of the two has its own bit: 20 is race to halt, 19 energy efficiency"
fresh; ini "[global]" "app.migrated=1" "intelextra.halt=0" "[plugins]" "intelextra=1"; start; is "race to halt off" "$(printf %x $(get_hw wr_1fc))" 14005b; quit
fresh; ini "[global]" "app.migrated=1" "intelextra.eeturbo=0" "[plugins]" "intelextra=1"; start; is "energy efficient turbo off" "$(printf %x $(get_hw wr_1fc))" c005b; quit
echo "a lower TDP leaves it alone"
fresh; ini "[global]" "app.migrated=1" "cpu.tdp=9000" "intelextra.limit2=1" "[plugins]" "intelextra=1"; start; is "PL1" "$(a)" 17; quit; is "PL1" "$(a)" 17
echo "locked"
fresh; put 0x9a0 $((before | 1 << 63)); ini "${S[@]}"; start; ok "said in the log" [ "$(log 'the firmware locks')" -gt 0 ]; quit
echo "another chip: the units do not match"
fresh; put 0x938 $((0xA0E04)); ini "${S[@]}"; start; ok "said in the log" [ "$(log 'no second power limit')" -gt 0 ]; quit
echo "Windows refuses the drivers"
fresh; set_hw io_off 1; set_hw wr_off 1; ini "${S[@]}"; start; ok "said in the log" [ "$(log 'did not start the InpOut')" -gt 0 ]; ok "both" [ "$(log 'did not start the WinRing0')" -gt 0 ]; is "PL1" "$(a)" 17; quit; factory
