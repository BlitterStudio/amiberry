/*
 * ZZ9000 SDK decompression service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "zz9000_sdk_decompress.h"

#include "zz9000_sdk.h"
#include "zz9000_sdk_internal.h"

#include "archivers/7z/Lzma2Dec.h"
#include "public/lha_decoder.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <variant>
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
constexpr uint32_t lzma_alone = 5;
constexpr uint32_t lzma2 = 6;
constexpr uint32_t alone_header_size = LZMA_PROPS_SIZE + 8;
constexpr size_t max_lzma_dictionary = 64 * 1024 * 1024;

int window_bits(uint32_t algorithm)
{
	switch (algorithm) {
	case 1: return -MAX_WBITS;      // Raw DEFLATE
	case 2: return MAX_WBITS;       // zlib
	case 3: return MAX_WBITS + 16;  // gzip
	default: return 0;
	}
}

bool is_lzma(uint32_t algorithm)
{
	return algorithm == lzma_alone || algorithm == lzma2;
}

bool supports_algorithm(uint32_t algorithm)
{
	return window_bits(algorithm) || is_lzma(algorithm);
}

const LHADecoderType *lzh_decoder_type(uint32_t algorithm)
{
	switch (algorithm) {
	case 7: return lha_decoder_for_name("-lh1-");
	case 8: return lha_decoder_for_name("-lh5-");
	case 9: return lha_decoder_for_name("-lh6-");
	case 10: return lha_decoder_for_name("-lh7-");
	default: return nullptr;
	}
}

struct BufferSpan {
	uint32_t handle = 0;
	uint32_t offset = 0;
	uint32_t length = 0;

	bool valid(const Engine &engine, bool allow_empty = false) const
	{
		const uint32_t size = engine.buffer_length(handle);
		return (length || allow_empty) && offset <= size && length <= size - offset;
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

void *allocate_lzma(void *, size_t size)
{
	// 7z rounds its dictionary size before calling this allocator. Its only
	// other allocation is the probability table, bounded by the properties.
	return size <= max_lzma_dictionary ? std::malloc(size) : nullptr;
}

void free_lzma(void *, void *address)
{
	std::free(address);
}

ISzAlloc lzma_allocator{allocate_lzma, free_lzma};

uint16_t lzma_error(SRes status)
{
	switch (status) {
	case SZ_OK: return ok;
	case SZ_ERROR_MEM: return no_memory;
	case SZ_ERROR_UNSUPPORTED: return unsupported;
	default: return bad_request;
	}
}

struct DecodeStep {
	uint32_t used;
	uint32_t produced;
	uint16_t error;
	bool finished;
	bool needs_input = false;
};

class LzmaDecoder {
public:
	explicit LzmaDecoder(bool second) : second_(second) {}
	~LzmaDecoder() { LzmaDec_Free(&stream_.decoder, &lzma_allocator); }

	LzmaDecoder(const LzmaDecoder &) = delete;
	LzmaDecoder &operator=(const LzmaDecoder &) = delete;

	uint32_t header_size() const { return second_ ? 1 : alone_header_size; }
	bool initialized() const { return stream_.decoder.dic != nullptr; }
	bool known_size() const { return known_size_; }

	uint16_t initialize(const uint8_t *properties, uint32_t &limit)
	{
		if (second_) {
			const auto rc = Lzma2Dec_Allocate(&stream_, properties[0], &lzma_allocator);
			if (rc == SZ_OK)
				Lzma2Dec_Init(&stream_);
			return lzma_error(rc);
		}

		uint64_t size = 0;
		for (unsigned i = 0; i < 8; ++i)
			size |= static_cast<uint64_t>(properties[LZMA_PROPS_SIZE + i]) << (8 * i);
		known_size_ = size != UINT64_MAX;
		if (known_size_) {
			if (size > limit)
				return no_memory;
			limit = static_cast<uint32_t>(size);
		}
		const auto rc = LzmaDec_Allocate(&stream_.decoder, properties, LZMA_PROPS_SIZE,
		                                 &lzma_allocator);
		if (rc == SZ_OK)
			LzmaDec_Init(&stream_.decoder);
		return lzma_error(rc);
	}

	DecodeStep decode(const uint8_t *input, uint32_t length, uint8_t *output,
	                  uint32_t room, bool at_known_end)
	{
		// 7z performs pointer arithmetic even on a zero-length input.
		constexpr uint8_t empty = 0;
		if (!input)
			input = &empty;
		SizeT used = length, produced = room;
		ELzmaStatus status;
		const auto mode = at_known_end ? LZMA_FINISH_END : LZMA_FINISH_ANY;
		const auto rc = second_
			? Lzma2Dec_DecodeToBuf(&stream_, output, &produced, input, &used, mode, &status)
			: LzmaDec_DecodeToBuf(&stream_.decoder, output, &produced, input, &used, mode, &status);
		return {static_cast<uint32_t>(used), static_cast<uint32_t>(produced), lzma_error(rc),
		        status == LZMA_STATUS_FINISHED_WITH_MARK ||
		            (at_known_end && status == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK),
		        status == LZMA_STATUS_NEEDS_MORE_INPUT};
	}

	std::array<uint8_t, alone_header_size> header;

private:
	// LZMA2 embeds the same CLzmaDec used by LZMA-alone.
	CLzma2Dec stream_{};
	bool second_;
	bool known_size_ = false;
};

DecodeStep decode_zlib(z_stream &stream, const uint8_t *input, uint32_t length,
                       uint8_t *output, uint32_t room)
{
	stream.next_in = const_cast<uint8_t *>(input);
	stream.avail_in = length;
	stream.next_out = output;
	stream.avail_out = room;
	const int rc = inflate(&stream, Z_NO_FLUSH);
	const uint32_t used = length - stream.avail_in;
	const uint32_t produced = room - stream.avail_out;
	stream.next_in = nullptr;
	stream.next_out = nullptr;
	const uint16_t error = rc == Z_MEM_ERROR ? no_memory :
		(rc == Z_OK || rc == Z_STREAM_END || rc == Z_BUF_ERROR) ? ok : bad_request;
	return {used, produced, error, rc == Z_STREAM_END};
}

class Decoder {
public:
	Decoder(uint32_t algorithm, uint32_t limit) : limit_(limit)
	{
		if (is_lzma(algorithm))
			codec_.emplace<LzmaDecoder>(algorithm == lzma2);
		else
			zlib_initialized_ = inflateInit2(&std::get<z_stream>(codec_), window_bits(algorithm)) == Z_OK;
	}

	~Decoder()
	{
		if (zlib_initialized_)
			inflateEnd(&std::get<z_stream>(codec_));
	}

	Decoder(const Decoder &) = delete;
	Decoder &operator=(const Decoder &) = delete;

	uint16_t begin(const uint8_t *input, BufferSpan &source)
	{
		const auto *lzma = std::get_if<LzmaDecoder>(&codec_);
		if (!lzma)
			return zlib_initialized_ ? ok : internal_error;
		if (!source.length)
			return ok; // Feed mode.
		if (source.length <= lzma->header_size())
			return bad_request;
		return accept_input(input, source, true);
	}

	uint16_t accept_input(const uint8_t *input, BufferSpan &source, bool eof)
	{
		auto *lzma = std::get_if<LzmaDecoder>(&codec_);
		if (!lzma || lzma->initialized())
			return ok;
		const uint32_t size = lzma->header_size();
		const uint32_t remaining = size - consumed;
		const uint32_t used = std::min(source.length, remaining);
		const uint8_t *properties = input + source.offset;
		if (used != size) {
			std::memcpy(lzma->header.data() + consumed, properties, used);
			properties = lzma->header.data();
		}
		consume(source, used);
		if (used != remaining)
			return eof ? bad_request : ok;
		return lzma->initialize(properties, limit_);
	}

	uint16_t read(const uint8_t *input, BufferSpan &source, bool eof,
	              uint8_t *output, uint32_t capacity)
	{
		auto *lzma = std::get_if<LzmaDecoder>(&codec_);
		const bool known_size = lzma && lzma->known_size();
		for (;;) {
			const uint32_t remaining = limit_ - written;
			// A declared LZMA size needs FINISH_END even with zero room.
			// For a caller limit, a private byte distinguishes overflow from
			// a split terminator or malformed input without writing past it.
			uint8_t probe;
			const bool probing = !remaining && !known_size;
			const uint32_t room = probing ? 1u : std::min(capacity, remaining);
			uint8_t *target = probing ? &probe : output;
			const uint8_t *next = source.length ? input + source.offset : nullptr;
			const auto step = lzma
				? lzma->decode(next, source.length, target, room, known_size && room == remaining)
				: decode_zlib(std::get<z_stream>(codec_), next, source.length, target, room);

			consume(source, step.used);
			if (step.produced) {
				if (probing)
					return no_memory;
				written += step.produced;
				checksum = static_cast<uint32_t>(crc32(checksum, target, step.produced));
			}
			if (step.error != ok)
				return step.error;
			if (step.finished) {
				if (known_size && written != limit_)
					return bad_request;
				finished = true;
				return ok;
			}
			if (step.needs_input)
				return !eof && !source.length ? ok : bad_request;
			if (remaining && written == limit_)
				continue;
			if ((!eof && !source.length) || step.used || step.produced)
				return ok;
			return bad_request;
		}
	}

	uint32_t consumed = 0;
	uint32_t written = 0;
	uint32_t checksum = 0;
	bool finished = false;

private:
	void consume(BufferSpan &source, uint32_t used)
	{
		source.offset += used;
		source.length -= used;
		consumed += used;
	}

	uint32_t limit_;
	std::variant<z_stream, LzmaDecoder> codec_;
	bool zlib_initialized_ = false;
};

struct DecodeResult {
	uint32_t consumed;
	uint32_t written;
	uint32_t checksum;
};

void write_result(uint8_t *reply, uint16_t *length, const DecodeResult &result,
                  uint32_t algorithm, uint32_t flags,
                  uint32_t session = 0)
{
	*length = payload_size;
	std::memset(reply, 0, payload_size);
	if (session) {
		put32(reply, session);
		reply += 4;
	}
	put32(reply, result.consumed);
	put32(reply + 4, result.written);
	put32(reply + 8, result.checksum);
	put32(reply + 12, algorithm);
	put32(reply + 16, flags);
}

struct LzhInput {
	const uint8_t *next;
	uint32_t remaining;
};

size_t read_lzh_input(void *buffer, size_t length, void *opaque)
{
	auto &input = *static_cast<LzhInput *>(opaque);
	if (!length || !input.remaining)
		return 0;
	// Short reads are retried as needed by Lhasa's bit reader, which otherwise
	// fills up to four bytes even when it needs only one.
	*static_cast<uint8_t *>(buffer) = *input.next++;
	--input.remaining;
	return 1;
}

uint16_t decode_lzh_member(const LHADecoderType *type, const uint8_t *input, uint32_t length,
                           uint8_t *output, uint32_t output_length, DecodeResult &result)
{
	LzhInput source{input, length};
	std::unique_ptr<LHADecoder, decltype(&lha_decoder_free)> decoder(
		lha_decoder_new(type, read_lzh_input, &source, output_length), lha_decoder_free);
	if (!decoder)
		return no_memory;

	// LZH has no end marker. The declared size must finish a whole token
	// and leave no unread packed bytes.
	if (lha_decoder_read(decoder.get(), output, output_length) != output_length ||
	    lha_decoder_has_pending_output(decoder.get()) || source.remaining)
		return bad_request;
	result = {length, output_length, lha_decoder_get_crc(decoder.get())};
	return ok;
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
	const uint32_t algorithm = be32(request + (test ? 16 : 24));
	const auto *lzh = test ? nullptr : lzh_decoder_type(algorithm);
	const uint32_t limit = test ? be32(request + 12) : dest.length;
	// As on the card, validate handles and ranges before flags, even for an empty member.
	const bool empty_lzh = lzh && !source.length && !dest.length;
	if ((!limit && !empty_lzh) || !source.valid(engine, empty_lzh) ||
	    (!test && (!dest.valid(engine, empty_lzh) || source.overlaps(dest))))
		return bad_request;

	const uint32_t flags = be32(request + (test ? 20 : 28));
	if ((!lzh && !supports_algorithm(algorithm)) || (flags & ~expect_end))
		return unsupported;

	if (lzh) {
		DecodeResult result{};
		if (!empty_lzh) {
			const auto status = decode_lzh_member(lzh, input + source.offset, source.length,
			                                      output + dest.offset, limit, result);
			if (status != ok)
				return status;
		}
		write_result(reply, reply_length, result, algorithm, stream_end | checksum_valid);
		return ok;
	}

	Decoder decoder(algorithm, limit);
	const auto init_status = decoder.begin(input, source);
	if (init_status != ok)
		return init_status;
	const auto status = test ? test_member(decoder, input, source)
	                         : decoder.read(input, source, true, output + dest.offset, limit);
	if (status != ok)
		return status;
	if (!decoder.finished)
		return bad_request;
	write_result(reply, reply_length, {decoder.consumed, decoder.written, decoder.checksum},
	             algorithm, stream_end | checksum_valid);
	return ok;
}

} // namespace

struct Decompression::Session {
	Session(uint32_t limit, BufferSpan source, uint32_t algorithm, uint16_t owner, bool feed_mode)
		: decoder(algorithm, limit), source(source), algorithm(algorithm), owner(owner),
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
		const uint8_t *input = nullptr;
		if (!limit)
			return bad_request;
		if (fed) {
			if (source.handle != invalid_handle || source.offset || source.length)
				return bad_request;
		} else {
			input = engine.buffer_data(source.handle);
			if (!input)
				return bad_handle;
			if (!source.valid(engine))
				return bad_request;
		}
		if (!supports_algorithm(algorithm) || (flags & ~(expect_end | feed_input)))
			return unsupported;

		for (auto &slot : sessions_) {
			if (slot)
				continue;
			slot.reset(new (std::nothrow) Session(limit, source, algorithm, owner, fed));
			if (!slot)
				return no_memory;
			const auto status = slot->decoder.begin(input, slot->source);
			if (status != ok) {
				slot.reset();
				return status;
			}
			do {
				++last_session_;
			} while (!last_session_ || find_session(last_session_));
			slot->id = last_session_;
			write_result(reply, reply_length, {}, algorithm, 0, slot->id);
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
		const auto status = decoder.accept_input(data, session.source, session.eof);
		if (status != ok) {
			slot->reset();
			return status;
		}
		write_result(reply, reply_length, {decoder.consumed, 0, decoder.checksum},
		             session.algorithm, need_input, id);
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
	write_result(reply, reply_length, {decoder.consumed, decoder.written - before, decoder.checksum},
	             session.algorithm, result_flags, id);
	return ok;
}

} // namespace zz9000_sdk
