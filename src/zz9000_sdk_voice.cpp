/*
 * ZZ9000AX SDK voice session, adapted from audio_voice_session.c in
 * zz9000-firmware v3.0.0-rc1 (be41f8ff).
 * Copyright (C) 2026 Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sysconfig.h"
#include "zz9000_sdk_voice.h"
#include "zz9000_sdk_internal.h"

#include <algorithm>
#include <cstring>

#if defined(AHI) && !defined(LIBRETRO)
#include <SDL3/SDL.h>
#endif

namespace zz9000_sdk {
namespace {
constexpr uint32_t ring_header_bytes = 16;
constexpr uint32_t ring_record_bytes = 16;
constexpr uint32_t upload_copy = 1;
constexpr uint32_t upload_define = 2;
constexpr uint32_t voice_features = 0x8f; // RAMP, LIMITER, CUBIC, VOICE_INTERP, CONFIG
#if defined(AHI) && !defined(LIBRETRO)
constexpr auto heartbeat_timeout = std::chrono::seconds(2);

uint32_t elapsed_us(std::chrono::steady_clock::duration elapsed)
{
	const auto us = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
	return static_cast<uint32_t>(std::min<int64_t>(us, UINT32_MAX - 1));
}

uint32_t playback_device(uint32_t device_id)
{
	return device_id ? device_id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
}

using AudioStream = std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>;

AudioStream open_playback(uint32_t &device, uint32_t current_device)
{
	const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, AUDIO_VOICE_OUT_HZ};
	auto *stream = SDL_OpenAudioDeviceStream(device, &spec, nullptr, nullptr);
	if (!stream && device != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
		device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
		if (device != current_device)
			stream = SDL_OpenAudioDeviceStream(device, &spec, nullptr, nullptr);
	}
	return AudioStream(stream, SDL_DestroyAudioStream);
}
#endif
} // namespace

VoiceSession::VoiceSession(uint8_t *ring, uint32_t ring_records, uint8_t *status,
                           const uint8_t *staging, uint32_t staging_bytes,
                           uint32_t bank_bytes, uint32_t lead_frames,
                           uint32_t flags, uint32_t voices)
	: ring_(ring), status_(status), staging_(staging), ring_records_(ring_records),
	  staging_bytes_(staging_bytes), bank_bytes_(bank_bytes), lead_frames_(lead_frames),
	  output_periods_(flags & 4 ? 2 : 6), voices_(voices),
	  bank_(std::make_unique<uint8_t[]>(bank_bytes))
{
	audio_voice_init(&engine_, bank_.get(), bank_bytes_,
		flags & 1 ? AUDIO_VOICE_CLOCK_NTSC : AUDIO_VOICE_CLOCK_PAL);
	engine_.interp = flags & 2 ? AUDIO_VOICE_INTERP_LINEAR : AUDIO_VOICE_INTERP_NEAREST;
}

VoiceSession::Clock::time_point VoiceSession::active_now() const
{
	return (paused_ ? pause_started_ : Clock::now()) - paused_total_;
}

void VoiceSession::publish_status()
{
	// CPU and SDK polling access guest memory on the same thread. The
	// RC1 layout has no sequence word; its reserved bytes stay zero.
	std::array<uint8_t, 64> block{};
	put32(block.data(), static_cast<uint32_t>(retired_frames_));
	put32(block.data() + 4, engine_.frame);
	put16(block.data() + 8, read_cursor_);
	put16(block.data() + 10, state_);
	put32(block.data() + 12, engine_.late);
	put32(block.data() + 16, engine_.rejected + rejected_);
	put32(block.data() + 20, underruns_);
	put32(block.data() + 24, dropped_);
	put32(block.data() + 28, session_id_);
	put32(block.data() + 32, margin_us_);
	put32(block.data() + 36, poll_gap_us_);
	put32(block.data() + 40, voice_features);
	if (block != status_shadow_) {
		std::memcpy(status_, block.data(), block.size());
		status_shadow_ = block;
	}
}

void VoiceSession::drain_ring(uint16_t write_cursor)
{
	const uint32_t count = static_cast<uint16_t>(write_cursor - read_cursor_);
	if (count > ring_records_) {
		// The publisher overwrote unread slots. No record in the span is safe.
		dropped_ += count;
	} else {
		for (uint32_t i = 0; i < count; ++i) {
			const uint32_t index = (read_cursor_ + i) & (ring_records_ - 1);
			const auto *record = ring_ + ring_header_bytes + index * ring_record_bytes;
			const uint8_t voice = record[4];
			const uint8_t op = record[5];
			if (op != AUDIO_VOICE_OP_MASTER && op != AUDIO_VOICE_OP_CONFIG && voice >= voices_) {
				++rejected_;
				continue;
			}
			if (queue_count_ == queue_.size()) {
				++dropped_;
				continue;
			}
			if (queue_head_ + queue_count_ == queue_.size()) {
				std::memmove(queue_.data(), queue_.data() + queue_head_,
					queue_count_ * sizeof(queue_[0]));
				queue_head_ = 0;
			}
			queue_[queue_head_ + queue_count_++] = {
				be32(record), voice, op, be16(record + 6), be32(record + 8), be32(record + 12)
			};
		}
	}
	read_cursor_ = write_cursor;
}

void VoiceSession::render_period()
{
	auto &period = periods_[(produced_frames_ / period_frames) % staging_periods];
	const auto used = static_cast<uint32_t>(audio_voice_render(&engine_, period.pcm.data(),
		period_frames, queue_.data() + queue_head_, queue_count_));
	queue_count_ -= used;
	queue_head_ = queue_count_ ? queue_head_ + used : 0;
	period.rendered_at = running_ ? active_now() : Clock::time_point{};
	produced_frames_ += period_frames;
}

uint16_t VoiceSession::upload(const uint32_t fields[8])
{
	if (state_ == closed)
		return bad_handle;
	heartbeat_at_ = active_now();
	const uint32_t flags = fields[0];
	const uint32_t staging_offset = fields[1];
	const uint32_t bank_offset = fields[2];
	const uint32_t copy_len = fields[3];
	const uint32_t sample_id = fields[4];
	const uint32_t sample_offset = fields[5];
	const uint32_t sample_len = fields[6];
	const uint32_t format = fields[7];
	if (!flags || (flags & ~(upload_copy | upload_define)))
		return bad_request;
	// Check both requested halves before changing the bank or its descriptors.
	if ((flags & upload_copy) && (staging_offset > staging_bytes_ ||
	    copy_len > staging_bytes_ - staging_offset || bank_offset > bank_bytes_ ||
	    copy_len > bank_bytes_ - bank_offset))
		return bad_request;
	if ((flags & upload_define) && (sample_id >= AUDIO_VOICE_MAX_SAMPLES ||
	    format >= AUDIO_VOICE_FMT_COUNT || sample_offset > bank_bytes_ ||
	    sample_len > bank_bytes_ - sample_offset))
		return bad_request;
	if ((flags & upload_copy) && copy_len)
		std::memcpy(bank_.get() + bank_offset, staging_ + staging_offset, copy_len);
	if ((flags & upload_define) &&
	    audio_voice_sample_set(&engine_, sample_id, sample_offset, sample_len, format) != 0)
		return bad_request;
	return ok;
}

#if defined(AHI) && !defined(LIBRETRO)
VoiceSession::~VoiceSession()
{
	if (output_)
		SDL_DestroyAudioStream(output_);
}

bool VoiceSession::open_output(uint32_t session_id, uint32_t device_id, bool paused)
{
	uint32_t device = playback_device(device_id);
	auto stream = open_playback(device, 0);
	if (!stream)
		return false;
	output_ = stream.release();
	output_device_ = device;
	requested_device_ = device_id;

	// SDL opens the device paused; leave it frozen while building the lead.
	session_id_ = session_id;
	read_cursor_ = be16(ring_);
	heartbeat_ = be32(ring_ + 4);
	paused_ = paused;
	pause_started_ = Clock::now();
	heartbeat_at_ = pause_started_;
	state_ = open;
	publish_status();
	return true;
}

bool VoiceSession::switch_output(uint32_t device_id, float gain)
{
	if (device_id == requested_device_ &&
	    (output_retry_ == Clock::time_point{} || Clock::now() < output_retry_))
		return true;
	requested_device_ = device_id;
	output_retry_ = {};
	uint32_t device = playback_device(device_id);
	if (device == output_device_)
		return true;

	output_retry_ = Clock::now() + std::chrono::seconds(1);
	auto replacement = open_playback(device, output_device_);
	if (!replacement) {
		if (device == output_device_)
			output_retry_ = {}; // The selected device failed, but the default is already open.
		return true;
	}

	// Freeze the old queue before measuring its unsent tail. The new
	// device starts paused, so only one stream can consume this data.
	const bool resume = running_ && !paused_;
	if (resume && !SDL_PauseAudioStreamDevice(output_))
		return true;
	const int bytes = SDL_GetAudioStreamQueued(output_);
	if (bytes < 0)
		return false;
	if (!SDL_SetAudioStreamGain(replacement.get(), gain) ||
	    !replay_output(replacement.get(), static_cast<uint32_t>(bytes)) ||
	    (resume && !SDL_ResumeAudioStreamDevice(replacement.get()))) {
		return !resume || SDL_ResumeAudioStreamDevice(output_);
	}
	SDL_DestroyAudioStream(output_);
	output_ = replacement.release();
	output_device_ = device;
	output_retry_ = {};
	gain_ = gain;
	return true;
}

bool VoiceSession::replay_output(SDL_AudioStream *stream, uint32_t bytes) const
{
	// SDL can take a fraction of a period. Replay that period's suffix,
	// followed by whole retained periods, without moving any cursor.
	uint64_t cursor = submitted_frames_ * (period_bytes / period_frames) - bytes;
	while (bytes) {
		const auto &period = periods_[(cursor / period_bytes) % staging_periods];
		const uint32_t offset = cursor % period_bytes;
		const uint32_t count = std::min(bytes, period_bytes - offset);
		const auto *pcm = reinterpret_cast<const uint8_t *>(period.pcm.data());
		if (!SDL_PutAudioStreamData(stream, pcm + offset, count))
			return false;
		cursor += count;
		bytes -= count;
	}
	return true;
}

bool VoiceSession::update_gain(float gain)
{
	if (gain != gain_) {
		if (!SDL_SetAudioStreamGain(output_, gain))
			return false;
		gain_ = gain;
	}
	return true;
}

int VoiceSession::queued_output_bytes()
{
	if (!running_)
		return static_cast<int>(submitted_frames_ * period_bytes / period_frames);
	const int bytes = SDL_GetAudioStreamQueued(output_);
	if (bytes >= 0) {
		// Queued bytes are unconsumed input, not a DAC clock. A period
		// cannot retire while even one of its input bytes remains queued.
		const uint32_t pending = (static_cast<uint32_t>(bytes) + period_bytes - 1) / period_bytes;
		retired_frames_ = submitted_frames_ - pending * period_frames;
	}
	return bytes;
}

bool VoiceSession::submit_period(bool swap_channels)
{
	auto &period = periods_[(submitted_frames_ / period_frames) % staging_periods];
	// Retain the submitted channel order for replay, even if the preference
	// changes before this period finishes playing.
	if (swap_channels) {
		for (uint32_t i = 0; i < period.pcm.size(); i += 2)
			std::swap(period.pcm[i], period.pcm[i + 1]);
	}
	if (!SDL_PutAudioStreamData(output_, period.pcm.data(), period_bytes))
		return false;
	if (period.rendered_at != Clock::time_point{})
		margin_us_ = std::min(margin_us_, elapsed_us(active_now() - period.rendered_at));
	submitted_frames_ += period_frames;
	return true;
}

bool VoiceSession::set_paused(bool paused)
{
	if (paused == paused_)
		return true;
	const auto now = Clock::now();
	if (paused) {
		if (running_ && !SDL_PauseAudioStreamDevice(output_))
			return false;
		pause_started_ = now;
		if (running_ && queued_output_bytes() < 0)
			return false;
	} else {
		if (running_ && !SDL_ResumeAudioStreamDevice(output_))
			return false;
		paused_total_ += now - pause_started_;
	}
	paused_ = paused;
	return true;
}

bool VoiceSession::pump(uint32_t device_id, float gain, bool swap_channels, bool paused)
{
	if ((paused && !set_paused(true)) || !switch_output(device_id, gain) ||
	    (!paused && (!update_gain(gain) || !set_paused(false))))
		return false;
	const auto now = active_now();
	if (last_poll_ != Clock::time_point{})
		poll_gap_us_ = std::max(poll_gap_us_, elapsed_us(now - last_poll_));
	last_poll_ = now;
	const uint32_t heartbeat = be32(ring_ + 4);
	if (heartbeat != heartbeat_) {
		heartbeat_ = heartbeat;
		heartbeat_at_ = now;
	} else if (now - heartbeat_at_ >= heartbeat_timeout) {
		return false;
	}
	const uint16_t write_cursor = be16(ring_);
	if (write_cursor != read_cursor_) {
		drain_ring(write_cursor);
		state_ = live;
	}
	if (state_ == live && !paused_) {
		const bool had_output = submitted_frames_ != retired_frames_;
		const int bytes = queued_output_bytes();
		if (bytes < 0)
			return false;
		// Count an observed depletion of the running host queue, not each
		// poll seeing it empty or time spent paused or intentionally flushed.
		if (running_ && had_output && bytes == 0)
			++underruns_;
		if (produced_frames_ - retired_frames_ < lead_frames_)
			render_period();
		if (submitted_frames_ < produced_frames_ &&
		    (running_ || produced_frames_ >= lead_frames_) &&
		    static_cast<uint32_t>(bytes) <= (output_periods_ - 1) * period_bytes) {
			if (!submit_period(swap_channels))
				return false;
			if (!running_ && submitted_frames_ == output_periods_ * period_frames) {
				if (!SDL_ResumeAudioStreamDevice(output_))
					return false;
				running_ = true;
			}
		}
	}
	publish_status();
	return true;
}

uint16_t VoiceSession::reset()
{
	if (state_ == closed)
		return bad_handle;
	heartbeat_at_ = active_now();
	if (!SDL_ClearAudioStream(output_))
		return io_error;

	read_cursor_ = be16(ring_);
	queue_head_ = queue_count_ = 0;
	audio_voice_silence(&engine_);
	// Skip the cleared SDL periods at the submitted frontier, as the card
	// does with its TX queue. Before playback, discard the entire prime.
	if (!running_)
		submitted_frames_ = 0;
	produced_frames_ = retired_frames_ = submitted_frames_;
	engine_.frame = static_cast<uint32_t>(produced_frames_);
	if (running_) {
		render_period();
		if (!paused_ && !submit_period(false))
			return io_error;
	}
	publish_status();
	return ok;
}

void VoiceSession::close()
{
	if (!output_)
		return;
	if (running_) {
		SDL_PauseAudioStreamDevice(output_);
		queued_output_bytes();
	}
	SDL_DestroyAudioStream(output_);
	output_ = nullptr;
	audio_voice_silence(&engine_);
	state_ = closed;
	publish_status();
}
#else
// The libretro SDL compatibility stream discards PCM. Never admit a voice session there.
VoiceSession::~VoiceSession() = default;
bool VoiceSession::open_output(uint32_t, uint32_t, bool) { return false; }
bool VoiceSession::set_paused(bool) { return true; }
bool VoiceSession::pump(uint32_t, float, bool, bool) { return false; }
uint16_t VoiceSession::reset() { return bad_handle; }
void VoiceSession::close() {}
#endif

} // namespace zz9000_sdk
