#!/bin/sh
# Build Slant's track generator for this computer and check it: thousands
# of sections, no drawing. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/slant_gentest.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT HUP INT TERM
out="$test_dir/gentest"
cc -O2 -std=c99 -w -I"$here/inc" -I"$src" "$here/gentest.c" "$here/stubs.c" "$src/savestate.c" "$here/../profile_clock.c" -lm -o "$out"
(cd "$test_dir" && "$out")
