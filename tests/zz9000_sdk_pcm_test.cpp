#include "zz9000_sdk_test_mailbox.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace {
// Wire values from v3.0.0-rc1 sdk/include/zz9k/abi.h. The SOURCE_S16BE bit
// and its contract are in the same tag's firmware-side sdk_mailbox.h.
constexpr uint16_t query_caps = 0x0001, query_service = 0x0004, client_release = 0x0006;
constexpr uint16_t fabric_state = 0x0512, ring_acquire = 0x0513, ring_release = 0x0514;
constexpr uint16_t ok = 0, busy = 2, unsupported = 3, bad_request = 4;
constexpr uint32_t cap_fabric = 1u << 27, service_fabric_rate = 3u << 22;
constexpr uint32_t source_rate = 1, source_s16be = 2, idle_paused = 4, codec = 8;
constexpr uint32_t producer_paused = 1;
constexpr uint32_t free_slot = 0, leased = 1, revoked = 3;
constexpr uint32_t heartbeat_expired = 1, cursor_fault = 2;
constexpr uint32_t z2_size = 0x00400000, z3_size = 0x08000000;
constexpr uint32_t first_control = 0x07fd0000, slot_stride = 65536, control_bytes = 128;
constexpr uint32_t period_bytes = 3840, capacity = 16 * period_bytes;
constexpr unsigned period_frames = 960;
using Payload = std::array<uint8_t, 48>;
using Stereo = std::array<int, 2>;
constexpr Stereo wav_a{12709, -6147}, wav_b{18873, -11343}, ahi{-14677, 5373};
constexpr Stereo discarded{7821, 20011};
SDL_AudioDeviceID output_device;

uint16_t be16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
uint32_t be32(const uint8_t *p) { return (uint32_t{be16(p)} << 16) | be16(p + 2); }
uint64_t be64(const uint8_t *p) { return (uint64_t{be32(p)} << 32) | be32(p + 4); }
void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }
void put64(uint8_t *p, uint64_t v) { put32(p, v >> 32); put32(p + 4, v); }

Payload words(std::initializer_list<uint32_t> values)
{
	Payload p{};
	size_t offset = 0;
	for (const uint32_t value : values) {
		put32(p.data() + offset, value);
		offset += 4;
	}
	return p;
}

Payload acquire_request(uint32_t slot, uint32_t flags = 0, uint32_t rate = 0,
                        uint32_t identity = 3)
{
	return words({slot, identity, 128, flags, rate});
}

struct Lease {
	uint32_t slot, generation;
	uint8_t *control, *ring;
	uint32_t sequence = 0;

	void samples(uint64_t begin, uint64_t end, Stereo sample, bool big_endian = false) const
	{
		for (uint64_t at = begin; at < end; at += 4) {
			auto *p = ring + at % capacity;
			for (unsigned channel = 0; channel < 2; ++channel, p += 2) {
				const auto value = static_cast<uint16_t>(sample[channel]);
				if (big_endian) {
					put16(p, value);
				} else {
					p[0] = value;
					p[1] = value >> 8;
				}
			}
		}
	}

	void publish(uint64_t written, uint32_t flags = 0, uint32_t stream_seq = 0)
	{
		put32(control, ++sequence); // Begin the seqlock write.
		put32(control + 4, generation);
		put64(control + 8, written);
		put32(control + 16, sequence); // Fresh heartbeat token.
		put32(control + 20, flags);
		put32(control + 24, stream_seq);
		put32(control + 28, stream_seq ? 0xffffffffu : 0); // Plain-PCM stop marker.
		put64(control + 32, stream_seq ? written : 0);
		put32(control, ++sequence);
	}

	void leave_torn_unpause()
	{
		put32(control, ++sequence);
		put32(control + 20, 0);
		put64(control + 8, uint64_t{1} << 32); // Not a cursor the card may accept.
	}

	uint32_t firmware_generation() const { return be32(control + 64 + 4); }
	uint64_t credit() const { return be64(control + 64 + 8); }
	uint32_t status() const { return be32(control + 64 + 16); }
	uint32_t echoed_marker() const { return be32(control + 64 + 20); }
};

struct SlotState {
	uint32_t generation, state;
	uint64_t written, consumed;
};

