#!/bin/bash
# Build the benchmark: Roadtrip-bench.3dsx (3DS) and/or a "Roadtrip bench"
# EBOOT (PSP). It plays every game by itself, in its heaviest situation, and
# writes the frame times to bench.txt.
# Usage: tools/bench_build.sh [3ds|psp|all] [seconds per game, default 20]
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
which=${1:-all}
seconds=${2:-20}
if [ "$which" = 3ds ] || [ "$which" = all ]; then
    export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
    "$DEVKITPRO/portlibs/3ds/bin/arm-none-eabi-cmake" -S "$repo/platform/3ds" -B "$repo/build-3ds-bench" -DBENCH=ON -DBENCH_SECONDS="$seconds" >/dev/null
    make -C "$repo/build-3ds-bench" >/dev/null
    echo "Built $repo/build-3ds-bench/Roadtrip-bench.3dsx"
fi
if [ "$which" = psp ] || [ "$which" = all ]; then
    export PSPDEV="${PSPDEV:-$HOME/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
    psp-cmake -S "$repo" -B "$repo/build-bench" -DCMAKE_BUILD_TYPE=Release -DBENCH=ON -DBENCH_SECONDS="$seconds" >/dev/null
    make -C "$repo/build-bench" >/dev/null
    echo "Built $repo/build-bench/EBOOT.PBP"
fi
