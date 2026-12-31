#!/bin/sh
set -eu

out="${TMPDIR:-/tmp}/guest_permissions_test.$$"
trap 'rm -f "$out"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -iquote src/include -o "$out" tests/guest_permissions_test.cpp
"$out"