struct Mailbox {
	std::vector<uint8_t> board;
	zz9000_sdk::Engine sdk;
	uint8_t *mb;
	uint32_t entries;
	uint16_t client = 0;
	uint32_t request_id = 0, completion_head = 0;

	explicit Mailbox(uint32_t bytes)
		: board(bytes), sdk(board.data(), bytes),
		  mb(zz9000_test_mailbox(sdk, board.data())), entries(be32(mb + 16))
	{
		if (bytes == z2_size)
			sdk.write_register(0x11e, 0xa502); // Even with the v2 aperture acknowledged.
		sdk.set_audio_controls_provider([] {
			zz9000_sdk::Engine::AudioControls controls;
			controls.device = output_device;
			return controls;
		});
	}

	const uint8_t *call(uint16_t op, const Payload &payload = {}, uint16_t length = 48,
	                    uint16_t expected = ok)
	{
		const uint32_t tail = be32(mb + 24);
		uint8_t *request = mb + be32(mb + 12) + tail * 64;
		std::fill_n(request, 64, 0);
		put32(request, ++request_id);
		put16(request + 4, op);
		put16(request + 8, (client << 5) | (length ? 1 : 0));
		put16(request + 10, length);
		std::copy_n(payload.begin(), length, request + 16);
		put32(mb + 24, (tail + 1) % entries);
		sdk.write_register(0x108, 1);
		const uint8_t *reply = mb + be32(mb + 28) + completion_head * 64;
		assert(be32(reply) == request_id && be16(reply + 4) == op);
		if (be16(reply + 6) != expected)
			std::fprintf(stderr, "Z%u PCM opcode %04x: status %u, expected %u\n",
			             board.size() == z2_size ? 2u : 3u, unsigned(op),
			             unsigned(be16(reply + 6)), unsigned(expected));
		assert(be16(reply + 6) == expected);
		completion_head = (completion_head + 1) % entries;
		put32(mb + 36, completion_head);
		return reply;
	}

	SlotState state(uint32_t slot)
	{
		const auto *reply = call(fabric_state, words({slot}));
		assert(be16(reply + 10) == 48);
		const auto *p = reply + 16;
		assert(be32(p) == slot);
		return {be32(p + 4), be32(p + 8), be64(p + 16), be64(p + 24)};
	}

	Lease acquire(uint32_t slot, uint32_t flags = 0, uint32_t rate = 0, uint32_t identity = 3)
	{
		const auto *reply = call(ring_acquire, acquire_request(slot, flags, rate, identity));
		assert(be16(reply + 10) == 48);
		const auto *p = reply + 16;
		const uint32_t generation = be32(p + 4), ring = be32(p + 8), control = be32(p + 16);
		assert(be32(p) == slot && generation != 0);
		assert(control == first_control + (slot - 1) * slot_stride);
		assert(ring == control + control_bytes && be32(p + 12) == capacity);
		assert(be32(p + 20) == period_bytes && be32(p + 24) == 20000);
		const uint32_t contract = (flags & source_s16be) ? 4 : (flags & source_rate) ? 2 : 1;
		assert(be32(p + 28) == contract && be32(p + 44) == (rate ? rate : 48000));
		assert(be32(p + 32) == 128 && be32(p + 36) == 2 && be32(p + 40) == 0);
		Lease grant{slot, generation, board.data() + control, board.data() + ring};
		assert(grant.firmware_generation() == generation && grant.credit() == 0);
		assert(grant.status() == ok && grant.echoed_marker() == 0);
		const auto current = state(slot);
		assert(current.generation == generation && current.state == leased);
		assert(current.written == 0 && current.consumed == 0);
		return grant;
	}

	void release(const Lease &lease)
	{
		assert(be16(call(ring_release, words({lease.slot, lease.generation})) + 10) == 0);
	}

	void warm_reset()
	{
		sdk.reset();
		completion_head = 0;
	}

	template <typename Predicate> void until(const char *what, Predicate ready, Uint64 limit = 1500)
	{
		const auto deadline = SDL_GetTicks() + limit;
		for (;;) {
			sdk.poll();
			if (ready())
				return;
			if (SDL_GetTicks() >= deadline) {
				std::fprintf(stderr, "PCM timeout waiting for %s\n", what);
				std::abort();
			}
			SDL_Delay(1);
		}
	}

