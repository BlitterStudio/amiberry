#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/zz9000_rtg_test.$$"
trap 'rm -f "$out"' EXIT
. tests/lib/zz9000_sdk_build.sh
# The test includes src/zz9000.cpp; the SDK sources come with the helper.
zz9000_sdk_compile "$out" tests/zz9000_rtg_test.cpp
"$out"
