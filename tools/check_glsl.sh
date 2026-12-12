#!/usr/bin/env bash
# Validates the GLSL ES 3.00 of every shader the matgen suite makes (the 41 shaders of the production's frames and the 1512 of the tests' grid, both stages: about
# 3,100 files) and of every permutation of the post-effect materials (the fx suite: 70 fragment shaders and the full-screen vertex shader) with the Khronos reference compiler, outside the process that wrote them. A driver judges the same text at run time (the player's --compile-all).
#
#   tools/check_glsl.sh [path/to/cube_tests]          needs glslangValidator (package glslang-tools / glslang)
set -euo pipefail
cd "$(dirname "$0")/.."
tests="${1:-build/debug/cube_tests}"
validator="${GLSLANG:-glslangValidator}"
if ! command -v "$validator" >/dev/null 2>&1; then
  echo "check_glsl: $validator not found: skipped" >&2
  exit 77
fi
dir="$(mktemp -d "${TMPDIR:-/tmp}/cube_glsl.XXXXXX")"
trap 'rm -rf "$dir"' EXIT
CUBE_DUMP_GLSL="$dir" "$tests" matgen fx >/dev/null
n=0
bad=0
for f in "$dir"/*.vert "$dir"/*.frag; do
  n=$((n + 1))
  if ! out="$("$validator" "$f" 2>&1)"; then
    bad=$((bad + 1))
    [ "$bad" -le 5 ] && { echo "== $f"; echo "$out" | head -8; }
  fi
done
echo "check_glsl: $n shaders validated, $bad rejected"
[ "$bad" -eq 0 ]
