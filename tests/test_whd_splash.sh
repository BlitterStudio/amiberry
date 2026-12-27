#!/usr/bin/env bash
# The WHDLoad splash phase's arming and exits (src/osdep/amiberry_whd_splash.h).
set -euo pipefail

cxx="${CXX:-c++}"
out="${TMPDIR:-/tmp}/whd_splash_test.$$"
trap 'rm -f "$out"' EXIT

"$cxx" -std=c++17 -Wall -Wextra -Werror -Isrc/osdep -o "$out" tests/whd_splash_test.cpp
"$out"