	template <typename Check> void observe_for(Uint64 duration, Check check)
	{
		const auto end = SDL_GetTicks() + duration;
		until("observation window", [&] {
			check();
			return SDL_GetTicks() >= end;
		}, duration + 500);
	}
};

void check_capabilities(Mailbox &mail, bool z3)
{
	const auto *caps = mail.call(query_caps, {}, 0) + 16;
	assert(bool(be32(caps + 8) & cap_fabric) == z3);
	const auto *service = mail.call(query_service, words({0x0500}), 4) + 16;
	assert(be32(service) == 0x0500);
	assert((be32(service + 12) & service_fabric_rate) == (z3 ? service_fabric_rate : 0));
}

void check_admission_and_lifetime()
{
	{
		Mailbox z2(z2_size);
		check_capabilities(z2, false);
		z2.call(fabric_state, words({1}), 48, unsupported);
		z2.call(ring_acquire, acquire_request(1), 48, unsupported);
		z2.call(ring_release, words({1, 1}), 48, unsupported);
	}
	Mailbox mail(z3_size);
	check_capabilities(mail, true);
	mail.call(ring_acquire, acquire_request(1, codec | idle_paused), 48, bad_request);
	mail.call(ring_acquire, acquire_request(1, source_s16be), 48, bad_request);
	mail.call(ring_acquire, acquire_request(1, source_rate, 22050), 48, bad_request);
	assert(mail.sdk.set_legacy_audio_playback(true));
	mail.call(ring_acquire, acquire_request(1, source_rate | idle_paused, 44100), 48, busy);
	mail.sdk.set_legacy_audio_playback(false);

	mail.client = 0x403;
	const auto one = mail.acquire(1, source_rate | idle_paused, 44100);
	assert(!mail.sdk.set_legacy_audio_playback(true));
	mail.client = 7;
	mail.call(ring_acquire, acquire_request(1), 48, busy);
	const auto two = mail.acquire(2);
	assert(one.ring + capacity <= two.control);
	mail.call(client_release, {}, 0);
	assert(mail.state(2).state == free_slot && mail.state(1).generation == one.generation);
	mail.client = 0x403;
	mail.release(one);
	assert(mail.state(1).state == free_slot);

	for (uint32_t rate : {8000u, 12000u, 24000u, 32000u, 48000u}) {
		const auto current = mail.acquire(1, source_rate, rate);
		assert(current.generation != one.generation);
		mail.release(one); // A stale release must not affect the current lease.
		assert(mail.state(1).generation == current.generation && mail.state(1).state == leased);
		mail.release(current);
	}
	const auto old = mail.acquire(1);
	mail.warm_reset();
	assert(mail.state(1).state == free_slot);
	assert(mail.sdk.set_legacy_audio_playback(true));
	mail.sdk.set_legacy_audio_playback(false);
	const auto after_reset = mail.acquire(1);
	assert(after_reset.generation != old.generation);
	mail.release(old);
	assert(mail.state(1).generation == after_reset.generation);
	mail.release(after_reset);

	for (const bool foreign : {false, true}) {
		auto current = mail.acquire(1);
		constexpr uint64_t end = 12 * period_bytes;
		current.publish(end);
		mail.until("first valid PCM period", [&] { return current.credit() > 0; });
		current.publish(end, foreign ? 0u : 2u);
		if (foreign)
			put32(current.control + 4, current.generation + 1);
		mail.observe_for(320, [&] { assert(current.credit() < end); });
		current.publish(end);
		mail.until("valid PCM after an invalid publication", [&] { return current.credit() == end; });
		mail.release(current);
	}

	for (uint64_t bad_cursor : {uint64_t{2}, uint64_t{capacity + 4}}) {
		auto faulted = mail.acquire(1);
		faulted.publish(bad_cursor);
		mail.until("cursor fault", [&] { return faulted.status() == cursor_fault; });
		const auto state = mail.state(1);
		assert(state.state == revoked && state.generation != faulted.generation);
		assert(faulted.firmware_generation() == faulted.generation && faulted.credit() == 0);
	}
	// The second fault must also have let go of playback ownership.
	assert(mail.sdk.set_legacy_audio_playback(true));
}

