# ZZ9000 SDK services

The emulated ZZ9000 exposes the SDK v2 mailbox discovery registers and a
polling completion ring. Amiberry targets the
[SDK of firmware commit 5e6d867e28bd](https://github.com/BlitterStudio/zz9000-firmware/tree/5e6d867e28bd/sdk)
and advertises only the services it implements. Guest clients that support
older firmware can use their existing fallback paths.

## Build options

| Feature | Needs |
|---|---|
| MP3 streams and one-shot `DECODE_MP3` | mpg123 and AHI support |
| FLAC and Ogg Vorbis audio streams | FFmpeg (`USE_FFMPEG`, default on) |
| MPEG-2, WebM and Matroska media sessions, MPEG-2 in a Transport Stream | FFmpeg, Zorro III |
| WebP stills and animations | libwebp with libwebpdemux (`USE_WEBP`, default on) |
| JPEG/PNG sessions and one-shot PNG, MPEG-1 media (Program and Transport Stream), shared-buffer output, surfaces, console encoder | always built |
| Raw DEFLATE, zlib, gzip, LZMA-alone, LZMA2, and LHA decompression | always built; LHA batching requires Zorro III |
| ZZ9000 SDK crypto offload | OpenSSL 3 `libcrypto` (`USE_ZZ9000_CRYPTO`, default on for supported desktop builds) |

FFmpeg 5.1 or newer is required. It is no longer tied to `USE_VIDEOGRAB`;
genlock video input still uses it when both are enabled. Android, iOS, the
Mac App Store build and the libretro core build without FFmpeg. Windows
ARM64 builds do not include FFmpeg either, because vcpkg's FFmpeg port does
not build for `arm64-mingw-dynamic`. Android, iOS and Windows ARM64 include
libwebp; the libretro core does not.

One-shot MP3 decode (`0x0500`) uses the same mpg123 gate as MP3 streams.
Android and iOS build mpg123 from source. Windows ARM64 forces
`USE_MPG123` off because the vcpkg port does not build for
`arm64-mingw-dynamic`, and the libretro makefile does not link mpg123.
Those builds do not advertise `ZZ9K_CAP_AUDIO_DECODE` (bit 7) on any path,
and `0x0500` answers `UNSUPPORTED`. The SDK audio path is compiled only
when `HAVE_MPG123`, `AHI` and not `LIBRETRO` are all set, so linking
mpg123 into the libretro core would still not serve `0x0500`.

## Discovery and memory

Discovery, service queries, and bounded shared-buffer allocation work on both
board models. Zorro II additionally answers the aperture-info handshake
(`0x111C`/`0x111E`) and the aperture layout query that current
`zz9k.library` builds use. Diagnostics, firmware modules and AAR apps
are not advertised. Current clients treat those services as optional.

The mailbox sits where the firmware places it, in the main board aperture:
ARM `0x08100000` with 64-entry rings on Zorro III, and ARM `0x005DF480` with
22-entry rings (ending at board offset `0x3F0000`) on Zorro II. Every SDK
client maps that range the same way. The older board-`0xD000` placement went
through the mapped-I/O window, whose ARM address the SDK moved from
`0x3FE40000` to `0x3FF70000` in October 2026, so it only worked with one
generation of clients.

The Zorro III model reserves a shared-buffer heap near the top of its 128 MB
board memory and also accepts card-only media allocations of up to 64 MiB
(`ZZ9K_ALLOC_MEDIA`), which ZZPlay's `--preload` option copies the file into
with `MEM_COPY` before playback. The Zorro II model provides a 61 KiB
(`0xF480`) host-visible staging window below the mailbox. The RC1 driver
acknowledges the generation-2 layout, leaving a 16 KiB host heap and
reserving the space up to the mailbox for native direct PCM. Guests that
need more than 16 KiB of staging must split the transfer or use a software
fallback. The [Zorro II PIP pool](zz9000.md#picture-in-picture) is separate
from both the staging heap and the PCM ring.
Amiberry leaves the legacy layout in place if a live allocation or SDK
audio session still uses that space; the driver can acknowledge again
after it is released. Card-only allocations are unaffected. Both models
reset the mailbox and release every session, worker thread and buffer on
board reset or removal.

`zz9k.library` revision 38 and later tags every mailbox entry with its
opener's client ID (flags bits 5-15) and sends `CLIENT_RELEASE` (`0x0006`)
when that opener's last close comes. Amiberry then closes the client's
image, media, audio and decompression sessions and frees the buffers and
surfaces it allocated. A program that exits without closing a session no
longer keeps the card busy until a reset. An untagged entry (client ID 0) or one
with a payload is `BAD_REQUEST`, as on the card; older libraries send only
untagged entries and never use the op. Unlike the card, which frees
everything the client allocated, Amiberry keeps a buffer or surface that
another client's live session still uses: an image tile buffer or
destination surface, or a media PCM ring, the cases where `FREE_SHARED` and
`FREE_SURFACE` answer `BUSY`. It passes to the client that owns that
session and is freed when that client is released. Audio stream rings are
freed with their owner, since a stream keeps the ring it resolved at begin.
The op never answers `BUSY`, because `zz9k.library` sends it again on
`BUSY`.

## Audio streams

The audio-stream service implements begin, codec-aware begin (`BeginEx`),
feed, read, play, stop, close and per-stream gain, and keeps up to four
concurrent sessions like the card's four stream slots; a begin against a
full table answers `NO_MEMORY`. MP3 sessions use mpg123; the legacy begin
opcode and `BeginEx` with the MP3 codec produce identical PCM. FLAC (8 to
192 kHz, up to 24 bits, mono or stereo) and Ogg Vorbis (8 to 96 kHz, mono
or stereo) are decoded incrementally with FFmpeg as the guest feeds them,
so large files are never held in host memory. As on the card, input waits
in the session's input ring until PCM space lets the decoder take it: a
feed is refused only when it does not fit that ring (still `OK`, with the
BACKPRESSURE result flag), and `bytes_consumed` counts decoded input.
Undecodable MP3 data never faults a session — the card's minimp3 consumes
nothing and waits — and the input ring of any open session can be freed,
because the session keeps the ring it resolved at begin. FLAC sessions can
return S16LE, S16BE or S32BE; Vorbis sessions return S16LE or S16BE.
Playback (`Play`) binds one session at a time; a `Play` for a different
session while one is bound answers `BUSY`, exactly as the card's single
output pump does.

MHI's S16LE stream plays through the selected Amiberry playback device on a
host output stream separate from the board's AHI path. The per-stream gain
applies to that output.
Without a reduction request, `mpega.library` reads MP3 PCM in S16BE at the
source rate and channel count.

**Stream rate and channel reduction**

The audio service reports `ZZ9K_SERVICE_FLAG_AUDIO_STREAM_REDUCE` (bit 27)
on Zorro II and Zorro III when the build can decode MP3, FLAC or Vorbis
streams. Check the codec's own service flag as well. Both `Begin` (MP3)
and `BeginEx` accept the reduction fields for S16LE and S16BE. Requests for
more than two channels or for reduction with an S32 format return
`UNSUPPORTED`. The one-shot `DECODE_MP3` call does not support reduction.

With either field set, reduction starts from the source PCM. A zero
`output_channels` keeps the source layout; 1 averages stereo as
`(L + R + 1) >> 1` and 2 duplicates mono. A zero `output_hz` keeps the
source rate. Otherwise the decoder uses the first divisor of 1, 2 or 4
that fits under the requested maximum, or 4 if none fits. The reply
reports the resulting rate rounded to the nearest hertz, and the ring
keeps the requested byte order. Setting both fields to zero keeps the
existing stream behavior, including the 48 kHz stereo S16LE MP3 path
used by MHI.

The card's 59-tap filter runs once for divisor 2 and twice for divisor 4.
History and phase carry across feeds and reads. EOF leaves the filter
tail unpublished. The reported rate and channel count remain zero until
the decoder reads the stream header. Cursors and water marks count
reduced PCM bytes, and read acknowledgements must cover whole output frames.
`high_water_bytes` limits PCM publication per call; a mark smaller than one
frame still allows one frame. A bound stream refills automatically at or
below `low_water_bytes`; a zero mark refills when the ring is empty.

On native AHI builds the audio service lists 28 opcodes, `0x0500` to
`0x051b`. The RC1 voice engine (`0x0518` to `0x051b`) accepts sample
uploads and timestamped commands on Zorro II and Zorro III. The voice
feature flags are clear on libretro and builds without AHI. See
[Hardware-mixing modes](zz9000-audio.md#hardware-mixing-modes) for the guest
driver and output behavior.

On native AHI builds, `FABRIC_STATE_GET` (`0x0512`), `RING_ACQUIRE`
(`0x0513`), and `RING_RELEASE` (`0x0514`) manage direct audio slots. Zorro
III has two 61,440-byte rings. Zorro II has one 46,080-byte ring after the
driver acknowledges the generation-2 layout; a request for a second slot
returns `BAD_REQUEST`. Each grant has two 64-byte control lines. Both boards
accept 48 kHz bypass or 8, 12, 16, 22.05, 24, 32, 44.1 or 48 kHz source-rate
stereo PCM.
Source-rate leases accept either S16 byte order. A released, revoked, or
reset lease cannot consume new data from the old generation. An
`IDLE_PAUSED` lease keeps its grant without a heartbeat while the producer
is paused.

Builds with mpg123 and FFmpeg also accept the codec-ring flag. Each stream
starts at a byte cursor and identifies raw PCM, MP3, native FLAC or Ogg
Vorbis. End-of-stream is reported after the last scheduled samples play.
A new marker can replace the track or append the next copy without
discarding the queued tail. A codec-ring request on a build without both
decoders returns `BAD_REQUEST` so WHDLoad.Audio retries with WAV.

The audio output clock (`0x0517`) reports retired and queued frames at
48 kHz for SDK streams bound with `STREAM_PLAY`, including ZZPlay's on-card
audio and ZZ9000 MHI playback. It counts frames consumed by SDL, not frames
still waiting in the guest ring or samples reaching the host speakers.
Pausing emulation leaves the queued frames intact. Stop and close discard
the queued tail without advancing the clock. The retired count carries
across tracks and resets when the board resets.

The clock needs native SDK stream playback. Legacy AX, direct PCM rings and
voice sessions keep their own playback timing. The clock returns
`UNSUPPORTED` if one of those paths is active without a bound SDK stream.
Scene and meter commands (`0x0509` to `0x050e`), including the card's stereo
separation control, return `UNSUPPORTED`. Amiberry's Stereo separation
preference affects Paula, not ZZ9000AX playback.

`DECODE_MP3` (`0x0500`) is the card's one-shot path (`handle_decode_mp3`,
`mp3_decode_compute`), and only when mpg123 is compiled in. A payload
shorter than 48 bytes, a zero source, a source above 16 MiB, a destination
shorter than 2 bytes, or a flag other than `EXPECT_END` is `BAD_REQUEST`.
A missing buffer is `BAD_HANDLE`. An output format other than S16LE or
S16BE is `UNSUPPORTED`. A requested rate or channel count that is nonzero
and differs from the stream is `UNSUPPORTED`: there is no resampling.
`EXPECT_END` works as on the card since firmware PR 305
(`mp3_expect_end_ok`): with it, a stream that does not end cleanly is
`BAD_REQUEST` (the output is then undefined). That is a cut-off last frame,
bytes after the last frame that are no tag, or a Xing or Info header that
counts other frames than the stream holds. An ID3v2 tag in front and an
ID3v1 (with `TAG+`) or APEv2 tag (with or without header) behind are not a
fault; a Lyrics3 tag is not recognised. A damaged frame in the middle is
skipped without the flag or with it. mpg123 does not report these, so
Amiberry checks the end itself: it recognises the tags, walks the frame
headers (layers I to III, resyncing over damaged bytes as the decoder does),
and compares the frame count with a Xing or Info header's. A file cut off
exactly between two frames is refused only when such a header declares the
count, as on the card. Running out of output space first is not a fault, and
skips the check. Without the flag the same input decodes what it can and
succeeds. Once the audio is decoded `bytes_consumed` is the whole source
length, tags and a cut-off frame included, and END is set, as on the card;
`bytes_consumed` is short of it only when the output filled first.
The destination
capacity is rounded down to an even length. The reply is the 48-byte
`SDKAudioDecodeResultPayload` the SDK decoder requires: bytes consumed,
bytes written, sample rate, channels, the requested sample format, frames
written, and the END flag when the input was consumed. mpg123 fills the
destination until it is full or the input ends. It has no minimp3 parse
cursor, so when the output filled first `bytes_consumed` is the fed length
less what mpg123 still holds (`MPG123_BUFFERFILL`): on a file of a few frames
that can read as fully consumed where the card, which does not count the
frame its output ended in, would not. Bit 7 is set in the
mailbox capability word, the audio service word, and the Zorro III video
service word only in a build that can serve this op.

## Decompression offload

The codec service (`0x0600`–`0x0605`) supports raw DEFLATE, zlib, gzip,
LZMA-alone, LZMA2, and per-member LHA on both board models. `zz9k-archive`
can offload supported payloads without changing which archive layouts it
can read. LZMA dictionaries are limited to 64 MiB per decoder. Amiberry
does not advertise LZ4.

A one-shot decode writes into a shared destination. For DEFLATE, zlib, gzip,
and LZMA, the test request returns the decoded length and CRC32 without
allocating that destination.
Streams can read from a preloaded shared buffer or from a reusable input
buffer fed in chunks. Keep the current input valid until the card consumes
it. Each read reports cumulative compressed bytes consumed and the decoded
bytes written by that call. The final result includes the stream CRC32.
The advertised output limit applies across all reads.

For LHA `-lh1-`, `-lh5-`, `-lh6-`, and `-lh7-`, the guest passes the exact
packed and unpacked member sizes to the one-shot decode. The result carries
the member's LHA CRC16 instead of CRC32. For `zz9k-archive t`, the destination
stays on the card and the guest compares the checksum without reading back
the decoded file. Members that do not fit fall back to guest software.

On Zorro III, guests can use `DECOMPRESS_BATCH` (`0x0606`) to test or extract
multiple LHA members in one call. Test mode discards output on the card.
Extract mode writes to the shared arena. Each member has its own status,
size, and CRC16; the guest checks the CRC16 against the archive. A rejected
member does not stop the rest of the batch.

A batch can describe up to 1,024 members. Amiberry returns `BUSY` without
changing the arena if the valid members would exceed 64 MiB total packed
input or 64 MiB total decoded output. The guest can fall back to per-member
decoding. Zorro II does not advertise batching.

The stock RC1 `zz9k-archive` tests and extracts ordinary LHA files one
member at a time, even on Zorro III. It uses the batch command only in
its in-memory fallback, and has no command-line option to select it.

## Surfaces

`ALLOC_SURFACE` (`0x0200`) follows `handle_alloc_surface`. A zero width or
height, an unknown format, `PLANAR`, a pitch shorter than one row, or a
surface larger than 32 MiB is `BAD_REQUEST`. A full table (four surfaces)
or no board space is `NO_MEMORY`. `ARM_LOCAL` (flag 16) keeps the pixels
in host memory and clears `CPU_VISIBLE`. Any other allocation is
CPU-visible: the pixels live in board memory, the guest reads and writes
them through the Zorro window, and the reply sets `CPU_VISIBLE` (flag 1).
`FRAMEBUFFER`, `DISPLAYED` and `SHARED_BUFFER` are stored as given. A
pitch of 0 means the minimum row size. Supported formats are RGB565,
ARGB8888, RGBA8888, INDEX8, RGB555, BGRA8888, RGB888 and YUV422CGX.

`FREE_SURFACE` refuses a missing handle (`BAD_HANDLE`) and a surface an
image session still uses (`BUSY`). `MAP_FRAMEBUFFER_SURFACE` returns
handle `0x80000000` for the live RTG framebuffer. `FILL_SURFACE` rejects
any flag (`UNSUPPORTED`) and a rectangle outside the surface
(`BAD_REQUEST`). The framebuffer handle is valid for fill, copy and scale.

`COPY_SURFACE` (`0x0204`) follows `handle_copy_surface` and
`sdk_surface_copy_rect`. The payload is 48 bytes. A missing source or
destination, including the framebuffer handle when no mode is set, is
`BAD_HANDLE`. Any flag, or a format mismatch, is `UNSUPPORTED`. A
rectangle outside either surface, a short pitch, or a format with no byte
size (YUV422CGX) is `BAD_REQUEST`. Each row is copied with `memmove`,
bottom-up when the destination is the same storage and starts on a lower
row, so an overlapping same-surface copy keeps the source bytes. A
successful copy into the framebuffer is a redraw from `poll`, as a fill
or a scale into the framebuffer is.

`QUERY_PALETTE` (`0x0205`) follows `handle_query_palette` and
`sdk_palette_pack_be`. The payload is at least 24 bytes. Flag bits other
than `SECONDARY` are `BAD_REQUEST`; `SECONDARY` is `UNSUPPORTED`, because
the secondary CLUT is not shadowed. `count` must be 1 to 256 and
`start + count` must not pass 256, or the answer is `BAD_REQUEST`. A
missing destination buffer, or a window that does not fit it, is
`BAD_HANDLE`. The `surface` field is accepted and ignored: the palette is
display-global. Entries are consecutive big-endian `0x00RRGGBB` words in
the caller's buffer. The shadow has 256 entries and is updated whenever
the RTG driver writes a primary CLUT entry (`set_palette_entry`). The
card's shadow is a static table that keeps its contents over an Amiga
reset, so after `reset()` clears it the board refills it from its CLUT.
The card fills its shadow from the RTG driver's DMA `SET_PALETTE`
operation (`dma_rtg.c`); Amiberry also fills it from the register-based
palette writes, which the card does not shadow.
The surface service advertises `ZZ9K_SERVICE_FLAG_SURFACE_PALETTE_QUERY`
on Zorro III only, with an opcode count of 6, as the card does since
firmware PR 302: only the Zorro III path loads the CLUT through the DMA
`SET_PALETTE` op the card shadows, so on Zorro II the shadow never fills.
On a Zorro II board the flag is clear and `QUERY_PALETTE` answers
`UNSUPPORTED` before it looks at the payload length or any argument.

## Images

`SCALE_IMAGE` (`0x0400`) is the clipped scaler with the destination
rectangle as the clip, and it ignores its flags word. Same-format scaling
is nearest for every format that has a byte size, and bilinear for the
4-byte formats. Across formats, only BGRA8888 to RGB565 or RGB555 is
accepted. A same-surface scale, any other format pair, or a filter above
bilinear is `UNSUPPORTED`. `SCALE_IMAGE_CLIPPED` (`0x0407`) is the same
scaler with an explicit clip; a nonzero flags word is `UNSUPPORTED`. An
empty clip intersection succeeds and writes nothing. A scale that changes
the framebuffer is a redraw.

`DECODE_JPEG` (`0x0401`) follows `handle_decode_jpeg`: the picture at its
own size, never scaled, into the destination rectangle. A destination
width or height of 0 runs to the surface edge. The output format must be
the surface's, and must be ARGB8888, RGBA8888, BGRA8888 or RGB888. Any
flag is `UNSUPPORTED`. A picture that is not a JPEG, or that does not fit
the rectangle, is `IO_ERROR`. The reply is the 48-byte
`SDKImageDecodeResultPayload`. A decode into the framebuffer is a redraw.
`DECODE_PNG` (`0x0402`) follows `handle_decode_png`, the session decoder
run start to finish, with the request and reply layout of `DECODE_JPEG`
and the image service flag `ZZ9K_SERVICE_FLAG_IMAGE_PNG_ONE_SHOT` (bit 30).
The picture keeps its own alpha: ARGB8888, RGBA8888 and BGRA8888 take it as
it is in the PNG, RGB888 drops it. The answers are those of a PNG session:
`FIT` is `UNSUPPORTED` (PNG has no fitting), any other flag bit than
`PRESERVE_ASPECT`, which is accepted and changes nothing, is `BAD_REQUEST`.
A picture that is not a PNG, or is cut short, is `IO_ERROR`; one with a side
above 8192 pixels, more than 24 megapixels, or larger than the rectangle is
`BAD_REQUEST` (`DECODE_JPEG` calls a picture that does not fit `IO_ERROR`).
The checks before the decode run in the card's order: a missing buffer or
surface, then the output format against the surface's (`UNSUPPORTED`), the
source range and the rectangle (`BAD_REQUEST`), then the flags and whether
the format is one of the four above. A decode into the framebuffer is a
redraw. `DECODE_GIF` (`0x0403`) answers `UNSUPPORTED`, as the card does.

Streaming JPEG, PNG and WebP sessions still feed tiles or an SDK surface
for the picture DataTypes and SDK viewers. WebP inputs follow the firmware
limits: 8 MiB of input, 8192 pixels per side, 6 megapixels per canvas, and
for animations 256 frames. Animated WebP sessions step frames with next,
present, retire and restart, report frame durations and loop counts, and
present YUV422CGX frames to the Picasso96 video window. When a still WebP
session completes, the reply carries the decoded canvas as its tile size and
byte count, in every output mode; later empty feeds answer `COMPLETE` with
no tile.

## Media sessions

On Zorro III the video service plays:

- MPEG-1 Program Stream with MP2 audio, decoded by pl_mpeg (always built);
- MPEG-1 in an MPEG Transport Stream, the same decoder behind the Transport
  Stream front end described below (always built);
- MPEG-2 Program Stream and VOB files with AC-3, DVD LPCM or MP2 audio,
  including audio-only and video-only sessions;
- MPEG-2 in a Transport Stream with MP2 audio or none;
- WebM with VP8 or VP9 video and Opus or Vorbis audio;
- Matroska with MPEG-1, MPEG-2, VP8 or VP9 video and the same audio codecs.

Everything except MPEG-1 is decoded by FFmpeg on one worker thread per
session. ZZPlay streams the file through a bounded input queue; the media
write reply reports the cumulative number of accepted bytes, and decoding
begins as soon as the stream headers arrive rather than at end of file.
Like the card's video FIFO, the worker demuxes up to 1 MiB of video ahead
of the decoded-frame queue, so audio that a Program Stream carries behind
its pictures keeps decoding while the guest holds a frame. Once all input
and EOF have arrived, DECODE answers BUSY rather than NEED_INPUT until the
worker has caught up.
Decoded frames are packed to YUY2 for the Picasso96 video window. Interlaced
frames are blended, and frames too large for the window are packed at half
size. A window with a planar YUV420P source cannot take them: PRESENT answers
`BUSY` (the card stages such pictures in its own buffers). Audio goes to the
session's S16BE PCM ring. Card-local AX media binding
is not advertised, so ZZPlay plays the sound through guest AHI. Zorro II video
sessions remain unadvertised because its video window aperture is not mapped
for this path.

The media status op (`0x0b0a`) answers eight card pages: timing (with the
timeline origin), audio, counters (decoded, presented and discarded frames
counted separately), audio output (zero underruns — there is no card-side
DMA pump here to starve), the overlay presentation path, per-stage
profiling, the shared-buffer output, and DVD subpictures. The presentation
page reports the PIP's flags and source,
destination and screen geometry packed into 16-bit pairs; because the
emulated PIP *is* the FPGA overlay plane, an active overlay always reports
the native path, and ZZPlay names it "native 1:1" or "native scaled" rather
than "card-local compositor". Profiling packs each stage as
`(microseconds << 32) | calls` measured around the real FFmpeg/pl_mpeg
decode, YUY2 pack, present copy and audio decode work; the NEON flag never
appears because the host packs in scalar C++. Pages above seven and nonzero
flags are rejected.

### DVD subtitles and menu highlights

The Zorro III video service advertises the ZZ9000 v3.0 RC1 subpicture API
with 17 opcodes. A player can send DVD SPU or INDEX8 units, timed colour
tables and menu highlights with `SUBPICTURE` (`0x0b0f`). Amiberry blends them
into the PIP or shared-buffer picture, before packing the shared picture into
its final pixel format. DVD SPU supports forced-only display; both formats
support nearest-neighbour and filtered scaling.

The player demuxes and submits the subtitle data. `STREAM` is unsupported,
as on the card. Timed units use raw 90 kHz stream timestamps, not the
session's playback clock.

With `HOLD_LAST`, `REFRESH` (`0x0b10`) redraws the last presented picture
with the current layer. It does not consume a decoded picture or advance
presentation counters. On a shared-buffer session it writes the next slot;
that slot is ready when the reply arrives. Changing the layer on a still
requires an explicit REFRESH. Status page 7 reports the active layer and the
outcome of the latest blend.

### Transport Stream sessions

Container id 3 (`ZZ9K_VIDEO_CONTAINER_MPEG_TS`) with MPEG-1 or MPEG-2 video
follows the card's `sdk_dvd_ts.c`. The input is 188-byte packets or 192-byte
M2TS packets (a 4-byte timestamp before each); the packet size is found from
three sync bytes one packet apart, and found again after damaged bytes. The
first program of the PAT is followed, and in its PMT the first video stream
of type `0x01` or `0x02` and the first audio stream of type `0x03` or `0x04`.
FFmpeg's `-mpegts_m2ts_mode 1` lists MPEG-1 video and MP2 as private data
(`0x06`). In 192-byte packets of a program with an `HDMV` registration, a
private PES that starts with an MPEG video sequence or audio frame header
fills a video or audio track the PMT types leave empty. The output waits for
that track, at most 1 MiB, so that the system header counts it.
Packets with the transport error flag, scrambled packets, packets without
payload and other streams are skipped, a repeated packet is ignored, and a
gap in the continuity counter of a followed stream drops the PES being
assembled. A PES header that an adaptation field splits over two packets is
collected from both (firmware PR 312). A PES with length 0 ends where the next
one starts. A stream with no PMT, or a PMT that names no MPEG video stream,
produces no pictures: the session reports `IO_ERROR` at DECODE, as a Program
Stream without video does.
Audio is `NONE` or `MP2`; Begin refuses AC-3 and LPCM with `UNSUPPORTED`, as
it does any other video codec, and a session with no audio codec ignores the
stream's audio.

pl_mpeg and FFmpeg's mpeg demuxer read Program Streams only, so the front end
(`zz9000_sdk_ts.cpp`) reassembles the PES packets and writes a Program Stream
of them: for MPEG-1, MPEG-1 packets with the PTS and the system header that
counts the streams pl_mpeg reads; for MPEG-2, the PES packets as they came
(DTS included) behind an MPEG-2 pack header. The pictures and the sound are
those of the same elementary streams in a Program Stream, which the tests
check. The write reply counts input bytes accepted, and accepts at most
64 KiB that the decoder has not taken yet, so a decoder that stops reading
stops the guest being accepted like a Program Stream session. Without FFmpeg
MPEG-2 in a Transport Stream is `UNSUPPORTED` at Begin, as in a Program
Stream. For MPEG-2 the FFmpeg demuxer probes 512 KiB instead of 4 KiB before
it names the streams, because a Transport Stream's audio can come after
several pictures of video; DECODE answers `NEED_INPUT` until it has them or
EOF arrives.

### Shared-buffer output

Begin with output format 2 (`ZZ9K_VIDEO_OUTPUT_SHARED_BUFFER`) writes each
presented picture to memory the guest reads, instead of the overlay, as the
card does (firmware PR 309; the video service lists 15 opcodes). An output
format other than 1 or 2 is `BAD_REQUEST`. The session never touches the
overlay: presentation page 4 reports it as not owned, and PRESENT needs no
overlay.

`OUTPUT_CONFIG` (`0x0b0e`) binds the slots: the 48-byte payload must have a
zero reserved word. An unknown session is `BAD_HANDLE`, an overlay session
`UNSUPPORTED`. Formats are RGB565, RGB555, INDEX8 and PLANAR, up to
1920x1088, with the card's checks in the card's order (`BAD_REQUEST` for a
malformed configuration, `UNSUPPORTED` for another surface format or for
error-diffusion dithering). The buffer must be a guest-visible one, not
card-only or media-class, and hold the slots; a host palette must lie in its
own buffer. The slot buffer and the palette buffer stay pinned (`FREE_SHARED`
answers `BUSY`) until the output is bound again or the session closes. The
reply is the main result with `bytes_written` set to the size of one picture.

PRESENT before `OUTPUT_CONFIG` is `BAD_REQUEST`. The conversion is the
card's (`sdk_media_output.c`, in `zz9000_sdk_media_output.cpp`) and gives the
same bytes: BT.601 limited range, each plane scaled vertically then
horizontally (bilinear, nearest, or a box average where an axis shrinks by two
or more), a 4x4 Bayer threshold for the ordered dither, the fixed palettes of
depths 1 to 8 or the nearest entry of a host palette. The tests compare it
with the firmware's converter on 25 pictures. A pl_mpeg picture is converted
from its planes. An FFmpeg picture is held as packed YUY2 with the chroma
rows repeated, so its planes are taken back from every second row, which is
exact for the 4:2:0 pictures FFmpeg sessions accept. Interlaced pictures are
not blended, as in the card's converter.

The card queues the conversion on core 1 and publishes the slot when it is
done; Amiberry converts inside PRESENT, so a picture is complete when the
reply arrives. The reply still carries `PRESENTED`, `OUTPUT_PENDING` and, for
the second slot, `OUTPUT_SLOT1`, and status page 6 never has `PENDING` set.
Pictures alternate slots 0, 1, 0, 1 with a nonzero stride; a new
configuration clears `COMPLETE` and starts at slot 0 again. Page 6 reports
the flags, the pictures written and presented, the newest conversion time in
microseconds and, in `value[3]`, the output flags accepted (all but
error-diffusion dithering). An overlay session reports zeros. Zorro II has no
video service, so it has no shared-buffer output either.

### Retired opcodes

`0x0b00` to `0x0b03` were the experimental video-session ops (firmware PR 304).
They answer `UNSUPPORTED` on both buses, whatever they carry, and the numbers
stay reserved. Amiberry never implemented them; the tests keep them so.

## Crypto offload

With OpenSSL 3, both boards expose the base crypto service (`0x0800`–`0x0802`):
SHA-1, SHA-256, HMAC with either hash, Poly1305, ChaCha20, and
ChaCha20-Poly1305. The AEAD operation uses an appended 16-byte tag.
A failed authentication leaves the destination unchanged, including when
it shares the input buffer.

AES-128-GCM and AES-256-GCM use the same AEAD operation. The service
advertises `ZZ9K_SERVICE_FLAG_CRYPTO_AES_GCM` only if the configured OpenSSL
provider supplies both key sizes.

On both boards, `CRYPTO_KX` (`0x0803`) supports X25519 when the configured
OpenSSL provider can perform it. The `ZZ9K_SERVICE_FLAG_CRYPTO_X25519` flag
advertises this path. The operation reads a 32-byte private scalar and a
32-byte peer point and writes a 32-byte shared secret. Passing the standard
base point derives a public key with the same operation. An all-zero shared
secret returns `BAD_REQUEST` and leaves the destination unchanged.

The same opcode supports P-256 on both boards. ECDH takes a 32-byte
big-endian private scalar and a 65-byte uncompressed SEC1 peer point. It
writes the shared point's 32-byte big-endian X coordinate. The `KEYGEN` flag
ignores the peer fields and derives a 65-byte uncompressed public point from
the supplied scalar. Service flags `ZZ9K_SERVICE_FLAG_CRYPTO_P256` and
`ZZ9K_SERVICE_FLAG_CRYPTO_P256_KEYGEN` advertise agreement and public-key
derivation separately. Invalid private scalars and peer points return
`BAD_REQUEST` without changing the destination.

`CRYPTO_VERIFY` (`0x0804`) supports ECDSA P-256/SHA-256 on both boards
when the configured OpenSSL provider can verify it. The RC1 AmiSSL
provider uses it when `ZZ9K_SERVICE_FLAG_CRYPTO_ECDSA_P256` is set and
otherwise verifies in software. The inputs are a precomputed 32-byte
digest, a 65-byte uncompressed SEC1 public point, and a 64-byte raw
`r || s` signature (not DER). As on the card, the operation uses those
fixed widths, ignores the descriptor length fields, and writes nothing to
shared buffers. The first result word is 1 for a valid signature and 0
for an invalid signature or public point, both with status `OK`.

RSA verification, signing and modular exponentiation are not supported.
The service is not built on Android, iOS, Mac App Store, or libretro.

## Console encoder

The console service (`0x8200`) encodes the live RTG framebuffer into RFB tile
updates for remote-console clients. It converts BGRA8888 or RGB565
framebuffers to big-endian RGB565 tiles, encodes 8-bit screens (reported as
INDEX8 surfaces) as CLUT8 tiles, refuses RGB555, and compresses tiles with
zlib when that makes them smaller. Tiles are always raw; the card's optional
XOR and copy-rectangle layers are not produced.

## Not emulated

SDK module and physical-card operations remain unadvertised and return
`UNSUPPORTED`. Archive parsing stays in the guest; the codec service handles
compressed data.

## Tests

`tests/test_zz9000_sdk.sh`, `tests/test_zz9000_sdk_audio.sh`,
`tests/test_zz9000_sdk_image.sh`, `tests/test_zz9000_sdk_media.sh` and
`tests/test_zz9000_sdk_console.sh` build the SDK against whichever optional
libraries `pkg-config` finds and generate their fixtures with the `ffmpeg`
command-line tool. `tests/test_zz9000_rtg.sh` drives the emulated board
through its registers: config keys and absent registers, transparent and
minterm copies, planar blits, narrow templates, the planar video window and
the vblank interrupt, with the pixel cases of the firmware's RTG tests.
`tests/test_zz9000_sdk_media_output.sh` and
`tests/test_zz9000_sdk_ts.sh` build the shared-buffer converter and the
Transport Stream front end alone. They cover mailbox completion, allocation, reset and
preload buffers; codec one-shot and streaming decode, test-only decode, LHA
CRC16 and per-member batch results, malformed batch rejection and Zorro II
fallback; MP3, FLAC and Vorbis PCM against FFmpeg-decoded references
and chunked feeding; exact RC1 rate and channel reduction in both byte
orders, partial reads, and water marks; the playback clock through pause,
drain and stop, including 12 kHz mono playback; one-shot MP3 decode (result fields,
S16BE against S16LE, rate and channel mismatch, a short destination); JPEG, PNG and WebP
pixels, limits and animation stepping; the one-shot PNG decode (exact pixels
and alpha in every format, palette, 16-bit and grayscale pictures, every
refusal, the framebuffer redraw); surface copy (including overlap,
bounds and a framebuffer redraw) and palette packing, with the query
advertised and served on Zorro III and refused on Zorro II; streaming playback
of every supported container and codec pair, truncated input, and
close/reopen; Transport Stream sessions against the same streams in a Program
Stream (188 and 192-byte packets, a second audio stream, no audio, MPEG-1 and
MPEG-2) and the front end on synthetic streams (PAT and PMT, damaged and
missing packets, unbounded PES packets, any input chunking); shared-buffer
output against the card's converter, every format, both slots, a host palette
and the whole `OUTPUT_CONFIG` protocol; the retired opcodes; and console tile
output.

`tests/test_zz9000_sdk_crypto.sh` checks mailbox discovery, published crypto
vectors, buffer bounds, AEAD authentication failure, and key agreement with
valid and invalid peers on both board models.

## Guest qualification

On the user's A4000 system drive, ZZPlay and AmigaAMP MHI playback, MPEGA
decoding, the JPEG and PNG picture DataTypes, the SDK viewer, and ZZPlay
MPEG-1/MP2 playback (pause, resume, resize, loop, longer clips) work with the
installed libraries. ZZPlay also played MPEG-2 Program Stream and VOB files
with MP2, AC-3 and LPCM audio (up to 1280x720), WebM VP8/Vorbis and
VP9/Opus, Matroska with MPEG-1, MPEG-2 and VP8 video, a 1920x1080 VP9 clip,
FLAC and Ogg Vorbis through AHI and through on-card output, animated WebP,
and preloaded playback; `zz9k-view` showed lossy, lossless and animated WebP.
A later run on a disposable copy of the same system, with drivers master
(`zz9k.library` 2.33, ZZPlay 0.6), passed the remaining checks: the WebP
picture DataType and the FLAC and Ogg Vorbis sound DataType decode correctly,
the console encoder's decoded tiles match the screen pixel for pixel, ZZPlay
reports the presentation path and card profile from status pages 4 and 5, and
a warm reset during media, audio and network sessions recovers all of them.
On a 4 MB Zorro II board with a 1024x768 16-bit Workbench, `zz9k-archive`,
`zz9k-view`, MHI, AHI and on-card audio work, and ZZPlay refuses video files
because Zorro II video sessions are not advertised.
