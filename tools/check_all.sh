#!/usr/bin/env bash
# Builds and tests every configuration of the project: release, debug, asan (clang, AddressSanitizer + UBSan), native-march, and the
# WebAssembly build with its headless-Chrome smoke test. Stops at the first failure.
#
#   tools/check_all.sh            all configurations
#   tools/check_all.sh release    only the named ones (release debug asan native-march web)
#
# The web configuration needs Emscripten: it sources $EMSDK/emsdk_env.sh (default ~/emsdk).
set -euo pipefail
# the compilers' messages are filtered for "warning: " and "error": in another language they would pass unseen (a Dutch gcc says "let op:")
export LC_ALL=C
cd "$(dirname "$0")/.."
presets=("$@")
[ ${#presets[@]} -eq 0 ] && presets=(release debug asan native-march web)
for p in "${presets[@]}"; do
  echo "=================== $p"
  if [ "$p" = web ]; then
    # shellcheck disable=SC1091
    source "${EMSDK:-$HOME/emsdk}/emsdk_env.sh" >/dev/null 2>&1
  fi
  cmake --preset "$p" >/dev/null
  cmake --build --preset "$p" 2>&1 | grep -E "warning: |error" | grep -v "_deps/" || true
  ctest --preset "$p" 2>&1 | tail -8
done
echo "all configurations passed: ${presets[*]}"
