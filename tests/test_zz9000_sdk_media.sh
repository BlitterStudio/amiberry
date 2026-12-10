#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$"
video="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mpg"
audio_only="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.audio.mpg"
vp8="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.vp8.webm"
vp9="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.vp9.webm"
mkv="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mkv"
ps="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.vob"
lpcm="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.lpcm.vob"
audio_ac3="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.audio.ac3.mpg"
interlaced="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.interlaced.vob"
large="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.large.vob"
large_odd_half="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.large_odd_half.vob"
truncated="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.truncated.webm"
offset="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.offset.webm"
mkv_pcm="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.pcm.mkv"
mkv_mp3="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mp3.mkv"
mkv_pcm_big="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.pcm_big.mkv"
switch_a="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.switch_a.mp2"
switch_b="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.switch_b.mp2"
switch="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.switch.vob"
ac3_51="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.ac3_51.vob"
held="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.held.vob"
ts_mpeg1="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mpeg1.ts"
ts_two_audio="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.two_audio.ts"
mp2ps="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mp2.vob"
ts_mpeg2="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.mpeg2.ts"
video_only="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.video_only.mpg"
ts_big="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.big.ts"
subpicture="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.subpicture.mpg"
subpicture_vob="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.subpicture.vob"
subpicture_gop="${TMPDIR:-/tmp}/zz9000_sdk_media_test.$$.subpicture_gop.vob"
trap 'rm -f "$out" "$video" "$audio_only" "$vp8" "$vp9" "$mkv" "$ps" "$lpcm" "$audio_ac3" "$interlaced" "$large" "$large_odd_half" "$truncated" "$offset" "$mkv_pcm" "$mkv_mp3" "$mkv_pcm_big" "$switch_a" "$switch_b" "$switch" "$ac3_51" "$held" "$ts_mpeg1" "$ts_two_audio" "$mp2ps" "$ts_mpeg2" "$video_only" "$ts_big" "$subpicture" "$subpicture_vob" "$subpicture_gop"' EXIT
. tests/lib/zz9000_sdk_build.sh
zz9000_sdk_compile "$out" tests/zz9000_sdk_media_test.cpp
# Black pictures make every blended byte predictable; a nonzero stream
# PTS makes raw-time cues distinguishable from the session's derived clock.
make_subpicture_fixture() {
	ffmpeg -nostdin -loglevel error -y -f lavfi -i 'color=c=black:s=64x48:r=25' \
		-frames:v 5 -an -c:v "$1" -pix_fmt yuv420p -color_range tv -g "${4:-1}" -bf 0 \
		-output_ts_offset 5 -f "$2" "$3"
}
make_subpicture_fixture mpeg1video mpeg "$subpicture"
"$out" --subpicture "$subpicture" 1
make_subpicture_fixture mpeg2video vob "$subpicture_vob"
"$out" --subpicture "$subpicture_vob" 2
# Five pictures (I P P P I), small enough that only the first has a PES PTS.
make_subpicture_fixture mpeg2video vob "$subpicture_gop" 4
"$out" --subpicture-skip "$subpicture_gop"
if [[ ${1:-} == --subpicture ]]; then
	exit 0
fi
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=1' -c:v mpeg1video -q:v 4 -c:a mp2 -b:a 128k -f mpeg "$video"
# FFmpeg builds without libvorbis (Homebrew 9.x) still ship the native
# experimental Vorbis encoder; it needs stereo input and -strict -2.
vorbis_args=libvorbis
# Capture the list first: with pipefail, grep -q closing the pipe early makes
# ffmpeg die of SIGPIPE, which would read as "no libvorbis".
encoders=$(ffmpeg -hide_banner -encoders 2>/dev/null)
if ! grep -q libvorbis <<<"$encoders"; then
	vorbis_args='vorbis -strict -2'
