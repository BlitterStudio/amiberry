#include "zz9000_sdk_test_mailbox.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

static SDL_AudioDeviceID output_device;

namespace {
// Wire values from v3.0.0-rc1 sdk/include/zz9k/{abi,voice}.h, not the emulator's
// own constants: wrong byte offsets, flags or status codes must fail this test.
constexpr uint16_t open_voice = 0x0518, close_voice = 0x0519;
constexpr uint16_t reset_voice = 0x051a, upload_voice = 0x051b;
constexpr uint16_t ok = 0, busy = 2, bad_request = 4, bad_handle = 5;
constexpr uint16_t closed = 0, opened = 1, live = 2;
constexpr uint8_t start = 1, loop = 2, set = 3, stop = 4, master = 5;
constexpr uint8_t mode = 7, envelope = 8, config = 9;
constexpr uint32_t z2_size = 4 * 1024 * 1024, z3_size = 128 * 1024 * 1024;
constexpr uint32_t period = 960, capacity = 16, ring_bytes = 16 + 16 * capacity;
constexpr uint32_t staging_bytes = 512, bank_bytes = 4096;
using Payload = std::array<uint8_t, 48>;

uint16_t be16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
uint32_t be32(const uint8_t *p) { return (uint32_t{be16(p)} << 16) | be16(p + 2); }
void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }

Payload words(std::initializer_list<uint32_t> values)
{
	Payload p{};
	size_t offset = 0;
	for (uint32_t value : values) {
		put32(p.data() + offset, value);
		offset += 4;
	}
	return p;
}

struct Buffer {
	uint32_t handle;
	uint32_t arm;
};

struct Mailbox {
	std::vector<uint8_t> board;
	zz9000_sdk::Engine sdk;
	uint8_t *mb;
	uint32_t entries;
	uint16_t client = 0;
	uint32_t request_id = 0, completion_head = 0;

	explicit Mailbox(uint32_t size)
		: board(size), sdk(board.data(), size),
		  mb(zz9000_test_mailbox(sdk, board.data())), entries(be32(mb + 16))
	{
		ack_aperture();
		sdk.set_audio_controls_provider([] {
			zz9000_sdk::Engine::AudioControls controls;
			controls.device = output_device;
			return controls;
		});
	}

	void ack_aperture()
	{
		if (board.size() == z2_size)
			sdk.write_register(0x11e, 0xa502); // RTG driver enables the v2 aperture.
	}

	void warm_reset()
	{
		sdk.reset();
		completion_head = 0;
		ack_aperture();
	}

	const uint8_t *call(uint16_t op, const Payload &payload = {},
	                    uint16_t length = 48, uint16_t expected = ok)
	{
		const uint32_t tail = be32(mb + 24);
		uint8_t *request = mb + be32(mb + 12) + tail * 64;
		std::fill_n(request, 64, 0);
		put32(request, ++request_id);
		put16(request + 4, op);
		put16(request + 8, client << 5);
		put16(request + 10, length);
		std::copy_n(payload.begin(), std::min<size_t>(length, payload.size()), request + 16);
		put32(mb + 24, (tail + 1) % entries);
		sdk.write_register(0x108, 1);
		const uint8_t *reply = mb + be32(mb + 28) + completion_head * 64;
		assert(be32(reply) == request_id && be16(reply + 4) == op);
		if (be16(reply + 6) != expected)
			std::fprintf(stderr, "Z%u voice opcode %04x, length %u: status %u, expected %u\n",
				board.size() == z2_size ? 2u : 3u, unsigned(op), unsigned(length),
				unsigned(be16(reply + 6)), unsigned(expected));
		assert(be16(reply + 6) == expected);
		completion_head = (completion_head + 1) % entries;
		put32(mb + 36, completion_head);
		return reply;
	}

	uint32_t shared_flags() const { return board.size() == z2_size ? 1u : 0u; }

