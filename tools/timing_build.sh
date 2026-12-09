#!/bin/bash
# Build the Roadtrip timing EBOOT in its own build directory.
set -euo pipefail
export PSPDEV="${PSPDEV:-$HOME/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
repo=$(cd "$(dirname "$0")/.." && pwd)
timing="$repo/build-timing"
mkdir -p "$timing/tree"
cp -R "$repo/CMakeLists.txt" "$repo/src" "$repo/assets" "$timing/tree/"
rm -f "$timing/out/EBOOT.PBP"
psp-cmake -S "$timing/tree" -B "$timing/out" -DCMAKE_BUILD_TYPE=Release -DPERF_LOG=ON
cmake --build "$timing/out" --clean-first
test -s "$timing/out/EBOOT.PBP"
echo "Built $timing/out/EBOOT.PBP"
if [ "${1:-}" = "--run" ]; then
    open -na PPSSPPSDL --args "$timing/out/EBOOT.PBP"
fi
