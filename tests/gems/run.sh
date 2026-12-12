#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
cc -std=c99 -O2 -Wall -Wextra -Werror -I"$here/../../src" "$here/test.c" "$here/../../src/gem_rules.c" -o "$temp/test"
"$temp/test"
