# pl_mpeg vendoring note

This directory contains `pl_mpeg.h` from
<https://github.com/phoboslab/pl_mpeg> at commit
`c871f2be022ece7ef4f64230b4fb8e1fb9eb6023` (2025-12-30).

Upstream identifies the single-header library as MIT licensed and carries
`SPDX-License-Identifier: MIT` in the source header. The vendored copy has
trailing whitespace removed and two local patches:

- A failed `PLM_REALLOC` in `plm_buffer_write()` returns zero without losing
  the original allocation. The adapter reports the short write as an I/O error.
- `plm_frame_t.pts` exposes the raw video PES timestamp in seconds without
  changing `frame.time`. Each timestamp applies to the first picture whose
  start code begins at or after the PES payload's position in the video stream.
  The latest timestamp wins if several precede the same picture. Pending
  timestamps follow the buffered video bytes across compaction, and a decoded
  timestamp follows its picture through reordering. Pictures without a
  timestamp, including video decoded directly from an elementary stream,
  report `PLM_PACKET_INVALID_TS`. Timestamp parsing preserves all 33 clock
  bits.

Adapter and output conversion code lives outside this directory under
GPL-3.0-or-later.

Amiberry uses the MPEG-PS demuxer, MPEG-1 video decoder, and MP2 audio decoder.
The MP2 output is written to the guest-visible PCM ring for AHI playback.