	Buffer allocate(uint32_t bytes, uint32_t flags, uint32_t align = 64)
	{
		const auto *reply = call(0x0100, words({bytes, align, flags}), 12) + 16;
		assert(be32(reply) && be32(reply + 8) == bytes);
		const uint32_t arm = be32(reply + 4);
		assert((arm & (align - 1)) == 0);
		if (flags == 1 && board.size() == z2_size)
			assert(arm >= 0x005d0000 && arm + bytes <= 0x005d4000);
		return {be32(reply), arm};
	}

	void free(Buffer buffer, uint16_t expected = ok)
	{
		call(0x0101, words({buffer.handle}), 4, expected);
	}

	uint8_t *guest(Buffer buffer)
	{
		const uint32_t offset = zz9000_test_arm_to_board(buffer.arm);
		assert(offset < board.size());
		return board.data() + offset;
	}
};

struct Progress {
	uint32_t playing, horizon;
	uint16_t read, state;
	uint32_t late, rejected, dropped, session;
};

struct Record {
	uint32_t stamp;
	uint8_t voice, op;
	uint16_t flags;
	uint32_t arg0, arg1;
};

struct Session {
	Mailbox &mail;
	Buffer ring_buf, status_buf, staging_buf;
	uint8_t *ring, *status, *staging;
	uint16_t cursor;
	uint32_t id = 0, lead = 0;

	explicit Session(Mailbox &m, uint16_t start_cursor = 0)
		: mail(m), ring_buf(m.allocate(ring_bytes, m.shared_flags())),
		  status_buf(m.allocate(64, m.shared_flags())),
		  staging_buf(m.allocate(staging_bytes, m.shared_flags())),
		  ring(m.guest(ring_buf)), status(m.guest(status_buf)),
		  staging(m.guest(staging_buf)), cursor(start_cursor)
	{
		std::fill_n(ring, ring_bytes, 0);
		std::fill_n(status, 64, 0xa5);
		publish();
	}

	Payload open_request(uint32_t requested = 0, uint32_t flags = 0) const
	{
		return words({ring_buf.handle, status_buf.handle, staging_buf.handle,
		              bank_bytes, requested, flags, 1});
	}

	void open(uint32_t requested, uint32_t flags, uint32_t expected_lead)
	{
		const auto *reply = mail.call(open_voice, open_request(requested, flags));
		assert(be16(reply + 10) == 48);
		const auto *p = reply + 16;
		id = be32(p);
		lead = be32(p + 12);
		assert(id && be32(p + 4) == 1 && be32(p + 8) == bank_bytes);
		assert(lead == expected_lead && be32(p + 16) == ((flags & 4) ? 2880u : 7680u));
		assert(be32(p + 20) == 24000 && be32(p + 24) == capacity);
		assert(be32(p + 28) == 48000 && be32(p + 32) == 256);
		assert(std::all_of(p + 36, p + 48, [](uint8_t v) { return v == 0; }));
		const auto s = progress();
		assert(s.session == id && s.state == opened && s.read == cursor);
		assert(s.playing == 0 && s.horizon == 0 && s.late == 0 && s.rejected == 0 && s.dropped == 0);
		assert(be32(status + 40) == 0x8f);
		assert(std::all_of(status + 44, status + 64, [](uint8_t v) { return v == 0; }));
	}

	Progress progress() const
	{
		return {be32(status), be32(status + 4), be16(status + 8), be16(status + 10),
		        be32(status + 12), be32(status + 16), be32(status + 24), be32(status + 28)};
	}

	void push(Record r)
	{
		auto *p = ring + 16 + (cursor++ & (capacity - 1)) * 16;
		put32(p, r.stamp);
		p[4] = r.voice;
		p[5] = r.op;
		put16(p + 6, r.flags);
		put32(p + 8, r.arg0);
		put32(p + 12, r.arg1);
	}

	void publish() { put16(ring, cursor); }

	void op(uint16_t command, uint16_t expected = ok)
	{
		assert(be16(mail.call(command, words({id}), 48, expected) + 10) == 0);
	}

	void free(uint16_t expected = ok)
	{
		for (Buffer b : {ring_buf, status_buf, staging_buf})
			mail.free(b, expected);
	}

