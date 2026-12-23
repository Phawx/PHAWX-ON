#!/bin/bash
# tests/exe/run.sh [folder with PhawxON.exe and plugins\] [case ...]
# Runs the built exe under Wine on made-up hardware. Each case has its own prefix and screen.
# Needs wine, Xvfb, openbox and the MinGW compiler. JOBS=n cases at a time (3).
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
if [ "$1" = --one ]; then
    CASE=$2; DIR=$3; N=$4; W=$5
    export WINEPREFIX=$W/$CASE DISPLAY=:$N WINEDEBUG=-all PHAWX_LOG=1 WINEDLLOVERRIDES='mscoree,mshtml=;powrprof,nvml,taskschd,wevtapi=n;powercfg.exe=n'
    cp -a "$W/template" "$WINEPREFIX"
    Xvfb :$N -screen 0 ${SCREEN:-1920x1080}x24 >/dev/null 2>&1 & X=$!
    sleep 0.5; openbox --sm-disable >/dev/null 2>&1 & O=$!
    . "$HERE/lib.sh"; mkdir -p "$APP"; cp -r "$DIR/." "$APP/"
    { . "$HERE/case_$CASE.sh"; } >"$W/$CASE.out" 2>&1
    kill_app; wineserver -k; kill $X $O 2>/dev/null
    echo "$CHECKS $FAILS" >"$W/$CASE.res"; rm -rf "$WINEPREFIX"
    exit 0
fi
DIR=$(cd "${1:-$ROOT/dist/PhawxON}" && pwd) || exit 2; shift
for t in wine Xvfb openbox; do command -v $t >/dev/null || { echo "tests/exe needs $t"; exit 2; }; done
CASES=("$@"); [ $# = 0 ] && CASES=($(cd "$HERE" && ls case_*.sh | sed 's/^case_//; s/\.sh$//'))
[ -d "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}" ] || { export XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"; }
[ "$(id -u)" = 0 ] && mkdir -p -m700 /run/user/0
W=$(mktemp -d); CC=${CC:-x86_64-w64-mingw32-gcc}
B=$W/bin; mkdir -p $B; cd "$HERE" || exit 2
for l in pawnio:PawnIOLib powrprof:powrprof wevtapi:wevtapi presentmon:PresentMonAPI2 nvml:nvml atiadlxx:atiadlxx controllib:ControlLib taskschd:taskschd plug:plug inpoutx64:inpoutx64 winring0x64:WinRing0x64; do $CC -O1 -w -shared -o $B/${l#*:}.dll ${l%:*}.c -loleaut32 -lgdi32 || exit 2; done
$CC -O1 -w -mwindows -o $B/game.exe game.c && $CC -O1 -w -o $B/ctl.exe ctl.c && $CC -O1 -w -o $B/powercfg.exe powercfg.c && $CC -O1 -w -mwindows -o $B/svc.exe svc.c || exit 2
export WINEDEBUG=-all; T=$W/template; C="$T/drive_c"
WINEPREFIX=$T WINEDLLOVERRIDES='mscoree,mshtml=' DISPLAY= timeout 120 wineboot -i >/dev/null 2>&1; WINEPREFIX=$T wineserver -w
mkdir -p "$C/Program Files/PawnIO" "$C/Program Files/Intel/PresentMon" $C/hw $C/games
cp $B/PawnIOLib.dll "$C/Program Files/PawnIO/"; cp $B/PresentMonAPI2.dll "$C/Program Files/Intel/PresentMon/"
cp --remove-destination $B/powrprof.dll $B/taskschd.dll $B/wevtapi.dll $B/powercfg.exe $C/windows/system32/; cp $B/ctl.exe $C/hw/
for g in game1 game2 browser; do cp $B/game.exe $C/games/$g.exe; done; mkdir -p $C/fakes; cp $B/svc.exe $B/nvml.dll $B/atiadlxx.dll $B/ControlLib.dll $B/plug.dll $B/inpoutx64.dll $B/WinRing0x64.dll $C/fakes/
n=${FIRST_DISPLAY:-90}
for c in "${CASES[@]}"; do
    while [ "$(jobs -rp | wc -l)" -ge "${JOBS:-3}" ]; do wait -n; done
    n=$((n + 1)); timeout ${LIMIT:-170} "$HERE/run.sh" --one "$c" "$DIR" $n "$W" &
done
wait
bad=0; tot=0
for c in "${CASES[@]}"; do
    if [ -f $W/$c.res ]; then read -r k f <$W/$c.res; else k=0; f=1; echo "  (did not finish)" >>$W/$c.out; fi
    echo "[$c] $k checks, $f failed"; { [ -n "$V" ] || [ $f != 0 ]; } && cat $W/$c.out; tot=$((tot + k)); bad=$((bad + f))
done
rm -rf "$W"; echo "$tot checks, $bad failed"; [ $bad = 0 ]
