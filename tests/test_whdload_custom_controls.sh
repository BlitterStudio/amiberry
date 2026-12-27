#!/bin/sh
# Behavioral test for the WHDLoad game database's custom controls with one
# gamepad; see tests/whdload_custom_controls_test.py.
#
# Usage: AMIBERRY_BIN=<path-to-amiberry> tests/test_whdload_custom_controls.sh
set -eu

if [ -z "${AMIBERRY_BIN:-}" ]; then
	echo "AMIBERRY_BIN is not set" >&2
	exit 1
fi
# The virtual gamepad is preloaded into the emulator.
if [ "$(uname -s)" != Linux ]; then
	echo "skipped: needs LD_PRELOAD (Linux)"
	exit 0
fi

out="${TMPDIR:-/tmp}/virtual_pad_preload.$$.so"
trap 'rm -f "$out"' EXIT
# shellcheck disable=SC2046
"${CC:-cc}" -shared -fPIC -Wall -Wextra -Werror -o "$out" \
	"$(dirname "$0")/virtual_pad_preload.c" $(pkg-config --cflags --libs sdl3) -ldl
python3 "$(dirname "$0")/whdload_custom_controls_test.py" "$AMIBERRY_BIN" "$out"
