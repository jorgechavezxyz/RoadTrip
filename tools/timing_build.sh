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
    if pgrep -ixq 'PPSSPP|PPSSPPSDL|PPSSPPQt|azahar|azahar-qt'; then
        echo "Close the running emulator before opening the timing build." >&2
        exit 1
    fi
    open -a PPSSPPSDL --args "$timing/out/EBOOT.PBP"
fi
