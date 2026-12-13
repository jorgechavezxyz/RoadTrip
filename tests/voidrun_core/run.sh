#!/bin/sh
# Build Voidrun's physics and level builder for this computer and test them:
# no drawing, no PSP. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/voidrun_coretest.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT HUP INT TERM
out="$test_dir/core"
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/voidrun_world.c" "$src/voidrun_levels.c" -lm -o "$out"
"$out"
# The camera and drawing, with the PSP drawing calls stubbed out.
cc -O1 -std=gnu99 -w -I"$here/../slant_gen/inc" -I"$src" "$here/render_test.c" "$src/voidrun_world.c" "$src/voidrun_levels.c" "$src/savestate.c" "$here/../profile_clock.c" -lm -o "$out.render"
(cd "$test_dir" && "$out.render") # it saves voidrun.dat where it runs
