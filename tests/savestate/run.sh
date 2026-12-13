#!/bin/sh
# Build the save state slots (src/savestate.c) for this computer and check
# them in a scratch folder: writing, scanning, loading, and refusing old,
# damaged and cut-short saves. Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
work=$(mktemp -d "${TMPDIR:-/tmp}/savestate.XXXXXX")
trap 'rm -rf "$work"' EXIT
cc -O2 -std=c99 -Wall -Wextra -I"$src" -Drename=test_slot_rename -c "$src/savestate.c" -o "$work/savestate.o"
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/achievements.c" "$work/savestate.o" -o "$work/test"
cd "$work"
./test
