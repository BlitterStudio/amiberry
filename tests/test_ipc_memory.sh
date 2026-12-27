#!/bin/sh
# Behavioral test for the IPC block memory and process inspection commands.
# Starts headless emulators; see tests/ipc_memory_test.py.
#
# Usage: AMIBERRY_BIN=<path-to-amiberry> tests/test_ipc_memory.sh
# Set AMIBERRY_TEST_KICKSTART to an A1200 Kickstart 3.x ROM to also inspect a
# program run from a booted CLI.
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

exec "$python" "$(dirname "$0")/ipc_memory_test.py" "$AMIBERRY_BIN"
