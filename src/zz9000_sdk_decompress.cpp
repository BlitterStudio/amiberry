/*
 * ZZ9000 SDK decompression service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "zz9000_sdk_decompress.h"

#include "zz9000_sdk.h"
#include "zz9000_sdk_internal.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <zlib.h>

namespace zz9000_sdk {
namespace {

constexpr uint16_t decompress = 0x0600;
constexpr uint16_t decompress_test = 0x0601;
constexpr uint16_t stream_begin = 0x0602;
constexpr uint16_t stream_read = 0x0603;
constexpr uint16_t stream_close = 0x0604;
constexpr uint16_t stream_feed = 0x0605;
constexpr uint16_t payload_size = 48;
constexpr uint16_t internal_error = 0xffff;
constexpr uint32_t invalid_handle = 0xffffffff;
constexpr uint32_t expect_end = 1u << 0;
constexpr uint32_t feed_input = 1u << 1;
constexpr uint32_t feed_eof = 1u << 0;
constexpr uint32_t stream_end = 1u << 0;
constexpr uint32_t checksum_valid = 1u << 1;
constexpr uint32_t need_input = 1u << 2;

int window_bits(uint32_t algorithm)
{
	switch (algorithm) {
	case 1: return -MAX_WBITS;      // Raw DEFLATE
	case 2: return MAX_WBITS;       // zlib
	case 3: return MAX_WBITS + 16;  // gzip
	default: return 0;
	}
}

struct BufferSpan {
	uint32_t handle = 0;
	uint32_t offset = 0;
	uint32_t length = 0;

	bool valid(const Engine &engine) const
	{
		const uint32_t size = engine.buffer_length(handle);
		return length && offset <= size && length <= size - offset;
	}

	// Both spans have passed valid(), so their ends fit in u32.
	bool overlaps(const BufferSpan &other) const
	{
		return handle == other.handle && offset < other.offset + other.length &&
		       other.offset < offset + length;
	}
};

BufferSpan read_span(const uint8_t *p)
{
	return {be32(p), be32(p + 4), be32(p + 8)};
}

class Decoder {
public:
	Decoder(int bits, uint32_t limit)
		: limit_(limit), initialized_(inflateInit2(&stream_, bits) == Z_OK)
	{
	}

	~Decoder()
	{
		if (initialized_)
			inflateEnd(&stream_);
	}

	Decoder(const Decoder &) = delete;
	Decoder &operator=(const Decoder &) = delete;

	bool initialized() const { return initialized_; }

	uint16_t read(const uint8_t *input, BufferSpan &source, bool eof,
	              uint8_t *output, uint32_t capacity)
	{
		for (;;) {
			// With the output limit reached, inflate still needs a nonempty
			// destination to finish a block or validate a split trailer. A byte
			// written to this probe proves overflow; it is not guest output.
			uint8_t probe;
			const bool probing = written == limit_;
			const uint32_t room = probing ? 1u : std::min(capacity, limit_ - written);
			uint8_t *target = probing ? &probe : output;
			stream_.next_in = source.length ? const_cast<uint8_t *>(input + source.offset) : nullptr;
			stream_.avail_in = source.length;
			stream_.next_out = target;
			stream_.avail_out = room;
			const int rc = inflate(&stream_, Z_NO_FLUSH);
			const uint32_t used = source.length - stream_.avail_in;
			const uint32_t produced = room - stream_.avail_out;
			stream_.next_in = nullptr;
			stream_.next_out = nullptr;

			source.offset += used;
			source.length -= used;
			consumed += used;
			if (produced) {
				if (probing)
					return no_memory;
				written += produced;
				checksum = static_cast<uint32_t>(crc32(checksum, target, produced));
			}
			if (rc == Z_STREAM_END) {
				finished = true;
				return ok;
			}
			if (rc == Z_MEM_ERROR)
				return no_memory;
			if (rc != Z_OK && rc != Z_BUF_ERROR)
				return bad_request;
			if (!probing && written == limit_)
				continue;
			if ((!eof && !source.length) || (rc == Z_OK && (used || produced)))
				return ok;
			return bad_request;
		}
	}

	uint32_t consumed = 0;
	uint32_t written = 0;
	uint32_t checksum = 0;
	bool finished = false;

private:
	uint32_t limit_;
	z_stream stream_{};
	bool initialized_;
};

void write_result(uint8_t *reply, uint16_t *length, const Decoder &decoder,
                  uint32_t written, uint32_t algorithm, uint32_t flags,
                  uint32_t session = 0)
{
	*length = payload_size;
	std::memset(reply, 0, payload_size);
	if (session) {
		put32(reply, session);
		reply += 4;
	}
	put32(reply, decoder.consumed);
	put32(reply + 4, written);
	put32(reply + 8, decoder.checksum);
	put32(reply + 12, algorithm);
	put32(reply + 16, flags);
}

uint16_t test_member(Decoder &decoder, const uint8_t *input, BufferSpan &source)
{
	std::array<uint8_t, 32768> scratch;
	while (!decoder.finished) {
		const auto status = decoder.read(input, source, true, scratch.data(), scratch.size());
		if (status != ok)
			return status;
	}
	return ok;
}

uint16_t decode_member(Engine &engine, bool test, const uint8_t *request,
                       uint8_t *reply, uint16_t *reply_length)
{
	BufferSpan source = read_span(request);
	const BufferSpan dest = test ? BufferSpan{} : read_span(request + 12);
	const auto *input = engine.buffer_data(source.handle);
	auto *output = test ? nullptr : engine.buffer_data(dest.handle);
	if (!input || (!test && !output))
		return bad_handle;
	const uint32_t limit = test ? be32(request + 12) : dest.length;
	if (!limit || !source.valid(engine) ||
	    (!test && (!dest.valid(engine) || source.overlaps(dest))))
		return bad_request;

	const uint32_t algorithm = be32(request + (test ? 16 : 24));
	const uint32_t flags = be32(request + (test ? 20 : 28));
	const int bits = window_bits(algorithm);
	if (!bits || (flags & ~expect_end))
		return unsupported;

	Decoder decoder(bits, limit);
	if (!decoder.initialized())
		return internal_error;
	const auto status = test ? test_member(decoder, input, source)
	                         : decoder.read(input, source, true, output + dest.offset, limit);
	if (status != ok)
		return status;
	if (!decoder.finished)
		return bad_request;
	write_result(reply, reply_length, decoder, decoder.written, algorithm, stream_end | checksum_valid);
	return ok;
}

} // namespace

struct Decompression::Session {
	Session(int bits, uint32_t limit, BufferSpan source, uint32_t algorithm,
	        uint16_t owner, bool feed_mode)
		: decoder(bits, limit), source(source), algorithm(algorithm), owner(owner),
		  feed_mode(feed_mode), eof(!feed_mode)
	{
	}

	Decoder decoder;
	BufferSpan source;
	uint32_t algorithm;
	uint32_t id = 0;
	uint16_t owner;
	bool feed_mode;
	bool eof;
};

Decompression::Decompression() = default;
Decompression::~Decompression() = default;

std::unique_ptr<Decompression::Session> *Decompression::find_session(uint32_t id)
{
	for (auto &slot : sessions_)
		if (slot && slot->id == id)
			return &slot;
	return nullptr;
}

void Decompression::release_client(uint16_t owner)
{
	for (auto &slot : sessions_)
		if (slot && slot->owner == owner)
			slot.reset();
}

uint16_t Decompression::dispatch(Engine &engine, uint16_t owner, uint16_t opcode,
                                 const uint8_t *request, uint16_t length,
                                 uint8_t *reply, uint16_t *reply_length)
{
	*reply_length = 0;
	if (length < payload_size)
		return bad_request;
	if (opcode == decompress || opcode == decompress_test)
		return decode_member(engine, opcode == decompress_test, request, reply, reply_length);

	if (opcode == stream_begin) {
		const BufferSpan source = read_span(request);
		const uint32_t limit = be32(request + 12);
		const uint32_t algorithm = be32(request + 16);
		const uint32_t flags = be32(request + 20);
		const bool fed = (flags & feed_input) != 0;
		if (!limit)
			return bad_request;
		if (fed) {
			if (source.handle != invalid_handle || source.offset || source.length)
				return bad_request;
		} else {
			if (!engine.buffer_data(source.handle))
				return bad_handle;
			if (!source.valid(engine))
				return bad_request;
		}
		const int bits = window_bits(algorithm);
		if (!bits || (flags & ~(expect_end | feed_input)))
			return unsupported;

		for (auto &slot : sessions_) {
			if (slot)
				continue;
			slot.reset(new (std::nothrow) Session(bits, limit, source, algorithm, owner, fed));
			if (!slot)
				return no_memory;
			if (!slot->decoder.initialized()) {
				slot.reset();
				return internal_error;
			}
			do {
				++last_session_;
			} while (!last_session_ || find_session(last_session_));
			slot->id = last_session_;
			write_result(reply, reply_length, slot->decoder, 0, algorithm, 0, slot->id);
			return ok;
		}
		return busy;
	}

	const uint32_t id = be32(request);
	if (opcode == stream_close) {
		if (!id || be32(request + 4))
			return bad_request;
		auto *slot = find_session(id);
		if (!slot || (*slot)->owner != owner)
			return bad_handle;
		slot->reset();
		return ok;
	}

	// READ and FEED validate their buffer and request fields before the session.
	const BufferSpan span = read_span(request + 4);
	auto *data = engine.buffer_data(span.handle);
	if (!data)
		return bad_handle;
	const uint32_t flags = be32(request + 16);
	const uint32_t allowed_flags = opcode == stream_feed ? feed_eof : 0;
	if (!id || (flags & ~allowed_flags) || !span.valid(engine))
		return bad_request;
	auto *slot = find_session(id);
	if (!slot || (*slot)->owner != owner)
		return bad_handle;
	auto &session = **slot;
	auto &decoder = session.decoder;
	if (decoder.finished)
		return bad_request;

	if (opcode == stream_feed) {
		if (!session.feed_mode || session.eof || session.source.length ||
		    span.length > UINT32_MAX - decoder.consumed)
			return bad_request;
		session.source = span;
		session.eof = (flags & feed_eof) != 0;
		write_result(reply, reply_length, decoder, 0, session.algorithm, need_input, id);
		return ok;
	}

	const uint8_t *input = nullptr;
	if (session.source.length) {
		input = session.source.handle == span.handle ? data : engine.buffer_data(session.source.handle);
		if (!input)
			return bad_handle;
		if (!session.source.valid(engine) || session.source.overlaps(span))
			return bad_request;
	}
	const uint32_t before = decoder.written;
	if (session.source.length || session.eof) {
		const auto status = decoder.read(input, session.source, session.eof,
		                                 data + span.offset, span.length);
		if (status != ok) {
			slot->reset();
			return status;
		}
	}
	const uint32_t result_flags = decoder.finished ? stream_end | checksum_valid :
	                              !session.source.length && !session.eof ? need_input : 0;
	write_result(reply, reply_length, decoder, decoder.written - before,
	             session.algorithm, result_flags, id);
	return ok;
}

} // namespace zz9000_sdk