fi
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=1' -c:a mp2 -b:a 128k -f mpeg "$audio_only"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=3' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=3' -ac 2 -c:v libvpx -deadline realtime -cpu-used 8 -c:a $vorbis_args "$vp8"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=3' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=3' -c:v libvpx-vp9 -row-mt 1 -cpu-used 8 -c:a libopus "$vp9"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=44100:duration=1' -c:v mpeg2video -pix_fmt yuv420p -c:a mp2 "$mkv"
# Matroska carries LPCM as A_PCM/INT/LIT and MPEG audio of any layer.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=1' -ac 2 -c:v mpeg2video -pix_fmt yuv420p -c:a pcm_s16le "$mkv_pcm"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=1' -c:v mpeg2video -pix_fmt yuv420p -c:a libmp3lame "$mkv_mp3"
# One 600 KB PCM block, larger than the decoder's whole audio queue.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=4' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=4' -ac 2 -af asetnsamples=n=150000 -c:v mpeg2video -pix_fmt yuv420p -c:a pcm_s16le "$mkv_pcm_big"
# MP2 that changes from 48 kHz mono to 44.1 kHz stereo halfway through.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=1' -ac 1 -c:a mp2 "$switch_a"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'sine=frequency=660:sample_rate=44100:duration=1' -ac 2 -c:a mp2 "$switch_b"
cat "$switch_a" "$switch_b" > "$switch.mp2"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=2' -i "$switch.mp2" -c:v mpeg2video -pix_fmt yuv420p -c:a copy -f vob "$switch"
rm -f "$switch.mp2"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=1' -c:v mpeg2video -pix_fmt yuv420p -c:a ac3 -f vob "$ps"
# 5.1 AC-3, which the card downmixes to stereo.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=1' -filter_complex '[1:a]pan=5.1|c0=c0|c1=c0|c2=c0|c3=c0|c4=c0|c5=c0[a]' -map 0:v -map '[a]' -c:v mpeg2video -pix_fmt yuv420p -c:a ac3 -f vob "$ac3_51"
# Three seconds of stereo PCM is several times the test's PCM ring.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=3' -ac 2 -c:a ac3 -f vob "$audio_ac3"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=1' -c:v mpeg2video -pix_fmt yuv420p -c:a pcm_dvd -f vob "$lpcm"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -c:v mpeg2video -flags +ilme+ildct -pix_fmt yuv420p -an -f vob "$interlaced"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=1280x720:rate=10:duration=1' -c:v mpeg2video -pix_fmt yuv420p -an -f vob "$large"
# 1282 / 2 = 641: the half-size row must still end on a whole YUY2 pair.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=1282x720:rate=10:duration=1' -c:v mpeg2video -pix_fmt yuv420p -an -f vob "$large_odd_half"
dd if="$vp8" of="$truncated" bs=1 count=512 status=none
# Timestamps starting at 5 s: the audio clock must keep that origin.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=3' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=3' -ac 2 -c:v libvpx -deadline realtime -cpu-used 8 -c:a $vorbis_args -output_ts_offset 5 "$offset"
# Four seconds of VOB: the muxer interleaves audio well behind its video.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=4' -f lavfi -i 'sine=frequency=440:sample_rate=48000:duration=4' -ac 2 -c:v mpeg2video -pix_fmt yuv420p -c:a ac3 -f vob "$held"
# Transport Streams are the same elementary streams remuxed, so the pictures and
# the sound must match the Program Stream's: 188-byte packets, 192-byte (M2TS)
# ones made from them by the test, and a second audio stream that is not followed.
ffmpeg -nostdin -loglevel error -y -i "$video" -c copy -f mpegts "$ts_mpeg1"
ffmpeg -nostdin -loglevel error -y -i "$video" -an -c:v copy -f mpeg "$video_only"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=1' -f lavfi -i 'sine=frequency=880:sample_rate=44100:duration=1' -map 0:v -map 1:a -map 2:a -c:v mpeg1video -q:v 4 -c:a mp2 -b:a 128k -f mpegts "$ts_two_audio"
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'testsrc2=size=160x120:rate=25:duration=1' -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=1' -c:v mpeg2video -pix_fmt yuv420p -c:a mp2 -f vob "$mp2ps"
ffmpeg -nostdin -loglevel error -y -i "$mp2ps" -c copy -f mpegts "$ts_mpeg2"
# About 9 MB of noisy MPEG-2, more than the FFmpeg decoder's 4 MiB input queue.
ffmpeg -nostdin -loglevel error -y -f lavfi -i 'color=c=gray:s=320x240:r=25,noise=alls=100:allf=t+u' -t 6 -c:v mpeg2video -pix_fmt yuv420p -b:v 12M -minrate 12M -maxrate 12M -bufsize 2M -f mpegts "$ts_big"
"$out" "$video" "$audio_only"
"$out" --protocol "$video" 160 120
"$out" --ts "$video" "$ts_mpeg1" 1 1 160 120
"$out" --m2ts "$video" "$ts_mpeg1" 1 1 160 120
"$out" --ts "$video" "$ts_two_audio" 1 1 160 120
# The same picture stream with audio not asked for: the Transport Stream's audio
# is not followed, and the Program Stream it makes declares none.
"$out" --ts "$video_only" "$ts_mpeg1" 1 0 160 120
"$out" --ts "$mp2ps" "$ts_mpeg2" 2 1 160 120
"$out" --ts "$mp2ps" "$ts_mpeg2" 2 0 160 120
"$out" --shared "$video" 1 1 160 120
"$out" --shared "$ts_mpeg1" 1 3 160 120
"$out" --shared "$mp2ps" 2 1 160 120
"$out" --shared "$ts_mpeg2" 2 3 160 120
"$out" --ts-backpressure "$ts_big"
"$out" --av "$vp8" 3 2 5 0 1 160 120
"$out" --av "$vp9" 4 2 4 0 1 160 120
"$out" --av "$mkv" 2 2 1 0 1 160 120
"$out" --av "$mkv_pcm" 2 2 2 0 1 160 120
"$out" --av "$mkv_mp3" 2 2 1 0 1 160 120
"$out" --av "$mkv_pcm_big" 2 2 2 0 1 160 120
"$out" --av "$switch" 2 1 1 0 1 160 120
"$out" --av "$ps" 2 1 3 0 1 160 120
"$out" --av "$ac3_51" 2 1 3 0 1 160 120
"$out" --av "$lpcm" 2 1 2 0 1 160 120
"$out" --av "$audio_ac3" 2 1 3 0 0 160 120
"$out" --av "$interlaced" 2 1 0 0 1 160 120
"$out" --av "$large" 2 1 0 0 1 1280 720
"$out" --av "$large_odd_half" 2 1 0 0 1 1282 720
"$out" --av "$truncated" 3 2 5 1 1 160 120
"$out" --av "$offset" 3 2 5 0 1 160 120
"$out" --held-video "$held"
