#!/bin/sh
# Behavioral test for 68030 MMU execution across CPU-thread handoffs.
set -eu

if [ -z "${AMIBERRY_BIN:-}" ]; then
	echo "AMIBERRY_BIN is not set" >&2
	exit 1
fi

exec python3 "$(dirname "$0")/cpu_thread_mmu_handoff_test.py" "$AMIBERRY_BIN"
