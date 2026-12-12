#!/usr/bin/env bash
# relink.sh <work-dir>: after recompiling single objects with cc.sh (W=<work-dir>), regenerate the stubs and link the oracle again.
# (A recompiled object that is not relinked leaves the old oracle in place: heap corruption and "fixed" bugs that are not.)
set -euo pipefail
export LC_ALL=C
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(cd "$1" && pwd)"
OBJS="$(ls "$W"/obj/*.o | grep -v 'wz4ops_\|asc_\|/wz4_gui\|/main.o\|videoencoder\|musicplayer\|movieplayer\|zz_stubs')"
g++ -Wl,--no-demangle -o "$W/probe" $OBJS -lpthread -lrt -lm 2>&1 | grep -o "undefined reference to \`[^']*'" | sed "s/.*\`//;s/'//" | sort -u > "$W/unres.txt" || true
python3 "$HERE/gen_stubs.py" "$W/unres.txt" "$W/stubs.s"
as "$W/stubs.s" -o "$W/obj/zz_stubs.o"
g++ -g -o "$W/oracle" $OBJS "$W/obj/zz_stubs.o" -lpthread -lrt -lm
echo "ok: $W/oracle"
