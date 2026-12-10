#!/bin/sh
# Build the save state slots (src/savestate.c) for this computer and check
# them in a scratch folder: writing, scanning, loading, and refusing old,
# damaged and cut-short saves. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out="${TMPDIR:-/tmp}/savestate_test"
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/savestate.c" -o "$out"
work=$(mktemp -d "${TMPDIR:-/tmp}/savestate.XXXXXX")
cd "$work" && "$out"
status=$?
rm -rf "$work"
exit $status
