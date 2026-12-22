#!/bin/sh
# tests/check_dist.sh <PhawxON.exe> [objdump]: what must hold before "make dist" packs anything
cd "$(dirname "$0")/.." || exit 2
bad=0

dlls=$("${2:-x86_64-w64-mingw32-objdump}" -p "$1" | sed -n 's/.*DLL Name: *//p' | tr 'A-Z' 'a-z')
[ -n "$dlls" ] || { echo "cannot read the imports of $1" >&2; exit 1; }

# Windows looks in the exe's own folder first for every import that is not on its KnownDLLs list
for d in $dlls; do
    case $d in
    advapi32.dll | gdi32.dll | kernel32.dll | msvcrt.dll | ole32.dll | oleaut32.dll | setupapi.dll | shell32.dll | user32.dll) ;;
    *) echo "$1 imports $d: load it from System32 at run time (src/util.c)" >&2; bad=1 ;;
    esac
done

# the PawnIO modules are the ones their README names
for f in plugins/PawnIO/modules/*.bin; do
    sum=$(sha256sum "$f" | cut -d' ' -f1)
    grep -q "^| \`${f##*/}\` | \`$sum\` |" plugins/PawnIO/modules/README.md || {
        echo "$f is not the file whose SHA-256 is in the README there" >&2; bad=1; }
done
exit $bad
