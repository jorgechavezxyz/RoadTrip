#!/bin/sh
# Build Slant's track generator for this computer and check it: thousands
# of sections, no drawing. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out="${TMPDIR:-/tmp}/slant_gentest"
cc -O2 -std=c99 -w -I"$here/inc" -I"$src" "$here/gentest.c" "$here/stubs.c" -lm -o "$out"
"$out"
