#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
cd "$scratch"
cc -std=c99 -Wall -Wextra -Werror -O2 -I"$root/src" \
    "$root/tests/warehouse/test.c" "$root/src/puzzle_rules.c" "$root/src/warehouse_modes.c" \
    "$root/src/warehouse_view.c" -lm \
    "$root/src/savestate.c" "$root/tests/profile_clock.c" -o test
./test
