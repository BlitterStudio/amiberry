/*
 * ZZ9000 SDK v2 mailbox bootstrap and bounded shared-buffer service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sysconfig.h"
#include "sysdeps.h"
#include "zz9000_sdk.h"
#include "zz9000_sdk_internal.h"
#include "zz9000_sdk_voice.h"
#include "zz9000_sdk_pcm.h"
#include "zz9000_sdk_audio_codec.h"
#include "zz9000_sdk_media_av.h"
#include "zz9000_sdk_console.h"
#include "zz9000_sdk_crypto.h"
#include "zz9000_sdk_decompress.h"
#include "zz9000_sdk_webp.h"
#include "zz9000_sdk_media_output.h"
#include "zz9000_sdk_ts.h"
#include "zz9000_sdk_subpicture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 8192
#include "../external/ImGuiFileDialog/stb/stb_image.h"


#define PLM_NO_STDIO 1
#define PL_MPEG_IMPLEMENTATION
#include "../external/pl_mpeg/pl_mpeg.h"

#if defined(HAVE_MPG123) && defined(AHI) && !defined(LIBRETRO)
#define ZZ9000_SDK_AUDIO
#include <mpg123.h>
#include <SDL3/SDL.h>
#include "options.h"
#include "sounddep/sound.h"
#include "xwin.h"
#endif

namespace zz9000_sdk {
namespace {

#ifdef ZZ9000_SDK_AUDIO
constexpr uint32_t audio_clock_rate = 48000;
#endif

constexpr uint32_t abi_magic = 0x5a5a394b;
constexpr uint32_t base_capabilities = (1u << 0) | (1u << 2) | (1u << 3) |
	(1u << 4) | (1u << 5) | (1u << 6) | (1u << 10) | (1u << 13) |
	(1u << 14) | (1u << 15);
constexpr uint32_t image_service_flags = 1u | (1u << 16) | (1u << 17) |
	(1u << 18) | (1u << 19) | (1u << 20) | (1u << 21) |
	(1u << 23) | (1u << 24) | (1u << 25) |
	(1u << 26) | (1u << 27) |
	(1u << 30) // PNG_ONE_SHOT: DECODE_PNG (0x0402)
#ifdef AMIBERRY_WITH_WEBP
	| (1u << 28) | (1u << 29)
#endif
	;
#if defined(ZZ9000_SDK_AUDIO) || defined(AMIBERRY_WITH_FFMPEG)
constexpr uint32_t audio_capabilities =
#ifdef ZZ9000_SDK_AUDIO
	// Bit 7 is ZZ9K_CAP_AUDIO_DECODE: only when DECODE_MP3 (0x0500) can
	// be served. FLAC and Vorbis streams do not implement that op.
	(1u << 7) | (1u << 19) | (1u << 23)
#endif
#if defined(ZZ9000_SDK_AUDIO) && defined(AMIBERRY_WITH_FFMPEG)
	|
#endif
#ifdef AMIBERRY_WITH_FFMPEG
	(1u << 28) | (1u << 29)
#endif
	;
#else
constexpr uint32_t audio_capabilities = 0;
#endif
#if defined(ZZ9000_SDK_AUDIO) || defined(AMIBERRY_WITH_FFMPEG)
constexpr uint32_t audio_service_flags =
	1u | (1u << 27) // AUDIO_STREAM_REDUCE, available wherever a codec is built.
#ifdef ZZ9000_SDK_AUDIO
	| (1u << 16) | (1u << 18) | (1u << 19) | (1u << 20) | (1u << 24)
#endif
#ifdef AMIBERRY_WITH_FFMPEG
	| (1u << 25) | (1u << 26)
#endif
	;
#else
constexpr uint32_t audio_service_flags = 0;
#endif
#if defined(AHI) && !defined(LIBRETRO)
constexpr uint32_t voice_service_flags = 1u | (1u << 28) | (1u << 29);
#else
constexpr uint32_t voice_service_flags = 0;
#endif
constexpr bool voice_supported = voice_service_flags != 0;
constexpr uint32_t supported_audio_services = audio_service_flags | voice_service_flags;
constexpr uint32_t pcm_fabric_capability = 1u << 27;
constexpr uint32_t pcm_fabric_service_flags = (1u << 22) | (1u << 23);
constexpr uint16_t decompression_service = 0x0600;
constexpr uint16_t decompression_ops = 6;
constexpr uint32_t decompression_capability = 1u << 16;
// Firmware; raw DEFLATE, zlib, gzip, LZMA-alone, LZMA2 and LZH.
constexpr uint32_t decompression_flags = 1u | (0x7u << 16) | (1u << 20) |
	(0x7fu << 21) | (1u << 28) | (1u << 29);
constexpr uint32_t decompression_batch_flag = 1u << 30;
// CARD_POOL_LIMIT_MEDIA_INPUT in the firmware's card_pool.h.
constexpr uint32_t media_input_limit = 64 * 1024 * 1024;
// The Transport Stream front end holds at most this much converted input
// that the decoder has not taken yet, so a session that stops reading stops
// being written to like a Program Stream session does.
constexpr uint32_t ts_input_window = 64 * 1024;
// Bit 7 rides in the Zorro III video service word only when DECODE_MP3
// can be served. supported_capabilities() ORs this word in on that
// board, so an ungated bit would advertise audio decode with no handler.
constexpr uint32_t video_capabilities =
#ifdef ZZ9000_SDK_AUDIO
	(1u << 7) |
#endif
	(1u << 21) | (1u << 22);
constexpr uint32_t video_service_flags = 1u | (1u << 16) | (1u << 17) |
	(1u << 18) | (1u << 19) | (1u << 21) | (1u << 22) |
	(1u << 23) | (1u << 24) | (1u << 25)
#ifdef AMIBERRY_WITH_FFMPEG
	| (1u << 27) | (1u << 28) | (1u << 29) | (1u << 30) | (1u << 31)
#endif
	;

constexpr uint32_t media_subpicture_config = 1;
constexpr uint32_t media_subpicture_clut = 2;
constexpr uint32_t media_subpicture_unit = 4;
constexpr uint32_t media_subpicture_shown = 1u << 17;
constexpr uint32_t media_subpicture_pts_jump = 1u << 18;

uint8_t clamp_byte(int32_t value)
{
	return static_cast<uint8_t>(std::clamp(value, 0, 255));
}

void rgba_to_yuv422cgx(const uint8_t *rgba, uint32_t width, uint32_t height,
	                  uint8_t *dst, uint32_t pitch)
{
	for (uint32_t y = 0; y < height; ++y) {
		const auto *src = rgba + static_cast<size_t>(y) * width * 4;
		auto *row = dst + static_cast<size_t>(y) * pitch;
		for (uint32_t x = 0; x < width; x += 2) {
			const auto *a = src + x * 4;
			const auto *b = src + std::min(x + 1, width - 1) * 4;
			const int32_t r = (a[0] + b[0]) / 2, g = (a[1] + b[1]) / 2;
			const int32_t blue = (a[2] + b[2]) / 2;
			row[0] = clamp_byte(((66 * a[0] + 129 * a[1] + 25 * a[2] + 128) >> 8) + 16);
			row[1] = clamp_byte(((-38 * r - 74 * g + 112 * blue + 128) >> 8) + 128);
			row[2] = clamp_byte(((66 * b[0] + 129 * b[1] + 25 * b[2] + 128) >> 8) + 16);
			row[3] = clamp_byte(((112 * r - 94 * g - 18 * blue + 128) >> 8) + 128);
			row += 4;
		}
	}
}

// sdk_surface.c surface_rect_valid(): the rectangle fits the pixel grid
// and the pitch. YUV422CGX has no byte size in sdk_surface_format_bytes(),
// so a copy of that format fails here.
bool copy_rect_fits(uint32_t x, uint32_t y, uint32_t rect_w, uint32_t rect_h,
	uint32_t width, uint32_t height, uint32_t pitch, uint32_t bpp)
{
	if (!bpp || !width || !height || !pitch || !rect_w || !rect_h)
		return false;
	if (x > width || y > height || rect_w > width - x || rect_h > height - y)
		return false;
	if (rect_w > 0xffffffffu / bpp || x > 0xffffffffu / bpp)
		return false;
	const uint32_t origin = x * bpp;
	const uint32_t row = rect_w * bpp;
	return origin <= pitch && row <= pitch - origin;
}

// RC1 audio_reduce.c and audio_reduce_table.h: a 59-tap Q30 half-band
// filter. Every second push produces a sample; divisor 4 cascades two
// stages, each with its own rounding, saturation, and phase.
struct AudioReduction {
	struct Stage {
		static constexpr uint32_t taps = 59;
		std::array<std::array<int16_t, taps * 2>, 2> history{};
		uint32_t pos = 0;
		uint32_t phase = 0;

		bool push(std::array<int16_t, 2> &samples, uint32_t channels)
		{
			for (uint32_t c = 0; c < channels; ++c)
				history[c][pos] = history[c][pos + taps] = samples[c];
			if (++pos == taps)
				pos = 0;
			phase ^= 1;
			if (phase)
				return false;

			static constexpr int32_t side[] = {
				340063466, -108859061, 60204437, -38001860, 24995891,
				-16507693, 10721605, -6747790, 4061073, -2303664,
				1208898, -570681, 230631, -71330, 10777,
			};
			for (uint32_t c = 0; c < channels; ++c) {
				const auto *centre = &history[c][pos + taps / 2];
				int64_t acc = int64_t{536872426} * centre[0];
				for (int i = 0; i < 15; ++i) {
					const int offset = 2 * i + 1;
					acc += static_cast<int64_t>(side[i]) * (centre[-offset] + centre[offset]);
				}
				samples[c] = static_cast<int16_t>(
					std::clamp<int64_t>((acc + (int64_t{1} << 29)) >> 30, -32768, 32767));
			}
			return true;
		}
	};

	const uint32_t requested_hz;
	const uint32_t requested_channels;
	uint32_t divisor = 1;
	std::array<Stage, 2> stages{};

	AudioReduction(uint32_t hz, uint32_t channels)
		: requested_hz(hz), requested_channels(channels) {}

	void set_rate(uint32_t hz)
	{
		divisor = !requested_hz || hz <= requested_hz ? 1 :
			hz <= uint64_t{requested_hz} * 2 ? 2 : 4;
		stages = {};
	}

	uint32_t source_room(uint32_t frames) const
	{
		// The phase counts input frames already held for the next output.
		const uint32_t phase = stages[0].phase + 2 * stages[1].phase;
		return frames * divisor + (divisor - 1 - phase);
	}

	bool push(std::array<int16_t, 2> &samples, uint32_t channels)
	{
		return divisor == 1 || (stages[0].push(samples, channels) &&
			(divisor == 2 || stages[1].push(samples, channels)));
	}
};

} // namespace

struct Engine::Audio {
	uint32_t session = 0;
	uint16_t owner = 0; // The client that began it (CLIENT_RELEASE).
	uint32_t codec = 1;
	uint32_t pcm_capacity = 0;
	uint32_t mp3_capacity = 0;
	// PCM ring resolved once at begin, like the card's pcm_ring_addr, so a
	// FREE_SHARED of the ring cannot dangle it. pcm_ring_owned keeps
	// card-only storage alive for the session's lifetime.
	uint8_t *pcm_ring = nullptr;
	std::shared_ptr<std::vector<uint8_t>> pcm_ring_owned;
	uint32_t pcm_written = 0;
	uint32_t pcm_read = 0;
	// Compressed bytes the decoder has taken out of the input ring.
	// MP3 counts input as consumed only when it produced PCM, as the
	// card's minimp3 loop does (no frame found -> nothing consumed);
	// FLAC/Vorbis count input as it is decoded. bytes_fed - bytes_consumed
	// is the input waiting in the ring.
	uint32_t bytes_consumed = 0;
	uint32_t bytes_fed = 0;
	uint32_t bytes_produced = 0;
	uint32_t frames_decoded = 0;
	uint32_t sample_rate = 0;
	uint32_t channels = 0;
	uint32_t sample_format = pcm_s16le;
	uint32_t samples_per_frame = 1152;
	uint32_t mp3_pcm_frames = 0;
	uint32_t source_rate = 0;
	uint32_t source_channels = 0;
	uint32_t low_water_bytes = 0;
	uint32_t high_water_bytes = 0;
	uint32_t stream_gain = 128;
	bool playing = false;
	bool eof = false;
	bool drain = false;
	bool decoder_pending = false;
	bool backpressure = false;
	bool faulted = false;
	uint16_t fault_status = io_error;
	bool paused = false;
	std::chrono::steady_clock::time_point next_pump{};
	float gain = -1.0f;
	std::unique_ptr<AudioCodecDecoder> codec_decoder;
	std::unique_ptr<AudioReduction> reduction;
#ifdef ZZ9000_SDK_AUDIO
	mpg123_handle *decoder = nullptr;
	SDL_AudioStream *output = nullptr;
	bool output_finalized = false;
	uint32_t output_rate = 0, output_frame_bytes = 0;
	uint64_t output_submitted = 0, output_retired = 0;

	void set_output_paused(bool pause)
	{
		if (paused != pause &&
		    (pause ? SDL_PauseAudioStreamDevice(output) : SDL_ResumeAudioStreamDevice(output)))
			paused = pause;
	}

	bool sample_output_clock(uint64_t &lead)
	{
		const int queued = SDL_GetAudioStreamQueued(output);
		if (queued < 0)
			return false;
		const auto at_clock_rate = [this](uint64_t bytes) {
			const uint64_t frames = bytes / output_frame_bytes;
			return frames / output_rate * audio_clock_rate +
			       frames % output_rate * audio_clock_rate / output_rate;
		};
		// SDL reports unread source bytes, not a physical DAC position.
		// Dropped queues are sampled before teardown, never after clearing.
		output_retired = at_clock_rate(output_submitted - static_cast<unsigned>(queued));
		lead = at_clock_rate(output_submitted) - output_retired;
		return true;
	}
#endif

	uint32_t frame_bytes() const
	{
		return channels * (sample_format == pcm_s32be ? 4 : 2);
	}

	uint32_t source_frame_bytes() const
	{
		return source_channels * (sample_format == pcm_s32be ? 4 : 2);
	}

	void set_format(uint32_t rate, uint32_t count)
	{
		if (rate == source_rate && count == source_channels)
			return;
		source_rate = sample_rate = rate;
		source_channels = channels = count;
		if (reduction) {
			reduction->set_rate(rate);
			const uint32_t divisor = reduction->divisor;
			sample_rate = (rate + divisor / 2) / divisor;
			if (reduction->requested_channels)
				channels = reduction->requested_channels;
		}
	}

	bool reducing() const
	{
		return reduction && (reduction->divisor > 1 || channels != source_channels);
	}

	uint32_t pcm_room(uint32_t previous_written) const
	{
		const uint32_t free = pcm_capacity - (pcm_written - pcm_read);
		if (!high_water_bytes)
			return free;
		// A nonzero budget smaller than a frame must still let it through.
		const uint32_t budget = std::max(high_water_bytes, frame_bytes());
		return std::min(free, budget - (pcm_written - previous_written));
	}

	uint32_t source_room(uint32_t room) const
	{
		if (!channels)
			return 0;
		const uint32_t frames = room / frame_bytes();
		return source_frame_bytes() * (reducing() ? reduction->source_room(frames) : frames);
	}

	void write_pcm(const uint8_t *input, uint32_t bytes)
	{
		const uint32_t pos = pcm_written % pcm_capacity;
		const uint32_t first = std::min(bytes, pcm_capacity - pos);
		std::memcpy(pcm_ring + pos, input, first);
		if (bytes > first)
			std::memcpy(pcm_ring, input + first, bytes - first);
		pcm_written += bytes;
		bytes_produced += bytes;
	}

	void write_reduced_pcm(const uint8_t *input, uint32_t bytes, bool input_be)
	{
		uint32_t pos = pcm_written % pcm_capacity;
		uint32_t written = 0;
		const bool output_be = sample_format == pcm_s16be;
		const uint32_t input_frame = source_channels * 2;
		const bool mix = source_channels == 2 && channels == 1;
		const uint32_t filter_channels = mix ? 1 : source_channels;
		const auto read_sample = [input_be](const uint8_t *p) {
			const uint32_t sample = input_be ? be16(p) :
				static_cast<uint32_t>(p[0] | (p[1] << 8));
			return static_cast<int16_t>(sample);
		};
		for (const auto *end = input + bytes; input != end; input += input_frame) {
			std::array<int16_t, 2> samples{read_sample(input), 0};
			if (source_channels == 2) {
				samples[1] = read_sample(input + 2);
				if (mix)
					samples[0] = (samples[0] + samples[1] + 1) >> 1;
			}
			if (!reduction->push(samples, filter_channels))
				continue;
			for (uint32_t c = 0; c < channels; ++c) {
				const auto sample = static_cast<uint16_t>(samples[filter_channels == 1 ? 0 : c]);
				pcm_ring[pos + !output_be] = sample >> 8;
				pcm_ring[pos + output_be] = sample;
				pos += 2;
				if (pos == pcm_capacity)
					pos = 0;
			}
			written += channels * 2;
		}
		pcm_written += written;
		bytes_produced += written;
	}
};

struct Engine::Image {
	uint32_t session = 0;
	uint16_t owner = 0; // The client that began it (CLIENT_RELEASE).
	uint32_t codec = 0;
	uint32_t output_format = 0;
	uint32_t tile_handle = 0;
	uint32_t output_mode = 0;
	uint32_t dst_surface = 0, dst_x = 0, dst_y = 0;
	uint32_t dst_width = 0, dst_height = 0, flags = 0;
	uint32_t tile_stride = 0;
	uint32_t tile_rows = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t next_row = 0;
	uint32_t animation_loop_count = 0;
	uint32_t animation_loop_index = 0;
	uint32_t animation_frame_index = 0;
	uint32_t animation_token = 0;
	uint32_t animation_token_sequence = 0;
	uint32_t animation_previous_timestamp = 0;
	bool animation = false;
	bool animation_presented = false;
	bool animation_ended = false;
	bool input_eof = false;
	// WebP: COMPLETE has been reported.
	bool complete = false;
	std::vector<uint8_t> compressed;
	std::vector<uint8_t> rgba;
	std::unique_ptr<WebpDecoder> webp;
};

struct Engine::Media {
	uint32_t session = 0;
	uint16_t owner = 0; // The client that began it (CLIENT_RELEASE).
	uint32_t width = 0, height = 0;
	uint32_t frame_rate_num = 0, frame_rate_den = 1;
	uint32_t frame_number = 0;
	uint32_t bytes_accepted = 0;
	uint32_t pcm_handle = 0, pcm_capacity = 0;
	uint32_t pcm_low_water = 0, pcm_high_water = 0;
	uint64_t pcm_produced = 0, pcm_acknowledged = 0;
	uint64_t video_pts = UINT64_MAX, audio_pts = UINT64_MAX;
	uint64_t first_audio_pts = UINT64_MAX; // origin of the acknowledged-PCM clock
	uint64_t format_base = 0; // pcm_produced when the current PCM format began
	// Timeline origin (first container PTS) for status page 0; zero for the
	// derived pl_mpeg clock, as the card's derived timelines report.
	uint64_t pts_origin = UINT64_MAX;
	uint64_t decoded_audio_pts = UINT64_MAX; // newest decoded audio, pages 0/1
	uint64_t last_raw_audio_pts = UINT64_MAX; // newest raw chunk PTS, page 0
	uint64_t presented_frames = 0, discarded_frames = 0; // status page 2
	uint32_t sample_rate = 0, channels = 0;
	uint32_t state = 1; // NEED_INPUT
	uint32_t video_codec = 0, container = 0;
	bool audio_enabled = false;
	bool eof = false;
	bool header_ready = false;
	bool held = false;
	bool held_interlaced = false;
	bool av = false;
	plm_buffer_t *input = nullptr;
	plm_t *decoder = nullptr;
	plm_frame_t *held_frame = nullptr;
	std::unique_ptr<MediaAv> av_decoder;
	MediaAvAudio av_audio;
	size_t av_audio_offset = 0;
	std::vector<uint8_t> held_yuy2;
	// Per-stage pipeline timing for status page 5, in ZZ9KMediaProfileStage
	// order, cumulative for the session (a new Media starts at zero, like
	// the card's profile reset at session begin). FFmpeg sessions merge the
	// worker's own counters at status time; these hold the host-side work:
	// the 0x0b08 present copy and the pl_mpeg decode and pack paths.
	uint64_t profile_us[4] = {};
	uint64_t profile_calls[4] = {};
	// Container 3 (MPEG Transport Stream): the front end that turns the
	// input into a Program Stream, the Program Stream bytes it has made
	// that the decoder has not taken yet, and whether the decoder has been
	// told the input ended.
	std::unique_ptr<TsDemux> ts;
	std::vector<uint8_t> ts_pending;
	size_t ts_pending_offset = 0;
	bool ts_end = false, ts_end_signalled = false;
	// Output format 2 (SHARED_BUFFER): pictures go to a guest-readable
	// buffer instead of the overlay, once OUTPUT_CONFIG has bound it.
	bool shared = false;
	struct Output {
		bool configured = false;
		// What the session pins: FREE_SHARED answers BUSY for them.
		uint32_t buffer_handle = 0, palette_handle = 0;
		uint32_t buffer_offset = 0, palette_offset = 0, slot_stride = 0;
		media_output::Job job;
		uint32_t picture_bytes = 0, slots = 1;
		// The slot the next picture goes to, and the newest complete one.
		uint32_t next_slot = 0, newest_slot = 0;
		bool complete = false;
		uint64_t written = 0, presented = 0;
		uint32_t last_us = 0;
	} output;
	std::unique_ptr<media_output::Converter> converter;
	// A MediaAv frame is packed YUY2; the converter reads planes.
	std::vector<uint8_t> planes;
	std::unique_ptr<MediaSubpicture> subpicture;
	// A still is kept before any subpicture blending: packed YUY2 for AV
	// and tightly packed 4:2:0 planes for the MPEG-1 decoder.
	std::vector<uint8_t> last_picture;
	uint64_t last_picture_pts = UINT64_MAX;
	uint64_t raw_pts = UINT64_MAX;
	RawPictureClock plm_raw_clock;
	bool raw_pts_jump_pending = false;
	bool capture_nomem = false;

	media_output::Frame picture_planes(bool refresh);
	void capture_picture();
};

Engine::Engine(uint8_t *board_memory, uint32_t board_size)
	: Engine(board_memory, board_memory + memory_base, board_size)
{
}

Engine::Engine(uint8_t *io_memory, uint8_t *vram_memory, uint32_t board_size)
	: io_memory_(io_memory), vram_memory_(vram_memory), board_size_(board_size),
	  mailbox_offset_(board_size == 0x08000000 ? z3_mailbox_offset : z2_mailbox_offset),
	  ring_entries_(board_size == 0x08000000 ? z3_mailbox_entries : z2_mailbox_entries)
{
	reset();
}

Engine::~Engine()
{
	close_audio();
	close_media();
	close_voice();
	image_.reset();
}

uint8_t *Engine::memory_at(uint32_t offset) const
{
	return offset < memory_base ? io_memory_ + offset :
		vram_memory_ + offset - memory_base;
}

bool Engine::pcm_fabric_supported() const
{
	return voice_supported && (board_size_ == 0x08000000 || aperture_acked_);
}

uint32_t Engine::supported_audio_capabilities() const
{
	return audio_capabilities | (pcm_fabric_supported() ? pcm_fabric_capability : 0);
}

uint32_t Engine::supported_capabilities() const
{
	return base_capabilities | supported_audio_capabilities() | decompression_capability |
		crypto_capability_bits() |
		(board_size_ == 0x08000000 ? video_capabilities | (1u << 30) :
		 (aperture_acked_ ? (1u << 20) | (1u << 24) : 0));
}

void Engine::reset()
{
	close_audio();
	audio_retired_frames_ = 0;
	close_media();
	close_voice();
	if (pcm_fabric_)
		pcm_fabric_->reset();
	legacy_audio_playback_ = false;
	image_.reset();
	decompression_.reset();
	if (console_)
		console_->reset();
	for (auto &buffer : buffers_)
		buffer = {};
	for (auto &surface : surfaces_)
		surface = {};
	framebuffer_ = {};
	palette_.fill(0);
	next_surface_handle_ = 1;
	next_handle_ = 1;
	next_audio_session_ = 1;
	next_image_session_ = 1;
	next_media_session_ = 1;
	overlay_ = {};
	aperture_acked_ = false;
	last_status_ = ok;
	auto *mb = memory_at(mailbox_offset_);
	std::memset(mb, 0, mailbox_descriptor_size + 2 * ring_entries_ * mailbox_entry_size);
	put32(mb + 0, abi_magic);
	put16(mb + 4, 2);
	put16(mb + 6, 0);
	put32(mb + 8, mailbox_descriptor_size);
	put32(mb + 12, mailbox_descriptor_size);
	put32(mb + 16, ring_entries_);
	put32(mb + 28, mailbox_descriptor_size + ring_entries_ * mailbox_entry_size);
	put32(mb + 32, ring_entries_);
	put32(mb + 44, supported_capabilities());
}

void Engine::set_palette_entry(uint32_t index, uint8_t red, uint8_t green,
	uint8_t blue)
{
	// sdk_palette_set(): the index is masked into the 256-entry table and
	// only the low 24 bits are kept, as 0x00RRGGBB.
	palette_[index & 255] = (static_cast<uint32_t>(red) << 16) |
		(static_cast<uint32_t>(green) << 8) | blue;
}

uint16_t Engine::read_register(uint32_t offset) const
{
	switch (offset) {
		case 0x100: return 0x5a39;
		case 0x102: return 0x0200;
		case 0x104: return (mailbox_offset_ - memory_base + arm_memory_start) >> 16;
		case 0x106: return (mailbox_offset_ - memory_base + arm_memory_start) & 0xffff;
		case 0x10a: return last_status_;
		case 0x11c: return board_size_ == 0x00400000 ? 0x5a02 : 0;
		case 0x11e: return board_size_ == 0x00400000 ? 0x0704 : 0;
		default: return 0;
	}
}

bool Engine::write_register(uint32_t offset, uint16_t value)
{
	if (offset == 0x108 && value)
		return poll();
	if (offset == 0x11e && board_size_ == 0x00400000 && value == 0xa502 && !aperture_acked_) {
		constexpr uint32_t first = z2_pcm_control_offset, end = z2_mailbox_offset;
		// Negotiation takes this range away from the legacy allocator.
		// A client can retry once the existing occupants are gone.
		if (!place_in_board(first, end, end - first, 1))
			return false;
		for (const auto &audio : audios_) {
			// A stream keeps its resolved PCM pointer after FREE_SHARED.
			if (!audio || audio->pcm_ring_owned)
				continue;
			const auto base = static_cast<uint32_t>(audio->pcm_ring - vram_memory_) + memory_base;
			if (base < end && base + audio->pcm_capacity > first)
				return false;
		}
		aperture_acked_ = true;
		put32(memory_at(mailbox_offset_) + 44, supported_capabilities());
		return false;
	}
	// Completion IRQ is deliberately unadvertised: SDK clients poll the ring.
	return false;
}

void Engine::set_framebuffer(uint32_t offset, uint32_t width, uint32_t height,
	                         uint32_t pitch, uint32_t format)
{
	const uint32_t bpp = pixel_bytes(format);
	if (!bpp || !width || !height || pitch < width * bpp ||
	    offset > board_size_ ||
	    static_cast<uint64_t>(pitch) * height > board_size_ - offset) {
		framebuffer_ = {};
		return;
	}
	framebuffer_ = {offset, width, height, pitch, format};
}

void Engine::set_overlay(uint32_t offset, uint32_t width, uint32_t height,
                         uint32_t pitch, uint32_t variant, bool configured,
                         bool active, const OverlayGeometry &geometry)
{
	const uint64_t size = static_cast<uint64_t>(pitch) * height;
	const bool geometry_valid = configured && width && height &&
		variant == 0 && pitch >= ((width + 1) / 2) * 4 &&
		offset <= board_size_ && size <= board_size_ - offset;
	// Like a card overlay SET: geometry that cannot be scanned clears every
	// fact, and an active overlay additionally needs a usable destination
	// rect. A disabled but otherwise valid overlay keeps its geometry with
	// the enable bit off, and releases the media session binding just as the
	// card's SET does for an inactive overlay.
	if (!geometry_valid || (active && (geometry.dst_w < 1 || geometry.dst_h < 1))) {
		overlay_ = {};
		return;
	}
	overlay_.offset = offset;
	overlay_.width = width;
	overlay_.height = height;
	overlay_.pitch = pitch;
	overlay_.variant = variant;
	overlay_.dst_x = geometry.dst_x;
	overlay_.dst_y = geometry.dst_y;
	overlay_.dst_w = geometry.dst_w;
	overlay_.dst_h = geometry.dst_h;
	overlay_.screen_w = geometry.screen_w;
	overlay_.screen_h = geometry.screen_h;
	overlay_.configured = configured;
	overlay_.active = configured && active;
	if (!overlay_.active)
		overlay_.presenting_session = 0;
}

Engine::Surface *Engine::find_surface(uint32_t handle)
{
	for (auto &surface : surfaces_)
		if (surface.handle == handle && handle)
			return &surface;
	return nullptr;
}

uint8_t *Engine::surface_pixels(uint32_t handle)
{
	if (handle == framebuffer_handle)
		return framebuffer_.width ? memory_at(framebuffer_.offset) : nullptr;
	auto *surface = find_surface(handle);
	if (!surface)
		return nullptr;
	return surface->board_offset ? memory_at(surface->board_offset) :
		surface->pixels.data();
}

uint32_t Engine::place_in_board(uint32_t start, uint32_t end, uint32_t length,
	                            uint32_t alignment) const
{
	uint32_t candidate = align_up(start, alignment);
	while (candidate <= end && length <= end - candidate) {
		uint32_t next = 0;
		for (const auto &buffer : buffers_)
			if (buffer.handle && !buffer.card_only &&
			    candidate < buffer.board_offset + buffer.length &&
			    buffer.board_offset < candidate + length)
				next = std::max(next, buffer.board_offset + buffer.length);
		for (const auto &surface : surfaces_)
			if (surface.handle && surface.board_offset &&
			    candidate < surface.board_offset + surface.length &&
			    surface.board_offset < candidate + length)
				next = std::max(next, surface.board_offset + surface.length);
		if (!next)
			return candidate;
		candidate = align_up(next, alignment);
	}
	return 0;
}

uint32_t Engine::surface_width(uint32_t handle) const
{
	if (handle == framebuffer_handle)
		return framebuffer_.width;
	for (const auto &surface : surfaces_)
		if (surface.handle == handle && handle)
			return surface.width;
	return 0;
}

uint32_t Engine::surface_height(uint32_t handle) const
{
	if (handle == framebuffer_handle)
		return framebuffer_.height;
	for (const auto &surface : surfaces_)
		if (surface.handle == handle && handle)
			return surface.height;
	return 0;
}

uint32_t Engine::surface_pitch(uint32_t handle) const
{
	if (handle == framebuffer_handle)
		return framebuffer_.pitch;
	for (const auto &surface : surfaces_)
		if (surface.handle == handle && handle)
			return surface.pitch;
	return 0;
}

uint32_t Engine::surface_format(uint32_t handle) const
{
	if (handle == framebuffer_handle)
		return framebuffer_.format;
	for (const auto &surface : surfaces_)
		if (surface.handle == handle && handle)
			return surface.format;
	return 0;
}

Engine::Buffer *Engine::find_buffer(uint32_t handle)
{
	for (auto &buffer : buffers_)
		if (buffer.handle == handle && handle != 0)
			return &buffer;
	return nullptr;
}

const Engine::Buffer *Engine::find_buffer(uint32_t handle) const
{
	for (const auto &buffer : buffers_)
		if (buffer.handle == handle && handle != 0)
			return &buffer;
	return nullptr;
}

uint8_t *Engine::buffer_data(uint32_t handle)
{
	auto *buffer = find_buffer(handle);
	if (!buffer)
		return nullptr;
	return buffer->card_only
		? buffer->card_only->data() : memory_at(buffer->board_offset);
}

uint32_t Engine::buffer_length(uint32_t handle) const
{
	const auto *buffer = find_buffer(handle);
	return buffer ? buffer->length : 0;
}

size_t Engine::media_ts_pending_bytes() const
{
	return media_ ? media_->ts_pending.size() : 0;
}

size_t Engine::media_ts_consumed_bytes() const
{
	return media_ ? media_->ts_pending_offset : 0;
}

Engine::Audio *Engine::find_audio(uint32_t session)
{
	if (!session)
		return nullptr;
	for (auto &audio : audios_)
		if (audio && audio->session == session)
			return audio.get();
	return nullptr;
}

#ifdef ZZ9000_SDK_AUDIO
void Engine::close_audio_output(Audio &audio)
{
	if (!audio.output)
		return;
	audio.set_output_paused(true);
	uint64_t lead;
	audio.sample_output_clock(lead);
	audio_retired_frames_ += audio.output_retired;
	SDL_DestroyAudioStream(audio.output);
	audio.output = nullptr;
	audio.output_submitted = audio.output_retired = 0;
}
#endif

void Engine::close_audio(Audio *audio)
{
	if (!audio)
		return;
#ifdef ZZ9000_SDK_AUDIO
	close_audio_output(*audio);
	if (audio->decoder)
		mpg123_delete(audio->decoder);
#endif
	// Closing a bound stream implies stop, as the card's CLOSE does.
	if (audio_playing_session_ == audio->session)
		audio_playing_session_ = 0;
	const auto slot = std::find_if(audios_.begin(), audios_.end(),
		[audio](const std::unique_ptr<Audio> &a) { return a.get() == audio; });
	if (slot != audios_.end())
		slot->reset();
}

void Engine::close_audio()
{
	for (auto &audio : audios_)
		close_audio(audio.get());
	audio_playing_session_ = 0;
}

void Engine::close_media()
{
	if (media_ && media_->decoder)
		plm_destroy(media_->decoder);
	// The card's overlay drops its direct-session binding when the media
	// session closes (overlay_video_session_closed).
	if (media_ && overlay_.presenting_session == media_->session)
		overlay_.presenting_session = 0;
	media_.reset();
}

void Engine::decode_audio(Audio &audio, const uint8_t *input, uint32_t length)
{
	if (audio.faulted)
		return;
	const uint32_t previous_written = audio.pcm_written;
	if (audio.codec_decoder) {
		if (input && length)
			audio.codec_decoder->append(input, length);
		// The decoder keeps up to one ring of PCM of its own. When the ring
		// had room, that PCM moves first and a second pass lets the decoder
		// take more input, so freed ring space reaches the input ring at once,
		// as it does on the card.
		for (int pass = 0; pass < 2; ++pass) {
			const uint16_t status = audio.codec_decoder->decode(audio.eof);
			if (status != ok) {
				audio.faulted = true;
				audio.fault_status = status;
				return;
			}
			if (audio.codec_decoder->sample_rate())
				audio.set_format(audio.codec_decoder->sample_rate(),
					audio.codec_decoder->channels());
			const uint32_t bytes = static_cast<uint32_t>(std::min<size_t>(
				audio.codec_decoder->pcm_size(), audio.source_room(audio.pcm_room(previous_written))));
			if (!bytes)
				break;
			const auto *decoded = audio.codec_decoder->pcm_data();
			if (audio.reducing())
				audio.write_reduced_pcm(decoded, bytes, audio.sample_format == pcm_s16be);
			else
				audio.write_pcm(decoded, bytes);
			audio.codec_decoder->consume_pcm(bytes);
			audio.frames_decoded += bytes / audio.source_frame_bytes();
		}
		audio.decoder_pending = audio.codec_decoder->has_pending();
		audio.bytes_consumed = audio.bytes_fed -
			static_cast<uint32_t>(audio.codec_decoder->input_size());
		return;
	}
#ifdef ZZ9000_SDK_AUDIO
	if (!audio.decoder)
		return;
	HostNearestRounding host_rounding;
	// Accepted input goes to mpg123's own staging, as the card's decode
	// loop reads from its input ring; consumption is read back from
	// mpg123 after the decode pass below.
	if (input && length)
		(void)mpg123_feed(audio.decoder, input, length);
	uint8_t decoded[16384];
	for (;;) {
		const uint32_t room = audio.pcm_room(previous_written);
		if (!audio.reduction && !audio.high_water_bytes && room < 8192) {
			audio.decoder_pending = true;
			break;
		}
		// Until NEW_FORMAT, allow at least one frame to discover the source
		// geometry; no PCM has reached the ring at this point.
		const uint32_t raw_room = audio.source_channels ? audio.source_room(room) :
			std::max(room & ~3u, 4u);
		if (!raw_room) {
			audio.decoder_pending = true;
			break;
		}
		size_t done = 0;
		const size_t output_size = std::min<size_t>(raw_room, sizeof decoded);
		const int rc = mpg123_decode(audio.decoder, nullptr, 0,
			decoded, output_size, &done);
		if (rc == MPG123_NEW_FORMAT) {
			long rate = 0;
			int channels = 0;
			int encoding = 0;
			if (mpg123_getformat(audio.decoder, &rate, &channels, &encoding) != MPG123_OK ||
			    rate <= 0 || (channels != 1 && channels != 2) ||
			    encoding != MPG123_ENC_SIGNED_16 ||
			    (audio.source_rate &&
			     (audio.source_rate != static_cast<uint32_t>(rate) ||
			      audio.source_channels != static_cast<uint32_t>(channels)))) {
				audio.faulted = true;
				break;
			}
			audio.set_format(static_cast<uint32_t>(rate), static_cast<uint32_t>(channels));
			if (audio.sample_format == pcm_s16be || audio.reduction) {
				mpg123_frameinfo2 info{};
				if (mpg123_info2(audio.decoder, &info) != MPG123_OK) {
					audio.faulted = true;
					break;
				}
				audio.samples_per_frame = info.layer == 1 ? 384 :
					(info.layer == 3 && info.version != MPG123_1_0 ? 576 : 1152);
			}
		}
		if (done) {
			if (!audio.source_channels) {
				audio.faulted = true;
				break;
			}
			const auto bytes = static_cast<uint32_t>(done);
			constexpr bool host_big_endian = SDL_BYTEORDER == SDL_BIG_ENDIAN;
			if (audio.reducing())
				audio.write_reduced_pcm(decoded, bytes, host_big_endian);
			else {
				if ((audio.sample_format == pcm_s16be) != host_big_endian)
					for (uint32_t i = 0; i < bytes; i += 2)
						std::swap(decoded[i], decoded[i + 1]);
				audio.write_pcm(decoded, bytes);
			}
			audio.mp3_pcm_frames += bytes / (audio.source_channels * 2);
			audio.frames_decoded = audio.mp3_pcm_frames / audio.samples_per_frame;
		}
		if (rc == MPG123_NEW_FORMAT)
			continue;
		if (rc == MPG123_NEED_MORE || (rc == MPG123_OK && !done)) {
			audio.decoder_pending = false;
			break;
		}
		if (rc == MPG123_OK)
			continue;
		if (rc == MPG123_DONE) {
			audio.decoder_pending = false;
			break;
		}
		// A decode error on content (a failed resync and friends) cannot
		// fault an MP3 session on the card: minimp3 keeps scanning for a
		// frame and waits for more input.
		audio.decoder_pending = false;
		break;
	}
	// The card consumes scanned junk rather than staging it: with no
	// frame found, mp3d_find_frame returns the bytes it walked
	// (minimp3.h:1705) and mp3dec_decode_frame reports them consumed
	// (minimp3.h:1734), so garbage, ID3v2 data and junk tails all count
	// as consumed. Account everything mpg123 has taken, every pass.
	long fill = 0;
	double fill_real = 0.0;
	if (mpg123_getstate(audio.decoder, MPG123_BUFFERFILL, &fill,
		&fill_real) == MPG123_OK && fill >= 0 &&
		static_cast<uint64_t>(fill) <= audio.bytes_fed) {
		const uint32_t consumed = audio.bytes_fed -
			static_cast<uint32_t>(fill);
		if (consumed > audio.bytes_consumed)
			audio.bytes_consumed = consumed;
	}
	// An unparsable tail is dropped rather than held forever: at EOF the
	// card discards input that will not decode (sdk_mailbox.c:3839-3844),
	// and a no-progress pass whose retained input already satisfies the
	// card's 4 KiB decode gate (audio_stream_decode_may_run) can only be
	// holding junk -- a complete frame is never that large. Reopen the
	// feed so mpg123 forgets it.
	const uint32_t retained = audio.bytes_fed - audio.bytes_consumed;
	if (retained && !audio.decoder_pending &&
	    (audio.eof || retained >= 4096)) {
		audio.bytes_consumed = audio.bytes_fed;
		mpg123_open_feed(audio.decoder);
	}
#else
	(void)input;
	(void)length;
#endif
}

void Engine::pump_audio(Audio &audio)
{
#ifdef ZZ9000_SDK_AUDIO
	const auto now = std::chrono::steady_clock::now();
	if (now < audio.next_pump)
		return;
	audio.next_pump = now + std::chrono::milliseconds(10);
	if (audio.output) {
		audio.set_output_paused(playback_paused_ || sound_paused());
		const float master = (100 - std::clamp(currprefs.sound_volume_master, 0, 100)) / 100.0f;
		const float board = (100 - std::clamp(currprefs.sound_volume_board, 0, 100)) / 100.0f;
		const float gain = sound_muted() ? 0.0f :
			master * board * static_cast<float>(audio.stream_gain) / 128.0f;
		if (gain != audio.gain && SDL_SetAudioStreamGain(audio.output, gain))
			audio.gain = gain;
	}
	if (!audio.playing || !audio.output)
		return;
	const uint32_t used = audio.pcm_written - audio.pcm_read;
	// A zero mark on a reduced or budgeted stream refills at empty.
	// Keep the legacy free-space trigger for streams without either.
	const bool custom_refill = audio.reduction || audio.high_water_bytes || audio.low_water_bytes;
	const uint32_t refill_threshold = custom_refill ? audio.low_water_bytes : audio.pcm_capacity - 8192;
	if (audio.decoder_pending && used <= refill_threshold)
		decode_audio(audio, nullptr, 0);
	const int queued = SDL_GetAudioStreamQueued(audio.output);
	if (queued < 0) {
		audio.faulted = true;
		return;
	}
	if (custom_refill && queued && !audio.output_finalized && audio.eof &&
	    !audio.decoder_pending && audio.pcm_written == audio.pcm_read &&
	    audio.bytes_consumed == audio.bytes_fed) {
		// SDL keeps a resampling tail queued until the source signals EOF.
		audio.output_finalized = SDL_FlushAudioStream(audio.output);
		if (!audio.output_finalized)
			audio.faulted = true;
		return;
	}
	const int rate = audio.sample_rate ? static_cast<int>(audio.sample_rate) : 48000;
	const int channels = audio.channels ? static_cast<int>(audio.channels) : 2;
	const int max_queued = rate * channels;
	if (queued >= max_queued)
		return;
	uint32_t available = audio.pcm_written - audio.pcm_read;
	available = std::min<uint32_t>(available, 16384);
	available = std::min<uint32_t>(available, static_cast<uint32_t>(max_queued - queued));
	const uint32_t frame = audio.frame_bytes();
	available -= available % frame;
	if (!available)
		return;
	const uint32_t pos = audio.pcm_read % audio.pcm_capacity;
	const uint32_t first = std::min(available, audio.pcm_capacity - pos);
	if (!SDL_PutAudioStreamData(audio.output, audio.pcm_ring + pos, first)) {
		audio.faulted = true;
		return;
	}
	audio.pcm_read += first;
	audio.output_submitted += first;
	audio.output_finalized = false;
	if (available > first) {
		if (!SDL_PutAudioStreamData(audio.output, audio.pcm_ring, available - first))
			audio.faulted = true;
		else {
			audio.pcm_read += available - first;
			audio.output_submitted += available - first;
		}
	}
#endif
}

void Engine::pump_audio()
{
	for (auto &audio : audios_)
		if (audio)
			pump_audio(*audio);
}

void Engine::audio_result(const Audio &audio, uint8_t *reply,
                          uint16_t *reply_length)
{
	const uint32_t used = audio.pcm_written - audio.pcm_read;
	// Input still waiting in the session's input ring; like the card's
	// audio_stream_needs_more_input, MP3 waits for 4 KiB before decoding.
	const uint32_t retained = audio.codec_decoder ?
		static_cast<uint32_t>(audio.codec_decoder->input_size()) :
		audio.bytes_fed - audio.bytes_consumed;
	bool output_drained = true;
#ifdef ZZ9000_SDK_AUDIO
	if (audio.output)
		output_drained = SDL_GetAudioStreamQueued(audio.output) <= 0;
#endif
	// EOF/DONE needs the input ring empty, as on the card. A resumable
	// drain completes while a partial frame is still retained: the card
	// sets drain_input_complete as soon as the decoder blocks on an
	// incomplete frame (audio_stream_drain_input_done) and reports
	// DRAINED with the NEED_INPUT state (audio_stream_transient_drained).
	const bool idle = !used && !audio.decoder_pending && output_drained;
	const bool drained = audio.drain && idle;
	const bool done = audio.eof && idle && retained == 0;
	// Like audio_stream_needs_more_input, input demand ignores the
	// playback tail still queued on the host: a playing client must be
	// asked for more while the output is still sounding.
	const bool needs_input = !audio.eof && !audio.drain && !used &&
		!audio.decoder_pending && (audio.codec_decoder || retained < 4096);
	const uint32_t state = audio.faulted ? 4 : done ? 3 :
		(needs_input || drained) ? 1 : 2;
	uint32_t flags = ((used || !output_drained) ? 2u : 0u) | (done ? 4u : 0u) |
		(audio.backpressure ? 8u : 0u) | (drained ? 16u : 0u);
	if (needs_input)
		flags |= 1u;
	put32(reply + 0, audio.session);
	put32(reply + 4, state);
	put32(reply + 8, audio.sample_rate);
	put32(reply + 12, audio.channels);
	put32(reply + 16, audio.sample_format);
	put32(reply + 20, audio.bytes_consumed % audio.mp3_capacity);
	put32(reply + 24, audio.pcm_written % audio.pcm_capacity);
	put32(reply + 28, audio.pcm_read % audio.pcm_capacity);
	put32(reply + 32, audio.frames_decoded);
	put32(reply + 36, audio.bytes_consumed);
	put32(reply + 40, audio.bytes_produced);
	put32(reply + 44, flags);
	*reply_length = 48;
}

void Engine::media_result(uint8_t *reply, uint16_t *reply_length,
	                      uint32_t bytes_written, uint32_t event_flags)
{
	if (!media_)
		return;
	put32(reply, media_->session);
	put32(reply + 4, media_->state);
	put32(reply + 8, media_->width);
	put32(reply + 12, media_->height);
	put32(reply + 16, media_->frame_rate_num);
	put32(reply + 20, media_->frame_rate_den);
	put32(reply + 24, media_->frame_number);
	put64(reply + 28, media_->video_pts);
	put32(reply + 36, media_->bytes_accepted);
	put32(reply + 40, bytes_written);
	uint32_t flags = event_flags;
	if (media_->header_ready) flags |= 1;
	if (media_->state == 1) flags |= 2;
	if (media_->held) flags |= 4;
	if (media_->state == 4) flags |= 8;
	if (media_->sample_rate) flags |= 1u << 7;
	put32(reply + 44, flags);
	*reply_length = 48;
}

void Engine::media_audio_result(uint8_t *reply, uint16_t *reply_length)
{
	if (!media_)
		return;
	put32(reply, media_->session);
	put32(reply + 4, media_->state);
	put32(reply + 8, media_->sample_rate);
	put32(reply + 12, media_->channels);
	put32(reply + 16, 2); // S16BE
	put64(reply + 20, media_->pcm_produced);
	put64(reply + 28, media_->pcm_acknowledged);
	put64(reply + 36, media_->audio_pts);
	put32(reply + 44, media_->sample_rate ? 1u << 7 : 0);
	*reply_length = 48;
}

void Engine::pump_media_audio()
{
	if (!media_ || !media_->audio_enabled || !media_->pcm_capacity)
		return;
	auto *ring = buffer_data(media_->pcm_handle);
	if (!ring)
		return;
	if (media_->av) {
		while (media_->pcm_produced - media_->pcm_acknowledged < media_->pcm_high_water) {
			if (media_->av_audio_offset == media_->av_audio.s16be.size()) {
				media_->av_audio = {};
				media_->av_audio_offset = 0;
				if (!media_->av_decoder->pop_audio(media_->av_audio))
					break;
				if (media_->av_audio.pts != UINT64_MAX) {
					media_->decoded_audio_pts = media_->av_audio.pts;
					media_->last_raw_audio_pts = media_->av_audio.pts;
					if (media_->pts_origin == UINT64_MAX)
						media_->pts_origin = media_->av_audio.pts;
				}
			}
			// A rate or channel change takes effect only once the guest has
			// acknowledged all PCM in the old format; the clock then restarts
			// from the new chunk's timestamp.
			if (media_->av_audio.sample_rate != media_->sample_rate ||
			    media_->av_audio.channels != media_->channels) {
				if (media_->pcm_produced != media_->pcm_acknowledged)
					break;
				media_->sample_rate = media_->av_audio.sample_rate;
				media_->channels = media_->av_audio.channels;
				media_->format_base = media_->pcm_produced;
				media_->first_audio_pts = media_->audio_pts = media_->av_audio.pts;
			}
			const uint64_t used = media_->pcm_produced - media_->pcm_acknowledged;
			const uint32_t space = static_cast<uint32_t>(media_->pcm_capacity - used);
			const uint32_t bytes = std::min<uint32_t>(space,
				static_cast<uint32_t>(media_->av_audio.s16be.size() - media_->av_audio_offset));
			if (!bytes)
				break;
			for (uint32_t i = 0; i < bytes; ++i)
				ring[(media_->pcm_produced + i) % media_->pcm_capacity] =
					media_->av_audio.s16be[media_->av_audio_offset + i];
			media_->pcm_produced += bytes;
			media_->av_audio_offset += bytes;
		}
		return;
	}
	if (!media_->decoder)
		return;
	HostNearestRounding host_rounding;
	for (unsigned block = 0; block < 4; ++block) {
		if (media_->decoder->video_buffer &&
		    plm_buffer_get_remaining(media_->decoder->video_buffer) > 256 * 1024)
			break;
		if (media_->pcm_produced - media_->pcm_acknowledged + 4608 >
		    media_->pcm_capacity || media_->pcm_produced - media_->pcm_acknowledged >=
		    media_->pcm_high_water)
			break;
		const uint64_t audio_decode_start = monotonic_us();
		plm_samples_t *samples = plm_decode_audio(media_->decoder);
		if (samples) {
			media_->profile_us[3] += monotonic_us() - audio_decode_start;
			media_->profile_calls[3]++;
			// pl_mpeg's audio clock is derived from the sample count; that
			// is the newest-decoded-audio fact this decoder can report.
			media_->decoded_audio_pts = static_cast<uint64_t>(
				samples->time * 90000.0 + 0.5);
		}
		if (!samples)
			break;
		media_->sample_rate = static_cast<uint32_t>(plm_get_samplerate(media_->decoder));
		media_->channels = 2;
		if (!media_->sample_rate)
			break;
		if (media_->first_audio_pts == UINT64_MAX)
			media_->first_audio_pts = media_->audio_pts = 0;
		for (uint32_t i = 0; i < samples->count * 2; ++i) {
			const auto scaled = std::lround(std::clamp(samples->interleaved[i],
				-1.0f, 1.0f) * 32767.0f);
			const auto value = static_cast<uint16_t>(static_cast<int16_t>(scaled));
			const uint32_t pos = static_cast<uint32_t>(
				media_->pcm_produced % media_->pcm_capacity);
			ring[pos] = static_cast<uint8_t>(value >> 8);
			ring[(pos + 1) % media_->pcm_capacity] = static_cast<uint8_t>(value);
			media_->pcm_produced += 2;
		}
	}
}

// Moves the Program Stream bytes a Transport Stream session has made into
// its decoder as far as the decoder takes them, with the Program Stream
// write's backpressure, and tells the decoder the input ended once they are
// all in.
void Engine::pump_media_ts()
{
	if (!media_ || !media_->ts)
		return;
	Media &media = *media_;
	if (media.ts_pending_offset < media.ts_pending.size()) {
		uint8_t *data = media.ts_pending.data() + media.ts_pending_offset;
		const size_t left = media.ts_pending.size() - media.ts_pending_offset;
		if (media.av) {
			media.ts_pending_offset += media.av_decoder->append(data,
				static_cast<uint32_t>(std::min<size_t>(left, UINT32_MAX)));
		} else {
			const bool es_backpressure =
				(media.decoder->video_buffer &&
				 plm_buffer_get_remaining(media.decoder->video_buffer) >
				 256 * 1024) ||
				(media.decoder->audio_buffer &&
				 plm_buffer_get_remaining(media.decoder->audio_buffer) >
				 128 * 1024);
			if (!es_backpressure &&
			    plm_buffer_get_remaining(media.input) < 256 * 1024) {
				HostNearestRounding host_rounding;
				if (plm_buffer_write(media.input, data, left) == left)
					media.ts_pending_offset += left;
			}
		}
		// Drop what the decoder has taken, also after a partial write, so
		// the vector holds only the unconsumed bytes the write window counts.
		if (media.ts_pending_offset) {
			media.ts_pending.erase(media.ts_pending.begin(),
				media.ts_pending.begin() + media.ts_pending_offset);
			media.ts_pending_offset = 0;
		}
	}
	if (media.ts_end && media.ts_pending.empty() && !media.ts_end_signalled) {
		if (media.av)
			media.av_decoder->finish_input();
		else
			plm_buffer_signal_end(media.input);
		media.ts_end_signalled = true;
	}
}

// OUTPUT_CONFIG (0x0b0e), as the card's handle_media_session_output_config():
// binds the picture slots of a shared-buffer session and, for PALETTE_HOST,
// the palette it reads. The slot buffer and the palette buffer stay pinned
// (FREE_SHARED answers BUSY) until the output is bound again or the session
// closes.
uint16_t Engine::media_output_config(const uint8_t *request,
	                                 uint16_t request_length, uint8_t *reply,
	                                 uint16_t *reply_length)
{
	if (request_length != 48 || be32(request + 44))
		return bad_request;
	if (!media_ || media_->session != be32(request))
		return bad_handle;
	if (!media_->shared)
		return unsupported;
	const uint32_t buffer_handle = be32(request + 4);
	media_output::Config config;
	config.buffer_offset = be32(request + 8);
	config.slot_stride = be32(request + 12);
	config.width = be32(request + 16);
	config.height = be32(request + 20);
	config.format = be32(request + 24);
	config.pitch = be32(request + 28);
	config.flags = be32(request + 32);
	const uint32_t palette_handle = be32(request + 36);
	const uint32_t palette_offset = be32(request + 40);
	media_output::Layout layout;
	const uint16_t status = media_output::check(config, layout);
	if (status != ok)
		return status;
	const bool host_palette = (config.flags & media_output::flag_palette_host) != 0;
	if (host_palette) {
		if (!palette_handle)
			return bad_request;
		const auto *palette = find_buffer(palette_handle);
		if (!palette)
			return bad_handle;
		if (palette_offset > palette->length ||
		    palette->length - palette_offset < media_output::palette_bytes ||
		    (palette_offset & 3))
			return bad_request;
	} else if (palette_handle || palette_offset) {
		return bad_request;
	}
	const auto *buffer = find_buffer(buffer_handle);
	if (!buffer)
		return bad_handle;
	// The guest reads the slots, so they must be in memory it can see: not
	// a card-only (2) or media-class (4) buffer.
	if (buffer->flags & 6)
		return bad_request;
	if (config.buffer_offset > buffer->length ||
	    layout.span_bytes > buffer->length - config.buffer_offset)
		return bad_request;
	if (media_->state == 5)
		return io_error;
	if (!media_->converter) {
		try {
			media_->converter = std::make_unique<media_output::Converter>();
		} catch (...) {
			return no_memory;
		}
	}
	auto &output = media_->output;
	output.configured = true;
	output.buffer_handle = buffer_handle;
	output.buffer_offset = config.buffer_offset;
	output.slot_stride = config.slot_stride;
	output.palette_handle = host_palette ? palette_handle : 0;
	output.palette_offset = host_palette ? palette_offset : 0;
	output.job.width = config.width;
	output.job.height = config.height;
	output.job.format = config.format;
	output.job.pitch = config.pitch;
	output.job.flags = config.flags;
	output.job.depth = layout.depth;
	output.picture_bytes = layout.picture_bytes;
	output.slots = layout.slots;
	// The slots hold pictures of the old layout until a new one lands.
	output.complete = false;
	output.newest_slot = 0;
	output.next_slot = 0;
	media_result(reply, reply_length, layout.picture_bytes);
	return ok;
}

uint16_t Engine::media_subpicture_command(const uint8_t *request, uint16_t request_length,
                                         uint8_t *reply, uint16_t *reply_length)
{
	if (request_length != 48)
		return bad_request;
	if (!media_ || media_->session != be32(request))
		return bad_handle;
	const uint32_t command = be32(request + 4);
	uint32_t args[10];
	for (unsigned i = 0; i < 10; ++i)
		args[i] = be32(request + 8 + 4 * i);

	auto &layer = media_->subpicture;
	const uint8_t *bytes = nullptr;
	if (command == media_subpicture_clut || command == media_subpicture_unit) {
		const auto *buffer = find_buffer(args[0]);
		const uint32_t length = command == media_subpicture_clut ? SDK_SUBPIC_CLUT_BYTES : args[2];
		if (!buffer || args[1] > buffer->length || length > buffer->length - args[1]) {
			if (layer && command == media_subpicture_unit)
				layer->drop_partial();
			return buffer ? bad_request : bad_handle;
		}
		bytes = buffer_data(args[0]) + args[1];
	}
	if (!layer) {
		if (command != media_subpicture_config)
			return bad_request;
		layer.reset(new (std::nothrow) MediaSubpicture);
		if (!layer)
			return no_memory;
	}
	const uint16_t status = layer->command(command, args, bytes, media_->width, media_->height);
	if (!layer->configured()) {
		layer.reset();
		media_->raw_pts_jump_pending = false;
	}
	if (!layer || !layer->hold_last()) {
		std::vector<uint8_t>().swap(media_->last_picture);
		media_->capture_nomem = false;
	}
	if (status == ok || status == busy)
		media_result(reply, reply_length, 0, status == busy ? 1u << 8 : 0);
	return status;
}

media_output::Frame Engine::Media::picture_planes(bool refresh)
{
	media_output::Frame frame;
	frame.width = width;
	frame.height = height;
	if (!av && !refresh) {
		frame.y = held_frame->y.data;
		frame.cb = held_frame->cb.data;
		frame.cr = held_frame->cr.data;
		frame.y_pitch = held_frame->y.width;
		frame.chroma_pitch = held_frame->cb.width;
		return frame;
	}
	const uint32_t cw = width / 2, ch = (height + 1) / 2;
	const size_t luma_len = static_cast<size_t>(width) * height;
	const size_t chroma_len = static_cast<size_t>(cw) * ch;
	const uint8_t *y = last_picture.data();
	if (av) {
		// 4:2:0 pictures were packed to YUY2 with each chroma row repeated.
		planes.resize(luma_len + 2 * chroma_len);
		const uint8_t *yuy2 = (refresh ? last_picture : held_yuy2).data();
		uint8_t *cb = planes.data() + luma_len;
		uint8_t *cr = cb + chroma_len;
		for (uint32_t row = 0; row < height; ++row) {
			const uint8_t *src = yuy2 + static_cast<size_t>(row) * width * 2;
			uint8_t *dst = planes.data() + static_cast<size_t>(row) * width;
			for (uint32_t x = 0; x < width; ++x)
				dst[x] = src[x * 2];
			if (row & 1)
				continue;
			for (uint32_t x = 0; x < cw; ++x) {
				cb[x] = src[x * 4 + 1];
				cr[x] = src[x * 4 + 3];
			}
			cb += cw;
			cr += cw;
		}
		y = planes.data();
	}
	frame.y = y;
	frame.cb = y + luma_len;
	frame.cr = frame.cb + chroma_len;
	frame.y_pitch = width;
	frame.chroma_pitch = cw;
	return frame;
}

void Engine::Media::capture_picture()
{
	capture_nomem = false;
	if (av) {
		last_picture = std::move(held_yuy2);
	} else {
		const auto frame = picture_planes(false);
		const uint32_t cw = width / 2, ch = (height + 1) / 2;
		const size_t luma_len = static_cast<size_t>(width) * height;
		const size_t chroma_len = static_cast<size_t>(cw) * ch;
		try {
			last_picture.resize(luma_len + 2 * chroma_len);
		} catch (const std::bad_alloc &) {
			last_picture.clear();
			capture_nomem = true;
			return;
		}
		auto copy = [](uint8_t *dst, const uint8_t *src, uint32_t row_bytes,
		               uint32_t pitch, uint32_t rows) {
			for (uint32_t y = 0; y < rows; ++y)
				std::memcpy(dst + static_cast<size_t>(y) * row_bytes,
				            src + static_cast<size_t>(y) * pitch, row_bytes);
		};
		uint8_t *dst = last_picture.data();
		copy(dst, frame.y, width, frame.y_pitch, height);
		copy(dst + luma_len, frame.cb, cw, frame.chroma_pitch, ch);
		copy(dst + luma_len + chroma_len, frame.cr, cw, frame.chroma_pitch, ch);
	}
	last_picture_pts = raw_pts;
}

bool Engine::media_prepare_subpicture(bool refresh, uint32_t width, uint32_t height,
                                      SDKSubpicBlend &blend, uint64_t &elapsed)
{
	if (!media_->subpicture)
		return false;
	const auto start = monotonic_us();
	const bool blending = media_->subpicture->prepare(
		refresh ? media_->last_picture_pts : media_->raw_pts, width, height, blend);
	elapsed = monotonic_us() - start;
	return blending;
}

uint32_t Engine::media_complete_subpicture(bool refresh, bool shown, uint64_t elapsed)
{
	if (!media_->subpicture)
		return 0;
	if (!refresh && media_->subpicture->hold_last()) {
		const auto start = monotonic_us();
		media_->capture_picture();
		elapsed += monotonic_us() - start;
	}
	const bool selected = media_->subpicture->presented(
		shown, static_cast<uint32_t>(std::min<uint64_t>(elapsed, UINT32_MAX)));
	return selected ? media_subpicture_shown : 0;
}

void Engine::media_release_picture(bool present)
{
	media_->held = false;
	media_->held_interlaced = false;
	media_->held_frame = nullptr;
	media_->state = 2;
	if (present)
		media_->presented_frames++;
}

// PRESENT of a shared-buffer session: converts the held picture into the
// next slot. The card queues the conversion on core 1 and publishes the slot
// when it is done; here it is done before the reply, so status page 6 never
// shows it pending.
uint16_t Engine::media_present_shared(bool refresh, uint8_t *reply, uint16_t *reply_length)
{
	auto &output = media_->output;
	if (!output.configured)
		return bad_request;
	const uint32_t slot = output.next_slot;
	uint8_t *dst = buffer_data(output.buffer_handle);
	if (!dst)
		return bad_handle;
	dst += output.buffer_offset + (slot ? output.slot_stride : 0);
	const uint8_t *palette = nullptr;
	if (output.palette_handle) {
		const uint8_t *data = buffer_data(output.palette_handle);
		if (!data)
			return bad_handle;
		palette = data + output.palette_offset;
	}
	const auto frame = media_->picture_planes(refresh);
	SDKSubpicBlend blend;
	uint64_t layer_us = 0, blend_us = 0;
	bool shown = false;
	const bool blending = media_prepare_subpicture(refresh, output.job.width, output.job.height, blend, layer_us);
	const uint64_t start = monotonic_us();
	const uint16_t status = media_->converter->convert(output.job, frame, dst, palette,
		blending ? &blend : nullptr, &shown, &blend_us);
	const uint64_t elapsed = monotonic_us() - start;
	if (status != ok) {
		media_->state = 5;
		return io_error;
	}
	// The conversion is the work the card times as its pack stage.
	media_->profile_us[1] += elapsed;
	media_->profile_calls[1]++;
	output.last_us = static_cast<uint32_t>(std::min<uint64_t>(elapsed, UINT32_MAX));
	output.complete = true;
	output.newest_slot = slot;
	output.next_slot = output.slots == 2 ? slot ^ 1u : 0;
	const uint32_t layer_flags = media_complete_subpicture(refresh, shown, layer_us + blend_us);
	if (!refresh) {
		output.written++;
		output.presented++;
		media_release_picture(true);
	}
	// PRESENTED, OUTPUT_PENDING and, for the second slot, OUTPUT_SLOT1.
	media_result(reply, reply_length, output.picture_bytes,
		(1u << 9) | (1u << 16) | (slot ? 1u << 15 : 0) | layer_flags);
	return ok;
}

uint16_t Engine::dispatch_media(uint16_t opcode, const uint8_t *request,
	                            uint16_t request_length, uint8_t *reply,
	                            uint16_t *reply_length)
{
	if (board_size_ != 0x08000000)
		return unsupported; // Zorro II PIP aperture is not mapped yet.
	if (opcode == 0x0b04) {
		if (request_length < 44)
			return bad_request;
		if (media_)
			return busy;
		const uint32_t video_codec = be32(request);
		const uint32_t container = be32(request + 4);
		const uint32_t width = be32(request + 8), height = be32(request + 12);
		const uint32_t audio_codec = be32(request + 20);
		// Output format 1 shows the pictures on the overlay, 2 writes them
		// to a shared buffer (OUTPUT_CONFIG); any other value is malformed.
		const uint32_t output_format = be32(request + 16);
		if (output_format != 1 && output_format != 2)
			return bad_request;
		if (be32(request + 40))
			return unsupported;
		// MPEG-1 is decoded by pl_mpeg from a Program Stream or, through
		// the Transport Stream front end, from container 3.
		const bool legacy_mpeg1 = video_codec == 1 &&
			(container == 1 || container == 3) &&
			(audio_codec == 0 || audio_codec == 1);
		const bool av_media =
#ifdef AMIBERRY_WITH_FFMPEG
			(video_codec == 2 && container == 1 && audio_codec <= 3) ||
			((video_codec == 3 || video_codec == 4) && container == 2 &&
			 (audio_codec == 0 || audio_codec == 4 || audio_codec == 5)) ||
			((video_codec == 1 || video_codec == 2) && container == 2 &&
			 audio_codec <= 3) ||
			// MPEG-2 in a Transport Stream carries MPEG audio only.
			(video_codec == 2 && container == 3 && audio_codec <= 1);
#else
			false;
#endif
		if (!legacy_mpeg1 && !av_media)
			return unsupported;
		if (!width || !height || width > 1920 || height > 1920 ||
		    static_cast<uint64_t>(width) * height > 1920u * 1088u || (width & 1))
			return bad_request;
		const uint32_t pcm_handle = be32(request + 24);
		const uint32_t pcm_capacity = be32(request + 28);
		const uint32_t low = be32(request + 32), high = be32(request + 36);
		if (audio_codec) {
			const auto *ring = find_buffer(pcm_handle);
			if (!ring)
				return bad_handle;
			if (pcm_capacity < 4608 || pcm_capacity > 256 * 1024 ||
			    pcm_capacity > ring->length || (pcm_capacity & 3) || low >= high ||
			    high < 4608 || high > pcm_capacity || (low & 3) || (high & 3))
				return bad_request;
		} else if (pcm_handle || pcm_capacity || low || high) {
			return bad_request;
		}
		media_ = std::make_unique<Media>();
		media_->session = next_media_session_++;
		media_->owner = client_id_;
		media_->width = width; media_->height = height;
		media_->video_codec = video_codec; media_->container = container;
		media_->audio_enabled = audio_codec != 0;
		media_->pcm_handle = pcm_handle;
		media_->pcm_capacity = pcm_capacity;
		media_->pcm_low_water = low;
		media_->pcm_high_water = high;
		if (av_media) {
			media_->av = true;
			// For container 3 the Transport Stream front end hands FFmpeg
			// a Program Stream.
			media_->av_decoder = std::make_unique<MediaAv>(video_codec,
				container, audio_codec);
		} else {
			HostNearestRounding host_rounding;
			auto *input = plm_buffer_create_with_capacity(256 * 1024);
			if (!input) { media_.reset(); return no_memory; }
			auto *decoder = plm_create_with_buffer(input, TRUE);
			if (!decoder) {
				plm_buffer_destroy(input);
				media_.reset();
				return no_memory;
			}
			plm_set_audio_enabled(decoder, audio_codec == 1);
			media_->input = input;
			media_->decoder = decoder;
			// pl_mpeg carries no container timestamps; the card's derived
			// timelines report a zero origin on status page 0.
			media_->pts_origin = 0;
		}
		media_->shared = output_format == 2;
		if (container == 3)
			media_->ts = std::make_unique<TsDemux>(media_->av ?
				TsDemux::Form::mpeg2 : TsDemux::Form::mpeg1, audio_codec != 0);
		media_result(reply, reply_length);
		return ok;
	}
	if (opcode == 0x0b0e)
		return media_output_config(request, request_length, reply, reply_length);
	if (opcode == 0x0b0f)
		return media_subpicture_command(request, request_length, reply, reply_length);
	if (opcode == 0x0b10 && (request_length != 48 || be32(request) == 0 ||
		be32(request + 4) || be32(request + 8) || be32(request + 12)))
		return bad_request;
	if (request_length < 16 || !media_ || be32(request) != media_->session)
		return request_length < 16 ? bad_request : bad_handle;
	if (opcode == 0x0b05) {
		const uint32_t handle = be32(request + 4);
		const uint32_t offset = be32(request + 8);
		const uint32_t length = be32(request + 12);
		const uint32_t flags = be32(request + 16);
		if (request_length < 20 || (flags & ~1u) || (!length && !flags))
			return bad_request;
		const auto *source = find_buffer(handle);
		if (!source)
			return bad_handle;
		if (offset > source->length || length > source->length - offset ||
		    media_->eof)
			return bad_request;
		if (media_->ts) {
			// Container 3: the front end turns the input into Program
			// Stream bytes, which the decoder takes as it has room. The
			// accepted count is of input bytes, so the guest's cursor is
			// the one of a Program Stream.
			pump_media_ts();
			const size_t queued =
				media_->ts_pending.size() - media_->ts_pending_offset;
			const uint32_t available = queued >= ts_input_window ? 0 :
				static_cast<uint32_t>(ts_input_window - queued);
			const uint32_t accepted = std::min(length, available);
			if (!accepted && length) {
				if (media_->av && media_->av_decoder->failed())
					return io_error;
				media_result(reply, reply_length, 0, 1u << 8);
				return busy;
			}
			if (accepted) {
				media_->ts->feed(buffer_data(handle) + offset, accepted,
					media_->ts_pending);
				media_->bytes_accepted = accepted > UINT32_MAX - media_->bytes_accepted ?
					UINT32_MAX : media_->bytes_accepted + accepted;
			}
			if ((flags & 1) && accepted == length) {
				media_->ts->finish(media_->ts_pending);
				media_->ts_end = true;
				media_->eof = true;
			}
			pump_media_ts();
			media_result(reply, reply_length, accepted,
				accepted < length ? 1u << 8 : 0);
			return ok;
		}
		if (media_->av) {
			const uint32_t accepted = length ? media_->av_decoder->append(
				buffer_data(handle) + offset, length) : 0;
			if (!accepted && length) {
				if (media_->av_decoder->failed())
					return io_error;
				media_result(reply, reply_length, 0, 1u << 8);
				return busy;
			}
			media_->bytes_accepted = accepted > UINT32_MAX - media_->bytes_accepted ?
				UINT32_MAX : media_->bytes_accepted + accepted;
			if ((flags & 1) && accepted == length) {
				media_->av_decoder->finish_input();
				media_->eof = true;
			}
			media_result(reply, reply_length, accepted,
				accepted < length ? 1u << 8 : 0);
			return ok;
		}
		const size_t remaining = plm_buffer_get_remaining(media_->input);
		const bool es_backpressure =
			(media_->decoder->video_buffer &&
			 plm_buffer_get_remaining(media_->decoder->video_buffer) >
			 256 * 1024) ||
			(media_->decoder->audio_buffer &&
			 plm_buffer_get_remaining(media_->decoder->audio_buffer) >
			 128 * 1024);
		const uint32_t available = es_backpressure || remaining >= 256 * 1024 ? 0 :
			static_cast<uint32_t>(256 * 1024 - remaining);
		const uint32_t accepted = std::min(length, available);
		if (!accepted && length) {
			media_result(reply, reply_length, 0, 1u << 8);
			return busy;
		}
		if (accepted) {
			HostNearestRounding host_rounding;
			if (plm_buffer_write(media_->input,
				buffer_data(handle) + offset, accepted) != accepted)
				return io_error;
			media_->bytes_accepted = accepted > UINT32_MAX - media_->bytes_accepted
				? UINT32_MAX : media_->bytes_accepted + accepted;
		}
		if ((flags & 1) && accepted == length) {
			plm_buffer_signal_end(media_->input);
			media_->eof = true;
		}
		media_result(reply, reply_length, accepted,
			accepted < length ? 1u << 8 : 0);
		return ok;
	}
	if (opcode == 0x0b06) {
		// Command payload: session, 64-bit value cursor (zero for DECODE),
		// then flags. ZZPlay sets the late-frame skip flags when it falls
		// behind, for example while switching to fullscreen.
		const uint32_t flags = be32(request + 12);
		if (be32(request + 4) || be32(request + 8) || (flags & ~3u))
			return bad_request;
		pump_media_ts();
		if (media_->held)
			return busy;
		uint32_t event_flags = 0;
		if (media_->av) {
			MediaAvFrame frame;
			bool raw_pts_jump;
			const int result = media_->av_decoder->decode(frame, flags, raw_pts_jump);
			if (result < 0) {
				media_->state = 5;
				return io_error;
			}
			// Hold a jump on a skipped picture until the guest has a
			// picture to hold while it switches subpicture timelines.
			if (media_->subpicture)
				media_->raw_pts_jump_pending |= raw_pts_jump;
			media_->header_ready = media_->av_decoder->header_ready();
			if (result == 1) {
				if (frame.width != media_->width || frame.height != media_->height) {
					media_->state = 5;
					return io_error;
				}
				media_->held_yuy2 = std::move(frame.yuy2);
				media_->held_interlaced = frame.interlaced;
				media_->held = true;
				media_->state = 3;
				media_->frame_number++;
				media_->frame_rate_num = frame.frame_rate_num;
				media_->frame_rate_den = frame.frame_rate_den;
				media_->video_pts = frame.pts;
				media_->raw_pts = frame.raw_pts;
				if (media_->raw_pts_jump_pending) {
					event_flags = media_subpicture_pts_jump;
					media_->raw_pts_jump_pending = false;
				}
				// The WebM backend's raw PTS tracks every accepted
				// frame, video included (sdk_video_webm.c:763).
				if (media_->video_codec == 3 || media_->video_codec == 4)
					media_->last_raw_audio_pts = frame.pts;
				if (media_->pts_origin == UINT64_MAX && frame.pts != UINT64_MAX)
					media_->pts_origin = frame.pts;
			} else if (result == 0 && media_->eof) {
				// All input has arrived and the worker is still decoding it
				// (a short file can be fed whole before FFmpeg finishes
				// probing). NEED_INPUT after EOF means a truncated stream to
				// ZZPlay, so ask the guest to retry instead.
				pump_media_audio();
				media_->state = 2;
				media_result(reply, reply_length, 0, 1u << 8);
				return busy;
			} else {
				media_->state = result == 2 ? 4 : 1;
			}
			pump_media_audio();
			// DONE is final for the guest: hold it back while decoded PCM is
			// still waiting for room in the guest ring.
			if (result == 2 && (media_->av_audio_offset < media_->av_audio.s16be.size() ||
			    media_->av_decoder->has_audio())) {
				media_->state = 2;
				media_result(reply, reply_length, 0, 1u << 8);
				return busy;
			}
			media_result(reply, reply_length, 0, event_flags);
			return ok;
		}
		HostNearestRounding host_rounding;
		media_->header_ready = plm_has_headers(media_->decoder);
		// The system header can be ready while a disabled audio decoder is not.
		if (plm_demux_has_headers(media_->decoder->demux) &&
		    !plm_get_num_video_streams(media_->decoder))
			return io_error;
		if (media_->header_ready) {
			const int width = plm_get_width(media_->decoder);
			const int height = plm_get_height(media_->decoder);
			if ((width && static_cast<uint32_t>(width) != media_->width) ||
			    (height && static_cast<uint32_t>(height) != media_->height))
				return io_error;
		} else if (media_->eof) {
			return io_error;
		}
		pump_media_audio();
		if (media_->audio_enabled && media_->decoder->audio_buffer &&
		    plm_buffer_get_remaining(media_->decoder->audio_buffer) >
		    128 * 1024 &&
		    media_->pcm_produced - media_->pcm_acknowledged >=
		    media_->pcm_high_water) {
			media_result(reply, reply_length, 0, 1u << 8);
			return busy;
		}
		const uint64_t decode_start = monotonic_us();
		auto *frame = plm_decode_video(media_->decoder);
		media_->profile_us[0] += monotonic_us() - decode_start;
		media_->profile_calls[0]++;
		if (frame) {
			if (frame->width != media_->width || frame->height != media_->height)
				return io_error;
			media_->held_frame = frame;
			media_->held = true;
			media_->state = 3;
			media_->frame_number++;
			const double rate = plm_get_framerate(media_->decoder);
			if (rate > 0 && rate < 121) {
				media_->frame_rate_num = static_cast<uint32_t>(std::lround(rate * 1000));
				media_->frame_rate_den = 1000;
			}
			media_->video_pts = static_cast<uint64_t>(
				std::max(0.0, frame->time) * 90000.0 + 0.5);
			const bool raw_pts_jump = media_->plm_raw_clock.advance(frame->pts < 0 ? UINT64_MAX :
				static_cast<uint64_t>(frame->pts * 90000.0 + 0.5),
				media_->frame_rate_num, media_->frame_rate_den);
			media_->raw_pts = media_->plm_raw_clock.pts();
			if (media_->subpicture && raw_pts_jump)
				event_flags = media_subpicture_pts_jump;
		} else {
			media_->state = media_->eof && plm_has_ended(media_->decoder) ? 4 : 1;
		}
		media_result(reply, reply_length, 0, event_flags);
		return ok;
	}
	if (opcode == 0x0b07) {
		if (!media_->audio_enabled)
			return unsupported;
		if (be32(request + 12))
			return bad_request;
		const uint64_t acknowledged =
			(static_cast<uint64_t>(be32(request + 4)) << 32) | be32(request + 8);
		const uint32_t frame_bytes = media_->channels ? media_->channels * 2 : 4;
		if (acknowledged < media_->pcm_acknowledged ||
		    acknowledged > media_->pcm_produced ||
		    ((acknowledged - media_->format_base) % frame_bytes))
			return bad_request;
		media_->pcm_acknowledged = acknowledged;
		pump_media_audio();
		// As on the card, the audio clock is the first decoded timestamp plus
		// the acknowledged PCM duration in the current format.
		if (media_->sample_rate && media_->first_audio_pts != UINT64_MAX) {
			const uint64_t frames = (acknowledged - media_->format_base) /
				(media_->channels * 2);
			media_->audio_pts = media_->first_audio_pts +
				(frames / media_->sample_rate) * 90000 +
				((frames % media_->sample_rate) * 90000) / media_->sample_rate;
		}
		media_audio_result(reply, reply_length);
		return ok;
	}
	if (opcode == 0x0b08 || opcode == 0x0b09 || opcode == 0x0b10) {
		const bool refresh = opcode == 0x0b10;
		const bool present = opcode != 0x0b09;
		if (be32(request + 4) || be32(request + 8) || be32(request + 12))
			return bad_request;
		if (refresh) {
			if (media_->state == 5)
				return io_error;
			if (media_->last_picture.empty())
				return bad_request;
		} else if (!media_->held || (!media_->av && !media_->held_frame)) {
			return bad_request;
		}
		if (present && media_->shared)
			return media_present_shared(refresh, reply, reply_length);
		SDKSubpicBlend blend;
		uint64_t blend_us = 0;
		bool shown = false;
		if (present) {
			// A planar (YUV420P) P96 window has no packed bitmap to take
			// the picture; the card stages sessions in its own buffers,
			// which are not emulated for this case.
			if (!overlay_.active || overlay_.variant >= 5)
				return busy;
			const bool half = overlay_.width < media_->width ||
				overlay_.height < media_->height;
			// YUY2 pairs pixels, so a half-size row keeps an even width.
			const uint32_t packed_width = half ? (media_->width / 2) & ~1u : media_->width;
			const uint32_t packed_height = half ? media_->height / 2 : media_->height;
			if (!packed_width || !packed_height || overlay_.width < packed_width ||
			    overlay_.height < packed_height || (!media_->av && half))
				return busy;
			const bool blending = media_prepare_subpicture(refresh, packed_width, packed_height, blend, blend_us);
			if (media_->av) {
				// The card's PRESENT stage covers the core-0 hand-off of a
				// decoded frame to the overlay; for an already-packed frame
				// that hand-off is this copy into the emulated overlay plane.
				const uint64_t present_start = monotonic_us();
				for (uint32_t y = 0; y < packed_height; ++y) {
					auto *dst = memory_at(overlay_.offset +
						static_cast<size_t>(y) * overlay_.pitch);
					const uint8_t *src = (refresh ? media_->last_picture : media_->held_yuy2).data() +
						static_cast<size_t>(half ? y * 2 : y) * media_->width * 2;
					if (half) {
						for (uint32_t x = 0; x < packed_width; x += 2) {
							const size_t input = static_cast<size_t>(x / 2) * 8;
							dst[x * 2] = src[input];
							dst[x * 2 + 1] = src[input + 1];
							dst[x * 2 + 2] = src[input + 4];
							dst[x * 2 + 3] = src[input + 3];
						}
					} else if (!refresh && media_->held_interlaced && y + 1 < media_->height) {
						const uint8_t *next = src + static_cast<size_t>(media_->width) * 2;
						for (uint32_t x = 0; x < media_->width * 2; ++x)
							dst[x] = static_cast<uint8_t>((src[x] + next[x] + 1) >> 1);
					} else {
						std::memcpy(dst, src, static_cast<size_t>(media_->width) * 2);
					}
				}
				media_->profile_us[2] += monotonic_us() - present_start;
				media_->profile_calls[2]++;
			} else {
				// A pl_mpeg frame is packed to YUY2 while presenting: the
				// planar conversion below is the work the card times on
				// core 1 as its pack stage.
				const auto frame = media_->picture_planes(refresh);
				const uint64_t pack_start = monotonic_us();
				for (uint32_t y = 0; y < media_->height; ++y) {
					auto *dst = memory_at(overlay_.offset +
						static_cast<size_t>(y) * overlay_.pitch);
					for (uint32_t x = 0; x < media_->width; x += 2) {
						const uint32_t luma = y * frame.y_pitch + x;
						const uint32_t chroma = (y / 2) * frame.chroma_pitch + x / 2;
						dst[0] = frame.y[luma];
						dst[1] = frame.cb[chroma];
						dst[2] = frame.y[luma + 1];
						dst[3] = frame.cr[chroma];
						dst += 4;
					}
				}
				media_->profile_us[1] += monotonic_us() - pack_start;
				media_->profile_calls[1]++;
			}
			if (blending) {
				const auto start = monotonic_us();
				uint32_t first, end;
				if (sdk_subpic_blend_rows(&blend, &first, &end)) {
					for (uint32_t y = first; y < end; ++y)
						shown |= sdk_subpic_blend_yuy2_row(&blend, y, memory_at(overlay_.offset +
							static_cast<size_t>(y) * overlay_.pitch)) != 0;
				}
				blend_us += monotonic_us() - start;
			}
		}
		uint32_t flags = 1u << 10; // DISCARDED
		if (present) {
			flags = 1u << 9;
			overlay_.presenting_session = media_->session;
			flags |= media_complete_subpicture(refresh, shown, blend_us);
		} else {
			media_->discarded_frames++;
		}
		const bool time_handoff = present && !media_->av;
		const uint64_t handoff_start = time_handoff ? monotonic_us() : 0;
		if (!refresh)
			media_release_picture(present);
		if (time_handoff) {
			media_->profile_us[2] += monotonic_us() - handoff_start;
			media_->profile_calls[2]++;
		}
		media_result(reply, reply_length, 0, flags);
		return ok;
	}
	if (opcode == 0x0b0a) {
		if (request_length < 12 || be32(request + 8))
			return bad_request;
		const uint32_t page = be32(request + 4);
		if (page > 7)
			return bad_request;
		put32(reply, media_->session);
		put32(reply + 4, media_->state);
		put32(reply + 8, page);
		// Pages 0, 1 and 3 share the card's audio fact flags: AUDIO_READY
		// once the decoder has produced PCM, BACKPRESSURE while staged PCM
		// waits for the guest at or above the high-water mark. Media AX
		// binding is not advertised here, so no BOUND/PLAYING/DRAINED/
		// UNDERRUN bits appear.
		const uint32_t audio_flags = (media_->sample_rate ? 1u << 7 : 0) |
			(media_->audio_enabled && media_->pcm_capacity &&
			 media_->pcm_produced - media_->pcm_acknowledged >=
				media_->pcm_high_water ? 1u << 8 : 0);
		if (page == 0) {
			put32(reply + 12, audio_flags);
			put64(reply + 16, media_->pts_origin);
			put64(reply + 24, media_->video_pts);
			// The WebM backend reports the acknowledged-PCM audio clock
			// here (audio_pts_at, sdk_video_webm.c:978-1012); the MPEG
			// backends report the newest decoded audio PTS
			// (sdk_video_mpeg2.c:2304).
			put64(reply + 32, media_->video_codec == 3 ||
				media_->video_codec == 4 ?
				media_->audio_pts : media_->decoded_audio_pts);
			// pl_mpeg exposes no container timestamps; its derived audio
			// clock runs from a zero basis, as the card's derived timelines
			// do, so only an FFmpeg session can report the raw chunk PTS.
			put64(reply + 40, media_->av ? media_->last_raw_audio_pts :
				(media_->sample_rate ? 0 : UINT64_MAX));
		} else if (page == 1) {
			put32(reply + 12, audio_flags);
			put64(reply + 16, media_->pcm_produced);
			put64(reply + 24, media_->pcm_acknowledged);
			put64(reply + 32, media_->decoded_audio_pts);
			put64(reply + 40, media_->first_audio_pts);
		} else if (page == 2) {
			put32(reply + 12, 0);
			put64(reply + 16, media_->bytes_accepted);
			put64(reply + 24, media_->frame_number);
			put64(reply + 32, media_->presented_frames);
			put64(reply + 40, media_->discarded_frames);
		} else if (page == 3) {
			const uint32_t frame_bytes = media_->channels ? media_->channels * 2 : 4;
			const uint64_t retired = frame_bytes ? media_->pcm_acknowledged / frame_bytes : 0;
			const uint64_t staged = frame_bytes ? media_->pcm_produced / frame_bytes : 0;
			const uint64_t queued = staged >= retired ? staged - retired : 0;
			put32(reply + 12, audio_flags);
			put64(reply + 16, retired);
			put64(reply + 24, queued);
			put64(reply + 32, staged);
			// The emulator has no card-side audio DMA pump that could
			// starve, so a session in this state reports zero underruns,
			// exactly like a card whose pump never ran dry.
			put64(reply + 40, 0);
		} else if (page == 4) {
			// The PIP emulates the FPGA overlay plane itself: zz9000.cpp
			// scales the YUY2 source during scanout exactly as the PL plane
			// does, and no card-local ARM shadow compositor exists here, so
			// an active overlay always presents through the native path.
			const bool active = overlay_.configured && overlay_.active;
			put32(reply + 12, (overlay_.configured ? 1u : 0u) |
				(active ? 2u | 4u : 0u) |
				(overlay_.presenting_session != 0 &&
				 overlay_.presenting_session == media_->session ? 8u : 0u));
			put64(reply + 16, pack_pair(overlay_.width, overlay_.height));
			put64(reply + 24, pack_pair(overlay_.dst_w, overlay_.dst_h));
			// Signed origins travel as their 16-bit two's-complement
			// pattern and are sign-extended by the reader.
			put64(reply + 32, pack_pair(overlay_.dst_x, overlay_.dst_y));
			put64(reply + 40, pack_pair(overlay_.screen_w, overlay_.screen_h));
		} else if (page == 5) {
			// Per-stage timing as (microseconds << 32) | calls, cumulative
			// for the session. NEON_PACK never applies: the host packs in
			// scalar C++, unlike the card's optional NEON kernel.
			put32(reply + 12, 0);
			uint64_t av_us[4] = {}, av_calls[4] = {};
			if (media_->av)
				media_->av_decoder->profile_totals(av_us, av_calls);
			for (uint32_t stage = 0; stage < 4; ++stage)
				put64(reply + 16 + stage * 8,
					(static_cast<uint64_t>(static_cast<uint32_t>(
						media_->profile_us[stage] + av_us[stage])) << 32) |
					static_cast<uint32_t>(media_->profile_calls[stage] +
						av_calls[stage]));
		} else if (page == 6) {
			// Page 6, the shared-buffer output: configured, complete (a
			// picture of the current layout is written), in slot 1, and
			// pending, which never shows here because PRESENT converts
			// before it answers; then pictures written and presented, the
			// newest conversion time in microseconds, and the flags this
			// emulation accepts. An overlay session reports zeros.
			if (media_->shared) {
				const auto &output = media_->output;
				put32(reply + 12, (output.configured ? 1u : 0u) |
					(output.complete ? 2u : 0u) |
					(output.complete && output.newest_slot ? 4u : 0u));
				put64(reply + 16, output.written);
				put64(reply + 24, output.presented);
				put64(reply + 32, output.last_us);
				put64(reply + 40, media_output::flags_supported);
			}
		} else {
			uint32_t layer_flags = 0;
			uint64_t values[4] = {};
			if (media_->subpicture)
				media_->subpicture->status(!media_->last_picture.empty(),
					media_->capture_nomem, media_->raw_pts != UINT64_MAX, layer_flags, values);
			put32(reply + 12, layer_flags);
			for (unsigned i = 0; i < 4; ++i)
				put64(reply + 16 + i * 8, values[i]);
		}
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0b0b) {
		return unsupported;
	}
	if (opcode == 0x0b0c) {
		if (be32(request + 4) || be32(request + 8) || be32(request + 12))
			return bad_request;
		media_audio_result(reply, reply_length);
		return ok;
	}
	if (opcode == 0x0b0d) {
		if (be32(request + 4) || be32(request + 8) || be32(request + 12))
			return bad_request;
		if (media_->held)
			return busy;
		media_result(reply, reply_length);
		close_media();
		return ok;
	}
	return unsupported;
}

uint16_t Engine::dispatch_console(const uint8_t *request, uint16_t request_length,
	                              uint8_t *reply, uint16_t *reply_length)
{
	if (request_length < 34)
		return bad_request;
	auto *pixels = surface_pixels(be32(request));
	auto *output = buffer_data(be32(request + 4));
	const auto *buffer = find_buffer(be32(request + 4));
	if (!pixels || !output || !buffer)
		return bad_handle;
	if (!console_)
		console_ = std::make_unique<ConsoleEncoder>();
	return console_->encode(request, pixels, surface_width(be32(request)),
		surface_height(be32(request)), surface_pitch(be32(request)),
		surface_format(be32(request)), output, buffer->length, reply, reply_length);
}

void Engine::set_audio_controls_provider(AudioControls (*provider)())
{
	audio_controls_provider_ = provider;
}

Engine::AudioControls Engine::audio_controls() const
{
	return audio_controls_provider_ ? audio_controls_provider_() : AudioControls{};
}

void Engine::set_playback_paused(bool paused)
{
	playback_paused_ = paused;
#ifdef ZZ9000_SDK_AUDIO
	if (auto *audio = find_audio(audio_playing_session_))
		audio->set_output_paused(paused || sound_paused());
#endif
	if (pcm_fabric_)
		pcm_fabric_->set_paused(paused);
	if (voice_ && !voice_->set_paused(paused))
		close_voice();
}

bool Engine::set_legacy_audio_playback(bool requested)
{
	legacy_audio_playback_ = requested && !voice_ && !(pcm_fabric_ && pcm_fabric_->active());
	return legacy_audio_playback_;
}

void Engine::close_voice()
{
	if (!voice_)
		return;
	voice_->close();
	voice_.reset();
	voice_buffers_.fill(0);
}

uint16_t Engine::dispatch_voice(uint16_t opcode, const uint8_t *request,
                                uint16_t request_length, uint8_t *reply,
                                uint16_t *reply_length)
{
	if (!voice_supported)
		return unsupported;
	if (request_length != 48)
		return bad_request;
	const unsigned reserved = opcode == 0x0518 ? 28 : opcode == 0x051b ? 36 : 4;
	if (std::any_of(request + reserved, request + 48, [](uint8_t b) { return b != 0; }))
		return bad_request;
	if (opcode == 0x0518) {
		if (voice_)
			return busy;
		const uint32_t ring_handle = be32(request), status_handle = be32(request + 4);
		const uint32_t staging_handle = be32(request + 8);
		if (ring_handle == status_handle || status_handle == staging_handle ||
			staging_handle == ring_handle)
			return bad_handle;
		const auto client_buffer = [this](uint32_t handle) -> const Buffer * {
			const auto *buffer = find_buffer(handle);
			if (!buffer || buffer->owner != client_id_ || (buffer->flags & 6) ||
				(board_size_ == 0x00400000 && !(buffer->flags & 1)))
				return nullptr;
			return buffer;
		};
		const auto *ring = client_buffer(ring_handle);
		const auto *status = client_buffer(status_handle);
		const auto *staging = client_buffer(staging_handle);
		if (!ring || !status || !staging)
			return bad_handle;
		const uint32_t bank_bytes = be32(request + 12), flags = be32(request + 20);
		const uint32_t voices = be32(request + 24);
		if (ring->length < 16 + 16 * 16 || status->length < 64 ||
			(status->board_offset & 31) || !bank_bytes || bank_bytes > 32u * 1024 * 1024 ||
			!voices || voices > 32 || (flags & ~7u))
			return bad_request;
		if (legacy_audio_playback_)
			return busy;

		uint32_t records = 16;
		const uint32_t capacity = (ring->length - 16) / 16;
		while (records < 4096 && records * 2 <= capacity)
			records *= 2;
		const uint32_t floor = flags & 4 ? 2880 : 7680;
		const uint32_t lead = (std::clamp(be32(request + 16), floor, 24000u) + 959) / 960 * 960;
		std::unique_ptr<VoiceSession> voice;
		try {
			voice = std::make_unique<VoiceSession>(memory_at(ring->board_offset), records,
				memory_at(status->board_offset), memory_at(staging->board_offset),
				staging->length, bank_bytes, lead, flags, voices);
		} catch (const std::bad_alloc &) {
			return no_memory;
		}
		const auto controls = audio_controls();
		const uint32_t next = voice_id_ == UINT32_MAX ? 1 : voice_id_ + 1;
		if (!voice->open_output(next, controls.device, playback_paused_))
			return io_error;
		voice_ = std::move(voice);
		voice_buffers_ = {ring_handle, status_handle, staging_handle};
		voice_owner_ = client_id_;
		voice_id_ = next;
		put32(reply, voice_id_);
		put32(reply + 4, voices);
		put32(reply + 8, bank_bytes);
		put32(reply + 12, lead);
		put32(reply + 16, floor);
		put32(reply + 20, 24000);
		put32(reply + 24, records);
		put32(reply + 28, 48000);
		put32(reply + 32, 256);
		*reply_length = 48;
		return ok;
	}
	if (!voice_ || voice_owner_ != client_id_ || be32(request) != voice_id_)
		return bad_handle;
	if (opcode == 0x0519) {
		close_voice();
		return ok;
	}
	if (opcode == 0x051a) {
		const auto status = voice_->reset();
		if (status == io_error)
			close_voice();
		return status;
	}
	uint32_t fields[8];
	for (unsigned i = 0; i < 8; ++i)
		fields[i] = be32(request + 4 + 4 * i);
	return voice_->upload(fields);
}

uint16_t Engine::dispatch(uint16_t opcode, const uint8_t *request,
	                       uint16_t request_length, uint8_t *reply,
	                       uint16_t *reply_length)
{
	*reply_length = 0;
	if (request_length > 48)
		return bad_request;
	if (opcode == 0x8200)
		return dispatch_console(request, request_length, reply, reply_length);
	const bool codec_batch = board_size_ == 0x08000000;
	const uint16_t codec_ops = decompression_ops + codec_batch;
	if (opcode >= decompression_service && opcode < decompression_service + codec_ops) {
		if (!decompression_) {
			try {
				decompression_ = std::make_unique<Decompression>();
			} catch (const std::bad_alloc &) {
				return no_memory;
			}
		}
		return decompression_->dispatch(*this, client_id_, opcode, request, request_length, reply, reply_length);
	}
	if (opcode >= 0x0b04 && opcode <= 0x0b10)
		return dispatch_media(opcode, request, request_length, reply, reply_length);
#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
	if (opcode >= crypto_service && opcode < crypto_service + crypto_ops) {
		// All or nothing, as the catalog says: UNSUPPORTED while the
		// configured OpenSSL providers do not serve the whole service.
		return crypto_supported() ?
			dispatch_crypto(*this, opcode, request, request_length, reply, reply_length) :
			unsupported;
	}
#endif
#ifdef ZZ9000_SDK_AUDIO
	if (opcode == 0x0517) {
		if (request_length < 4 || be32(request))
			return bad_request;
		uint64_t retired = audio_retired_frames_, lead = 0;
		if (auto *audio = find_audio(audio_playing_session_)) {
			if (!audio->sample_output_clock(lead))
				return io_error;
			retired += audio->output_retired;
		} else if (legacy_audio_playback_ || voice_ || (pcm_fabric_ && pcm_fabric_->active())) {
			// Those paths have separate host outputs. Do not return an
			// apparently valid, stopped stream clock for their playback.
			return unsupported;
		}
		put64(reply, retired);
		put64(reply + 8, lead);
		put32(reply + 16, audio_clock_rate);
		*reply_length = 48;
		return ok;
	}
#endif
	if (opcode >= 0x0518 && opcode <= 0x051b)
		return dispatch_voice(opcode, request, request_length, reply, reply_length);
	if (opcode >= 0x0512 && opcode <= 0x0514) {
		if (!pcm_fabric_supported())
			return unsupported;
		if (!pcm_fabric_) {
			try {
				const bool zorro2 = board_size_ == 0x00400000;
				pcm_fabric_ = std::make_unique<PcmFabric>(
					memory_at(zorro2 ? z2_pcm_control_offset : z3_pcm_control_offset), zorro2);
			} catch (const std::bad_alloc &) {
				return no_memory;
			}
			pcm_fabric_->set_paused(playback_paused_);
		}
		return pcm_fabric_->dispatch(opcode, request, request_length, reply, reply_length,
			client_id_, legacy_audio_playback_);
	}
	if (opcode == 0x0000)
		return ok;
	if (opcode == 0x0002) {
		std::memcpy(reply, request, request_length);
		*reply_length = request_length;
		return ok;
	}
	if (opcode == 0x0001) {
		put32(reply + 0, abi_magic);
		put16(reply + 4, 2);
		put16(reply + 6, 0);
		put32(reply + 8, supported_capabilities());
		put32(reply + 12, 48);
		put32(reply + 16, buffers_.size());
		put32(reply + 20, 0);
		put32(reply + 24, 0);
		put32(reply + 28, ring_entries_);
		put32(reply + 32, ring_entries_);
		put32(reply + 36, board_size_ == 0x00400000 ?
			(aperture_acked_ ? z2_pcm_control_offset : host_window_end) - host_window_begin : 0);
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0006) {
		// CLIENT_RELEASE, as the card's handle_client_release(): everything
		// the tagged client still holds is reclaimed (zz9k.library sends it
		// when its last opener closes, from revision 38), so a client that
		// exits without closing its sessions does not block the card until
		// a reset. No payload; client id 0 (an untagged entry) is refused.
		if (request_length || !client_id_)
			return bad_request;
		release_client(client_id_);
		return ok;
	}
	if (opcode == 0x0005) {
		if (board_size_ != 0x00400000 || !aperture_acked_)
			return unsupported;
		put32(reply + 0, 0x0002000f);
		put32(reply + 4, 0x00400000);
		put32(reply + 8, memory_base);
		put32(reply + 12, z2_pip_begin - memory_base);
		put32(reply + 16, z2_pip_begin);
		put32(reply + 20, z2_template_begin - z2_pip_begin);
		put32(reply + 24, z2_template_begin);
		put32(reply + 28, 0x00010000);
		put32(reply + 32, host_window_begin);
		put32(reply + 36, z2_pcm_control_offset - host_window_begin);
		put32(reply + 40, 0x003f0000);
		put32(reply + 44, 0x00010000);
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0004) {
		if (request_length < 4)
			return bad_request;
		const uint32_t service = be32(request);
#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
		// The crypto service requires every baseline primitive.
		if (service == crypto_service) {
			if (!crypto_supported())
				return not_found;
			const uint32_t flags = crypto_service_flags();
			put32(reply + 0, crypto_service);
			put32(reply + 4, crypto_service_version);
			put32(reply + 8, crypto_capability);
			put32(reply + 12, flags);
			put32(reply + 16, crypto_service);
			put32(reply + 20, (flags & crypto_ecdsa_p256_flag) ? crypto_ops :
			                  (flags & crypto_kx_service_flags) ? crypto_kx_ops : crypto_base_ops);
			put32(reply + 24, 48);
			std::memcpy(reply + 28, "crypto", sizeof("crypto"));
			*reply_length = 48;
			return ok;
		}
#endif
		if (service != 0 && service != 0x100 && service != 0x200 &&
		    service != 0x400 && service != 0x8200 &&
		    service != decompression_service &&
		    (service != 0x0b00 || board_size_ != 0x08000000) &&
		    (service != 0x500 || supported_audio_services == 0))
			return not_found;
		put32(reply + 0, service);
		put32(reply + 4, service == 0x500 && voice_supported ? 0x00020001 : 0x00020000);
		put32(reply + 8, service == 0 ? supported_capabilities() & ~((1u << 2) |
			(1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) |
			(1u << 7) | crypto_capability | (1u << 15) | decompression_capability | (1u << 19) | (1u << 21) |
			(1u << 22) | (1u << 30)) :
			service == 0x100 ? ((1u << 2) | (1u << 10) |
				(board_size_ == 0x08000000 ? (1u << 30) :
				 (aperture_acked_ ? (1u << 20) : 0))) :
			service == 0x200 ? ((1u << 3) | (1u << 4) | (1u << 15)) :
			service == 0x400 ? ((1u << 5) | (1u << 6)) :
			service == 0x0b00 ? video_capabilities :
			service == decompression_service ? decompression_capability :
			service == 0x8200 ? 0 : supported_audio_capabilities());
		put32(reply + 12, service == 0x100 ?
			(1u | (board_size_ == 0x08000000 ? (1u << 16) : 0)) :
			service == 0x200 ? (1u | (board_size_ == 0x08000000 ? (1u << 16) : 0)) : // PALETTE_QUERY, Zorro III only
			service == 0x400 ? image_service_flags :
			service == 0x0b00 ? video_service_flags :
			service == decompression_service ?
				(decompression_flags | (codec_batch ? decompression_batch_flag : 0)) :
			service == 0x500 ? supported_audio_services |
				(pcm_fabric_supported() ? pcm_fabric_service_flags : 0) : 1u);
		put32(reply + 16, service);
		put32(reply + 20, service == 0x500 && voice_supported ? 28 :
			service == 0 ? 6 : service == 0x100 ? 4 :
			service == 0x200 ? 6 : service == 0x400 ?
#ifdef AMIBERRY_WITH_WEBP
			12 :
#else
			8 :
#endif
			service == decompression_service ? codec_ops :
			service == 0x0b00 ? 17 : service == 0x8200 ? 1 : 23);
		put32(reply + 24, 48);
		const char *name = service == 0 ? "core" : service == 0x100 ?
			"memory" : service == 0x200 ? "surface" : service == 0x400 ? "image" :
			service == decompression_service ? "codec" : service == 0x0b00 ? "video" :
			service == 0x8200 ? "console" : "audio";
		std::memcpy(reply + 28, name, std::strlen(name));
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0100) {
		if (request_length < 12)
			return bad_request;
		const uint32_t length = be32(request);
		uint32_t alignment = be32(request + 4);
		const uint32_t flags = be32(request + 8);
		const bool media = (flags & 4) != 0;
		const bool z2 = board_size_ == 0x00400000;
		if (alignment == 0)
			alignment = 16;
		if (!length || (alignment & (alignment - 1)) || (flags & ~7u))
			return bad_request;
		if (media) {
			if (board_size_ != 0x08000000)
				return unsupported;
			if (!(flags & 2) || (flags & 1) || length > media_input_limit ||
				alignment > 64 * 1024)
				return bad_request;
			// Like the card's MEDIA_INPUT pool class, all media-input
			// buffers together share one 64 MiB budget.
			uint32_t media_used = 0;
			for (const auto &buffer : buffers_)
				if (buffer.handle && (buffer.flags & 4))
					media_used += buffer.length;
			if (length > media_input_limit - media_used)
				return no_memory;
		} else if (alignment > 4096 || length > 0x003f0000 ||
			(z2 && (flags & 1) &&
			 length > (aperture_acked_ ? z2_pcm_control_offset : host_window_end) - host_window_begin)) {
			return bad_request;
		}
		auto free_slot = std::find_if(buffers_.begin(), buffers_.end(),
			[](const Buffer &buffer) { return buffer.handle == 0; });
		if (free_slot == buffers_.end())
			return no_memory;
		const bool card_only = media || (z2 && (flags & 2));
		const uint32_t start = z2 && !card_only ? host_window_begin : z3_heap_begin;
		const uint32_t end = z2 && !card_only ?
			(aperture_acked_ ? z2_pcm_control_offset : host_window_end) : z3_heap_end;
		uint32_t board_offset = 0;
		if (!card_only) {
			board_offset = place_in_board(start, end, length, alignment);
			if (!board_offset)
				return no_memory;
		}
		try {
			if (card_only) {
				free_slot->card_only = std::make_shared<std::vector<uint8_t>>();
				free_slot->card_only->resize(length);
			}
		} catch (...) {
			*free_slot = {};
			return no_memory;
		}
		free_slot->handle = next_handle_++;
		free_slot->owner = client_id_;
		free_slot->board_offset = board_offset;
		free_slot->length = length;
		free_slot->flags = flags;
		put32(reply + 0, free_slot->handle);
		put32(reply + 4, card_only ? 0x02000000 + free_slot->handle * 0x400000 :
			0x00200000 + board_offset - 0x00010000);
		put32(reply + 8, length);
		put32(reply + 12, flags);
		*reply_length = 16;
		return ok;
	}
	if (opcode == 0x0101) {
		if (request_length < 4)
			return bad_request;
		auto *buffer = find_buffer(be32(request));
		if (!buffer)
			return bad_handle;
		if (image_ && image_->tile_handle == buffer->handle)
			return busy;
		// The card refuses only pinned buffers here (sdk_mailbox.c:2510);
		// audio stream rings are never pinned, and the media PCM ring and
		// the image tile buffer are.
		if (media_ && media_->pcm_handle == buffer->handle)
			return busy;
		if (media_ && media_->output.buffer_handle &&
		    (media_->output.buffer_handle == buffer->handle ||
		     media_->output.palette_handle == buffer->handle))
			return busy;
		if (voice_ && std::find(voice_buffers_.begin(), voice_buffers_.end(),
			buffer->handle) != voice_buffers_.end())
			return busy;
		*buffer = {};
		return ok;
	}
	if (opcode == 0x0102) {
		if (request_length < 13)
			return bad_request;
		auto *buffer = find_buffer(be32(request));
		const uint32_t offset = be32(request + 4);
		const uint32_t length = be32(request + 8);
		if (!buffer)
			return bad_handle;
		if (offset > buffer->length || length > buffer->length - offset)
			return bad_request;
		if (length)
			std::memset(buffer_data(buffer->handle) + offset, request[12], length);
		return ok;
	}
	if (opcode == 0x0103) {
		if (request_length < 20)
			return bad_request;
		auto *dst = find_buffer(be32(request));
		const uint32_t dst_offset = be32(request + 4);
		auto *src = find_buffer(be32(request + 8));
		const uint32_t src_offset = be32(request + 12);
		const uint32_t length = be32(request + 16);
		if (!dst || !src)
			return bad_handle;
		if (dst_offset > dst->length || length > dst->length - dst_offset ||
			src_offset > src->length || length > src->length - src_offset)
			return bad_request;
		if (length)
			std::memmove(buffer_data(dst->handle) + dst_offset,
				buffer_data(src->handle) + src_offset, length);
		return ok;
	}
	if (opcode == 0x0200) {
		if (request_length < 20)
			return bad_request;
		const uint32_t width = be32(request), height = be32(request + 4);
		const uint32_t format = be32(request + 8), flags = be32(request + 12);
		uint32_t pitch = be32(request + 16);
		// As the card's handle_alloc_surface(): ARM_LOCAL (16) surfaces are
		// card-only; any other is CPU-visible, in board memory the guest
		// maps. Other flags (FRAMEBUFFER, DISPLAYED, SHARED_BUFFER) are kept
		// as given. A zero size, an unknown format, a short pitch or a
		// surface too big is BAD_REQUEST; no room is NO_MEMORY.
		const bool arm_local = (flags & 16u) != 0;
		const uint32_t bpp = pixel_bytes(format);
		const uint32_t minimum_pitch = format == 9 ?
			(width > 0xffff ? 0 : ((width + 1) / 2) * 4) :
			(bpp && width <= 0xffffffffu / bpp ? width * bpp : 0);
		if (!width || !height || !minimum_pitch)
			return bad_request;
		if (!pitch)
			pitch = minimum_pitch;
		if (pitch < minimum_pitch ||
		    static_cast<uint64_t>(pitch) * height > max_surface_bytes)
			return bad_request;
		auto slot = std::find_if(surfaces_.begin(), surfaces_.end(),
			[](const Surface &surface) { return !surface.handle; });
		if (slot == surfaces_.end())
			return no_memory;
		size_t used = 0;
		for (const auto &surface : surfaces_)
			used += surface.length;
		const size_t length = static_cast<size_t>(pitch) * height;
		if (length > max_surface_bytes - used)
			return no_memory;
		uint32_t board_offset = 0;
		if (!arm_local) {
			const bool z2 = board_size_ == 0x00400000;
			const uint32_t start = z2 ? host_window_begin : z3_heap_begin;
			const uint32_t end = z2 ? (aperture_acked_ ?
				z2_pcm_control_offset : host_window_end) : z3_heap_end;
			board_offset = place_in_board(start, end,
				static_cast<uint32_t>(length), 64);
			if (!board_offset)
				return no_memory;
		}
		*slot = {};
		slot->handle = surface_handle_base | next_surface_handle_++;
		slot->owner = client_id_;
		slot->width = width; slot->height = height;
		slot->pitch = pitch; slot->format = format;
		slot->flags = arm_local ? (flags | 16u) & ~1u : flags | 1u;
		slot->board_offset = board_offset;
		slot->length = static_cast<uint32_t>(length);
		if (arm_local)
			slot->pixels.resize(length);
		else
			std::memset(memory_at(board_offset), 0, length);
		put32(reply, slot->handle);
		put32(reply + 4, arm_local ? 0x06000000 +
			static_cast<uint32_t>(slot - surfaces_.begin()) * 0x01000000 :
			arm_memory_start + board_offset - memory_base);
		put32(reply + 8, width); put32(reply + 12, height);
		put32(reply + 16, pitch); put32(reply + 20, format);
		put32(reply + 24, slot->flags); put32(reply + 28, static_cast<uint32_t>(length));
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0201) {
		if (request_length < 4)
			return bad_request;
		auto *surface = find_surface(be32(request));
		if (!surface)
			return bad_handle;
		if (image_ && image_->dst_surface == surface->handle)
			return busy;
		*surface = {};
		return ok;
	}
	if (opcode == 0x0202) {
		if (!framebuffer_.width)
			return io_error;
		put32(reply, framebuffer_handle);
		put32(reply + 4, 0x00200000 + framebuffer_.offset - 0x10000);
		put32(reply + 8, framebuffer_.width);
		put32(reply + 12, framebuffer_.height);
		put32(reply + 16, framebuffer_.pitch);
		put32(reply + 20, framebuffer_.format);
		put32(reply + 24, 7);
		put32(reply + 28, framebuffer_.pitch * framebuffer_.height);
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0203) {
		if (request_length < 28)
			return bad_request;
		const uint32_t handle = be32(request);
		auto *pixels = surface_pixels(handle);
		if (!pixels)
			return bad_handle;
		const uint32_t x = be32(request + 4), y = be32(request + 8);
		const uint32_t width = be32(request + 12), height = be32(request + 16);
		const uint32_t color = be32(request + 20), flags = be32(request + 24);
		if (flags)
			return unsupported;
		if (!rect_valid(x, y, width, height, surface_width(handle),
		                surface_height(handle)))
			return bad_request;
		const uint32_t pitch = surface_pitch(handle), format = surface_format(handle);
		const uint32_t bpp = pixel_bytes(format);
		if (!bpp)
			return unsupported;
		for (uint32_t row = y; row < y + height; ++row)
			for (uint32_t col = x; col < x + width; ++col)
				write_pixel(pixels + static_cast<size_t>(row) * pitch + col * bpp,
					format, color >> 16, color >> 8, color);
		return ok;
	}
	if (opcode == 0x0204) {
		// COPY_SURFACE, as handle_copy_surface() and
		// sdk_surface_copy_rect(). Same format, no flags. memmove keeps
		// a same-surface overlap defined; rows go bottom-up when the
		// destination starts below the source, as the card does.
		if (request_length < 48)
			return bad_request;
		const uint32_t src_handle = be32(request);
		const uint32_t dst_handle = be32(request + 4);
		auto *src = surface_pixels(src_handle);
		auto *dst = surface_pixels(dst_handle);
		if (!src || !dst)
			return bad_handle;
		const uint32_t src_x = be32(request + 8), src_y = be32(request + 12);
		const uint32_t dst_x = be32(request + 16), dst_y = be32(request + 20);
		const uint32_t width = be32(request + 24), height = be32(request + 28);
		const uint32_t flags = be32(request + 32);
		if (flags)
			return unsupported;
		const uint32_t format = surface_format(src_handle);
		if (format != surface_format(dst_handle))
			return unsupported;
		const uint32_t bpp = pixel_bytes(format);
		const uint32_t src_pitch = surface_pitch(src_handle);
		const uint32_t dst_pitch = surface_pitch(dst_handle);
		if (!copy_rect_fits(src_x, src_y, width, height,
		                    surface_width(src_handle), surface_height(src_handle),
		                    src_pitch, bpp) ||
		    !copy_rect_fits(dst_x, dst_y, width, height,
		                    surface_width(dst_handle), surface_height(dst_handle),
		                    dst_pitch, bpp))
			return bad_request;
		const uint32_t row_bytes = width * bpp;
		const bool bottom_up = dst == src && dst_y > src_y;
		for (uint32_t row = 0; row < height; ++row) {
			const uint32_t copy_row = bottom_up ? height - 1 - row : row;
			const auto *src_row = src +
				static_cast<size_t>(src_y + copy_row) * src_pitch +
				static_cast<size_t>(src_x) * bpp;
			auto *dst_row = dst +
				static_cast<size_t>(dst_y + copy_row) * dst_pitch +
				static_cast<size_t>(dst_x) * bpp;
			std::memmove(dst_row, src_row, row_bytes);
		}
		return ok;
	}
	if (opcode == 0x0205) {
		// QUERY_PALETTE, as handle_query_palette() and
		// sdk_palette_pack_be(). The surface field is accepted and
		// ignored: the CLUT is display-global. The result is consecutive
		// big-endian 0x00RRGGBB words in the caller's buffer.
		// Zorro II never advertises the shadow, because only the Zorro III
		// path loads the CLUT through the DMA SET_PALETTE op the card
		// shadows; the card answers UNSUPPORTED before it looks at the
		// request.
		if (board_size_ != 0x08000000)
			return unsupported;
		if (request_length < 24)
			return bad_request;
		const uint32_t start = be32(request + 4);
		const uint32_t count = be32(request + 8);
		const uint32_t dst_offset = be32(request + 16);
		const uint32_t flags = be32(request + 20);
		if (flags & ~1u)
			return bad_request;
		if (flags & 1u)
			return unsupported;
		if (!count || count > 256 || start > 256 || start + count > 256)
			return bad_request;
		auto *buffer = find_buffer(be32(request + 12));
		if (!buffer || dst_offset > buffer->length ||
		    count * 4 > buffer->length - dst_offset)
			return bad_handle;
		auto *packed = buffer_data(buffer->handle) + dst_offset;
		for (uint32_t i = 0; i < count; ++i)
			put32(packed + i * 4, palette_[start + i]);
		return ok;
	}
	if (opcode == 0x0404) {
		if (request_length < 48)
			return bad_request;
		if (image_)
			return busy;
		const uint32_t codec = be32(request);
		const uint32_t output_mode = be32(request + 4);
		const uint32_t dst_surface = be32(request + 8);
		const uint32_t dst_x = be32(request + 12), dst_y = be32(request + 16);
		const uint32_t dst_width = be32(request + 20);
		const uint32_t dst_height = be32(request + 24);
		const uint32_t format = be32(request + 28);
		const uint32_t tile_handle = be32(request + 32);
		const uint32_t stride = be32(request + 36);
		const uint32_t rows = be32(request + 40);
		const uint32_t flags = be32(request + 44);
		if (codec != 1 && codec != 2 && codec != 4)
			return codec == 3 ? unsupported : bad_request;
#ifndef AMIBERRY_WITH_WEBP
		if (codec == 4)
			return unsupported;
#endif
		const bool animation = (flags & 8u) != 0;
		if ((animation && (codec != 4 || flags != 8u)) ||
		    (!animation && (flags & ~3u)))
			return animation ? bad_request : unsupported;
		if (codec == 4 && (flags & 1u))
			return unsupported;
		if ((output_mode != 1 && output_mode != 2 && output_mode != 3) ||
		    (animation && output_mode != 1))
			return animation ? bad_request : unsupported;
		if (animation) {
			if (format != 9 || !surface_pixels(dst_surface))
				return format == 9 ? bad_handle : unsupported;
			if (surface_format(dst_surface) != 9 ||
			    dst_x || dst_y || dst_width != surface_width(dst_surface) ||
			    dst_height != surface_height(dst_surface) || tile_handle || stride || rows)
				return unsupported;
		} else if (format != 2 && format != 3 && format != 7 && format != 8) {
			return unsupported;
		} else if (output_mode == 3) {
			const auto *tile = find_buffer(tile_handle);
			if (!tile)
				return bad_handle;
			if (!stride || !rows || stride > tile->length ||
			    rows > tile->length / stride)
				return bad_request;
		} else {
			if (!surface_pixels(dst_surface))
				return bad_handle;
			// As the card's validate_image_session_buffers(): the output
			// format (ARGB8888, RGBA8888, BGRA8888 or RGB888, checked above)
			// must be the surface's, for every codec.
			if ((output_mode == 2 && dst_surface != framebuffer_handle) ||
			    surface_format(dst_surface) != format)
				return unsupported;
			if (!rect_valid(dst_x, dst_y, dst_width, dst_height,
			                surface_width(dst_surface), surface_height(dst_surface)) ||
			    tile_handle || stride || rows)
				return bad_request;
		}
		image_ = std::make_unique<Image>();
		image_->session = next_image_session_++;
		image_->owner = client_id_;
		image_->codec = codec;
		image_->output_format = format;
		image_->tile_handle = tile_handle;
		image_->output_mode = output_mode;
		image_->dst_surface = output_mode != 3 ? dst_surface : 0;
		image_->dst_x = dst_x; image_->dst_y = dst_y;
		image_->dst_width = dst_width; image_->dst_height = dst_height;
		image_->flags = flags;
		image_->tile_stride = stride;
		image_->tile_rows = rows;
		image_->animation = animation;
		if (codec == 4)
			image_->webp = std::make_unique<WebpDecoder>();
		put32(reply, image_->session);
		put32(reply + 4, 1); // NEED_INPUT
		put32(reply + 16, format);
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0405) {
		if (request_length < 48)
			return bad_request;
		if (!image_ || be32(request) != image_->session)
			return bad_handle;
		const uint32_t source_handle = be32(request + 4);
		const uint32_t source_offset = be32(request + 8);
		const uint32_t source_length = be32(request + 12);
		const uint32_t flags = be32(request + 16);
		if ((flags & ~1u) || (!source_length && !flags))
			return bad_request;
		const auto *source = find_buffer(source_handle);
		if (!source)
			return bad_handle;
		if (source_offset > source->length ||
		    source_length > source->length - source_offset)
			return bad_request;
		uint32_t state = 1; // NEED_INPUT
		uint32_t tile_y = 0, tile_width = 0, tile_height = 0, bytes_written = 0;
		uint32_t result_flags = 0;
		if ((!image_->rgba.empty() || image_->input_eof) && source_length)
			return bad_request;
		if (image_->codec == 4) {
			const auto map_webp_result = [](WebpInputResult result) {
				return result == WebpInputResult::limit ? bad_request :
					result == WebpInputResult::no_memory ? no_memory : io_error;
			};
			if (source_length) {
				const auto result = image_->webp->append(
					buffer_data(source_handle) + source_offset, source_length);
				if (result != WebpInputResult::ok)
					return map_webp_result(result);
			}
			if (flags & 1u) {
				image_->input_eof = true;
				// Later EOF-marked feeds (one per tile band) reuse what the
				// first one decoded, as the JPEG/PNG path does.
				if (image_->animation) {
					if (!image_->width) {
						uint32_t width = 0, height = 0, loops = 0;
						const auto result = image_->webp->begin_animation(width, height, loops);
						if (result != WebpInputResult::ok)
							return map_webp_result(result);
						if (width > surface_width(image_->dst_surface) ||
						    height > surface_height(image_->dst_surface) ||
						    surface_pitch(image_->dst_surface) < ((width + 1) / 2) * 4)
							return bad_request;
						image_->width = width;
						image_->height = height;
						image_->animation_loop_count = loops;
					}
					put32(reply, image_->session);
					put32(reply + 4, 6); // ANIMATION_READY
					put32(reply + 8, image_->width);
					put32(reply + 12, image_->height);
					put32(reply + 16, image_->output_format);
					put32(reply + 36, source_length);
					*reply_length = 48;
					return ok;
				}
				if (image_->rgba.empty()) {
					bool animated = false;
					const auto result = image_->webp->decode_still(image_->width, image_->height,
						animated, image_->rgba);
					if (result != WebpInputResult::ok)
						return map_webp_result(result);
					const uint32_t bpp = image_->output_format == 8 ? 3 : 4;
					if (image_->output_mode == 3 &&
					    static_cast<uint64_t>(image_->width) * bpp > image_->tile_stride)
						return bad_request;
				}
			}
		} else {
			if (image_->rgba.empty() && source_length) {
				if (source_length > max_image_input - image_->compressed.size())
					return no_memory;
				const auto *data = buffer_data(source_handle) + source_offset;
				image_->compressed.insert(image_->compressed.end(), data,
					data + source_length);
			}
			if ((flags & 1) && image_->rgba.empty()) {
				const auto &data = image_->compressed;
				const bool signature = image_->codec == 1 ?
					(data.size() >= 2 && data[0] == 0xff && data[1] == 0xd8) :
					(data.size() >= 8 && std::memcmp(data.data(),
						"\x89PNG\r\n\x1a\n", 8) == 0);
				if (!signature || data.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
					return io_error;
				int width = 0, height = 0, channels = 0;
				if (!stbi_info_from_memory(data.data(), static_cast<int>(data.size()),
					&width, &height, &channels) || width <= 0 || height <= 0 ||
					static_cast<uint64_t>(width) * height > max_image_pixels)
					return io_error;
				const uint32_t bpp = image_->output_format == 8 ? 3 : 4;
				if (image_->output_mode == 3 &&
				    static_cast<uint64_t>(width) * bpp > image_->tile_stride)
					return bad_request;
				int decoded_width = 0, decoded_height = 0;
				auto *decoded = stbi_load_from_memory(data.data(),
					static_cast<int>(data.size()), &decoded_width, &decoded_height,
					&channels, 4);
				if (!decoded || decoded_width != width || decoded_height != height) {
					stbi_image_free(decoded);
					return io_error;
				}
				image_->width = static_cast<uint32_t>(width);
				image_->height = static_cast<uint32_t>(height);
				image_->rgba.assign(decoded, decoded + static_cast<size_t>(width) * height * 4);
				stbi_image_free(decoded);
				image_->compressed.clear();
			}
		}
		if (!image_->rgba.empty()) {
			const uint32_t bpp = image_->output_format == 8 ? 3 : 4;
			const uint32_t width = image_->width;
			if (image_->output_mode != 3 && image_->next_row == 0) {
				auto *dst = surface_pixels(image_->dst_surface);
				if (!dst)
					return bad_handle;
				// (The live framebuffer can change format under a session.)
				const uint32_t format = image_->output_format;
				if (surface_format(image_->dst_surface) != format)
					return unsupported;
				if (!rect_valid(image_->dst_x, image_->dst_y,
				                image_->dst_width, image_->dst_height,
				                surface_width(image_->dst_surface),
				                surface_height(image_->dst_surface)))
					return bad_request;
				uint32_t out_width = width, out_height = image_->height;
				if (image_->flags & 1) {
					const uint64_t x_ratio = (static_cast<uint64_t>(image_->dst_width) << 16) / width;
					const uint64_t y_ratio = (static_cast<uint64_t>(image_->dst_height) << 16) / image_->height;
					const uint64_t ratio = std::min<uint64_t>(1u << 16,
						std::min(x_ratio, y_ratio));
					out_width = std::max<uint32_t>(1, static_cast<uint32_t>(
						(static_cast<uint64_t>(width) * ratio) >> 16));
					out_height = std::max<uint32_t>(1, static_cast<uint32_t>(
						(static_cast<uint64_t>(image_->height) * ratio) >> 16));
				}
				if (out_width > image_->dst_width || out_height > image_->dst_height)
					return bad_request;
				const uint32_t pitch = surface_pitch(image_->dst_surface);
				for (uint32_t y = 0; y < out_height; ++y) {
					const uint32_t sy = static_cast<uint32_t>(
						static_cast<uint64_t>(y) * image_->height / out_height);
					for (uint32_t x = 0; x < out_width; ++x) {
						const uint32_t sx = static_cast<uint32_t>(
							static_cast<uint64_t>(x) * width / out_width);
						const auto *src = image_->rgba.data() +
							(static_cast<size_t>(sy) * width + sx) * 4;
						write_pixel(dst + static_cast<size_t>(image_->dst_y + y) * pitch +
							static_cast<size_t>(image_->dst_x + x) * bpp, format,
							src[0], src[1], src[2], src[3]);
					}
				}
				tile_height = out_height;
				bytes_written = out_width * out_height * bpp;
				image_->next_row = image_->height;
				state = 4; // COMPLETE
				result_flags = 1 | ((out_width != width || out_height != image_->height) ? 4u : 0u);
				tile_width = out_width;
			} else if (image_->output_mode == 3) {
				tile_y = image_->next_row;
				tile_height = std::min(image_->tile_rows, image_->height - tile_y);
				auto *tile = buffer_data(image_->tile_handle);
				if (!tile)
					return bad_handle;
				for (uint32_t row = 0; row < tile_height; ++row) {
				const auto *src = image_->rgba.data() +
					static_cast<size_t>(tile_y + row) * width * 4;
				auto *dst = tile + static_cast<size_t>(row) * image_->tile_stride;
				for (uint32_t x = 0; x < width; ++x) {
					const uint8_t red = src[x * 4];
					const uint8_t green = src[x * 4 + 1];
					const uint8_t blue = src[x * 4 + 2];
					const uint8_t alpha = src[x * 4 + 3];
					if (image_->output_format == 8) {
						dst[x * 3] = red; dst[x * 3 + 1] = green; dst[x * 3 + 2] = blue;
					} else if (image_->output_format == 7) {
						dst[x * 4] = blue; dst[x * 4 + 1] = green;
						dst[x * 4 + 2] = red; dst[x * 4 + 3] = alpha;
					} else if (image_->output_format == 2) {
						dst[x * 4] = alpha; dst[x * 4 + 1] = red;
						dst[x * 4 + 2] = green; dst[x * 4 + 3] = blue;
					} else {
						std::memcpy(dst + x * 4, src + x * 4, 4);
					}
				}
				}
				image_->next_row += tile_height;
				tile_width = tile_height ? image_->width : 0;
				state = tile_height ? 3 : 4; // TILE_READY or COMPLETE
				bytes_written = width * tile_height * bpp;
				result_flags = 1 | (image_->next_row < image_->height ? 2 : 0);
			}
		}
		// As the card's WebP module, the first COMPLETE reports the whole
		// canvas in every output mode; later feeds repeat only the state.
		if (image_->codec == 4 && image_->complete) {
			state = 4;
			tile_y = tile_width = tile_height = bytes_written = result_flags = 0;
		} else if (image_->codec == 4 && state == 4) {
			image_->complete = true;
			tile_y = 0;
			tile_width = image_->width;
			tile_height = image_->height;
			bytes_written = image_->width * image_->height *
				(image_->output_format == 8 ? 3 : 4);
		}
		put32(reply, image_->session);
		put32(reply + 4, state);
		put32(reply + 8, image_->width);
		put32(reply + 12, image_->height);
		put32(reply + 16, image_->output_format);
		put32(reply + 24, tile_y);
		put32(reply + 28, tile_width);
		put32(reply + 32, tile_height);
		put32(reply + 36, source_length);
		put32(reply + 40, bytes_written);
		put32(reply + 44, result_flags);
		*reply_length = 48;
		return ok;
	}
	if (opcode == 0x0406) {
		if (request_length < 48)
			return bad_request;
		if (!image_ || be32(request) != image_->session)
			return bad_handle;
		if (be32(request + 4))
			return bad_request;
		image_.reset();
		return ok;
	}
	if (opcode >= 0x0408 && opcode <= 0x040b) {
#ifndef AMIBERRY_WITH_WEBP
		return unsupported;
#else
		if (request_length < 48)
			return bad_request;
		const uint32_t session = be32(request), token = be32(request + 4);
		const uint32_t flags = be32(request + 8);
		if ((opcode == 0x0408 || opcode == 0x040b) ? token != 0 : token == 0)
			return bad_request;
		if (!image_ || image_->session != session)
			return bad_handle;
		if (!image_->animation)
			return bad_request;
		const auto result = [&](uint32_t state, uint32_t result_flags,
			uint32_t duration, uint32_t result_token) {
			put32(reply, image_->session); put32(reply + 4, state);
			put32(reply + 8, image_->width); put32(reply + 12, image_->height);
			put32(reply + 16, image_->animation_frame_index ?
				image_->animation_frame_index - 1 : 0);
			put32(reply + 20, duration); put32(reply + 24, image_->animation_loop_index);
			put32(reply + 28, image_->animation_loop_count); put32(reply + 32, result_token);
			put32(reply + 36, 9); put32(reply + 40, result_flags);
			*reply_length = 48;
		};
		if (opcode == 0x0408) {
			if (flags || image_->animation_token || (!image_->animation_ended && !image_->input_eof))
				return bad_request;
			if (image_->animation_ended) {
				result(7, 8, 0, 0);
				return ok;
			}
			if (!image_->webp->animation_has_more()) {
				if (image_->animation_loop_count &&
				    image_->animation_loop_index + 1 >= image_->animation_loop_count) {
					image_->animation_ended = true;
					result(7, 8, 0, 0);
					return ok;
				}
				if (image_->webp->reset_animation() != WebpInputResult::ok)
					return io_error;
				++image_->animation_loop_index;
				image_->animation_frame_index = 0;
				image_->animation_previous_timestamp = 0;
			}
			const uint8_t *rgba = nullptr;
			uint32_t timestamp = 0;
			if (image_->webp->next_animation(rgba, timestamp) != WebpInputResult::ok)
				return io_error;
			auto *dst = surface_pixels(image_->dst_surface);
			if (!dst || surface_format(image_->dst_surface) != 9 ||
			    surface_pitch(image_->dst_surface) < ((image_->width + 1) / 2) * 4)
				return bad_request;
			rgba_to_yuv422cgx(rgba, image_->width, image_->height, dst,
				surface_pitch(image_->dst_surface));
			const uint32_t duration = timestamp >= image_->animation_previous_timestamp ?
				timestamp - image_->animation_previous_timestamp : 0;
			image_->animation_previous_timestamp = timestamp;
			if (++image_->animation_token_sequence == 0)
				++image_->animation_token_sequence;
			image_->animation_token = image_->animation_token_sequence;
			const bool last = !image_->webp->animation_has_more() &&
				image_->animation_loop_count &&
				image_->animation_loop_index + 1 >= image_->animation_loop_count;
			++image_->animation_frame_index;
			result(6, 1 | (last ? 2u : 0u), duration, image_->animation_token);
			return ok;
		}
		if (opcode == 0x0409) {
			if (flags || token != image_->animation_token || image_->animation_presented)
				return bad_request;
			image_->animation_presented = true;
			if (overlay_.active && overlay_.variant == 0) {
				const uint32_t width = std::min(image_->width, overlay_.width);
				const uint32_t rows = std::min(image_->height, overlay_.height);
				const uint32_t bytes = std::min({((width + 1) / 2) * 4,
					surface_pitch(image_->dst_surface), overlay_.pitch});
				const auto *src = surface_pixels(image_->dst_surface);
				for (uint32_t y = 0; y < rows; ++y)
					std::memcpy(memory_at(overlay_.offset + static_cast<size_t>(y) *
						overlay_.pitch), src + static_cast<size_t>(y) *
						surface_pitch(image_->dst_surface), bytes);
			}
			result(6, 4, 0, token);
			return ok;
		}
		if (opcode == 0x040a) {
			if (flags || token != image_->animation_token || !image_->animation_presented)
				return bad_request;
			image_->animation_token = 0;
			image_->animation_presented = false;
			if (!image_->webp->animation_has_more() && image_->animation_loop_count &&
			    image_->animation_loop_index + 1 >= image_->animation_loop_count)
				image_->animation_ended = true;
			result(image_->animation_ended ? 7 : 6, image_->animation_ended ? 8 : 0, 0, 0);
			return ok;
		}
		if (flags || image_->animation_token || (!image_->animation_ended && !image_->input_eof))
			return bad_request;
		if (image_->webp->reset_animation() != WebpInputResult::ok)
			return io_error;
		image_->animation_loop_index = 0;
		image_->animation_frame_index = 0;
		image_->animation_previous_timestamp = 0;
		image_->animation_ended = false;
		result(6, 0, 0, 0);
		return ok;
#endif
	}
	if (opcode == 0x0400) {
		// SCALE_IMAGE: SCALE_IMAGE_CLIPPED's scaler with no clip (the
		// destination rectangle is the clip), as the card's
		// handle_scale_image(); it ignores flags.
		if (request_length < 48)
			return bad_request;
		const uint32_t dx = be32(request + 24), dy = be32(request + 28);
		const uint32_t dw = be32(request + 32), dh = be32(request + 36);
		return scale_surface(be32(request), be32(request + 4),
			be32(request + 8), be32(request + 12), be32(request + 16),
			be32(request + 20), dx, dy, dw, dh, dx, dy, dw, dh,
			be32(request + 40), 0);
	}
	if (opcode == 0x0401 || opcode == 0x0402) {
		if (request_length < 40)
			return bad_request;
		return decode_still_to_surface(opcode == 0x0402, request, reply,
			reply_length);
	}
	if (opcode == 0x0403)
		return unsupported; // DECODE_GIF
	if (opcode == 0x0407) {
		if (request_length < 40)
			return bad_request;
		return scale_surface(be32(request), be32(request + 4),
			be16(request + 8), be16(request + 10), be16(request + 12),
			be16(request + 14), be16(request + 16), be16(request + 18),
			be16(request + 20), be16(request + 22), be16(request + 24),
			be16(request + 26), be16(request + 28), be16(request + 30),
			be32(request + 32), be32(request + 36));
	}
	if (opcode == 0x0500)
		return decode_mp3(request, request_length, reply, reply_length);
#if defined(ZZ9000_SDK_AUDIO) || defined(AMIBERRY_WITH_FFMPEG)
#ifdef ZZ9000_SDK_AUDIO
	if (opcode == 0x0503) {
		if (request_length < 40)
			return bad_request;
		const auto *mp3 = find_buffer(be32(request));
		const auto *pcm = find_buffer(be32(request + 8));
		if (!mp3 || !pcm || mp3 == pcm)
			return bad_handle;
		const uint32_t mp3_capacity = be32(request + 4);
		const uint32_t pcm_capacity = be32(request + 12);
		if (!mp3_capacity || mp3_capacity > mp3->length || pcm_capacity < 8192 ||
		    pcm_capacity > pcm->length || (pcm_capacity & 3) ||
		    be32(request + 28) >= pcm_capacity || be32(request + 32) >= pcm_capacity)
			return bad_request;
		const uint32_t output_hz = be32(request + 16);
		const uint32_t output_channels = be32(request + 20);
		if (output_channels > 2 || be32(request + 36) ||
		    (be32(request + 24) != pcm_s16le &&
		     be32(request + 24) != pcm_s16be))
			return unsupported;
		// The card keeps four stream slots and answers NO_MEMORY when they
		// are all taken (sdk_mailbox.c:4950); it never answers BUSY here.
		auto slot = std::find_if(audios_.begin(), audios_.end(),
			[](const std::unique_ptr<Audio> &audio) { return !audio; });
		if (slot == audios_.end())
			return no_memory;
		HostNearestRounding host_rounding;
		static const bool mpg123_ready = mpg123_init() == MPG123_OK;
		if (!mpg123_ready)
			return io_error;
		int decoder_error = MPG123_OK;
		auto *decoder = mpg123_new(nullptr, &decoder_error);
		if (!decoder)
			return no_memory;
		const uint32_t sample_format = be32(request + 24);
		// minimp3 on the card scans any amount of junk for a frame header
		// and never reports it; let mpg123 resync without a limit and keep
		// its diagnostics off the host's stderr.
		bool configured = mpg123_format_none(decoder) == MPG123_OK &&
			mpg123_param(decoder, MPG123_RESYNC_LIMIT, -1, 0.0) == MPG123_OK &&
			mpg123_param(decoder, MPG123_ADD_FLAGS, MPG123_QUIET, 0.0) == MPG123_OK;
		// Keep the legacy MHI format with neither reduction field set.
		// RC1 requests must operate on the source rate and channel count.
		if (sample_format == pcm_s16le && !output_hz && !output_channels) {
			configured = configured &&
				mpg123_param(decoder, MPG123_FORCE_RATE, 48000, 0.0) == MPG123_OK &&
				mpg123_format(decoder, 48000, MPG123_STEREO,
				              MPG123_ENC_SIGNED_16) == MPG123_OK;
		} else {
			for (const long rate : {8000L, 11025L, 12000L, 16000L, 22050L,
			                       24000L, 32000L, 44100L, 48000L})
				configured = configured &&
					mpg123_format(decoder, rate, MPG123_MONO | MPG123_STEREO,
					              MPG123_ENC_SIGNED_16) == MPG123_OK;
		}
		configured = configured && mpg123_open_feed(decoder) == MPG123_OK;
		if (!configured) {
			mpg123_delete(decoder);
			return io_error;
		}
		*slot = std::make_unique<Audio>();
		(*slot)->session = next_audio_session_++;
		(*slot)->owner = client_id_;
		if (next_audio_session_ == 0)
			next_audio_session_ = 1;
		(*slot)->mp3_capacity = mp3_capacity;
		(*slot)->pcm_capacity = pcm_capacity;
		(*slot)->sample_format = sample_format;
		(*slot)->low_water_bytes = be32(request + 28);
		(*slot)->high_water_bytes = be32(request + 32);
		if (output_hz || output_channels)
			(*slot)->reduction = std::make_unique<AudioReduction>(output_hz, output_channels);
		(*slot)->pcm_ring = pcm->card_only ? pcm->card_only->data() :
			memory_at(pcm->board_offset);
		(*slot)->pcm_ring_owned = pcm->card_only;
		(*slot)->decoder = decoder;
		audio_result(**slot, reply, reply_length);
		return ok;
	}
#endif
	if (opcode == 0x0516) {
		if (request_length < 48)
			return bad_request;
		const uint32_t codec = be32(request);
		if (!codec || codec > 3)
			return bad_request;
		if (codec == 1) {
			uint8_t legacy[48] = {};
			std::memcpy(legacy, request + 4, 36);
			return dispatch(0x0503, legacy, 40, reply, reply_length);
		}
#ifndef AMIBERRY_WITH_FFMPEG
		return unsupported;
#else
		const auto *input = find_buffer(be32(request + 4));
		const auto *pcm = find_buffer(be32(request + 12));
		if (!input || !pcm || input == pcm)
			return bad_handle;
		const uint32_t input_capacity = be32(request + 8);
		const uint32_t pcm_capacity = be32(request + 16);
		const uint32_t format = be32(request + 28);
		const uint32_t output_hz = be32(request + 20);
		const uint32_t output_channels = be32(request + 24);
		if (be32(request + 40))
			return unsupported;
		if ((codec == 2 && format != pcm_s16le && format != pcm_s16be &&
		     format != pcm_s32be) ||
		    (codec == 3 && format != pcm_s16le && format != pcm_s16be)) {
			if (format == 3 || format == 4)
				return unsupported;
			return bad_request;
		}
		if ((output_hz || output_channels) &&
		    (format == pcm_s32be || output_channels > 2))
			return unsupported;
		if (!input_capacity || input_capacity > input->length || pcm_capacity < 8192 ||
		    pcm_capacity > pcm->length || (pcm_capacity & 1) ||
		    be32(request + 32) >= pcm_capacity || be32(request + 36) >= pcm_capacity)
			return bad_request;
		// Four slots, as the card's open_audio_stream has; a full table
		// answers NO_MEMORY, never BUSY.
		auto slot = std::find_if(audios_.begin(), audios_.end(),
			[](const std::unique_ptr<Audio> &audio) { return !audio; });
		if (slot == audios_.end())
			return no_memory;
		*slot = std::make_unique<Audio>();
		(*slot)->session = next_audio_session_++;
		(*slot)->owner = client_id_;
		if (next_audio_session_ == 0)
			next_audio_session_ = 1;
		(*slot)->codec = codec;
		(*slot)->mp3_capacity = input_capacity;
		(*slot)->pcm_capacity = pcm_capacity;
		(*slot)->sample_format = format;
		(*slot)->low_water_bytes = be32(request + 32);
		(*slot)->high_water_bytes = be32(request + 36);
		if (output_hz || output_channels)
			(*slot)->reduction = std::make_unique<AudioReduction>(output_hz, output_channels);
		(*slot)->pcm_ring = pcm->card_only ? pcm->card_only->data() :
			memory_at(pcm->board_offset);
		(*slot)->pcm_ring_owned = pcm->card_only;
		(*slot)->codec_decoder = std::make_unique<AudioCodecDecoder>(codec, format,
			(*slot)->pcm_capacity, input_capacity);
		audio_result(**slot, reply, reply_length);
		return ok;
#endif
	}
	if (opcode >= 0x0504 && opcode <= 0x0508) {
		const uint16_t needed = opcode == 0x0504 ? 20 :
			                         opcode == 0x0505 ? 12 : 8;
		if (request_length < needed)
			return bad_request;
		auto *audio = find_audio(be32(request));
		if (!audio)
			return bad_handle;
		if (opcode == 0x0504) {
			const uint32_t length = be32(request + 12);
			const uint32_t flags = be32(request + 16);
			if ((flags & ~3u) || flags == 3 || ((flags & 2) && length))
				return bad_request;
			if (audio->faulted)
				return audio->fault_status;
			if (length) {
				const auto *source = find_buffer(be32(request + 4));
				const uint32_t offset = be32(request + 8);
				if (!source || offset > source->length || length > source->length - offset)
					return bad_handle;
				// The card refuses a feed only when its input ring has no
				// room; it then answers OK with BACKPRESSURE, never an
				// error (audio_stream_feed_compute).
				const uint32_t retained = audio->codec_decoder ?
					static_cast<uint32_t>(audio->codec_decoder->input_size()) :
					audio->bytes_fed - audio->bytes_consumed;
				if (length > audio->mp3_capacity -
				    std::min(retained, audio->mp3_capacity)) {
					audio->backpressure = true;
					audio_result(*audio, reply, reply_length);
					return ok;
				}
				audio->backpressure = false;
				audio->drain = false;
				if (audio->codec_decoder)
					audio->codec_decoder->set_draining(false);
				audio->bytes_fed += length;
				if (flags & 1)
					audio->eof = true;
				decode_audio(*audio, buffer_data(source->handle) + offset, length);
			} else if (flags & 1) {
				audio->eof = true;
				decode_audio(*audio, nullptr, 0);
			}
			// EOF ends any resumable drain (sdk_mailbox.c:4042-4045).
			if (flags & 1)
				audio->drain = false;
			if (flags & 2) {
				audio->drain = true;
				// The card holds no decoded PCM back; let the decoder
				// publish what it kept for end-of-stream trimming.
				if (audio->codec_decoder)
					audio->codec_decoder->set_draining(true);
				if (audio->codec_decoder || audio->decoder_pending)
					decode_audio(*audio, nullptr, 0);
			} else if (!length && !flags && audio->decoder_pending) {
				decode_audio(*audio, nullptr, 0);
			}
			if (audio->faulted)
				return audio->fault_status;
		} else if (opcode == 0x0505) {
			const uint32_t count = be32(request + 4);
			if (be32(request + 8) || count > audio->pcm_written - audio->pcm_read)
				return bad_request;
			if (audio->faulted)
				return audio->fault_status;
			if (audio->playing)
				return bad_request;
			if (count && count % audio->frame_bytes())
				return bad_request;
			audio->pcm_read += count;
			decode_audio(*audio, nullptr, 0);
			if (audio->faulted)
				return audio->fault_status;
		} else {
			if (be32(request + 4))
				return bad_request;
			if (opcode == 0x0507) {
#ifndef ZZ9000_SDK_AUDIO
				return unsupported;
#else
				if (audio->faulted) {
					// An envelope rejection is the client's AHI fallback
					// signal; corruption stays IO_ERROR.
					if ((audio->codec == 2 || audio->codec == 3) &&
					    audio->fault_status == unsupported)
						return unsupported;
					return io_error;
				}
				// Already bound to this session: idempotent. Another
				// session holds the single playback binding: BUSY, as the
				// card's pump answers before any admission check
				// (sdk_mailbox.c:4614).
				if (audio_playing_session_ && audio_playing_session_ != audio->session)
					return busy;
				if (!audio->sample_rate)
					return bad_request;
				if (audio->sample_format != pcm_s16le)
					return unsupported;
				if (audio->codec == 2 || audio->codec == 3) {
					if (audio->channels != 1 && audio->channels != 2)
						return unsupported;
					const uint32_t r = audio->sample_rate;
					if (r != 8000 && r != 11025 && r != 12000 && r != 16000 && r != 22050 &&
					    r != 24000 && r != 32000 && r != 44100 && r != 48000 && r != 88200 && r != 96000)
						return unsupported;
				}
				if (!audio->output) {
					SDL_AudioSpec spec = {
						SDL_AUDIO_S16LE,
						static_cast<int>(audio->channels ? audio->channels : 2),
						static_cast<int>(audio->sample_rate ? audio->sample_rate : 48000)
					};
					const int selected = currprefs.soundcard;
					const bool use_default = currprefs.soundcard_default || selected < 0 ||
					    selected >= MAX_SOUND_DEVICES || !sound_devices[selected];
					const auto device = use_default ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK :
					    static_cast<SDL_AudioDeviceID>(sound_devices[selected]->id);
					audio->output = SDL_OpenAudioDeviceStream(device, &spec, nullptr, nullptr);
					if (!audio->output && !use_default)
						audio->output = SDL_OpenAudioDeviceStream(
							SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
					if (!audio->output)
						return io_error;
					// A new stream starts at unity gain; force pump_audio()
					// to apply the session's gain to it.
					audio->gain = -1.0f;
					audio->output_rate = static_cast<uint32_t>(spec.freq);
					audio->output_frame_bytes = static_cast<uint32_t>(spec.channels) * sizeof(int16_t);
					audio->paused = true; // SDL opens the device paused.
					audio->set_output_paused(playback_paused_ || sound_paused());
				}
				audio->playing = true;
				audio_playing_session_ = audio->session;
#endif
			} else if (opcode == 0x0508) {
				audio->playing = false;
				if (audio_playing_session_ == audio->session)
					audio_playing_session_ = 0;
#ifdef ZZ9000_SDK_AUDIO
				close_audio_output(*audio);
#endif
			} else {
				// CLOSE always succeeds, even for a faulted or
				// backpressured session, and a bound session stops first.
				audio_result(*audio, reply, reply_length);
				close_audio(audio);
				return ok;
			}
		}
		pump_audio();
		audio_result(*audio, reply, reply_length);
		return ok;
	}
	if (opcode == 0x0515) {
		if (request_length < 48)
			return bad_request;
		const uint32_t gain = be32(request + 4);
		if (be32(request + 8) || gain > 128)
			return bad_request;
		auto *audio = find_audio(be32(request));
		if (!audio)
			return bad_request;
		audio->stream_gain = gain;
		audio_result(*audio, reply, reply_length);
		return ok;
	}
#endif
	return unsupported;
}

uint16_t Engine::decode_still_to_surface(bool png, const uint8_t *request,
	                                     uint8_t *reply, uint16_t *reply_length)
{
	// DECODE_JPEG and DECODE_PNG, as the card's handle_decode_jpeg() and
	// handle_decode_png(): the whole picture at its own size, never scaled,
	// into the destination rectangle at (dst_x, dst_y). A dst_width or
	// dst_height of 0 runs to the surface's edge. Fitting a picture to a
	// size is a session's job (FIT). The PNG one-shot runs the session
	// decoder start to finish, so it answers as a session does: FIT is
	// UNSUPPORTED, any other unknown flag BAD_REQUEST, a picture that does
	// not parse or is cut short IO_ERROR, and one that is out of range or
	// does not fit the rectangle BAD_REQUEST. DECODE_JPEG accepts no flag
	// at all and reports a picture that does not fit as IO_ERROR.
	const auto *src = find_buffer(be32(request));
	const uint32_t dst_handle = be32(request + 12);
	auto *dst = surface_pixels(dst_handle);
	if (!src || !dst)
		return bad_handle;
	const uint32_t src_offset = be32(request + 4), src_length = be32(request + 8);
	const uint32_t dst_x = be32(request + 16), dst_y = be32(request + 20);
	const uint32_t format = be32(request + 32), flags = be32(request + 36);
	const bool supported_format =
		format == 2 || format == 3 || format == 7 || format == 8;
	if (!png && flags)
		return unsupported;
	if (format != surface_format(dst_handle) || (!png && !supported_format))
		return unsupported;
	if (!src_length || src_offset > src->length || src_length > src->length - src_offset)
		return bad_request;
	// The card's decode_bounds(): the rectangle's right and bottom edges.
	const auto bounds = [](uint32_t limit, uint32_t offset, uint32_t requested,
	                       uint32_t &edge) {
		if (offset > limit)
			return false;
		if (!requested) {
			edge = limit;
			return true;
		}
		if (requested > limit - offset)
			return false;
		edge = offset + requested;
		return true;
	};
	uint32_t right = 0, bottom = 0;
	if (!bounds(surface_width(dst_handle), dst_x, be32(request + 24), right) ||
	    !bounds(surface_height(dst_handle), dst_y, be32(request + 28), bottom))
		return bad_request;
	if (png) {
		// The session decoder's validate_begin(), after the card's
		// range and rectangle checks above.
		if (flags & ~3u)
			return bad_request;
		if (flags & 1u)
			return unsupported; // FIT: not available for PNG
		if (!supported_format)
			return unsupported;
	}
	const auto *data = buffer_data(src->handle) + src_offset;
	const bool signature = png ?
		src_length >= 8 && std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0 :
		src_length >= 2 && data[0] == 0xff && data[1] == 0xd8;
	if (!signature || src_length > static_cast<uint32_t>(std::numeric_limits<int>::max()))
		return io_error;
	if (png && src_length >= 24 && std::memcmp(data + 12, "IHDR", 4) == 0) {
		// A picture the decoder will not take (a side above 8192, or more
		// than 24 megapixels) is out of range, not corrupt. stb refuses
		// the side limit with a message stbi_info() then overwrites, so
		// the header is read here.
		const uint32_t header_width = be32(data + 16), header_height = be32(data + 20);
		if (header_width > 8192 || header_height > 8192 ||
		    static_cast<uint64_t>(header_width) * header_height > max_image_pixels)
			return bad_request;
	}
	HostNearestRounding host_rounding;
	int width = 0, height = 0, channels = 0;
	if (!stbi_info_from_memory(data, static_cast<int>(src_length), &width, &height,
	                           &channels))
		return io_error;
	if (width <= 0 || height <= 0 ||
	    static_cast<uint64_t>(width) * height > max_image_pixels)
		return png ? bad_request : io_error;
	if (static_cast<uint32_t>(width) > right - dst_x ||
	    static_cast<uint32_t>(height) > bottom - dst_y)
		return png ? bad_request : io_error;
	int decoded_width = 0, decoded_height = 0;
	auto *decoded = stbi_load_from_memory(data, static_cast<int>(src_length),
		&decoded_width, &decoded_height, &channels, 4);
	if (!decoded || decoded_width != width || decoded_height != height) {
		stbi_image_free(decoded);
		return io_error;
	}
	const uint32_t pitch = surface_pitch(dst_handle), bpp = pixel_bytes(format);
	for (uint32_t y = 0; y < static_cast<uint32_t>(height); ++y) {
		const auto *in = decoded + static_cast<size_t>(y) * width * 4;
		auto *out = dst + static_cast<size_t>(dst_y + y) * pitch +
			static_cast<size_t>(dst_x) * bpp;
		for (uint32_t x = 0; x < static_cast<uint32_t>(width); ++x, in += 4, out += bpp)
			write_pixel(out, format, in[0], in[1], in[2], png ? in[3] : 255);
	}
	stbi_image_free(decoded);
	put32(reply, static_cast<uint32_t>(width));
	put32(reply + 4, static_cast<uint32_t>(height));
	put32(reply + 8, format);
	put32(reply + 12, 0);
	put32(reply + 16, static_cast<uint32_t>(width) * height * bpp);
	// The whole SDKImageDecodeResultPayload (48 bytes, 28 reserved): the
	// SDK's reply decoder requires that length.
	*reply_length = 48;
	return ok;
}

uint16_t Engine::scale_surface(uint32_t src_handle, uint32_t dst_handle,
	                           uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh,
	                           uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
	                           uint32_t cx, uint32_t cy, uint32_t cw, uint32_t ch,
	                           uint32_t filter, uint32_t flags)
{
	auto *src = surface_pixels(src_handle);
	auto *dst = surface_pixels(dst_handle);
	if (!src || !dst)
		return bad_handle;
	// The card's sdk_surface_scale_formats_supported(): between surfaces of
	// one format, nearest for any and bilinear for the 4-byte ones; across
	// formats only BGRA8888 to RGB565 or RGB555.
	const uint32_t src_format = surface_format(src_handle);
	const uint32_t dst_format = surface_format(dst_handle);
	const bool same = src_format == dst_format;
	const uint32_t src_bpp = pixel_bytes(src_format);
	if (flags || filter > 1 || src_handle == dst_handle ||
	    (same && (!src_bpp || (filter && src_bpp != 4))) ||
	    (!same && (src_format != 7 || (dst_format != 1 && dst_format != 6))))
		return unsupported;
	if (!rect_valid(sx, sy, sw, sh, surface_width(src_handle),
	                surface_height(src_handle)) ||
	    !rect_valid(dx, dy, dw, dh, surface_width(dst_handle),
	                surface_height(dst_handle)) || !cw || !ch)
		return bad_request;
	const uint32_t x0 = std::max(dx, cx), y0 = std::max(dy, cy);
	const uint32_t x1 = std::min(dx + dw, cx + cw);
	const uint32_t y1 = std::min(dy + dh, cy + ch);
	if (x0 >= x1 || y0 >= y1)
		return ok;
	const uint32_t src_pitch = surface_pitch(src_handle);
	const uint32_t dst_pitch = surface_pitch(dst_handle);
	const uint32_t dst_bpp = pixel_bytes(dst_format);
	for (uint32_t y = y0; y < y1; ++y) {
		int64_t yf = ((static_cast<int64_t>(2 * (y - dy) + 1) * sh) << 15) /
			static_cast<int64_t>(dh) - 32768;
		yf = std::clamp<int64_t>(yf, 0, static_cast<int64_t>(sh - 1) << 16);
		const uint32_t iy = sy + static_cast<uint32_t>(yf >> 16);
		const uint32_t jy = std::min(iy + 1, sy + sh - 1);
		const uint32_t wy = static_cast<uint32_t>(yf & 65535);
		for (uint32_t x = x0; x < x1; ++x) {
			int64_t xf = ((static_cast<int64_t>(2 * (x - dx) + 1) * sw) << 15) /
				static_cast<int64_t>(dw) - 32768;
			xf = std::clamp<int64_t>(xf, 0, static_cast<int64_t>(sw - 1) << 16);
			const uint32_t ix = sx + static_cast<uint32_t>(xf >> 16);
			const uint32_t jx = std::min(ix + 1, sx + sw - 1);
			const uint32_t wx = static_cast<uint32_t>(xf & 65535);
			const auto *p00 = src + static_cast<size_t>(iy) * src_pitch + ix * src_bpp;
			const auto *p10 = src + static_cast<size_t>(iy) * src_pitch + jx * src_bpp;
			const auto *p01 = src + static_cast<size_t>(jy) * src_pitch + ix * src_bpp;
			const auto *p11 = src + static_cast<size_t>(jy) * src_pitch + jx * src_bpp;
			// Byte by byte: one format's pixels need no knowing which byte is
			// which (a bilinear one is always 4 bytes); BGRA8888 is converted.
			const uint32_t components = same ? src_bpp : 4;
			uint8_t color[4];
			for (uint32_t component = 0; component < components; ++component) {
				if (filter == 0) {
					color[component] = (wy >= 32768 ?
						(wx >= 32768 ? p11 : p01) :
						(wx >= 32768 ? p10 : p00))[component];
				} else {
					const uint32_t top = (p00[component] * (65536u - wx) +
						p10[component] * wx + 32768u) >> 16;
					const uint32_t bottom = (p01[component] * (65536u - wx) +
						p11[component] * wx + 32768u) >> 16;
					color[component] = static_cast<uint8_t>((top * (65536u - wy) +
						bottom * wy + 32768u) >> 16);
				}
			}
			auto *out = dst + static_cast<size_t>(y) * dst_pitch + x * dst_bpp;
			if (same)
				std::memcpy(out, color, dst_bpp);
			else
				write_pixel(out, dst_format, color[2], color[1], color[0], color[3]);
		}
	}
	return ok;
}

#ifdef ZZ9000_SDK_AUDIO
namespace {

// One MPEG audio frame header (layers I to III), as minimp3 accepts it.
struct Mp3Frame {
	uint32_t bytes = 0;
	uint32_t samples = 0;
	bool layer3 = false, mpeg1 = false, mono = false, crc = false;
};

bool mp3_frame_at(const uint8_t *p, size_t available, Mp3Frame &frame)
{
	if (available < 4 || p[0] != 0xff || (p[1] & 0xe0) != 0xe0)
		return false;
	const unsigned version = (p[1] >> 3) & 3, layer = (p[1] >> 1) & 3;
	const unsigned bitrate_index = p[2] >> 4, rate_index = (p[2] >> 2) & 3;
	if (version == 1 || layer == 0 || bitrate_index == 0 || bitrate_index == 15 ||
	    rate_index == 3)
		return false;
	static const uint16_t kbps[2][3][14] = {
		{{32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256},   // MPEG-2/2.5 layer I
		 {8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},       // layer II
		 {8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}},      // layer III
		{{32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
		 {32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
		 {32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}}};
	static const uint32_t hz[3] = {44100, 48000, 32000};
	const bool mpeg1 = version == 3;
	const unsigned layer_index = 3 - layer; // 0 = layer I
	uint32_t rate = hz[rate_index] >> (mpeg1 ? 0 : (version == 2 ? 1 : 2));
	const uint32_t bitrate = kbps[mpeg1 ? 1 : 0][layer_index][bitrate_index - 1] * 1000u;
	const uint32_t padding = (p[2] >> 1) & 1;
	frame.layer3 = layer_index == 2;
	frame.mpeg1 = mpeg1;
	frame.mono = (p[3] >> 6) == 3;
	frame.crc = (p[1] & 1) == 0;
	if (layer_index == 0) {
		frame.bytes = (12 * bitrate / rate + padding) * 4;
		frame.samples = 384;
	} else if (layer_index == 1) {
		frame.bytes = 144 * bitrate / rate + padding;
		frame.samples = 1152;
	} else {
		frame.samples = mpeg1 ? 1152 : 576;
		frame.bytes = (mpeg1 ? 144 : 72) * bitrate / rate + padding;
	}
	return frame.bytes >= 4 && frame.bytes <= available;
}

// A frame the decoder would sync on: its header is valid, it fits, and what
// follows is another valid header or the end of the audio.
bool mp3_sync_at(const uint8_t *data, size_t pos, size_t end)
{
	Mp3Frame frame;
	if (!mp3_frame_at(data + pos, end - pos, frame))
		return false;
	const size_t next = pos + frame.bytes;
	Mp3Frame following;
	return next == end || mp3_frame_at(data + next, end - next, following);
}

// The card's mp3_expect_end_ok() for a stream the decoder has run to its
// end: false when the last frame is cut off, bytes follow the last frame
// that are not a recognised tag, or the Xing or Info header declares another
// number of frames than the stream holds. An ID3v2 tag in front and an
// ID3v1 (with TAG+) or APEv2 tag (with or without header) behind are not a
// fault; a Lyrics3 tag is not recognised. A damaged frame in the middle is
// skipped, not reported.
bool mp3_ends_cleanly(const uint8_t *data, size_t size)
{
	size_t begin = 0, end = size;
	if (size >= 10 && std::memcmp(data, "ID3", 3) == 0 && data[3] != 0xff &&
	    data[4] != 0xff && !((data[6] | data[7] | data[8] | data[9]) & 0x80)) {
		const size_t tag = 10 + ((static_cast<size_t>(data[6]) << 21) |
			(static_cast<size_t>(data[7]) << 14) | (static_cast<size_t>(data[8]) << 7) |
			data[9]) + ((data[5] & 0x10) ? 10 : 0);
		if (tag <= size)
			begin = tag;
	}
	if (end - begin >= 128 && std::memcmp(data + end - 128, "TAG", 3) == 0) {
		end -= 128;
		if (end - begin >= 227 && std::memcmp(data + end - 227, "TAG+", 4) == 0)
			end -= 227;
	}
	if (end - begin >= 32 && std::memcmp(data + end - 32, "APETAGEX", 8) == 0) {
		const uint8_t *footer = data + end - 32;
		const size_t tag = static_cast<size_t>(footer[12]) | (static_cast<size_t>(footer[13]) << 8) |
			(static_cast<size_t>(footer[14]) << 16) | (static_cast<size_t>(footer[15]) << 24);
		const bool header = (footer[23] & 0x80) != 0;
		const size_t total = tag + (header ? 32 : 0);
		if (tag >= 32 && total <= end - begin)
			end -= total;
	}
	size_t pos = begin;
	while (pos < end && !mp3_sync_at(data, pos, end))
		++pos;
	if (pos >= end)
		return false; // no frame at all
	uint32_t frames = 0, declared = 0;
	bool has_count = false;
	bool first = true;
	while (pos < end) {
		Mp3Frame frame;
		if (mp3_sync_at(data, pos, end) && mp3_frame_at(data + pos, end - pos, frame)) {
			if (first && frame.layer3) {
				// Xing or Info after the side information.
				const size_t side = frame.mpeg1 ? (frame.mono ? 17 : 32) : (frame.mono ? 9 : 17);
				const size_t at = pos + 4 + (frame.crc ? 2 : 0) + side;
				if (at + 12 <= end &&
				    (std::memcmp(data + at, "Xing", 4) == 0 ||
				     std::memcmp(data + at, "Info", 4) == 0) && (data[at + 7] & 1)) {
					has_count = true;
					declared = (static_cast<uint32_t>(data[at + 8]) << 24) |
						(static_cast<uint32_t>(data[at + 9]) << 16) |
						(static_cast<uint32_t>(data[at + 10]) << 8) | data[at + 11];
					first = false;
					pos += frame.bytes; // the header frame carries no audio
					continue;
				}
			}
			first = false;
			++frames;
			pos += frame.bytes;
			continue;
		}
		// Skip damaged bytes up to the next frame; none left means a cut-off
		// last frame or trailing bytes.
		size_t next = pos + 1;
		while (next < end && !mp3_sync_at(data, next, end))
			++next;
		if (next >= end)
			return false;
		pos = next;
	}
	return !has_count || frames == declared;
}

} // namespace
#endif

uint16_t Engine::decode_mp3(const uint8_t *request, uint16_t request_length,
	uint8_t *reply, uint16_t *reply_length)
{
#ifndef ZZ9000_SDK_AUDIO
	(void)request;
	(void)request_length;
	(void)reply;
	(void)reply_length;
	return unsupported;
#else
	// handle_decode_mp3() then mp3_decode_compute(). EXPECT_END fails a
	// stream that does not end cleanly with BAD_REQUEST (firmware PR 305,
	// mp3_expect_end_ok()), unless the output filled first: then the caller
	// asked for a partial decode.
	if (request_length < 48)
		return bad_request;
	auto *src = find_buffer(be32(request));
	auto *dst = find_buffer(be32(request + 12));
	if (!src || !dst)
		return bad_handle;
	const uint32_t src_offset = be32(request + 4);
	const uint32_t src_length = be32(request + 8);
	const uint32_t dst_offset = be32(request + 16);
	const uint32_t dst_capacity = be32(request + 20);
	const uint32_t output_hz = be32(request + 24);
	const uint32_t output_channels = be32(request + 28);
	const uint32_t output_format = be32(request + 32);
	const uint32_t flags = be32(request + 36);
	constexpr uint32_t mp3_one_shot_max_input = 16u << 20; // SDK_MP3_ONE_SHOT_MAX_INPUT
	if (src_offset > src->length || src_length > src->length - src_offset ||
	    dst_offset > dst->length || dst_capacity > dst->length - dst_offset ||
	    src_length == 0 || src_length > mp3_one_shot_max_input ||
	    dst_capacity < 2)
		return bad_request;
	if (flags & ~1u)
		return bad_request;
	if (output_format != pcm_s16le && output_format != pcm_s16be)
		return unsupported;

	HostNearestRounding host_rounding;
	static const bool mpg123_ready = mpg123_init() == MPG123_OK;
	if (!mpg123_ready)
		return io_error;
	int decoder_error = MPG123_OK;
	mpg123_handle *decoder = mpg123_new(nullptr, &decoder_error);
	if (!decoder)
		return no_memory;
	struct DeleteDecoder {
		mpg123_handle *handle;
		~DeleteDecoder() { if (handle) mpg123_delete(handle); }
	} delete_decoder{decoder};
	// No MPG123_FORCE_RATE and no channel force. The stream path forces
	// 48000 for S16LE playback; this one-shot path must not resample.
	// A nonzero requested rate or channel count that differs from the
	// stream is UNSUPPORTED, as mp3_decode_compute() does.
	bool configured = mpg123_format_none(decoder) == MPG123_OK &&
		mpg123_param(decoder, MPG123_RESYNC_LIMIT, -1, 0.0) == MPG123_OK &&
		mpg123_param(decoder, MPG123_ADD_FLAGS, MPG123_QUIET, 0.0) == MPG123_OK;
	for (const long stream_rate : {8000L, 11025L, 12000L, 16000L, 22050L,
	                              24000L, 32000L, 44100L, 48000L})
		configured = configured &&
			mpg123_format(decoder, stream_rate, MPG123_MONO | MPG123_STEREO,
			              MPG123_ENC_SIGNED_16) == MPG123_OK;
	configured = configured && mpg123_open_feed(decoder) == MPG123_OK;
	if (!configured)
		return io_error;
	if (mpg123_feed(decoder, buffer_data(src->handle) + src_offset,
	                src_length) != MPG123_OK)
		return bad_request;

	// decode_mp3_samples() fills the destination until it is full or the
	// input ends. mpg123 has no minimp3 offset cursor: the supplied
	// buffer is fed, and MPG123_BUFFERFILL is the unconsumed tail. A
	// truncated trailing frame can therefore be counted differently from
	// the card, which reports the whole source as consumed once the audio
	// is decoded, a trailing ID3v1 or APEv2 tag included. Output is still
	// native-rate S16.
	const uint32_t cap = dst_capacity & ~1u;
	auto *out = buffer_data(dst->handle) + dst_offset;
	uint32_t written = 0;
	long rate = 0;
	int channels = 0;
	bool accepted = false;
	uint8_t chunk[8192];
	for (;;) {
		if (written >= cap)
			break;
		size_t done = 0;
		const int rc = mpg123_decode(decoder, nullptr, 0, chunk,
			sizeof chunk, &done);
		if (rc == MPG123_NEW_FORMAT) {
			int encoding = 0;
			long next_rate = 0;
			int next_channels = 0;
			if (mpg123_getformat(decoder, &next_rate, &next_channels,
			                     &encoding) != MPG123_OK ||
			    next_rate <= 0 || (next_channels != 1 && next_channels != 2) ||
			    encoding != MPG123_ENC_SIGNED_16)
				return bad_request;
			if (!accepted) {
				if ((output_hz && output_hz != static_cast<uint32_t>(next_rate)) ||
				    (output_channels &&
				     output_channels != static_cast<uint32_t>(next_channels)))
					return unsupported;
				std::memset(out, 0, cap);
				accepted = true;
				rate = next_rate;
				channels = next_channels;
			} else if (next_rate != rate || next_channels != channels) {
				break;
			}
		}
		if (done) {
			if (!accepted)
				return bad_request;
			const uint32_t copy = std::min<uint32_t>(
				static_cast<uint32_t>(done) & ~1u, cap - written);
			if (copy) {
				std::memcpy(out + written, chunk, copy);
				written += copy;
			}
			if (written >= cap || copy < done)
				break;
		}
		if (rc == MPG123_NEED_MORE || rc == MPG123_DONE ||
		    (rc == MPG123_OK && !done))
			break;
		if (rc == MPG123_OK || rc == MPG123_NEW_FORMAT)
			continue;
		break;
	}
	if (!accepted)
		return bad_request;
	if ((flags & 1u) && written < cap &&
	    !mp3_ends_cleanly(buffer_data(src->handle) + src_offset, src_length))
		return bad_request;
	if (output_format == pcm_s16be)
		for (uint32_t i = 0; i + 1 < written; i += 2)
			std::swap(out[i], out[i + 1]);
	long fill = 0;
	double fill_real = 0.0;
	// The card reports the whole source consumed once the audio is: a
	// trailing tag or a cut-off last frame included. mpg123 holds no
	// offset cursor, so while the output filled first the unconsumed
	// tail is what it still buffers.
	uint32_t consumed = src_length;
	if (written >= cap &&
	    mpg123_getstate(decoder, MPG123_BUFFERFILL, &fill,
	                    &fill_real) == MPG123_OK &&
	    fill >= 0 && static_cast<uint64_t>(fill) <= src_length)
		consumed = src_length - static_cast<uint32_t>(fill);
	std::memset(reply, 0, 48);
	put32(reply + 0, consumed);
	put32(reply + 4, written);
	put32(reply + 8, static_cast<uint32_t>(rate));
	put32(reply + 12, static_cast<uint32_t>(channels));
	put32(reply + 16, output_format);
	put32(reply + 20, written / (2u * static_cast<uint32_t>(channels)));
	// SDK_AUDIO_DECODE_RESULT_END when the input was consumed.
	put32(reply + 24, consumed >= src_length ? 1u : 0u);
	*reply_length = 48;
	return ok;
#endif
}

void Engine::release_client(uint16_t client)
{
	// Sessions first, then what they read and write, as the card does.
	if (image_ && image_->owner == client)
		image_.reset();
	if (media_ && media_->owner == client)
		close_media();
	if (voice_ && voice_owner_ == client)
		close_voice();
	if (pcm_fabric_)
		pcm_fabric_->release_client(client);
	if (decompression_)
		decompression_->release_client(client);
	for (auto &audio : audios_)
		if (audio && audio->owner == client)
			close_audio(audio.get());
	// What another client's live session still uses (an image tile buffer
	// or destination surface, a media PCM ring: those FREE_SHARED and
	// FREE_SURFACE refuse as busy) is not freed under it: it passes to the
	// client whose session it is, and goes when that one is released. The
	// card frees it regardless; Amiberry keeps it, as its FREE_SURFACE does.
	// Never answered BUSY: zz9k.library sends CLIENT_RELEASE again on BUSY.
	// Audio stream rings are not pinned: each stream resolved its own when
	// it began, and keeps it.
	for (auto &buffer : buffers_) {
		if (!buffer.handle || buffer.owner != client)
			continue;
		if (image_ && image_->tile_handle == buffer.handle)
			buffer.owner = image_->owner;
		else if (media_ && media_->pcm_handle == buffer.handle)
			buffer.owner = media_->owner;
		else if (media_ && media_->output.buffer_handle &&
		         (media_->output.buffer_handle == buffer.handle ||
		          media_->output.palette_handle == buffer.handle))
			buffer.owner = media_->owner;
		else
			buffer = {};
	}
	for (auto &surface : surfaces_) {
		if (!surface.handle || surface.owner != client)
			continue;
		if (image_ && image_->dst_surface == surface.handle)
			surface.owner = image_->owner;
		else
			surface = {};
	}
}

bool Engine::poll()
{
	bool dirty = false;
	pump_audio();
	if (voice_ || (pcm_fabric_ && pcm_fabric_->active())) {
		const auto controls = audio_controls();
		if (voice_ && !voice_->pump(controls.device, controls.gain, controls.swap_channels, playback_paused_))
			close_voice();
		if (pcm_fabric_)
			pcm_fabric_->pump(controls.device, controls.gain, controls.swap_channels);
	}
	auto *mb = memory_at(mailbox_offset_);
	uint32_t head = be32(mb + 20);
	const uint32_t tail = be32(mb + 24);
	uint32_t completion_tail = be32(mb + 40);
	const uint32_t completion_head = be32(mb + 36);
	if (head >= ring_entries_ || tail >= ring_entries_ ||
		completion_tail >= ring_entries_ || completion_head >= ring_entries_) {
		last_status_ = bad_request;
		return false;
	}
	while (head != tail) {
		const uint32_t next_completion = (completion_tail + 1) % ring_entries_;
		if (next_completion == completion_head) {
			last_status_ = busy;
			break;
		}
		const uint8_t *request = mb + mailbox_descriptor_size + head * mailbox_entry_size;
		uint8_t *reply = mb + mailbox_descriptor_size +
			(ring_entries_ + completion_tail) * mailbox_entry_size;
		uint8_t payload[48] = {};
		uint16_t payload_length = 0;
		const uint16_t opcode = be16(request + 4);
		// The SDK tags each entry with its opener's client id (flags
		// bits 5-15, ZZ9K_ENTRY_CLIENT_ID_MASK); 0 for older libraries.
		client_id_ = static_cast<uint16_t>((be16(request + 8) & 0xffe0) >> 5);
		last_status_ = dispatch(opcode, request + 16, be16(request + 10),
			payload, &payload_length);
		const bool image_framebuffer_write = opcode == 0x0405 && image_ &&
			image_->output_mode != 3 &&
			image_->dst_surface == framebuffer_handle && payload_length >= 44 &&
			be32(payload + 4) == 4 && be32(payload + 40) != 0;
		bool surface_framebuffer_write = false;
		if (last_status_ == ok && opcode == 0x0203)
			surface_framebuffer_write = be32(request + 16) == framebuffer_handle;
		if (last_status_ == ok && opcode == 0x0204 &&
		    be32(request + 20) == framebuffer_handle)
			surface_framebuffer_write = true;
		if (last_status_ == ok && opcode == 0x0407 &&
		    be32(request + 20) == framebuffer_handle) {
			const auto *args = request + 16;
			const uint32_t dx = be16(args + 16), dy = be16(args + 18);
			const uint32_t dw = be16(args + 20), dh = be16(args + 22);
			const uint32_t cx = be16(args + 24), cy = be16(args + 26);
			const uint32_t cw = be16(args + 28), ch = be16(args + 30);
			surface_framebuffer_write =
				std::max(dx, cx) < std::min(dx + dw, cx + cw) &&
				std::max(dy, cy) < std::min(dy + dh, cy + ch);
		}
		if (last_status_ == ok && (opcode == 0x0401 || opcode == 0x0402) &&
		    be32(request + 16 + 12) == framebuffer_handle)
			surface_framebuffer_write = true;
		if (last_status_ == ok && opcode == 0x0400 &&
		    be32(request + 16 + 4) == framebuffer_handle)
			surface_framebuffer_write = true;
		const bool image_overlay_write = opcode == 0x0409 && overlay_.active;
		if (last_status_ == ok && (surface_framebuffer_write ||
		    image_framebuffer_write || image_overlay_write ||
		    ((opcode == 0x0b08 || opcode == 0x0b10) && !(media_ && media_->shared))))
			dirty = true;
		std::memset(reply, 0, mailbox_entry_size);
		std::memcpy(reply, request, 4); // request id
		put16(reply + 4, opcode);
		put16(reply + 6, last_status_);
		put16(reply + 8, be16(request + 8));
		put16(reply + 10, payload_length);
		std::memcpy(reply + 12, request + 12, 4); // cookie
		std::memcpy(reply + 16, payload, payload_length);
		head = (head + 1) % ring_entries_;
		completion_tail = next_completion;
		put32(mb + 20, head);
		put32(mb + 40, completion_tail);
	}
	return dirty;
}

} // namespace zz9000_sdk
