#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

# shellcheck disable=SC2046,SC2086
${CXX:-c++} -std=c++17 -O1 -Isrc -Isrc/include -Isrc/osdep -Isrc/threaddep \
	$(pkg-config --cflags sdl3) -o "$out/scp_reader_test" tests/scp_reader_test.cpp src/scp.cpp
"$out/scp_reader_test"
