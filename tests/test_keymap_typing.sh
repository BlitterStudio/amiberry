#!/usr/bin/env bash
# Typing on the guest's keyboard layout: the flat keymap the boot ROM reports
# is inverted into raw keys per character. Runs again under AddressSanitizer,
# since the data comes from the guest.
set -euo pipefail
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/keymap_typing_test.$$"
trap 'rm -f "$out" "$out.c"' EXIT

keymap_compile() {
	# shellcheck disable=SC2046
	${CXX:-c++} -std=c++17 -O1 -Isrc -Isrc/include -Isrc/osdep -Isrc/threaddep \
		$(pkg-config --cflags sdl3) -o "$out" tests/keymap_typing_test.cpp src/keymap_typing.cpp
}

keymap_compile
"$out"

printf 'int main(void) { return 0; }\n' > "$out.c"
if ${CC:-cc} -fsanitize=address -o "$out" "$out.c" 2> /dev/null; then
	CXX="${CXX:-c++} -fsanitize=address,undefined -fno-omit-frame-pointer" keymap_compile
	ASAN_OPTIONS=detect_leaks=0 "$out"
else
	echo "keymap typing test: no AddressSanitizer runtime, sanitized run skipped" >&2
fi
