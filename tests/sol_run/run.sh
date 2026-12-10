#!/bin/sh
# Build Solitaire Ladder's rules (src/sol_run.c with src/card_rules.c) for
# this computer and check them: rule checks, then thousands of deals played
# by a simple bot to show how the score targets compare with real play.
# Needs a C compiler (cc).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../../src"
out="${TMPDIR:-/tmp}/sol_run_test"
cc -O2 -std=c99 -Wall -Wextra -I"$src" "$here/test.c" "$src/sol_run.c" "$src/card_rules.c" -o "$out"
"$out" "$@"
