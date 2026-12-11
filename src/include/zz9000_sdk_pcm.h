/*
 * ZZ9000AX SDK direct-ring PCM leases.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_PCM_H
#define AMIBERRY_ZZ9000_SDK_PCM_H

#include <array>
#include <cstdint>
#include <memory>

#include "zz9000_sdk_codec_ring.h"

struct SDL_AudioStream;

namespace zz9000_sdk {

// SDK_AUDIO_DIRECT_RING_Z2_CONTROL_ADDRESS for the 4 MiB aperture.
constexpr uint32_t z2_pcm_control_offset = 0x003e4000;
// SDK_AUDIO_DIRECT_RING_Z3_CONTROL1_ADDRESS (ARM 0x081c0000).
constexpr uint32_t z3_pcm_control_offset = 0x07fd0000;

class PcmFabric {
public:
	// reserved points to slot 1's control block for the selected bus.
	PcmFabric(uint8_t *reserved, bool zorro2);
	~PcmFabric();
	PcmFabric(const PcmFabric &) = delete;
	PcmFabric &operator=(const PcmFabric &) = delete;

	void reset();
	bool active() const;
	uint16_t dispatch(uint16_t opcode, const uint8_t *request, uint16_t length,
	                  uint8_t *reply, uint16_t *reply_length, uint16_t owner,
	                  bool legacy_playback);
	void release_client(uint16_t owner);
	void pump(uint32_t device, float gain, bool swap_channels);
	void set_paused(bool paused);

private:
	struct Layout {
		uint32_t control_offset;
		uint32_t ring_bytes;
		uint32_t slot_count;
		uint32_t result_flags;
	};

	// A Z3 grant holds at most 96 source periods (8 kHz, stereo S16).
	static constexpr unsigned max_lead_periods = 96;
	struct Period {
		uint64_t retire_at;
		bool delivered;
	};
	struct Slot {
		uint8_t *control = nullptr;
		bool line_valid = false;
		uint32_t generation = 0;
		uint32_t state = 0;
		uint16_t owner = 0;
		uint32_t rate = 0;
		uint32_t period_bytes = 0;
		uint32_t gain = 0;
		bool big_endian = false;
		bool idle_paused = false;
		bool paused = false;
		uint64_t paused_at = 0;
		uint32_t heartbeat = 0;
		uint64_t heartbeat_at = 0;
		uint32_t revoked_age_ms = 0;
		uint32_t marker = 0;
		uint32_t producer_sequence = 1; // No stable (even) publication seen yet.
		uint32_t firmware_sequence = 0;
		uint64_t write = 0;
		uint64_t credit = 0;
		uint64_t submitted = 0;
		uint64_t metered = 0;
		uint64_t timeline_end = 0;
		uint64_t next_service = 0;
		std::array<Period, max_lead_periods> periods{};
		unsigned lead_limit = 4;
		unsigned first_period = 0;
		uint32_t underruns = 0;
		uint32_t peak = 0;
		uint32_t clips = 0;
		bool peak_reset = false;
		bool clip_open = false;
		SDL_AudioStream *output = nullptr;
		uint32_t requested_device = 0;
		uint64_t output_retry_at = 0;
		uint64_t output_buffer_us = 0;
		float output_gain = 0;
		bool output_paused = false;
		bool output_flushed = false;

		std::unique_ptr<CodecRing> codec;

		uint64_t guest_credit() const;
		bool live() const;
		unsigned pending() const;
		void publish(uint32_t status);
		void detach();
		void revoke(uint32_t status, uint64_t elapsed_us);
		void close_output();
		void set_output_paused(bool paused);
		void reset_queue(uint64_t cursor);
		void meter(const uint8_t *pcm, uint32_t bytes);
	};

	uint64_t active_now() const;
	void poll(Slot &slot, uint64_t now, uint32_t device, float gain, bool swap_channels);
	void service(Slot &slot, uint64_t now, uint32_t device, float gain, bool swap_channels);
	std::array<Slot, 2> slots_{};
	const Layout layout_;
	uint64_t paused_at_ = 0;
	uint64_t paused_total_ = 0;
	bool paused_ = false;
};

} // namespace zz9000_sdk

#endif
