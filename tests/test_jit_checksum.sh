#!/bin/sh
set -eu

cd "$(dirname "$0")/.."

cxx=${CXX:-c++}
out="${TMPDIR:-/tmp}/jit_checksum_test.$$"
trap 'rm -f "$out"' EXIT

"$cxx" -std=c++17 -Wall -Wextra -Werror -Isrc \
	-o "$out" tests/jit_checksum_test.cpp
"$out"
