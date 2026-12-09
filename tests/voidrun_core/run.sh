#!/bin/sh
# Build Voidrun's physics and level builder for this computer and test them:
# no drawing, no PSP. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out="${TMPDIR:-/tmp}/voidrun_coretest"
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/voidrun_world.c" "$src/voidrun_levels.c" -lm -o "$out"
"$out"
# The camera and drawing, with the PSP drawing calls stubbed out.
cc -O1 -std=gnu99 -w -I"$here/../slant_gen/inc" -I"$src" "$here/render_test.c" "$src/voidrun_world.c" "$src/voidrun_levels.c" -lm -o "$out.render"
(cd "${TMPDIR:-/tmp}" && "$out.render") # it saves voidrun.dat where it runs
