#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CC:-cc} -std=c99 -Wall -Wextra -Werror -O2 -I"$root/src" \
    "$root/tests/puzzles/test.c" "$root/src/puzzle_rules.c" -o "$tmp/test"
"$tmp/test"
