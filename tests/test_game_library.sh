#!/usr/bin/env bash
# File-backed catalogue, media detection and incremental rescans. No GUI or guest.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d "${TMPDIR:-/tmp}/amiberry-library.XXXXXXXX")
trap 'rm -rf "$out"' EXIT

cxx=${CXX:-c++}
flags=(-std=c++17 -pthread -Isrc -Isrc/include -Isrc/osdep -Isrc/threaddep -Isrc/archivers)
# The same SDK as zfile, but the scanner never opens an emulator archive handle.
for unit in 7zArcIn 7zDec 7zStream 7zBuf 7zBuf2 7zCrc 7zCrcOpt CpuArch LzmaDec Lzma2Dec \
	Bcj2 Bra Bra86 BraIA64 Delta Ppmd7 Ppmd7Dec; do
	"${CC:-cc}" -c "src/archivers/7z/$unit.c" -o "$out/$unit.o"
done

# Build shared objects once for the individual tests and the end-to-end scan.
for unit in src/crc32 src/tinyxml2 src/osdep/rp9_manifest src/osdep/imgui/play_content_detection; do
	# shellcheck disable=SC2046
	"$cxx" "${flags[@]}" $(pkg-config --cflags sdl3) -c "$unit.cpp" -o "$out/${unit##*/}.o"
done
flags+=(-Wall -Wextra -Werror)
for unit in store detect whd_match scan; do
	"$cxx" "${flags[@]}" -c "src/osdep/library/$unit.cpp" -o "$out/$unit.o"
done
for test in store detect match scan; do
	# shellcheck disable=SC2046
	"$cxx" "${flags[@]}" "tests/library_${test}_test.cpp" "$out"/*.o -lsqlite3 -lz $(pkg-config --libs sdl3) -o "$out/$test"
	"$out/$test" "$out"
done
