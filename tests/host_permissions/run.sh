#!/usr/bin/env bash
# Pass the binary from a build configured with -DAMIBERRY_HOST_PERMISSION_TESTS=ON.
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$1" "$work/emulator"
cd "$work"
touch amiberry.portable
ln -s "$repo/data" data
ln -s "$repo/roms" roms
mkdir -p media vol/d
printf Hello > vol/f
printf World > vol/d/g
truncate -s 901120 media/a.adf
printf B > media/b.adf
truncate -s 901120 media/b.adf
truncate -s 2097152 media/drive.hdf media/other.hdf
export HOME="$work" AMIBERRY_HOME_DIR="$work" AMIBERRY_TEST_HOME="$work"
export SDL_VIDEO_DRIVER=offscreen SDL_VIDEODRIVER=offscreen SDL_RENDER_DRIVER=software
export SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy LIBGL_ALWAYS_SOFTWARE=1
if ! timeout 20 ./emulator --model A500 -G -s use_gui=no -s sound_output=none \
        -s kickstart_rom_file=:AROS > emulator.log 2>&1 || [[ ! -f passed ]]; then
    cat emulator.log >&2
    if [[ -f failed ]]; then cat failed >&2; fi
    exit 1
fi
[[ $(cat vol/f) == Hello && ! -e vol/missing && ! -e vol/d/missing ]]
echo 'PASS host permission handlers'
