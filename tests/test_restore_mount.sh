#!/bin/sh
set -eu

cxx=${CXX:-c++}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
out="$work/restore_mount_test"

# -iquote: src/include has headers whose names would shadow system ones.
"$cxx" -std=c++17 -Wall -Wextra -Werror -iquote src/include -o "$out" tests/restore_mount_test.cpp
"$out" "$work"
