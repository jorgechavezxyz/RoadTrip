#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
cc -std=c99 -Wall -Wextra -Werror -O2 -I"$root/src" \
    "$root/tests/mahjong/test.c" "$root/src/puzzle_rules.c" "$root/src/mahjong_modes.c" \
    "$root/src/savestate.c" "$root/tests/profile_clock.c" -o test
./test
cc -std=c99 -Wall -Wextra -Werror -O2 -I"$root/src" \
    "$root/tests/mahjong/render.c" "$root/src/puzzle_rules.c" "$root/src/mahjong_modes.c" \
    "$root/src/mahjong_view.c" -lm \
    "$root/src/savestate.c" "$root/tests/profile_clock.c" -o render
./render
