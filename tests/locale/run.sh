#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out=$(mktemp "${TMPDIR:-/tmp}/roadtrip-locale.XXXXXX")
trap 'rm -f "$out"' EXIT
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/locale.c" -o "$out"
"$out"
