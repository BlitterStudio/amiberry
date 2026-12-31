#!/bin/sh
set -eu

out="${TMPDIR:-/tmp}/window_display_test.$$"
trap 'rm -f "$out"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -Isrc/osdep \
	$(pkg-config --cflags sdl3) -o "$out" tests/window_display_test.cpp $(pkg-config --libs sdl3)
"$out"