	template <typename Predicate> Progress until(Predicate done, Uint64 timeout_ms = 1500)
	{
		const Uint64 deadline = SDL_GetTicks() + timeout_ms;
		for (;;) {
			mail.sdk.poll();
			const auto s = progress();
			if (done(s))
				return s;
			if (SDL_GetTicks() >= deadline) {
				std::fprintf(stderr, "voice timeout: state=%u playing=%u horizon=%u rejected=%u\n",
					unsigned(s.state), unsigned(s.playing), unsigned(s.horizon), unsigned(s.rejected));
				assert(false);
			}
			SDL_Delay(1);
		}
	}
};

void check_admission(Mailbox &mail, const Session &s, Buffer misaligned)
{
	const auto *desc = mail.call(0x0004, words({0x0500}), 4) + 16;
	assert(be32(desc) == 0x0500 && be32(desc + 4) == 0x00020001);
	assert(be32(desc + 20) == 28);
	assert((be32(desc + 12) & (3u << 28)) == (3u << 28));
	assert(!(be32(desc + 12) & (1u << 21))); // No scene/meter control plane.

	const auto request = s.open_request();
	mail.call(open_voice, request, 47, bad_request);
	mail.call(open_voice, request, 49, bad_request);
	auto malformed = request;
	malformed[47] = 1;
	mail.call(open_voice, malformed, 48, bad_request);
	for (const auto &field : {std::array<uint32_t, 2>{12, 0}, {12, 0x02000001},
	                          {20, 8}, {24, 0}, {24, 33}}) {
		malformed = request;
		put32(malformed.data() + field[0], field[1]);
		mail.call(open_voice, malformed, 48, bad_request);
	}
	const auto replace = [&](size_t offset, Buffer buffer, uint16_t expected) {
		auto p = request;
		put32(p.data() + offset, buffer.handle);
		mail.call(open_voice, p, 48, expected);
	};
	replace(4, s.ring_buf, bad_handle);
	replace(4, misaligned, bad_request);
	const auto short_ring = mail.allocate(ring_bytes - 1, mail.shared_flags());
	const auto short_status = mail.allocate(63, mail.shared_flags());
	replace(0, short_ring, bad_request);
	replace(4, short_status, bad_request);
	mail.free(short_ring);
	mail.free(short_status);

	const auto card = mail.allocate(64, 2);
	replace(8, card, bad_handle);
	mail.free(card); // A rejected OPEN must not leave a pin behind.
	const auto inaccessible = mail.allocate(64, mail.shared_flags() ? 0u : 6u);
	replace(8, inaccessible, bad_handle); // Z2 non-HOST_WINDOW, Z3 MEDIA.
	mail.free(inaccessible);
	mail.client = 7;
	mail.call(open_voice, request, 48, bad_handle); // Handles owned by client 0.
	mail.client = 0;
	assert(mail.sdk.set_legacy_audio_playback(true));
	mail.call(open_voice, request, 48, busy);
	mail.sdk.set_legacy_audio_playback(false);
}

