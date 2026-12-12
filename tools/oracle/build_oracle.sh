#!/usr/bin/env bash
# Builds the headless native oracle of the ORIGINAL werkkzeug4 code on Linux (no window, no GPU): the program that produced the ground truth in
# tests/data/oracle_*.txt (see doc/REFERENCE.md and doc/TESTING.md).
#
#   FR_PUBLIC=<checkout of github.com/farbrausch/fr_public> build_oracle.sh <work-dir>
#   <work-dir>/oracle <wz4 document>        -> loads the document and evaluates stores with the original C++
#
# What it does:
#   1. copies altona_wz4 of the checkout into <work-dir> (the checkout is never modified), applies patches/
#   2. builds Altona base/util with the blank renderer, then the wz4ops and asc tools
#   3. runs wz4ops over every *_ops.ops (operator tables) and asc over every *.asc (shader headers)
#   4. compiles wz4lib + wz4frlib + oracle.cpp, generates no-op stubs for what is not needed (GUI, IPP, ...), links
# Needs: g++, python3, patch, as. A few minutes on 16+ cores.
set -euo pipefail
export LC_ALL=C
HERE="$(cd "$(dirname "$0")" && pwd)"
FR_PUBLIC="${FR_PUBLIC:?set FR_PUBLIC to a checkout of https://github.com/farbrausch/fr_public}"
SRC="$FR_PUBLIC/altona_wz4"
mkdir -p "$1"; W="$(cd "$1" && pwd)"; export W
J="${JOBS:-$(nproc)}"
CC="$HERE/cc.sh"
mkdir -p "$W/obj"

if [ ! -d "$W/altona" ]; then
  cp -r "$SRC/altona" "$SRC/wz4" "$W/"
  cp "$W/altona/altona_config_sample.hpp" "$W/altona/altona_config.hpp"
  patch -s "$W/altona/altona_config.hpp" < "$HERE/patches/altona_config.hpp.diff"
  patch -s "$W/altona/main/base/types.hpp" < "$HERE/patches/types.hpp.diff"
  patch -s "$W/altona/main/base/types.hpp" < "$HERE/patches/types.hpp.crt.diff"
  patch -s "$W/altona/main/base/types.cpp" < "$HERE/patches/types.cpp.diff"
  # the renderer that draws nothing reports what the post effects ask of it (-ipp), constant buffers start as zeroes
  patch -s "$W/altona/main/base/graphics.hpp" < "$HERE/patches/graphics.hpp.diff"
  patch -s "$W/altona/main/base/graphics_blank.cpp" < "$HERE/patches/graphics_blank.cpp.diff"
  patch -s "$W/altona/main/util/ipp.cpp" < "$HERE/patches/ipp.cpp.diff"
  patch -s "$W/wz4/wz4frlib/wz4_ipp.hpp" < "$HERE/patches/wz4_ipp.hpp.diff"
  patch -s "$W/wz4/wz4frlib/tron.hpp" < "$HERE/patches/tron.hpp.diff"
  patch -s "$W/wz4/wz4frlib/wz4_mesh.cpp" < "$HERE/patches/wz4_mesh.cpp.diff"
  patch -s "$W/wz4/wz4frlib/wz3_bitmap_code.cpp" < "$HERE/patches/wz3_bitmap_code.cpp.diff"
  # the recording hooks of -frames (tools/oracle/make_frame_patches.py), and a Windows include path in wz4_ipp.cpp
  for f in wz4_demo2 wz4_demo2nodes wz4_ipp tron; do patch -s "$W/wz4/wz4frlib/$f.cpp" < "$HERE/patches/$f.cpp.diff"; done
  # the shader generator runs on Linux and hands its HLSL to a hook (-shaders)
  for f in wz4_modmtrlsc.cpp wz4_modmtrl.cpp wz4_modmtrl.hpp wz4_modmtrlmod.cpp; do patch -s "$W/wz4/wz4frlib/$f" < "$HERE/patches/$f.diff"; done
fi

echo "[1/5] base + util"
for f in types types2 serialize system system_linux graphics graphics_blank math input2; do "$CC" "$W/altona/main/base/$f.cpp" "base_$f" 2>&1 | grep -E "error" || true; done
for f in scanner scanconfig; do "$CC" "$W/altona/main/util/$f.cpp" "util_$f" 2>&1 | grep -E "error" || true; done

echo "[2/5] wz4ops + asc"
for f in main doc parse output wikitext; do "$CC" "$W/altona/tools/wz4ops/$f.cpp" "wz4ops_$f" 2>&1 | grep -E "error" || true; done
g++ -o "$W/wz4ops" "$W"/obj/base_*.o "$W"/obj/util_*.o "$W"/obj/wz4ops_*.o -lpthread -lrt -lm
for f in main parse output new; do "$CC" "$W/altona/tools/asc/$f.cpp" "asc_$f" 2>&1 | grep -E "error" || true; done
for f in asc_doc asc_output asc_parser compile_cg shaderdis; do "$CC" "$W/altona/main/shadercomp/$f.cpp" "asc_$f" 2>&1 | grep -E "error" || true; done
g++ -o "$W/asc" "$W"/obj/base_*.o "$W"/obj/util_*.o "$W"/obj/asc_*.o -lpthread -lrt -lm

echo "[3/5] generate operator tables and shader headers"
for d in altona/main/wz4lib wz4/wz4frlib; do
  ( cd "$W/$d"; for f in *_ops.ops; do "$W/wz4ops" "$f" >/dev/null; done; for f in *.asc; do "$W/asc" "$f" >/dev/null 2>&1 || true; done )
done
( cd "$W/altona/main/util"; "$W/asc" shaders.asc >/dev/null 2>&1 || true )

echo "[4/5] compile wz4lib + wz4frlib"
LIST="$W/srclist.txt"; : > "$LIST"
for f in basic basic_ops build doc poc poc_ops script view wiki wz4shaders; do printf '%s %s\n' "$W/altona/main/wz4lib/$f.cpp" "$f" >> "$LIST"; done
for f in "$W"/wz4/wz4frlib/*.cpp; do printf '%s %s\n' "$f" "$(basename "$f" .cpp)" >> "$LIST"; done
for f in algorithms animation bitio camera effect fastcompress image ipp painter perfmon rasterizer shaders taskscheduler; do printf '%s %s\n' "$W/altona/main/util/$f.cpp" "util_$f" >> "$LIST"; done
printf '%s %s\n' "$HERE/oracle.cpp" oracle >> "$LIST"
# some modules (GUI, IPP, ...) do not compile or are not needed: they are stubbed below
tr '\n' '\0' < "$LIST" | xargs -0 -n1 -P "$J" sh -c 'set -- $0; "'"$CC"'" "$1" "$2" >/dev/null 2>&1 || true'

echo "[5/5] stubs + link"
OBJS="$(ls "$W"/obj/*.o | grep -v 'wz4ops_\|asc_\|/wz4_gui\|/main.o\|videoencoder\|musicplayer\|movieplayer')"
g++ -Wl,--no-demangle -o "$W/probe" $OBJS -lpthread -lrt -lm 2>&1 | grep -o "undefined reference to \`[^']*'" | sed "s/.*\`//;s/'//" | sort -u > "$W/unres.txt" || true
python3 "$HERE/gen_stubs.py" "$W/unres.txt" "$W/stubs.s"
as "$W/stubs.s" -o "$W/obj/zz_stubs.o"
g++ -g -o "$W/oracle" $OBJS "$W/obj/zz_stubs.o" -lpthread -lrt -lm
echo "ok: $W/oracle"
