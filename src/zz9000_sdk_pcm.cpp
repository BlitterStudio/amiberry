/*
 * ZZ9000AX SDK direct-ring leases (zz9000-firmware v3.0.0-rc2).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sysconfig.h"
#include "zz9000_sdk_pcm.h"
#include "zz9000_sdk_internal.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
#include <utility>

#if defined(AHI) && !defined(LIBRETRO)
#include <SDL3/SDL.h>
#endif

namespace zz9000_sdk {
namespace {
constexpr uint16_t state_get = 0x0512;
constexpr uint16_t ring_acquire = 0x0513;
constexpr uint16_t ring_release = 0x0514;
constexpr uint16_t payload_bytes = 48;
constexpr uint32_t slot_stride = 0x10000;
constexpr uint32_t line_bytes = 64;
constexpr uint32_t control_bytes = 2 * line_bytes;
constexpr uint32_t frame_bytes = 4;
constexpr uint32_t period_bytes = 3840;
constexpr uint32_t period_us = 20000;
constexpr uint32_t z2_ring_bytes = 12 * period_bytes;
constexpr uint32_t z3_ring_bytes = 16 * period_bytes;
static_assert(control_bytes + z3_ring_bytes <= slot_stride);
// SDK_MAILBOX_Z2_RESERVE_OFFSET: the mailbox starts at +0xb480.
static_assert(z2_pcm_control_offset + control_bytes + z2_ring_bytes == z2_mailbox_offset);
constexpr uint32_t bus_zorro2 = 1u << 1;
constexpr uint32_t source_rate = 1;
constexpr uint32_t source_s16be = 2;
constexpr uint32_t idle_paused = 4;
constexpr uint32_t codec_stream = 8;
constexpr uint32_t producer_paused = 1;
constexpr uint32_t hold_reset = 1;
constexpr uint32_t slot_free = 0;
constexpr uint32_t slot_leased = 1;
constexpr uint32_t slot_active = 2;
constexpr uint32_t slot_revoked = 3;
constexpr uint32_t fault_heartbeat = 1;
constexpr uint32_t fault_cursor = 2;
constexpr uint64_t heartbeat_timeout_us = 2000000;
constexpr uint64_t service_interval_us = period_us / 4;

uint64_t read64(const uint8_t *p)
{
	return (uint64_t{be32(p)} << 32) | be32(p + 4);
}

uint32_t next_generation(uint32_t generation)
{
	return ++generation ? generation : 1;
}

// fabric_rate_known: rates whose 20 ms period is a whole number of frames.
bool known_rate(uint32_t rate)
{
	return rate == 8000 || rate == 12000 || rate == 16000 || rate == 22050 ||
		rate == 24000 || rate == 32000 || rate == 44100 || rate == 48000;
}

uint32_t age_ms(uint64_t elapsed_us)
{
	return static_cast<uint32_t>(std::min<uint64_t>(elapsed_us / 1000, UINT32_MAX - 1));
}

struct ProducerLine {
	uint32_t heartbeat, flags;
	uint64_t write;
	CodecRing::Marker stream;
};

enum class Publication { unchanged, invalid, valid };

Publication read_producer(const uint8_t *control, uint32_t generation,
                          uint32_t &sequence, ProducerLine &line)
{
	const uint32_t seq = be32(control);
	if ((seq & 1) || seq == sequence)
		return Publication::unchanged;

	// Board access and the hsync poll run on the emulation thread. Keep
	// the guest's odd/even protocol; the SDL thread never reads the ring.
	std::atomic_signal_fence(std::memory_order_acq_rel);
	const bool foreign = be32(control + 4) != generation;
	line.write = read64(control + 8);
	line.heartbeat = be32(control + 16);
	line.flags = be32(control + 20);
	line.stream.serial = be32(control + 24);
	line.stream.codec = be32(control + 28);
	line.stream.start = read64(control + 32);
	line.stream.flags = be32(control + 40);
	line.stream.param = be32(control + 44);
	line.stream.gain = be32(control + 48);
	std::atomic_signal_fence(std::memory_order_acq_rel);
	if (be32(control) != seq)
		return Publication::unchanged;
	sequence = seq;
	return foreign || (line.flags & ~producer_paused) ? Publication::invalid : Publication::valid;
}

#if defined(AHI) && !defined(LIBRETRO)
constexpr uint64_t output_retry_us = 1000000;

SDL_AudioStream *open_output(uint32_t device, uint32_t rate, bool big_endian)
{
	const SDL_AudioSpec spec{big_endian ? SDL_AUDIO_S16BE : SDL_AUDIO_S16LE,
	                        2, static_cast<int>(rate)};
	const auto default_device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
	auto *output = SDL_OpenAudioDeviceStream(device ? device : default_device,
	                                       &spec, nullptr, nullptr);
	if (!output && device && device != default_device)
		output = SDL_OpenAudioDeviceStream(default_device, &spec, nullptr, nullptr);
	return output;
}

uint64_t output_buffer_us(SDL_AudioStream *output)
{
	SDL_AudioSpec spec{};
	int frames = 0;
	if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(output), &spec, &frames) &&
	    spec.freq > 0 && frames > 0)
		return std::max<uint64_t>(period_us, (1000000ull * frames + spec.freq - 1) / spec.freq);
	return period_us;
}
#endif
} // namespace

PcmFabric::PcmFabric(uint8_t *reserved, bool zorro2)
	: layout_(zorro2 ? Layout{z2_pcm_control_offset, z2_ring_bytes, 1, bus_zorro2}
	                 : Layout{z3_pcm_control_offset, z3_ring_bytes, static_cast<uint32_t>(slots_.size()), 0})
{
	// Zorro II only has slot 1, so the stride applies only on Zorro III.
	for (uint32_t i = 0; i < layout_.slot_count; ++i)
		slots_[i].control = reserved + i * slot_stride;
}

PcmFabric::~PcmFabric()
{
	for (uint32_t i = 0; i < layout_.slot_count; ++i)
		slots_[i].close_output();
}

bool PcmFabric::Slot::live() const
{
	return state == slot_leased || state == slot_active;
}

unsigned PcmFabric::Slot::pending() const
{
	return static_cast<unsigned>((submitted - credit) / period_bytes);
}

uint64_t PcmFabric::Slot::guest_credit() const
{
	return codec ? codec->input_credit() : credit;
}

void PcmFabric::Slot::publish(uint32_t status)
{
	auto *fw = control + line_bytes;
	const auto stream = codec ? codec->status() : CodecRing::Status{marker, 0, 0, 0, 0};
	const auto cursor = guest_credit();
	if (codec && status == ok && be32(fw + 4) == generation && read64(fw + 8) == cursor &&
	    be32(fw + 20) == stream.serial && be32(fw + 24) == stream.state &&
	    be32(fw + 28) == stream.error && be32(fw + 32) == stream.rate && be32(fw + 36) == stream.channels)
		return;
	firmware_sequence += 2;
	put32(fw, firmware_sequence | 1);
	std::atomic_signal_fence(std::memory_order_acq_rel);
	put32(fw + 4, generation);
	put64(fw + 8, cursor);
	put32(fw + 16, status);
	put32(fw + 20, stream.serial);
	put32(fw + 24, stream.state);
	put32(fw + 28, stream.error);
	put32(fw + 32, stream.rate);
	put32(fw + 36, stream.channels);
	std::atomic_signal_fence(std::memory_order_acq_rel);
	put32(fw, firmware_sequence);
}

void PcmFabric::Slot::close_output()
{
#if defined(AHI) && !defined(LIBRETRO)
	if (output) {
		SDL_DestroyAudioStream(output);
		output = nullptr;
	}
#endif
}

void PcmFabric::Slot::set_output_paused(bool pause)
{
#if defined(AHI) && !defined(LIBRETRO)
	if (output && pause != output_paused) {
		if (pause ? SDL_PauseAudioStreamDevice(output) : SDL_ResumeAudioStreamDevice(output))
			output_paused = pause;
		else
			close_output();
	}
#else
	(void)pause;
#endif
}

void PcmFabric::Slot::detach()
{
	close_output();
	codec.reset();
	generation = next_generation(generation);
	state = slot_free;
}

void PcmFabric::Slot::revoke(uint32_t status, uint64_t elapsed_us)
{
	revoked_age_ms = age_ms(elapsed_us);
	publish(status); // Report the reason under the revoked grant's generation.
	detach();
	state = slot_revoked;
}

void PcmFabric::Slot::reset_queue(uint64_t cursor)
{
	submitted = cursor;
	timeline_end = 0;
	first_period = 0;
	output_flushed = false;
}

void PcmFabric::reset()
{
	for (uint32_t i = 0; i < layout_.slot_count; ++i) {
		auto &slot = slots_[i];
		if (slot.live())
			slot.detach();
		slot.state = slot_free;
		std::memset(slot.control, 0, control_bytes + layout_.ring_bytes);
	}
}

bool PcmFabric::active() const
{
	return std::any_of(slots_.begin(), slots_.begin() + layout_.slot_count,
	                   [](const Slot &slot) { return slot.live(); });
}

void PcmFabric::release_client(uint16_t owner)
{
	for (uint32_t i = 0; i < layout_.slot_count; ++i) {
		auto &slot = slots_[i];
		if (slot.live() && slot.owner == owner)
			slot.detach();
	}
}

uint64_t PcmFabric::active_now() const
{
	return (paused_ ? paused_at_ : monotonic_us()) - paused_total_;
}

void PcmFabric::set_paused(bool paused)
{
	if (paused == paused_)
		return;
	const auto now = monotonic_us();
	if (paused)
		paused_at_ = now;
	else
		paused_total_ += now - paused_at_;
	paused_ = paused;
	for (uint32_t i = 0; i < layout_.slot_count; ++i)
		if (slots_[i].live())
			slots_[i].set_output_paused(paused || slots_[i].paused);
}

uint16_t PcmFabric::dispatch(uint16_t opcode, const uint8_t *request, uint16_t length,
                            uint8_t *reply, uint16_t *reply_length, uint16_t owner,
                            bool legacy_playback)
{
	*reply_length = 0;
	if (length < payload_bytes)
		return bad_request;
	const uint32_t id = be32(request);
	// STATE_GET reports all firmware slots; those outside the grant map are free.
	const auto max_id = opcode == state_get ? slots_.size() : layout_.slot_count;
	if (id > max_id || (id == 0 && opcode != state_get))
		return bad_request;

	if (opcode == state_get) {
		const uint32_t flags = be32(request + 4);
		if (flags & ~hold_reset)
			return bad_request;
		std::memset(reply, 0, payload_bytes);
		put32(reply, id);
		put32(reply + 12, UINT32_MAX); // heartbeat unknown for a free slot or the reserved pump
		put32(reply + 36, flags);
		if (id) {
			auto &slot = slots_[id - 1];
			put32(reply + 4, slot.generation);
			put32(reply + 8, slot.state);
			if (slot.live()) {
				const auto age = slot.idle_paused && slot.paused ? 0 :
					age_ms(active_now() - slot.heartbeat_at);
				put32(reply + 12, age);
				put64(reply + 16, slot.write);
				put64(reply + 24, slot.guest_credit());
				put32(reply + 40, slot.peak);
				put32(reply + 44, slot.clips);
				slot.peak_reset |= (flags & hold_reset) != 0;
			} else if (slot.state == slot_revoked) {
				put32(reply + 12, slot.revoked_age_ms);
			}
			if (slot.state != slot_free)
				put32(reply + 32, slot.underruns);
		}
		*reply_length = payload_bytes;
		return ok;
	}

	auto &slot = slots_[id - 1];
	if (opcode == ring_release) {
		if (be32(request + 8))
			return bad_request;
		if (slot.live() && be32(request + 4) == slot.generation)
			slot.detach();
		return ok;
	}
	if (opcode != ring_acquire)
		return unsupported;

	const uint32_t gain = be32(request + 8);
	const uint32_t flags = be32(request + 12);
	const uint32_t rate = be32(request + 16);
	const bool has_rate = (flags & source_rate) != 0;
	const bool big_endian = (flags & source_s16be) != 0;
	const bool has_codec = (flags & codec_stream) != 0;
	// RC1 WHDLoad.Audio advertises every format as soon as it gets a codec
	// grant. BAD_REQUEST makes it fall back to WAV on partial builds.
	if (gain > 255 || (flags & ~(source_rate | source_s16be | idle_paused | codec_stream)) ||
	    (has_codec && (!codec_ring_supported || has_rate || big_endian)) ||
	    (has_rate ? !known_rate(rate) : (rate != 0 || big_endian)))
		return bad_request;
	if (slot.live() || legacy_playback)
		return busy;

	auto *control = slot.control;
	std::unique_ptr<CodecRing> codec;
	if (has_codec) {
		try {
			codec = std::make_unique<CodecRing>(control + control_bytes, layout_.ring_bytes);
		} catch (const std::bad_alloc &) {
			return no_memory;
		}
	}
	const uint32_t generation = next_generation(slot.generation);
	slot = {};
	slot.control = control;
	slot.codec = std::move(codec);
	slot.generation = generation;
	slot.state = slot_leased;
	slot.owner = owner;
	slot.rate = has_rate ? rate : 48000;
	slot.period_bytes = (slot.rate / 50) * frame_bytes;
	slot.gain = gain;
	slot.big_endian = big_endian;
	slot.idle_paused = (flags & idle_paused) != 0;
	slot.heartbeat_at = active_now();
	std::memset(control, 0, control_bytes + layout_.ring_bytes);
	slot.publish(ok);

	const uint32_t offset = layout_.control_offset + (id - 1) * slot_stride;
	put32(reply, id);
	put32(reply + 4, generation);
	put32(reply + 8, offset + control_bytes);
	put32(reply + 12, layout_.ring_bytes);
	put32(reply + 16, offset);
	put32(reply + 20, period_bytes);
	put32(reply + 24, period_us);
	put32(reply + 28, has_codec ? 8 : has_rate ? (big_endian ? 4 : 2) : 1);
	put32(reply + 32, gain);
	put32(reply + 36, layout_.slot_count);
	put32(reply + 40, layout_.result_flags);
	put32(reply + 44, has_codec ? 0 : slot.rate);
	*reply_length = payload_bytes;
	return ok;
}

void PcmFabric::pump(uint32_t device, float gain, bool swap_channels)
{
	if (paused_ || !active())
		return;
	const auto now = active_now();
	for (uint32_t i = 0; i < layout_.slot_count; ++i)
		if (slots_[i].live())
			poll(slots_[i], now, device, gain, swap_channels);
}

void PcmFabric::poll(Slot &slot, uint64_t now, uint32_t device, float gain, bool swap_channels)
{
	ProducerLine line;
	const auto publication = read_producer(slot.control, slot.generation, slot.producer_sequence, line);
	if (publication != Publication::unchanged)
		slot.line_valid = publication == Publication::valid;
	const bool valid = publication == Publication::valid;
	bool producer_is_paused = slot.paused;
	bool flush = false;
	if (valid) {
		producer_is_paused = (line.flags & producer_paused) != 0;
		bool cursor_fault;
		if (slot.codec) {
			const auto update = slot.codec->publish(line.write, line.stream);
			flush = update == CodecRing::Update::flush;
			cursor_fault = update == CodecRing::Update::fault_cursor;
		} else {
			flush = line.stream.serial != 0 && line.stream.serial != slot.marker &&
				line.stream.start >= slot.credit && line.stream.start <= line.write &&
				line.stream.start % frame_bytes == 0;
			const uint64_t base = flush ? line.stream.start : slot.credit;
			cursor_fault = line.write < slot.write || line.write < base ||
				line.write - base > layout_.ring_bytes || line.write % frame_bytes != 0;
		}
		if (cursor_fault) {
			slot.revoke(fault_cursor, slot.idle_paused && slot.paused ? 0 : now - slot.heartbeat_at);
			return;
		}
		if (line.heartbeat != slot.heartbeat) {
			slot.heartbeat = line.heartbeat;
			slot.heartbeat_at = now;
		}
	}

	// Torn, foreign, or unknown-flag publications cannot refresh the token
	// or change the last valid pause state. An idle pause starts a new
	// heartbeat window on resume, even if the token remained unchanged.
	if (slot.idle_paused && (slot.paused || producer_is_paused))
		slot.heartbeat_at = now;
	const uint64_t elapsed = now - slot.heartbeat_at;
	if (elapsed >= heartbeat_timeout_us) {
		slot.revoke(fault_heartbeat, elapsed);
		return;
	}

	if (valid) {
		slot.write = line.write;
		slot.state = slot_active;
		if (flush) {
			// Validate against published credit, not the private SDL lead.
			// WHDLoad needs the echo before it can rely on drain accounting.
#if defined(AHI) && !defined(LIBRETRO)
			if (slot.output && !SDL_ClearAudioStream(slot.output))
				slot.close_output();
#endif
			const uint64_t start = slot.codec ? 0 : line.stream.start;
			slot.credit = start;
			slot.metered = start;
			slot.marker = line.stream.serial;
			slot.reset_queue(start);
			slot.clip_open = false;
			slot.next_service = 0;
			slot.publish(ok);
		} else if (slot.codec) {
			slot.publish(ok);
		}
	}
	if (producer_is_paused != slot.paused) {
		if (producer_is_paused) {
			slot.paused_at = now;
		} else if (slot.timeline_end) {
			const uint64_t held = now - slot.paused_at;
			slot.timeline_end += held;
			for (unsigned i = 0; i < slot.pending(); ++i)
				slot.periods[(slot.first_period + i) % max_lead_periods].retire_at += held;
		}
		slot.paused = producer_is_paused;
		slot.set_output_paused(producer_is_paused);
		slot.next_service = 0;
	}
	if (!slot.paused && now >= slot.next_service) {
		slot.next_service = now + service_interval_us;
		service(slot, now, device, gain, swap_channels);
	}
}

void PcmFabric::Slot::meter(const uint8_t *pcm, uint32_t bytes)
{
	if (peak_reset) {
		peak_reset = false;
		peak = 0;
	}
	const unsigned hi = big_endian ? 0 : 1;
	for (uint32_t i = 0; i < bytes; i += 2) {
		const uint32_t sample = (uint32_t{pcm[i + hi]} << 8) | pcm[i + (hi ^ 1)];
		const uint32_t magnitude = (sample & 0x8000) ? 0x10000 - sample : sample;
		peak = std::max(peak, magnitude << 1);
		const bool at_rail = sample == 0x8000 || sample == 0x7fff;
		if (at_rail && !clip_open && clips != UINT32_MAX)
			++clips;
		clip_open = at_rail;
	}
}

void PcmFabric::service(Slot &slot, uint64_t now, uint32_t device, float gain, bool swap_channels)
{
	if (slot.codec && slot.line_valid)
		slot.codec->poll(slot.credit);
	const uint64_t available = slot.codec ? slot.codec->pcm_written() : slot.write;
#if defined(AHI) && !defined(LIBRETRO)
	if (device != slot.requested_device) {
		slot.close_output();
		slot.requested_device = device;
		slot.output_retry_at = 0;
	}
	if (slot.line_valid && !slot.output && available - slot.credit >= slot.period_bytes &&
	    now >= slot.output_retry_at) {
		slot.output_retry_at = now + output_retry_us;
		slot.output = open_output(device, slot.rate, slot.big_endian);
		if (slot.output) {
			// Credit keeps pending PCM intact for a device change; replay it
			// from the last modeled retirement, not the old SDL read head.
			slot.reset_queue(slot.credit);
			slot.output_buffer_us = output_buffer_us(slot.output);
			// A callback can read a whole device buffer at once. Keep enough
			// future audio for the next read while credits wait one buffer.
			const uint64_t lead = 2 * slot.output_buffer_us + service_interval_us + period_us;
			slot.lead_limit = static_cast<unsigned>(std::min<uint64_t>(
				layout_.ring_bytes / slot.period_bytes, (lead + period_us - 1) / period_us));
			slot.output_gain = 1.0f;
			slot.output_paused = true;
		}
	}
	if (slot.output) {
		const float output_gain = gain * static_cast<float>(slot.gain) / 128.0f;
		if (output_gain != slot.output_gain && SDL_SetAudioStreamGain(slot.output, output_gain))
			slot.output_gain = output_gain;
	}
	if (slot.output && slot.pending()) {
		// Release SDL's resampler tail only if no full period follows by
		// the expected end. Do not flush between steady-state periods.
		if ((!slot.line_valid || available - slot.submitted < slot.period_bytes) &&
		    now >= slot.timeline_end &&
		    !slot.output_flushed) {
			slot.output_flushed = SDL_FlushAudioStream(slot.output);
			if (!slot.output_flushed)
				slot.close_output();
		}
		const int queued = slot.output ? SDL_GetAudioStreamQueued(slot.output) : -1;
		if (queued < 0) {
			slot.close_output();
		} else {
			const uint64_t delivered = slot.submitted - static_cast<unsigned>(queued);
			for (unsigned i = 0; i < slot.pending() &&
			     slot.credit + (i + 1) * slot.period_bytes <= delivered; ++i) {
				auto &period = slot.periods[(slot.first_period + i) % max_lead_periods];
				if (!period.delivered) {
					// SDL exposes source bytes transferred to the mixer, not
					// samples played by the DAC. Allow one host device buffer
					// after transfer, and never retire before the nominal end.
					period.retire_at = std::max(period.retire_at, now + slot.output_buffer_us);
					period.delivered = true;
				}
			}
		}
	}
#else
	(void)device;
	(void)gain;
	(void)swap_channels;
#endif

	const uint64_t old_credit = slot.credit;
	while (slot.pending()) {
		const auto &period = slot.periods[slot.first_period];
		if ((slot.output && !period.delivered) || now < period.retire_at)
			break;
		slot.first_period = (slot.first_period + 1) % max_lead_periods;
		slot.credit += slot.period_bytes;
	}
	if (!slot.codec && slot.credit != old_credit)
		slot.publish(ok);

	if (!slot.pending() && available - slot.submitted < slot.period_bytes && slot.timeline_end) {
		const uint64_t missed = (now - slot.timeline_end) / period_us;
		slot.underruns += static_cast<uint32_t>(std::min<uint64_t>(missed, UINT32_MAX - slot.underruns));
		slot.timeline_end += missed * period_us;
	}

	const auto *ring = slot.control + control_bytes;
	for (unsigned n = slot.pending(); slot.line_valid && n < slot.lead_limit &&
	     available - slot.submitted >= slot.period_bytes; ++n) {
		uint32_t first = slot.period_bytes;
		const uint8_t *pcm;
		if (slot.codec) {
			pcm = slot.codec->period(slot.submitted);
		} else {
			const auto offset = static_cast<uint32_t>(slot.submitted % layout_.ring_bytes);
			first = std::min(first, layout_.ring_bytes - offset);
			pcm = ring + offset;
		}
		const uint32_t rest = slot.period_bytes - first;
		if (slot.submitted >= slot.metered) {
			slot.meter(pcm, first);
			if (rest)
				slot.meter(ring, rest);
			slot.metered = slot.submitted + slot.period_bytes;
		}
#if defined(AHI) && !defined(LIBRETRO)
		if (slot.output) {
			uint8_t scratch[period_bytes];
			const float stream_scale = slot.codec ? slot.codec->period_scale(slot.submitted) : 1.0f;
			if (rest || swap_channels || stream_scale != 1.0f) {
				std::memcpy(scratch, pcm, first);
				if (rest)
					std::memcpy(scratch + first, ring, rest);
				if (swap_channels)
					for (uint32_t i = 0; i < slot.period_bytes; i += frame_bytes) {
						std::swap(scratch[i], scratch[i + 2]);
						std::swap(scratch[i + 1], scratch[i + 3]);
					}
				if (stream_scale != 1.0f)
					for (uint32_t i = 0; i < first; i += 2) {
						const int sample = (static_cast<int>(scratch[i] | scratch[i + 1] << 8)
							^ 0x8000) - 0x8000;
						const auto scaled = static_cast<uint16_t>(static_cast<int>(sample * stream_scale));
						scratch[i] = static_cast<uint8_t>(scaled);
						scratch[i + 1] = static_cast<uint8_t>(scaled >> 8);
					}
				pcm = scratch;
			}
			if (!SDL_PutAudioStreamData(slot.output, pcm, static_cast<int>(slot.period_bytes)))
				slot.close_output();
			else
				slot.output_flushed = false;
		}
#endif
		// A silent slot uses the same source clock. This bounded lead also
		// prevents a late hsync from retiring input that was never staged.
		slot.timeline_end = std::max(now, slot.timeline_end) + period_us;
		slot.periods[(slot.first_period + n) % max_lead_periods] = {slot.timeline_end, !slot.output};
		slot.submitted += slot.period_bytes;
	}
	slot.set_output_paused(false);
	if (slot.codec)
		slot.publish(ok);
}

} // namespace zz9000_sdk