void check_ring(Mailbox &mail)
{
	const auto padding = mail.allocate(16, mail.shared_flags());
	const auto misaligned = mail.allocate(64, mail.shared_flags(), 16);
	assert((misaligned.arm & 31) != 0);
	Session s(mail, 0xfff8);
	check_admission(mail, s, misaligned);
	mail.free(misaligned);
	mail.free(padding);

	// A record published before OPEN must not be replayed (even accidentally
	// upon wrap). Put ENVELOPE in every old slot before publishing fresh ones.
	for (unsigned n = 0; n < capacity; ++n)
		s.push({0, 0, envelope, 0, 0, 0});
	s.cursor = 0xfff8;
	const auto flags = mail.shared_flags() ? 4u : 0u;
	s.open(8001, flags, 8640); // Round to the next output period on either bus.
	assert(!mail.sdk.set_legacy_audio_playback(true));
	mail.call(open_voice, s.open_request(), 48, busy);
	s.free(busy);
	for (const auto op : {close_voice, reset_voice, upload_voice}) {
		auto p = words({s.id});
		mail.call(op, p, 47, bad_request);
		mail.call(op, p, 49, bad_request);
		p[47] = 0x80;
		mail.call(op, p, 48, bad_request);
	}
	mail.client = 9;
	s.op(close_voice, bad_handle);
	s.op(reset_voice, bad_handle);
	mail.call(upload_voice, words({s.id, 1}), 48, bad_handle);
	mail.client = 0;

	s.push({0, 0, envelope, 0, 0, 0});
	s.push({0, 1, stop, 0, 0, 0}); // Not one of the granted voices.
	s.push({0, 0xff, config, 3, 0, 2}); // Invalid limiter value.
	for (unsigned n = 3; n < capacity - 1; ++n)
		s.push({0, 0xff, master, 0, 256, 0}); // MASTER ignores voice index.
	s.push({0, 0, start, 255, 0, 0}); // Undefined sample in the sixteenth slot.
	mail.sdk.poll();
	assert(s.progress().state == opened && s.progress().read == 0xfff8);
	s.publish();
	mail.sdk.poll();
	const auto priming = s.progress();
	assert(priming.state == live && priming.read == 8);
	assert(priming.horizon == period && priming.playing == 0);
	assert(priming.rejected == 4 && priming.late == 0 && priming.dropped == 0);

	const auto playing = s.until([](Progress p) { return p.playing >= 2 * period; });
	assert(playing.playing % period == 0 && playing.horizon > playing.playing);
	assert(playing.horizon - playing.playing <= s.lead);
	mail.sdk.set_playback_paused(true);
	mail.sdk.poll();
	const auto frozen = s.progress();
	int devices = 0;
	auto *outputs = SDL_GetAudioPlaybackDevices(&devices);
	assert(outputs && devices > 0);
	output_device = outputs[0]; // Move the open SDL stream from default to explicit.
	SDL_free(outputs);
	mail.sdk.poll();
	assert(s.progress().playing == frozen.playing && s.progress().horizon == frozen.horizon);
	SDL_Delay(mail.shared_flags() ? 75 : 2100); // Full heartbeat interval on Z3.
	mail.sdk.poll();
	assert(s.progress().state == live && s.progress().playing == frozen.playing);
	mail.sdk.set_playback_paused(false);
	s.until([&](Progress p) { return p.playing > frozen.playing; });
	output_device = 0;
	mail.sdk.poll();

	s.push({0, 0, mode, 1, 4, 0}); // Invalid interpolation, submitted too late.
	s.publish();
	const auto late = s.until([](Progress p) { return p.late != 0; });
	assert(late.late == 1 && late.rejected == 5 && late.read == s.cursor);

	s.cursor += capacity + 1;
	s.publish(); // The entire overrun span is lost, not just its oldest slot.
	mail.sdk.poll();
	const auto overflow = s.progress();
	assert(overflow.read == s.cursor && overflow.dropped == capacity + 1);
	assert(overflow.rejected == 5);

	const uint32_t future_stamp = overflow.horizon + 8 * period;
	s.push({future_stamp, 0, envelope, 0, 0, 0});
	s.publish();
	mail.sdk.poll();
	const auto before = s.progress();
	assert(before.read == s.cursor && before.rejected == 5);
	// RESET also snapshots records published since the last poll.
	s.push({before.horizon, 0, envelope, 0, 0, 0});
	s.publish();
	s.op(reset_voice);
	const auto after = s.progress();
	assert(after.session == s.id && after.state == live && after.read == s.cursor);
	assert(after.playing >= before.playing && after.horizon >= after.playing + period);
	const auto retained = s.until([=](Progress p) { return p.horizon > future_stamp; });
	assert(retained.rejected == 5 && retained.late == 1 && retained.dropped == capacity + 1);

	s.op(close_voice);
	assert(s.progress().state == closed && s.progress().session == s.id);
	s.op(close_voice, bad_handle);
	s.free(); // CLOSE unpins, but it does not free the guest's allocations.
}

