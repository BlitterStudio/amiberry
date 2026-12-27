#!/bin/sh
# Behavioral test for the WHDLoad splash phase under a fixed crop; see
# tests/whd_splash_live_test.py. Needs no Kickstart, WHDLoad or game.
#
# Usage: AMIBERRY_BIN=<path-to-amiberry> tests/test_whd_splash_live.sh
set -eu

if [ -z "${AMIBERRY_BIN:-}" ]; then
	echo "AMIBERRY_BIN is not set" >&2
	exit 1
fi
python=""
for candidate in python3 python; do
	if command -v "$candidate" > /dev/null 2>&1 && "$candidate" -c '' > /dev/null 2>&1; then
		python="$candidate"
		break
	fi
done
if [ -z "$python" ]; then
	echo "python3 is required" >&2
	exit 1
fi

exec "$python" "$(dirname "$0")/whd_splash_live_test.py" "$AMIBERRY_BIN"