void exercise_playback()
{
	Mailbox mail(z3_size);
	auto wav = mail.acquire(1, source_rate | idle_paused, 44100);
	auto native = mail.acquire(2, source_rate | source_s16be | idle_paused, 48000, 1);
	constexpr uint64_t wav_period = 44100 / 50 * 4;
	const auto wait_credit = [&](const Lease &lease, uint64_t end, const char *what) {
		mail.until(what, [&] {
			assert(lease.firmware_generation() == lease.generation && lease.status() == ok);
			assert(lease.credit() <= end);
			return lease.credit() == end;
		});
	};

	// The ring starts silent. A write ending one frame short of its 17th
	// source period may return the first sixteen credits, but not the tail.
	wav.samples(0, 17 * wav_period, {});
	const auto started = SDL_GetTicks();
	wav.publish(17 * wav_period - 4);
	wait_credit(wav, 16 * wav_period, "sixteen WAV periods to play");
	// 16 * 20 ms of audio cannot all retire in the first few SDL callbacks.
	// Allow 60 ms for callback granularity and startup, but not pre-crediting
	// a batch when it is simply read or queued.
	assert(SDL_GetTicks() - started >= 260);
	mail.observe_for(60, [&] { assert(wav.credit() == 16 * wav_period); });

	mail.sdk.set_playback_paused(true);
	wav.publish(17 * wav_period);
	mail.observe_for(70, [&] { assert(wav.credit() == 16 * wav_period); });
	mail.sdk.set_playback_paused(false);
	wait_credit(wav, 17 * wav_period, "WAV playback to resume");

	// Period 18 straddles the physical end of the grant. Both its fragments
	// must play, and 882 source frames per period must become 960 at SDL.
	wav.samples(17 * wav_period, 19 * wav_period, wav_a);
	wav.samples(19 * wav_period, 21 * wav_period, wav_b);
	wav.publish(21 * wav_period);
	wait_credit(wav, 21 * wav_period, "wrapped WAV playback");
	const auto played = mail.state(1);
	assert(played.written == 21 * wav_period && played.consumed == played.written);

	constexpr uint64_t stop = 33 * wav_period;
	constexpr uint32_t stop_seq = 0x12345678;
	wav.samples(21 * wav_period, stop, discarded);
	wav.publish(stop);
	mail.until("first period of the next burst to play", [&] {
		return wav.credit() >= 22 * wav_period;
	});
	assert(wav.credit() < stop);
	wav.publish(stop, 0, stop_seq);
	mail.until("flush marker and its credit", [&] {
		return wav.echoed_marker() == stop_seq && wav.credit() == stop;
	});
	mail.observe_for(80, [&] { assert(wav.credit() == stop); });

	native.samples(0, 3 * period_bytes, ahi, true);
	native.publish(3 * period_bytes);
	wait_credit(native, 3 * period_bytes, "S16BE AHI playback");

	// Leave a full period behind a stable PAUSED line, then tear the next
	// publication. Neither the pre-existing PCM nor the incomplete update
	// may be consumed. The other lease has the same idle flag but is not paused.
	constexpr uint64_t paused_write = stop + wav_period;
	wav.samples(stop, paused_write, discarded);
	wav.publish(paused_write, producer_paused);
	native.publish(3 * period_bytes);
	mail.until("paused cursor to be visible", [&] { return mail.state(1).written == paused_write; });
	assert(wav.credit() == stop);
	wav.leave_torn_unpause();
	mail.observe_for(2150, [&] {
		assert(wav.credit() == stop && wav.status() == ok);
		assert(wav.firmware_generation() == wav.generation);
	});
	mail.until("unpaused heartbeat expiry", [&] { return native.status() == heartbeat_expired; }, 500);
	const auto expired = mail.state(2);
	assert(expired.state == revoked && expired.generation != native.generation);
	assert(native.firmware_generation() == native.generation);
	mail.release(wav);
}

constexpr unsigned large_buffer_periods = 12;