void check_release_and_reset(Mailbox &mail)
{
	mail.client = 0x403; // Nonzero owner with a bit in the top byte of entry flags.
	Session old(mail);
	old.open(0xffffffff, 7, 24000); // All three OPEN flags and lead clamp.
	old.free(busy);
	mail.client = 4;
	mail.call(0x0006, {}, 0);
	assert(old.progress().state == opened);
	mail.client = 0x403;
	mail.call(0x0006, {}, 0);
	assert(old.progress().state == closed);
	old.op(close_voice, bad_handle);
	old.free(bad_handle); // CLIENT_RELEASE closes first, then frees the buffers.

	Session next(mail);
	next.open(0, 0, 7680);
	assert(next.id != old.id);
	old.op(reset_voice, bad_handle);
	mail.warm_reset();
	assert(next.progress().state == closed);
	next.free(bad_handle);
	Session reopened(mail);
	reopened.open(0, 4, 2880);
	reopened.op(close_voice);
	reopened.free();
	mail.client = 0;
}

void check_heartbeat(Mailbox &mail)
{
	Session s(mail); // The released driver's unstamped client cannot release itself.
	s.open(0, 4, 2880);
	SDL_Delay(1050);
	put32(s.ring + 4, 1);
	mail.sdk.poll();
	SDL_Delay(1050);
	mail.sdk.poll();
	assert(s.progress().state == opened); // Over 2 s from OPEN, but not from heartbeat.
	s.until([](Progress p) { return p.state == closed; });
	s.op(close_voice, bad_handle);
	s.free();
}

// Like the tagged audio_voice_session_test.c stereo fixture, use 50 S16BE
// stereo frames so a phase discontinuity at a 960-frame period boundary is
// visible. Power-of-two gains make the RC1 fixed-point result exact.
using Stereo = std::array<int, 2>;
constexpr uint32_t sample_frames = 50, sample_bytes = sample_frames * 4;
Stereo source(unsigned i)
{
	if (i == sample_frames - 1)
		i = 0; // Same edge value whether interpolation wraps or clamps on first pass.
	return {16384 + int(i % 7) * 96, -8192 - int(i % 11) * 160};
}

Stereo expected_pcm(unsigned frame)
{
	const unsigned i = (frame / 2) % sample_frames;
	const auto a = source(i), b = source((i + 1) % sample_frames);
	const auto v = (frame & 1) ? Stereo{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2} : a;
	return {v[0] / 4, v[1] / 8}; // SET left 1/2, right 1/4; MASTER 1/2.
}

void prepare_samples(Session &s)
{
	for (unsigned i = 0; i < sample_frames; ++i) {
		const auto v = source(i);
		put16(s.staging + 4 * i, static_cast<uint16_t>(v[0]));
		put16(s.staging + 4 * i + 2, static_cast<uint16_t>(v[1]));
	}
	std::fill_n(s.staging + sample_bytes, sample_bytes, 0x33);
	const uint32_t invalid = 0xffffffff;
	const auto upload = [&](const Payload &p, uint16_t status = ok) {
		assert(be16(s.mail.call(upload_voice, p, 48, status) + 10) == 0);
	};
	constexpr uint32_t bank_offset = 32, poison_offset = 512;
	upload(words({s.id, 2, invalid, invalid, invalid, 7, bank_offset, sample_bytes, 3}));
	upload(words({s.id, 1, 0, bank_offset, sample_bytes, invalid, invalid, invalid, invalid}));
	upload(words({s.id, 1, staging_bytes, bank_bytes, 0})); // Zero-byte COPY at the end.
	// The two halves of one request can refer to different ranges.
	upload(words({s.id, 3, sample_bytes, poison_offset, sample_bytes, 8, bank_offset, sample_bytes, 3}));
	upload(words({s.id, 3, invalid, bank_offset, sample_bytes, 7, poison_offset, sample_bytes, 3}), bad_request);
	upload(words({s.id, 3, sample_bytes, bank_offset, sample_bytes, 7, bank_offset, sample_bytes, 4}), bad_request);
	upload(words({s.id, 1, 0, bank_bytes - 1, 2}), bad_request);
	upload(words({s.id, 2, 0, 0, 0, 256, bank_offset, sample_bytes, 3}), bad_request);
	upload(words({s.id, 2, 0, 0, 0, 7, bank_bytes - 1, invalid, 3}), bad_request);
	upload(words({s.id, 0}), bad_request);
	upload(words({s.id, 4}), bad_request);
}

