/*
 * ZZ9000AX SDK direct-ring codec timeline (zz9000-firmware v3.0.0-rc1).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "zz9000_sdk_codec_ring.h"

#if defined(AHI) && !defined(LIBRETRO) && defined(HAVE_MPG123) && defined(AMIBERRY_WITH_FFMPEG)
#include "zz9000_sdk_audio_codec.h"
#include "zz9000_sdk_internal.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <new>

namespace zz9000_sdk {
namespace {
constexpr uint32_t pcm_codec = 0;
constexpr uint32_t vorbis_codec = 3;
constexpr uint32_t stop_codec = UINT32_MAX;
constexpr uint32_t append_flag = 1;
constexpr uint32_t end_flag = 2;
constexpr uint32_t idle = 0;
constexpr uint32_t running = 1;
constexpr uint32_t drained = 2;
constexpr uint32_t error = 3;
constexpr uint32_t bad_codec = 1;
constexpr uint32_t bad_marker = 2;
constexpr uint32_t bad_format = 3;
constexpr uint32_t corrupt = 4;
constexpr uint32_t out_of_memory = 5;
constexpr uint32_t empty = 6;

constexpr uint32_t frame_bytes = 4;
constexpr uint32_t period_bytes = 3840;
constexpr uint32_t periods = 24;
constexpr uint32_t preroll_bytes = 6 * period_bytes;
constexpr uint32_t feed_frames = period_bytes / frame_bytes;
constexpr uint32_t input_limit = 512 * 1024; // A complete maximum-size FLAC frame and lookahead.
constexpr uint32_t codec_output_limit = 8192; // The decoder may overshoot by one frame.
constexpr uint32_t input_per_poll = 16 * 1024;
constexpr uint32_t periods_per_poll = 2;
constexpr unsigned steps_per_poll = 24;
constexpr SDL_AudioSpec output_format{SDL_AUDIO_S16LE, 2, 48000};

bool known_rate(uint32_t rate, bool compressed)
{
	switch (rate) {
	case 8000: case 11025: case 12000: case 16000: case 22050: case 24000:
	case 32000: case 44100: case 48000: case 88200: case 96000:
		return true;
	case 176400: case 192000:
		return compressed;
	default:
		return false;
	}
}

uint32_t decoder_error(uint16_t result)
{
	return result == unsupported ? bad_format : result == no_memory ? out_of_memory : corrupt;
}

uint32_t period_index(uint64_t cursor)
{
	return static_cast<uint32_t>(cursor / period_bytes % periods);
}

struct Track {
	CodecRing::Marker marker{};
	bool eof = false;
	uint64_t end = 0;
};
} // namespace

struct CodecRing::Impl {
	Impl(const uint8_t *ring, uint32_t capacity)
		: ring(ring), capacity(capacity), converter(nullptr, SDL_DestroyAudioStream) {}

	const uint8_t *const ring;
	const uint32_t capacity;
	uint64_t written = 0;
	uint64_t credit = 0;
	Track current;
	Track next;
	Status state{};
	uint32_t gain = 0;
	uint32_t track_error = 0;
	bool source_finished = false;
	bool had_pcm = false;
	bool done = false;
	std::unique_ptr<AudioCodecDecoder> decoder;

	std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> converter;
	uint32_t converter_rate = 0;
	bool converter_compressed = false;
	bool converter_flushed = false;
	uint32_t source_tail = 0;

	struct alignas(uint32_t) Period {
		std::array<uint8_t, period_bytes> samples;
		bool compressed;
	};
	std::array<Period, periods> pcm;
	uint64_t staged = 0;
	uint64_t retired = 0;
	uint32_t partial = 0;
	bool primed = false;

	void start(const Track &track)
	{
		current = track;
		next = {};
		state = {track.marker.serial, track.marker.codec == stop_codec ? idle : running, 0, 0, 0};
		if (track.marker.codec == pcm_codec) {
			state.rate = track.marker.param ? track.marker.param : 44100;
			state.channels = 2;
		}
		source_finished = had_pcm = done = false;
		track_error = source_tail = 0;
		decoder.reset();
	}

	void flush(uint64_t start_at)
	{
		credit = start_at;
		converter.reset();
		staged = retired = partial = 0;
		primed = false;
	}

	bool compressed() const { return current.marker.codec != pcm_codec; }
	uint64_t source_end() const { return current.eof ? current.end : written; }
	uint64_t pcm_written() const { return primed ? staged : 0; }

	bool has_period(uint64_t cursor) const
	{
		return cursor >= retired && cursor < pcm_written() && cursor % period_bytes == 0;
	}

	// At 11025 Hz the source quantum is 40 ms (441 frames). All other
	// negotiated rates have an integer number of frames in one 20 ms period.
	uint32_t source_quantum() const { return state.rate == 11025 ? 441 : state.rate / 50; }

	void finish_source(uint32_t reason)
	{
		if (!track_error)
			track_error = reason;
		source_finished = true;
	}

	void commit_period()
	{
		pcm[period_index(staged)].compressed = converter_compressed;
		staged += period_bytes;
		partial = 0;
		if (staged - retired >= preroll_bytes)
			primed = true;
	}

	void close_converter()
	{
		converter.reset();
		if (partial) {
			// SDL normally returns a whole number of periods after source
			// padding. Keep any samples already retrieved if it falls short.
			auto &samples = pcm[period_index(staged)].samples;
			std::memset(samples.data() + partial, 0, period_bytes - partial);
			commit_period();
		}
	}

	void converter_failed()
	{
		finish_source(out_of_memory);
		decoder.reset();
		source_tail = 0;
		close_converter();
	}

	void flush_converter()
	{
		if (SDL_FlushAudioStream(converter.get()))
			converter_flushed = true;
		else
			converter_failed();
	}

	bool pull_pcm()
	{
		if (!converter)
			return false;
		auto &samples = pcm[period_index(staged)].samples;
		const int bytes = SDL_GetAudioStreamData(converter.get(), samples.data() + partial,
			static_cast<int>(period_bytes - partial));
		if (bytes > 0) {
			partial += static_cast<uint32_t>(bytes);
			if (partial == period_bytes)
				commit_period();
		} else if (bytes < 0) {
			converter_failed();
		} else if (converter_flushed) {
			close_converter();
		} else {
			return false;
		}
		return true;
	}

	bool put_pcm(const uint8_t *samples, uint32_t frames)
	{
		if (converter && (converter_rate != state.rate || converter_compressed != compressed())) {
			// Finish the prior rate/gain domain before assigning new periods
			// to this one. A compatible append deliberately never flushes SDL.
			flush_converter();
			return false;
		}
		if (!converter) {
			const SDL_AudioSpec input{SDL_AUDIO_S16LE, 2, static_cast<int>(state.rate)};
			converter.reset(SDL_CreateAudioStream(&input, &output_format));
			if (!converter) {
				converter_failed();
				return false;
			}
			converter_rate = state.rate;
			converter_compressed = compressed();
			converter_flushed = false;
		}
		// Widen mono before resampling so an APPEND at the same rate can
		// keep the filter history even if the source channel count changes.
		bool copied;
		if (state.channels == 1) {
			std::array<uint8_t, feed_frames * frame_bytes> stereo;
			for (uint32_t i = 0; i < frames; ++i) {
				stereo[4 * i] = stereo[4 * i + 2] = samples[2 * i];
				stereo[4 * i + 1] = stereo[4 * i + 3] = samples[2 * i + 1];
			}
			copied = SDL_PutAudioStreamData(converter.get(), stereo.data(), static_cast<int>(frames * frame_bytes));
		} else {
			copied = SDL_PutAudioStreamData(converter.get(), samples, static_cast<int>(frames * frame_bytes));
		}
		if (!copied) {
			converter_failed();
			return false;
		}
		source_tail = (source_tail + frames) % source_quantum();
		had_pcm = true;
		return true;
	}

	bool step_raw()
	{
		if (!known_rate(state.rate, false)) {
			finish_source(bad_format);
			return true;
		}
		const uint64_t available = source_end() - credit;
		if (available < frame_bytes) {
			if (current.eof)
				finish_source(available ? corrupt : had_pcm ? 0 : empty);
			return current.eof;
		}
		const auto offset = static_cast<uint32_t>(credit % capacity);
		const auto bytes = static_cast<uint32_t>(std::min<uint64_t>({available, capacity - offset,
			feed_frames * frame_bytes}));
		const uint32_t frames = bytes / frame_bytes;
		if (frames) {
			if (put_pcm(ring + offset, frames))
				credit += frames * frame_bytes;
		} else {
			// Only a single split source frame needs copying on ring wrap.
			uint8_t wrapped[frame_bytes];
			std::memcpy(wrapped, ring + offset, bytes);
			std::memcpy(wrapped + bytes, ring, frame_bytes - bytes);
			if (put_pcm(wrapped, 1))
				credit += frame_bytes;
		}
		return true;
	}

	void pull_decoded_pcm()
	{
		const uint32_t width = state.channels * sizeof(int16_t);
		const auto frames = static_cast<uint32_t>(std::min<size_t>(decoder->pcm_size() / width, feed_frames));
		if (put_pcm(decoder->pcm_data(), frames))
			decoder->consume_pcm(frames * width);
	}

	bool step_codec(uint32_t &budget)
	{
		const uint64_t end = source_end();
		if (!decoder) {
			if (end == credit) {
				if (current.eof)
					finish_source(empty);
				return current.eof;
			}
			if (!budget)
				return false;
			try {
				decoder = std::make_unique<AudioCodecDecoder>(current.marker.codec, pcm_s16le,
					codec_output_limit, input_limit);
			} catch (const std::bad_alloc &) {
				finish_source(out_of_memory);
				return true;
			}
		}
		const auto to_copy = static_cast<uint32_t>(std::min<uint64_t>({end - credit, budget,
			input_limit - decoder->input_size()}));
		uint32_t remaining = to_copy;
		while (remaining) {
			const auto offset = static_cast<uint32_t>(credit % capacity);
			const auto count = std::min(remaining, capacity - offset);
			decoder->append(ring + offset, count);
			credit += count;
			remaining -= count;
			budget -= count;
		}
		const bool eof = current.eof && credit == end;
		const size_t before = decoder->input_size();
		if (!to_copy && !eof && before < input_limit && !decoder->has_pending())
			return false;

		const uint16_t result = decoder->decode(eof);
		state.rate = decoder->sample_rate();
		state.channels = decoder->channels();
		if (state.rate && (!known_rate(state.rate, true) || state.channels < 1 || state.channels > 2)) {
			finish_source(bad_format);
			decoder.reset();
		} else if (result != ok) {
			finish_source(decoder_error(result));
			decoder->set_draining(true);
		} else if (decoder->finished()) {
			finish_source(had_pcm || decoder->pcm_size() ? 0 : empty);
		} else if (!decoder->pcm_size() && decoder->input_size() == before) {
			if (eof || before == input_limit)
				finish_source(corrupt);
			else
				return false;
		}
		return true;
	}

	void finish_track()
	{
		decoder.reset();
		if (source_tail) {
			// End this stream on an exact period boundary so the next one
			// can continue the same SDL filter without mixing gain domains.
			static constexpr std::array<uint8_t, feed_frames * frame_bytes> silence{};
			const uint32_t frames = std::min(source_quantum() - source_tail, feed_frames);
			if (SDL_PutAudioStreamData(converter.get(), silence.data(), static_cast<int>(frames * frame_bytes)))
				source_tail = (source_tail + frames) % source_quantum();
			else
				converter_failed();
			return;
		}
		if (next.marker.serial) {
			if (!track_error) {
				const auto appended = next;
				credit = appended.marker.start;
				start(appended);
				primed = true;
				return;
			}
			// A failed predecessor belongs to the pending serial the guest
			// is waiting on, but its already decoded tail remains playable.
			current = next;
			state.serial = next.marker.serial;
			next = {};
		}
		if (converter) {
			flush_converter();
			return;
		}
		done = primed = true;
	}

	void poll(uint64_t pcm_retired)
	{
		retired = std::max(retired, std::min(pcm_retired, pcm_written()) / period_bytes * period_bytes);
		if (state.state != running)
			return;
		if (!done) {
			HostNearestRounding host_rounding;
			const uint64_t limit = staged + periods_per_poll * period_bytes;
			uint32_t budget = input_per_poll;
			for (unsigned step = 0; step < steps_per_poll && !done && staged < limit &&
			     staged - retired < periods * period_bytes; ++step) {
				if (pull_pcm())
					continue;
				if (decoder && decoder->pcm_size()) {
					pull_decoded_pcm();
				} else if (source_finished) {
					finish_track();
				} else if (!compressed()) {
					if (!step_raw())
						break;
				} else if (!step_codec(budget)) {
					break;
				}
			}
		}
		if (done && retired == staged) {
			state.state = track_error ? error : drained;
			state.error = track_error;
		}
	}

	Update publish(uint64_t write, const Marker &marker)
	{
		const bool changed = marker.serial && marker.serial != current.marker.serial &&
			marker.serial != next.marker.serial;
		const bool append = (marker.flags & append_flag) != 0;
		const bool start_valid = marker.start >= credit && marker.start <= write;
		const uint64_t base = changed && !append && start_valid ? marker.start : credit;
		if (write < written || write < base || write - base > capacity)
			return Update::fault_cursor;
		written = write;
		gain = marker.gain;
		const bool eof = (marker.flags & end_flag) != 0;
		if (!changed) {
			if (marker.serial && eof) {
				auto &track = marker.serial == next.marker.serial ? next : current;
				if (!track.eof) {
					track.eof = true;
					track.end = write;
				}
			}
			return Update::accepted;
		}
		const Track track{marker, eof, write};
		uint32_t malformed = 0;
		if (marker.codec > vorbis_codec && marker.codec != stop_codec)
			malformed = bad_codec;
		else if (!start_valid || (marker.flags & ~(append_flag | end_flag)) ||
		         (marker.codec != pcm_codec && marker.param) ||
		         (append && (next.marker.serial || (current.eof && state.state != idle && marker.start != current.end))))
			malformed = bad_marker;

		if (!malformed && append && marker.codec != stop_codec) {
			if (state.state == running && !done) {
				next = track;
				current.eof = true;
				current.end = marker.start;
				return Update::accepted;
			}
			if (track_error) {
				current = track;
				state.serial = marker.serial;
				return Update::accepted;
			}
			if (done) {
				credit = marker.start;
				start(track);
				return Update::accepted;
			}
		}
		flush(malformed ? write : marker.start);
		start(track);
		if (malformed)
			state = {marker.serial, error, malformed, 0, 0};
		return Update::flush;
	}
};

CodecRing::CodecRing(const uint8_t *ring, uint32_t capacity) : impl_(std::make_unique<Impl>(ring, capacity)) {}
CodecRing::~CodecRing() = default;

CodecRing::Update CodecRing::publish(uint64_t written, const Marker &marker) { return impl_->publish(written, marker); }
void CodecRing::poll(uint64_t pcm_retired) { impl_->poll(pcm_retired); }
uint64_t CodecRing::input_credit() const { return impl_->credit; }
uint64_t CodecRing::pcm_written() const { return impl_->pcm_written(); }
CodecRing::Status CodecRing::status() const { return impl_->state; }

const uint8_t *CodecRing::period(uint64_t cursor) const
{
	return impl_->has_period(cursor) ? impl_->pcm[period_index(cursor)].samples.data() : nullptr;
}

float CodecRing::period_scale(uint64_t cursor) const
{
	return impl_->has_period(cursor) && impl_->pcm[period_index(cursor)].compressed && impl_->gain < 32767
		? static_cast<float>(impl_->gain) / 32768.0f : 1.0f;
}

} // namespace zz9000_sdk
#else
namespace zz9000_sdk {

// The mailbox rejects codec acquisition on these builds; no SDL or decoder
// dependency escapes the feature guard.
struct CodecRing::Impl {};
CodecRing::CodecRing(const uint8_t *, uint32_t) {}
CodecRing::~CodecRing() = default;
CodecRing::Update CodecRing::publish(uint64_t, const Marker &) { return Update::accepted; }
void CodecRing::poll(uint64_t) {}
uint64_t CodecRing::input_credit() const { return 0; }
uint64_t CodecRing::pcm_written() const { return 0; }
CodecRing::Status CodecRing::status() const { return {}; }
const uint8_t *CodecRing::period(uint64_t) const { return nullptr; }
float CodecRing::period_scale(uint64_t) const { return 1.0f; }

} // namespace zz9000_sdk
#endif