void exercise_large_buffer()
{
	Mailbox mail(z3_size);
	auto lease = mail.acquire(1);
	constexpr uint64_t end = large_buffer_periods * period_bytes;
	lease.samples(0, end, wav_a);
	lease.publish(end);
	mail.until("all PCM to play on a large callback buffer", [&] { return lease.credit() == end; });
	mail.release(lease);
}

struct CapturedTone {
	size_t frames = 0, first = 0, last = 0;
	void add(size_t at)
	{
		if (frames++ == 0)
			first = at;
		last = at;
	}
};

void check_capture(const char *path, bool large_buffer)
{
	size_t bytes = 0;
	auto *data = static_cast<uint8_t *>(SDL_LoadFile(path, &bytes));
	assert(data && bytes % 4 == 0);
	const auto read_s16le = [](const uint8_t *p) {
		return ((p[0] | p[1] << 8) ^ 0x8000) - 0x8000;
	};
	constexpr std::array<Stereo, 4> expected{wav_a, wav_b, discarded, ahi};
	std::array<CapturedTone, expected.size()> tones{};
	for (size_t i = 0; i < bytes / 4; ++i) {
		const int left = read_s16le(data + 4 * i), right = read_s16le(data + 4 * i + 2);
		for (size_t tone = 0; tone < expected.size(); ++tone) {
			if (std::abs(left - expected[tone][0]) <= 128 &&
			    std::abs(right - expected[tone][1]) <= 128)
				tones[tone].add(i);
		}
	}
	SDL_free(data);
	if (large_buffer) {
		const auto &t = tones[0];
		assert(t.frames == large_buffer_periods * period_frames);
		assert(t.last - t.first + 1 == t.frames); // No silent gaps between device callbacks.
		return;
	}
	std::fprintf(stderr, "PCM captured stereo frames: WAV %zu/%zu, stopped burst %zu, AHI %zu\n",
	             tones[0].frames, tones[1].frames, tones[2].frames, tones[3].frames);
	// Ignore device startup silence and conversion transients, but leave less
	// margin than the 156 frames missing if two 44.1 kHz periods play at 48 kHz.
	for (size_t i : {0u, 1u}) {
		assert(tones[i].frames >= 2 * period_frames - 96);
		assert(tones[i].frames <= 2 * period_frames + 96);
	}
	assert(tones[3].frames == 3 * period_frames);
	// The marker interrupts a twelve-period burst. A period already handed
	// off to SDL, including the one whose credit we observed, can still play.
	assert(tones[2].frames >= period_frames - 96 && tones[2].frames <= 3 * period_frames);
	for (size_t i = 1; i < tones.size(); ++i)
		assert(tones[i - 1].last < tones[i].first);
}
} // namespace

int main(int argc, char **argv)
{
	assert(argc >= 1 && argc <= 3);
	const bool large_buffer = argc == 3;
	if (!SDL_Init(SDL_INIT_AUDIO)) {
		std::fprintf(stderr, "SDL audio init: %s\n", SDL_GetError());
		return 1;
	}
	assert(std::strcmp(SDL_GetCurrentAudioDriver(), argc >= 2 ? "disk" : "dummy") == 0);
	int devices = 0;
	auto *outputs = SDL_GetAudioPlaybackDevices(&devices);
	assert(outputs && devices > 0);
	output_device = outputs[0];
	SDL_free(outputs);
	if (argc >= 2) {
		// SDL uses the first stream's format when opening the disk device.
		// Keep it open at a different rate from the WAV lease so this test
		// measures actual conversion, not the source clock.
		const SDL_AudioSpec capture_spec{SDL_AUDIO_S16LE, 2, 48000};
		const auto capture_device = SDL_OpenAudioDevice(output_device, &capture_spec);
		assert(capture_device);
		SDL_AudioSpec actual{};
		int frames = 0;
		assert(SDL_GetAudioDeviceFormat(capture_device, &actual, &frames));
		assert(actual.format == capture_spec.format && actual.channels == 2 && actual.freq == 48000);
		assert(!large_buffer || frames == 4096);
		if (large_buffer)
			exercise_large_buffer();
		else
			exercise_playback();
		SDL_CloseAudioDevice(capture_device);
		check_capture(argv[1], large_buffer);
	} else {
		check_admission_and_lifetime();
	}
	SDL_Quit();
}