void check_captured_audio(const char *capture)
{
	constexpr uint32_t onset = 37, first_frames = 2 * period + 25, second_frames = period + 19;
	{
		Mailbox mail(z3_size);
		Session s(mail);
		s.open(0, 4, 2880);
		prepare_samples(s);
		s.push({onset, 0, set, 7, 24000, 0x80004000});
		s.push({onset, 0xff, master, 0, 128, 0});
		s.push({onset, 0, mode, 1, 2, 0}); // Per-voice linear; OPEN default is nearest.
		const auto burst = [&](uint32_t stamp, uint16_t sample, uint32_t frames) {
			s.push({stamp, 0, start, sample, 0, 0});
			s.push({stamp, 0, loop, 0, 0, sample_bytes});
			s.push({stamp + frames, 0, stop, 0, 0, 0});
			s.publish();
		};
		burst(onset, 7, first_frames);
		s.until([](Progress p) { return p.playing >= 3 * period; });
		s.op(reset_voice);
		// With no new UPLOAD, SET, MASTER or MODE, this must still play the
		// same stereo samples at the same volume and fractional rate.
		const uint32_t next_onset = s.progress().horizon + period;
		burst(next_onset, 8, second_frames);
		s.until([=](Progress p) { return p.playing >= next_onset + second_frames + period; });
		s.op(close_voice); // Close the SDL disk stream and flush the file.
		s.free();
	}

	size_t bytes = 0;
	const auto *data = static_cast<const uint8_t *>(SDL_LoadFile(capture, &bytes));
	assert(data && bytes % 4 == 0);
	const size_t frames = bytes / 4;
	const auto read_frame = [=](size_t i) {
		const auto signed_le16 = [](const uint8_t *p) {
			return ((p[0] | p[1] << 8) ^ 0x8000) - 0x8000;
		};
		return Stereo{signed_le16(data + 4 * i), signed_le16(data + 4 * i + 2)};
	};
	const Stereo silence{};
	size_t at = 0;
	for (const auto length : {first_frames, second_frames}) {
		size_t silent = 0;
		while (at < frames && read_frame(at) == silence) {
			++at;
			++silent;
		}
		assert(silent >= onset && at + length + 16 <= frames);
		for (unsigned i = 0; i < length; ++i, ++at) {
			const auto actual = read_frame(at), expected = expected_pcm(i);
			if (actual != expected)
				std::fprintf(stderr, "captured frame %u of %u: %d,%d, expected %d,%d\n",
					i, length, actual[0], actual[1], expected[0], expected[1]);
			assert(actual == expected);
		}
		for (unsigned i = 0; i < 16; ++i)
			assert(read_frame(at + i) == silence);
	}
	SDL_free(const_cast<uint8_t *>(data));
}
} // namespace

int main(int argc, char **argv)
{
	assert(argc == 1 || argc == 2);
	if (!SDL_Init(SDL_INIT_AUDIO)) {
		std::fprintf(stderr, "SDL audio init: %s\n", SDL_GetError());
		return 1;
	}
	assert(std::strcmp(SDL_GetCurrentAudioDriver(), argc == 2 ? "disk" : "dummy") == 0);
	if (argc == 2) {
		check_captured_audio(argv[1]);
	} else {
		Mailbox z2(z2_size);
		check_ring(z2);
		check_heartbeat(z2);
		Mailbox z3(z3_size);
		check_ring(z3);
		check_release_and_reset(z3);
	}
	SDL_Quit();
}
