/*
 * ZZ9000AX SDK voice session, adapted from audio_voice_session.c in
 * zz9000-firmware v3.0.0-rc1 (be41f8ff).
 * Copyright (C) 2026 Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_VOICE_H
#define AMIBERRY_ZZ9000_SDK_VOICE_H

#include "zz9000_sdk_voice_kernels.h"

#include <array>
#include <chrono>
#include <memory>

struct SDL_AudioStream;

namespace zz9000_sdk {

class VoiceSession {
public:
	// The mailbox has already validated and pinned the shared buffers.
	VoiceSession(uint8_t *ring, uint32_t ring_records, uint8_t *status,
	             const uint8_t *staging, uint32_t staging_bytes,
	             uint32_t bank_bytes, uint32_t lead_frames,
	             uint32_t flags, uint32_t voices);
	~VoiceSession();
	VoiceSession(const VoiceSession &) = delete;
	VoiceSession &operator=(const VoiceSession &) = delete;

	bool open_output(uint32_t session_id, uint32_t device_id, bool paused);
	bool pump(uint32_t device_id, float gain, bool swap_channels, bool paused);
	bool set_paused(bool paused);
	void close();
	uint16_t reset();
	uint16_t upload(const uint32_t fields[8]);

private:
	using Clock = std::chrono::steady_clock;
	static constexpr uint32_t period_frames = 960;
	static constexpr uint32_t period_bytes = period_frames * 2 * sizeof(int16_t);
	static constexpr uint32_t staging_periods = 40;
	static_assert(24000 / period_frames <= staging_periods);
	struct Period {
		std::array<int16_t, period_frames * 2> pcm;
		Clock::time_point rendered_at;
	};
	enum State : uint16_t { closed = 0, open = 1, live = 2 };

	Clock::time_point active_now() const;
	void publish_status();
	void drain_ring(uint16_t write_cursor);
	void render_period();
	bool submit_period(bool swap_channels);
	int queued_output_bytes();
	bool update_gain(float gain);
	bool switch_output(uint32_t device_id, float gain);
	bool replay_output(SDL_AudioStream *stream, uint32_t bytes) const;

	uint8_t *const ring_;
	uint8_t *const status_;
	const uint8_t *const staging_;
	const uint32_t ring_records_;
	const uint32_t staging_bytes_;
	const uint32_t bank_bytes_;
	const uint32_t lead_frames_;
	const uint32_t output_periods_;
	const uint32_t voices_;
	std::unique_ptr<uint8_t[]> bank_;
	audio_voice_engine engine_;
	std::array<audio_voice_cmd, 4096> queue_;
	std::array<Period, staging_periods> periods_;
	uint32_t queue_head_ = 0;
	uint32_t queue_count_ = 0;
	uint16_t read_cursor_ = 0;
	uint32_t rejected_ = 0;
	uint32_t dropped_ = 0;
	uint32_t underruns_ = 0;
	uint32_t session_id_ = 0;
	uint32_t heartbeat_ = 0;
	Clock::time_point heartbeat_at_{};
	Clock::time_point last_poll_{};
	Clock::time_point pause_started_{};
	Clock::duration paused_total_{};
	uint32_t margin_us_ = UINT32_MAX;
	uint32_t poll_gap_us_ = 0;
	// Absolute period-aligned cursors; only the 32-bit wire timeline wraps.
	uint64_t produced_frames_ = 0;
	uint64_t submitted_frames_ = 0;
	uint64_t retired_frames_ = 0;
	State state_ = closed;
	std::array<uint8_t, 64> status_shadow_{};
	SDL_AudioStream *output_ = nullptr;
	uint32_t output_device_ = 0;
	uint32_t requested_device_ = 0;
	Clock::time_point output_retry_{};
	float gain_ = -1.0f;
	bool running_ = false; // Initial lead and SDL queue primed; logical device started.
	bool paused_ = false;
};

} // namespace zz9000_sdk

#endif
