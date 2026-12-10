#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/zz9000_sdk_pcm.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
# Build native AHI without any optional codecs, even when they are installed.
# shellcheck disable=SC2046
${CXX:-c++} -std=c++17 -Isrc -Isrc/include -Isrc/osdep \
  $(pkg-config --cflags sdl3) -o "$tmp/test" \
  tests/zz9000_sdk_pcm_test.cpp src/zz9000_sdk*.cpp \
  $(pkg-config --libs sdl3) -lz -lpthread

export SDL_AUDIO_FREQUENCY=48000 SDL_AUDIO_CHANNELS=2 SDL_AUDIO_FORMAT=S16LE
export SDL_AUDIO_DEVICE_SAMPLE_FRAMES=480
SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy "$tmp/test"
SDL_AUDIO_DRIVER=disk SDL_AUDIODRIVER=disk SDL_AUDIO_DISK_TIMESCALE=1 \
  SDL_AUDIO_DISK_OUTPUT_FILE="$tmp/pcm.s16le" "$tmp/test" "$tmp/pcm.s16le"
SDL_AUDIO_DRIVER=disk SDL_AUDIODRIVER=disk SDL_AUDIO_DISK_TIMESCALE=1 \
  SDL_AUDIO_DEVICE_SAMPLE_FRAMES=4096 SDL_AUDIO_DISK_OUTPUT_FILE="$tmp/large.s16le" \
  "$tmp/test" "$tmp/large.s16le" large-buffer
