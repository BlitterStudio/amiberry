#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/zz9000_sdk_pcm.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
# Build native AHI without any optional codecs, even when they are installed.
. tests/lib/zz9000_sdk_build.sh
ZZ9000_SDK_CORE_ONLY=1 zz9000_sdk_compile "$tmp/test" tests/zz9000_sdk_pcm_test.cpp

export SDL_AUDIO_FREQUENCY=48000 SDL_AUDIO_CHANNELS=2 SDL_AUDIO_FORMAT=S16LE
export SDL_AUDIO_DEVICE_SAMPLE_FRAMES=480
SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy "$tmp/test"
SDL_AUDIO_DRIVER=disk SDL_AUDIODRIVER=disk SDL_AUDIO_DISK_TIMESCALE=1 \
  SDL_AUDIO_DISK_OUTPUT_FILE="$tmp/pcm.s16le" "$tmp/test" "$tmp/pcm.s16le"
SDL_AUDIO_DRIVER=disk SDL_AUDIODRIVER=disk SDL_AUDIO_DISK_TIMESCALE=1 \
  SDL_AUDIO_DEVICE_SAMPLE_FRAMES=4096 SDL_AUDIO_DISK_OUTPUT_FILE="$tmp/large.s16le" \
  "$tmp/test" "$tmp/large.s16le" large-buffer
