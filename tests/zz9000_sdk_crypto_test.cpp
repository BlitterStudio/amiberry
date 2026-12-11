// ZZ9000 SDK crypto offload through the mailbox, the way zz9k.library's crypto
// calls reach it: service 0x0800 with HASH, STREAM, AEAD and KX. An operation
// may change only the bytes it reports.
#include "zz9000_sdk.h"
#include "zz9000_sdk_test_mailbox.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <utility>
#include <vector>

#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
#include <openssl/err.h>
#include <openssl/evp.h>
#endif

namespace {
uint16_t get16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
uint32_t get32(const uint8_t *p) { return (uint32_t(get16(p)) << 16) | get16(p + 2); }
void put16(uint8_t *p, uint16_t n) { p[0] = n >> 8; p[1] = n; }
void put32(uint8_t *p, uint32_t n) { put16(p, n >> 16); put16(p + 2, n); }

constexpr uint16_t unsupported = 3, bad_request = 4, bad_handle = 5, io_error = 9,
                   not_found = 10;
constexpr uint32_t service = 0x0800, capability = 1u << 8, invalid_handle = 0xffffffffu;
constexpr uint32_t alloc_shared = 0x0100, free_shared = 0x0101, mem_copy = 0x0103;
constexpr uint32_t sha256 = 2; // ZZ9KCryptoHashAlgorithm
constexpr uint32_t text_size = 256, out_size = 2112;
// No field of any descriptor below starts at offset zero.
constexpr uint32_t text_at = 3, out_at = 5;

struct Mailbox {
	std::vector<uint8_t> board;
	zz9000_sdk::Engine sdk;
	uint8_t *mb;
	uint32_t entries;
	uint32_t request_id = 0;
	uint32_t completion_head = 0;

	explicit Mailbox(uint32_t size)
		: board(size), sdk(board.data(), size),
		  mb(zz9000_test_mailbox(sdk, board.data())), entries(get32(mb + 16)) {}

	// Puts one request in the next free slot. The card runs it, and whatever was
	// queued behind it, at the next poll; the id tells their completions apart.
	uint32_t enqueue(uint16_t opcode, const uint8_t *payload, uint16_t length,
	                 uint32_t cookie = 0)
	{
		uint8_t *request = mb + get32(mb + 12) + get32(mb + 24) * 64;
		for (int i = 0; i < 64; ++i)
			request[i] = 0;
		put32(request, ++request_id);
		put16(request + 4, opcode);
		put16(request + 10, length);
		put32(request + 12, cookie);
		for (uint16_t i = 0; i < length && i < 48; ++i)
			request[16 + i] = payload[i];
		put32(mb + 24, (get32(mb + 24) + 1) % entries);
		return request_id;
	}

	// Takes the next completion, which must answer request `id`.
	const uint8_t *complete(uint32_t id, uint16_t opcode, uint16_t expected_status)
	{
		const uint8_t *reply = mb + get32(mb + 28) + completion_head * 64;
		assert(get32(reply) == id && get16(reply + 4) == opcode);
		if (get16(reply + 6) != expected_status)
			fprintf(stderr, "status mismatch: opcode=0x%04x expected=%u got=%u\n",
				opcode, expected_status, get16(reply + 6));
		assert(get16(reply + 6) == expected_status);
		completion_head = (completion_head + 1) % entries;
		put32(mb + 36, completion_head);
		return reply;
	}

	const uint8_t *call(uint16_t opcode, const uint8_t *payload, uint16_t length,
	                    uint16_t expected_status = 0)
	{
		const uint32_t id = enqueue(opcode, payload, length);
		sdk.poll();
		return complete(id, opcode, expected_status);
	}
};

void pack(uint8_t *request, std::initializer_list<uint32_t> words)
{
	std::memset(request, 0, 48);
	for (const uint32_t value : words) {
		put32(request, value);
		request += 4;
	}
}

// A request of big-endian words, `length` bytes long.
const uint8_t *words(Mailbox &mailbox, uint16_t opcode, uint16_t length,
                     std::initializer_list<uint32_t> list, uint16_t status = 0)
{
	uint8_t request[48];
	pack(request, list);
	return mailbox.call(opcode, request, length, status);
}

// A full descriptor. The reply starts with its 16-byte header.
const uint8_t *send(Mailbox &mailbox, uint16_t opcode,
                    std::initializer_list<uint32_t> descriptor, uint16_t status = 0)
{
	return words(mailbox, opcode, 48, descriptor, status);
}

const uint8_t *bytes(const char *text)
{
	return reinterpret_cast<const uint8_t *>(text);
}

#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
constexpr uint16_t hash_op = 0x0800, stream_op = 0x0801, aead_op = 0x0802, kx_op = 0x0803;
constexpr uint32_t x25519 = 1, p256 = 2; // ZZ9KCryptoKXAlgorithm
constexpr uint16_t verify_op = 0x0804;
constexpr uint32_t ecdsa_p256 = 1; // ZZ9KCryptoVerifyAlgorithm
constexpr uint32_t p256_keygen_flag = 1;
constexpr uint32_t sha1 = 1, poly1305 = 6;
constexpr uint32_t hmac = 1; // ZZ9K_CRYPTO_HASH_FLAG_HMAC
constexpr uint32_t chacha20 = 1, chacha20_poly1305 = 1;
constexpr uint32_t aes128_gcm = 2, aes256_gcm = 3;
constexpr uint32_t decrypt = 1; // ZZ9K_CRYPTO_AEAD_FLAG_DECRYPT
constexpr uint32_t aes_gcm_service_flag = 1u << 20;
constexpr uint32_t x25519_service_flag = 1u << 16;
constexpr uint32_t p256_service_flags = (1u << 17) | (1u << 21);
constexpr uint32_t ecdsa_service_flag = 1u << 18;
constexpr uint32_t host_window = 1, card_only = 2; // ZZ9K_ALLOC_SHARED flags
constexpr uint8_t sentinel = 0xa5;

// Published answers: FIPS 180-2 A.1 and B.1 for the hashes, RFC 2202 and
// RFC 4231 test case 1 for HMAC, RFC 8439 2.3.2, 2.4.2, 2.5.2 and 2.8.2 for
// ChaCha20, Poly1305 and ChaCha20-Poly1305.
constexpr char abc[] = "abc", hi_there[] = "Hi There";
constexpr char forum[] = "Cryptographic Forum Research Group";
constexpr char sunscreen[] = "Ladies and Gentlemen of the class of '99: If I could "
	"offer you only one tip for the future, sunscreen would be it.";
constexpr uint32_t sunscreen_size = sizeof(sunscreen) - 1;

constexpr uint8_t hmac_key[20] = {
	0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
	0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
};
constexpr uint8_t sha1_abc[] = {
	0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e, 0x25, 0x71,
	0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d,
};
constexpr uint8_t sha256_abc[] = {
	0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde,
	0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
	0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
};
// SHA-256 of 'a' repeated a million times (RFC 6234 8.5).
constexpr uint8_t sha256_million_a[] = {
	0xcd, 0xc7, 0x6e, 0x5c, 0x99, 0x14, 0xfb, 0x92, 0x81, 0xa1, 0xc7, 0xe2,
	0x84, 0xd7, 0x3e, 0x67, 0xf1, 0x80, 0x9a, 0x48, 0xa4, 0x97, 0x20, 0x0e,
	0x04, 0x6d, 0x39, 0xcc, 0xc7, 0x11, 0x2c, 0xd0,
};
constexpr uint8_t hmac_sha1_hi_there[] = {
	0xb6, 0x17, 0x31, 0x86, 0x55, 0x05, 0x72, 0x64, 0xe2, 0x8b, 0xc0, 0xb6,
	0xfb, 0x37, 0x8c, 0x8e, 0xf1, 0x46, 0xbe, 0x00,
};
constexpr uint8_t hmac_sha256_hi_there[] = {
	0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53, 0x5c, 0xa8, 0xaf, 0xce,
	0xaf, 0x0b, 0xf1, 0x2b, 0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
	0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7,
};
constexpr uint8_t poly1305_key[] = {
	0x85, 0xd6, 0xbe, 0x78, 0x57, 0x55, 0x6d, 0x33, 0x7f, 0x44, 0x52, 0xfe,
	0x42, 0xd5, 0x06, 0xa8, 0x01, 0x03, 0x80, 0x8a, 0xfb, 0x0d, 0xb2, 0xfd,
	0x4a, 0xbf, 0xf6, 0xaf, 0x41, 0x49, 0xf5, 0x1b,
};
constexpr uint8_t poly1305_tag[] = {
	0xa8, 0x06, 0x1d, 0xc1, 0x30, 0x51, 0x36, 0xc6, 0xc2, 0x2b, 0x8b, 0xaf,
	0x0c, 0x01, 0x27, 0xa9,
};
constexpr uint8_t chacha_key[32] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
	0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
	0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
};
constexpr uint8_t chacha_nonce[12] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4a, 0x00, 0x00, 0x00, 0x00,
};
constexpr uint8_t chacha_block_nonce[12] = {
	0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x4a, 0x00, 0x00, 0x00, 0x00,
};
constexpr uint8_t chacha_block[64] = {
	0x10, 0xf1, 0xe7, 0xe4, 0xd1, 0x3b, 0x59, 0x15, 0x50, 0x0f, 0xdd, 0x1f,
	0xa3, 0x20, 0x71, 0xc4, 0xc7, 0xd1, 0xf4, 0xc7, 0x33, 0xc0, 0x68, 0x03,
	0x04, 0x22, 0xaa, 0x9a, 0xc3, 0xd4, 0x6c, 0x4e, 0xd2, 0x82, 0x64, 0x46,
	0x07, 0x9f, 0xaa, 0x09, 0x14, 0xc2, 0xd7, 0x05, 0xd9, 0x8b, 0x02, 0xa2,
	0xb5, 0x12, 0x9c, 0xd1, 0xde, 0x16, 0x4e, 0xb9, 0xcb, 0xd0, 0x83, 0xe8,
	0xa2, 0x50, 0x3c, 0x4e,
};
// RFC 8439 A.1 test 1: the zero key and nonce at counter 0.
constexpr uint8_t chacha_zero_block[64] = {
	0x76, 0xb8, 0xe0, 0xad, 0xa0, 0xf1, 0x3d, 0x90, 0x40, 0x5d, 0x6a, 0xe5,
	0x53, 0x86, 0xbd, 0x28, 0xbd, 0xd2, 0x19, 0xb8, 0xa0, 0x8d, 0xed, 0x1a,
	0xa8, 0x36, 0xef, 0xcc, 0x8b, 0x77, 0x0d, 0xc7, 0xda, 0x41, 0x59, 0x7c,
	0x51, 0x57, 0x48, 0x8d, 0x77, 0x24, 0xe0, 0x3f, 0xb8, 0xd8, 0x4a, 0x37,
	0x6a, 0x43, 0xb8, 0xf4, 0x15, 0x18, 0xa1, 0x1c, 0xc3, 0x87, 0xb6, 0x69,
	0xb2, 0xee, 0x65, 0x86,
};
constexpr uint8_t sunscreen_cipher[114] = {
	0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80, 0x41, 0xba, 0x07, 0x28,
	0xdd, 0x0d, 0x69, 0x81, 0xe9, 0x7e, 0x7a, 0xec, 0x1d, 0x43, 0x60, 0xc2,
	0x0a, 0x27, 0xaf, 0xcc, 0xfd, 0x9f, 0xae, 0x0b, 0xf9, 0x1b, 0x65, 0xc5,
	0x52, 0x47, 0x33, 0xab, 0x8f, 0x59, 0x3d, 0xab, 0xcd, 0x62, 0xb3, 0x57,
	0x16, 0x39, 0xd6, 0x24, 0xe6, 0x51, 0x52, 0xab, 0x8f, 0x53, 0x0c, 0x35,
	0x9f, 0x08, 0x61, 0xd8, 0x07, 0xca, 0x0d, 0xbf, 0x50, 0x0d, 0x6a, 0x61,
	0x56, 0xa3, 0x8e, 0x08, 0x8a, 0x22, 0xb6, 0x5e, 0x52, 0xbc, 0x51, 0x4d,
	0x16, 0xcc, 0xf8, 0x06, 0x81, 0x8c, 0xe9, 0x1a, 0xb7, 0x79, 0x37, 0x36,
	0x5a, 0xf9, 0x0b, 0xbf, 0x74, 0xa3, 0x5b, 0xe6, 0xb4, 0x0b, 0x8e, 0xed,
	0xf2, 0x78, 0x5e, 0x42, 0x87, 0x4d,
};
constexpr uint8_t aead_key[32] = {
	0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x8b,
	0x8c, 0x8d, 0x8e, 0x8f, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
	0x98, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f,
};
constexpr uint8_t aead_nonce[12] = {
	0x07, 0x00, 0x00, 0x00, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
};
constexpr uint8_t aead_aad[12] = {
	0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
};
constexpr uint8_t aead_cipher[130] = { // The ciphertext, then its tag.
	0xd3, 0x1a, 0x8d, 0x34, 0x64, 0x8e, 0x60, 0xdb, 0x7b, 0x86, 0xaf, 0xbc,
	0x53, 0xef, 0x7e, 0xc2, 0xa4, 0xad, 0xed, 0x51, 0x29, 0x6e, 0x08, 0xfe,
	0xa9, 0xe2, 0xb5, 0xa7, 0x36, 0xee, 0x62, 0xd6, 0x3d, 0xbe, 0xa4, 0x5e,
	0x8c, 0xa9, 0x67, 0x12, 0x82, 0xfa, 0xfb, 0x69, 0xda, 0x92, 0x72, 0x8b,
	0x1a, 0x71, 0xde, 0x0a, 0x9e, 0x06, 0x0b, 0x29, 0x05, 0xd6, 0xa5, 0xb6,
	0x7e, 0xcd, 0x3b, 0x36, 0x92, 0xdd, 0xbd, 0x7f, 0x2d, 0x77, 0x8b, 0x8c,
	0x98, 0x03, 0xae, 0xe3, 0x28, 0x09, 0x1b, 0x58, 0xfa, 0xb3, 0x24, 0xe4,
	0xfa, 0xd6, 0x75, 0x94, 0x55, 0x85, 0x80, 0x8b, 0x48, 0x31, 0xd7, 0xbc,
	0x3f, 0xf4, 0xde, 0xf0, 0x8e, 0x4b, 0x7a, 0x9d, 0xe5, 0x76, 0xd2, 0x65,
	0x86, 0xce, 0xc6, 0x4b, 0x61, 0x16, 0x1a, 0xe1, 0x0b, 0x59, 0x4f, 0x09,
	0xe2, 0x6a, 0x7e, 0x90, 0x2e, 0xcb, 0xd0, 0x60, 0x06, 0x91,
};
constexpr uint8_t zeros[64] = {}, zero_key[32] = {}, zero_nonce[12] = {};

static_assert(sunscreen_size == 114 && sizeof(forum) == 35 && sizeof(hi_there) == 9);

constexpr uint32_t key_size = 128, nonce_size = 32, aad_size = 64, tiny_size = 11;
// The ChaCha20 key and nonce end at the last byte of their buffers, and the
// longest associated data at the last byte of its own.
constexpr uint32_t key_at = key_size - 32, nonce_at = nonce_size - 12, aad_at = aad_size - 17;

// The shared buffers of one test set, and what every byte of them should be. A
// card-only buffer is reached through MEM_COPY alone, as a Zorro II client
// reaches what it allocated beyond its 64 KiB window.
struct Memory {
	Mailbox &mailbox;
	const uint32_t flags;
	const bool indirect;
	uint32_t staging = 0;
	std::vector<uint8_t> image; // Every buffer in allocation order.
	struct Region {
		uint32_t handle, start, length;
	};
	std::vector<Region> regions;

	Memory(Mailbox &m, uint32_t alloc_flags)
		: mailbox(m), flags(alloc_flags), indirect((alloc_flags & card_only) != 0)
	{
		if (indirect) {
			staging = get32(words(mailbox, alloc_shared, 12, {staging_size, 16, host_window}) + 16);
			assert(staging && mailbox.sdk.buffer_data(staging));
		}
	}
	~Memory()
	{
		while (!regions.empty())
			release();
	}

	uint32_t allocate(uint32_t length)
	{
		const uint32_t handle = get32(words(mailbox, alloc_shared, 12, {length, 16, flags}) + 16);
		assert(handle && handle != invalid_handle);
		regions.push_back({handle, static_cast<uint32_t>(image.size()), length});
		image.resize(image.size() + length);
		return handle;
	}

	// The newest buffer goes first.
	void release()
	{
		words(mailbox, free_shared, 4, {regions.back().handle});
		image.resize(regions.back().start);
		regions.pop_back();
	}

	uint32_t start(uint32_t handle) const
	{
		const auto found = std::find_if(regions.begin(), regions.end(),
			[handle](const Region &region) { return region.handle == handle; });
		assert(found != regions.end());
		return found->start;
	}

	void copy(uint32_t dst, uint32_t dst_offset, uint32_t src, uint32_t src_offset, uint32_t length)
	{
		words(mailbox, mem_copy, 20, {dst, dst_offset, src, src_offset, length});
	}

	// Card-only traffic moves in pieces that fit the staging buffer.
	template <typename Piece>
	void pieces(uint32_t length, Piece piece)
	{
		for (uint32_t done = 0; done < length; done += std::min(length - done, staging_size))
			piece(done, std::min(length - done, staging_size));
	}

	// Writes to the buffer and to the image.
	void write(uint32_t handle, uint32_t offset, const uint8_t *data, uint32_t length)
	{
		std::memcpy(image.data() + start(handle) + offset, data, length);
		if (uint8_t *out = indirect ? nullptr : mailbox.sdk.buffer_data(handle)) {
			std::memcpy(out + offset, data, length);
			return;
		}
		pieces(length, [&](uint32_t done, uint32_t chunk) {
			std::memcpy(mailbox.sdk.buffer_data(staging), data + done, chunk);
			copy(handle, offset + done, staging, 0, chunk);
		});
	}

	void fill(uint32_t handle, uint32_t offset, uint32_t length, uint8_t value)
	{
		const std::vector<uint8_t> pattern(std::min(length, staging_size), value);
		pieces(length, [&](uint32_t done, uint32_t chunk) {
			write(handle, offset + done, pattern.data(), chunk);
		});
	}

	// Declares what an operation was allowed to write.
	void expect(uint32_t handle, uint32_t offset, const uint8_t *data, uint32_t length)
	{
		std::memcpy(image.data() + start(handle) + offset, data, length);
	}

	void read(uint32_t handle, uint32_t offset, uint8_t *out, uint32_t length)
	{
		if (const uint8_t *in = indirect ? nullptr : mailbox.sdk.buffer_data(handle)) {
			std::memcpy(out, in + offset, length);
			return;
		}
		pieces(length, [&](uint32_t done, uint32_t chunk) {
			copy(staging, 0, handle, offset + done, chunk);
			std::memcpy(out + done, mailbox.sdk.buffer_data(staging), chunk);
		});
	}

	// True when every buffer holds exactly what the test expects of it.
	bool verify()
	{
		for (const auto &region : regions) {
			const uint8_t *expected = image.data() + region.start;
			if (const uint8_t *actual = indirect ? nullptr : mailbox.sdk.buffer_data(region.handle)) {
				if (!std::equal(expected, expected + region.length, actual))
					return false;
				continue;
			}
			bool same = true;
			pieces(region.length, [&](uint32_t done, uint32_t chunk) {
				copy(staging, 0, region.handle, done, chunk);
				same = same && std::equal(expected + done, expected + done + chunk,
				                          mailbox.sdk.buffer_data(staging));
			});
			if (!same)
				return false;
		}
		return true;
	}

	static constexpr uint32_t staging_size = 4096;
};

struct Set {
	uint32_t text, out, key, nonce, aad, tiny;
};

Set allocate(Memory &memory)
{
	return {memory.allocate(text_size), memory.allocate(out_size), memory.allocate(key_size),
	        memory.allocate(nonce_size), memory.allocate(aad_size), memory.allocate(tiny_size)};
}

// A successful crypto completion carries one 48-byte result: the bytes written,
// the algorithm, the request's flags, and zero reserved bytes.
void check_result(const uint8_t *reply, uint32_t written, uint32_t algorithm, uint32_t flags)
{
	assert(get16(reply + 10) == 48);
	const uint8_t *result = reply + 16;
	assert(get32(result) == written && get32(result + 4) == algorithm && get32(result + 8) == flags);
	assert(std::all_of(result + 12, result + 48, [](uint8_t b) { return b == 0; }));
}

void check_service(Mailbox &mailbox, uint32_t flags, uint32_t op_count)
{
	assert(get32(mailbox.mb + 44) & capability);
	assert(get32(mailbox.call(0x0001, nullptr, 0) + 24) & capability);
	const uint8_t *reply = words(mailbox, 0x0004, 4, {service});
	assert(get16(reply + 10) == 48);
	const uint8_t *info = reply + 16;
	assert(get32(info) == 0x0800 && get32(info + 4) == 0x00020000);
	assert(get32(info + 8) == capability && get32(info + 12) == flags);
	assert(get32(info + 16) == 0x0800 && get32(info + 20) == op_count && get32(info + 24) == 48);
	constexpr char name[] = "crypto";
	assert(std::equal(std::begin(name), std::end(name), info + 28));
	assert(std::all_of(info + 28 + sizeof(name), info + 48, [](uint8_t b) { return b == 0; }));
}

struct Size {
	uint32_t length, aad;
};

// Every operation names its own offsets and may leave nothing else changed: the
// buffers start as sentinel, and verify() holds all of every buffer against
// what the test has declared.
void check_ops(Memory &memory, const Set &set)
{
	Mailbox &mailbox = memory.mailbox;
	const uint32_t text = set.text, out = set.out, key = set.key, nonce = set.nonce, aad = set.aad;
	const uint32_t tiny = set.tiny;
	const auto reset = [&] {
		for (const auto &region : memory.regions)
			memory.fill(region.handle, 0, region.length, sentinel);
	};
	const auto clear_out = [&] { memory.fill(out, 0, out_size, sentinel); };
	// A refused request answers with no result and changes nothing.
	const auto rejected = [&](const uint8_t *reply) {
		assert(get16(reply + 10) == 0);
		assert(memory.verify());
	};
	// The RFC 8439 2.8.2 record: plaintext, key, nonce and associated data in place.
	const auto sealed = [&] {
		reset();
		memory.write(text, text_at, bytes(sunscreen), sunscreen_size);
		memory.write(key, key_at, aead_key, sizeof(aead_key));
		memory.write(nonce, 0, aead_nonce, sizeof(aead_nonce)); // The AEAD nonce has no offset.
		memory.write(aad, aad_at, aead_aad, sizeof(aead_aad));
	};

	// Hash and MAC. Without the HMAC flag zz9k.library leaves the key handle at zero.
	const auto known = [&](uint32_t algorithm, uint32_t flags, const uint8_t *key_bytes, uint32_t key_length,
	                       const char *message, uint32_t length, const uint8_t *answer, uint32_t answer_length) {
		reset();
		memory.write(text, text_at, bytes(message), length);
		if (key_length)
			memory.write(key, key_at, key_bytes, key_length);
		check_result(send(mailbox, hash_op,
		                  {text, text_at, length, out, out_at, key_length ? key : 0u, key_at, key_length, algorithm, flags}),
		             answer_length, algorithm, flags);
		memory.expect(out, out_at, answer, answer_length);
		assert(memory.verify());
	};
	known(sha1, 0, nullptr, 0, abc, sizeof(abc) - 1, sha1_abc, sizeof(sha1_abc));
	known(sha256, 0, nullptr, 0, abc, sizeof(abc) - 1, sha256_abc, sizeof(sha256_abc));
	known(sha1, hmac, hmac_key, sizeof(hmac_key), hi_there, sizeof(hi_there) - 1,
	      hmac_sha1_hi_there, sizeof(hmac_sha1_hi_there));
	known(sha256, hmac, hmac_key, sizeof(hmac_key), hi_there, sizeof(hi_there) - 1,
	      hmac_sha256_hi_there, sizeof(hmac_sha256_hi_there));
	known(poly1305, 0, poly1305_key, sizeof(poly1305_key), forum, sizeof(forum) - 1,
	      poly1305_tag, sizeof(poly1305_tag));

	// ChaCha20. Zero plaintext leaves the block function's output behind.
	const auto known_stream = [&](const uint8_t *key_bytes, const uint8_t *nonce_bytes, uint32_t counter,
	                              const uint8_t *message, uint32_t length, const uint8_t *cipher) {
		reset();
		memory.write(text, text_at, message, length);
		memory.write(key, key_at, key_bytes, 32);
		memory.write(nonce, nonce_at, nonce_bytes, 12);
		check_result(send(mailbox, stream_op,
		                  {text, text_at, length, out, out_at, key, key_at, nonce, nonce_at, counter, chacha20, 0}),
		             length, chacha20, 0);
		memory.expect(out, out_at, cipher, length);
		assert(memory.verify());
	};
	known_stream(chacha_key, chacha_block_nonce, 1, zeros, sizeof(zeros), chacha_block); // RFC 8439 2.3.2
	known_stream(zero_key, zero_nonce, 0, zeros, sizeof(zeros), chacha_zero_block); // A.1 test 1
	known_stream(chacha_key, chacha_nonce, 1, bytes(sunscreen), sunscreen_size, sunscreen_cipher); // 2.4.2
	// In place, there and back.
	reset();
	memory.write(text, text_at, bytes(sunscreen), sunscreen_size);
	memory.write(key, key_at, chacha_key, sizeof(chacha_key));
	memory.write(nonce, nonce_at, chacha_nonce, sizeof(chacha_nonce));
	for (const uint8_t *expected : {sunscreen_cipher, bytes(sunscreen)}) {
		check_result(send(mailbox, stream_op,
		                  {text, text_at, sunscreen_size, text, text_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}),
		             sunscreen_size, chacha20, 0);
		memory.expect(text, text_at, expected, sunscreen_size);
		assert(memory.verify());
	}

	// ChaCha20-Poly1305: the ciphertext and its tag, then the plaintext back.
	const auto aead = [&](uint32_t src, uint32_t src_offset, uint32_t length, uint32_t dst, uint32_t dst_offset,
	                      uint32_t aad_handle, uint32_t aad_length, uint32_t flags, uint16_t status) {
		return send(mailbox, aead_op,
		            {src, src_offset, length, dst, dst_offset, aad_handle, aad_at, aad_length, key, key_at, nonce, flags},
		            status);
	};
	sealed();
	check_result(aead(text, text_at, sunscreen_size, out, out_at, aad, sizeof(aead_aad), chacha20_poly1305 << 8, 0),
	             sizeof(aead_cipher), chacha20_poly1305, chacha20_poly1305 << 8);
	memory.expect(out, out_at, aead_cipher, sizeof(aead_cipher));
	assert(memory.verify());
	sealed();
	memory.write(text, text_at, aead_cipher, sizeof(aead_cipher));
	check_result(aead(text, text_at, sunscreen_size, out, out_at, aad, sizeof(aead_aad), decrypt, 0),
	             sunscreen_size, chacha20_poly1305, decrypt);
	memory.expect(out, out_at, bytes(sunscreen), sunscreen_size);
	assert(memory.verify());
	// In place the plaintext takes the ciphertext's bytes; the tag stays behind it.
	check_result(aead(text, text_at, sunscreen_size, text, text_at, aad, sizeof(aead_aad), decrypt, 0),
	             sunscreen_size, chacha20_poly1305, decrypt);
	memory.expect(text, text_at, bytes(sunscreen), sunscreen_size);
	assert(memory.verify());

	// A record that does not authenticate writes nothing, least of all the buffer it is read from.
	static_assert(sizeof(aead_cipher) == 130);
	for (const uint32_t damage : {129u, 0u, 57u}) { // The tag, the first ciphertext byte, one in the middle.
		uint8_t broken[sizeof(aead_cipher)];
		std::memcpy(broken, aead_cipher, sizeof(broken));
		broken[damage] ^= 0x80;
		for (const bool in_place : {false, true}) {
			sealed();
			memory.write(text, text_at, broken, sizeof(broken));
			rejected(aead(text, text_at, sunscreen_size, in_place ? text : out, in_place ? text_at : out_at,
			              aad, sizeof(aead_aad), decrypt, io_error));
		}
	}
	// So does a record with altered associated data.
	sealed();
	memory.write(text, text_at, aead_cipher, sizeof(aead_cipher));
	uint8_t broken_aad[sizeof(aead_aad)];
	std::memcpy(broken_aad, aead_aad, sizeof(broken_aad));
	broken_aad[5] ^= 1;
	memory.write(aad, aad_at, broken_aad, sizeof(broken_aad));
	rejected(aead(text, text_at, sunscreen_size, out, out_at, aad, sizeof(aead_aad), decrypt, io_error));

	// Record lengths around the 64-byte ChaCha20 block and the 16-byte Poly1305
	// block, with associated data of matching lengths. These records have no
	// published ciphertext: the test takes the card's and checks it takes them back.
	for (const auto &size : {Size{1, 0}, Size{15, 1}, Size{16, 16}, Size{17, 15}, Size{63, 17},
	                         Size{64, 12}, Size{65, 1}}) {
		uint8_t plain[65], associated[17], ciphertext[81];
		for (uint32_t i = 0; i < size.length; ++i)
			plain[i] = static_cast<uint8_t>(3 + 7 * i);
		for (uint32_t i = 0; i < size.aad; ++i)
			associated[i] = static_cast<uint8_t>(0xf0 - i);
		sealed();
		memory.write(text, text_at, plain, size.length);
		memory.write(aad, aad_at, associated, size.aad);
		check_result(aead(text, text_at, size.length, out, out_at, aad, size.aad, 0, 0),
		             size.length + 16, chacha20_poly1305, 0);
		memory.read(out, out_at, ciphertext, size.length + 16);
		memory.expect(out, out_at, ciphertext, size.length + 16);
		assert(memory.verify());
		memory.write(text, text_at, ciphertext, size.length + 16);
		clear_out();
		check_result(aead(text, text_at, size.length, out, out_at, aad, size.aad, decrypt, 0),
		             size.length, chacha20_poly1305, decrypt);
		memory.expect(out, out_at, plain, size.length);
		assert(memory.verify());
	}

	// Refusals. The card looks at flags, then the algorithm, then the handles.
	sealed();
	memory.write(text, text_at, aead_cipher, sizeof(aead_cipher));
	// Short descriptors: HASH reads 40 bytes, STREAM and AEAD all 48. Nothing may declare more than 48.
	rejected(words(mailbox, hash_op, 39, {text, text_at, 3, out, out_at, 0, 0, 0, sha256, 0}, bad_request));
	rejected(words(mailbox, stream_op, 47,
	               {text, text_at, 64, out, out_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_request));
	rejected(words(mailbox, aead_op, 47,
	               {text, text_at, 64, out, out_at, aad, aad_at, 12, key, key_at, nonce, 0}, bad_request));
	rejected(words(mailbox, hash_op, 49, {text, text_at, 3, out, out_at, 0, 0, 0, sha256, 0}, bad_request));
	for (const uint32_t flags : {2u, 0x80000000u})
		rejected(send(mailbox, hash_op, {invalid_handle, text_at, 0, invalid_handle, out_at, 0, 0, 0, sha256, flags},
		              unsupported));
	// SHA-384, SHA-512 and BLAKE2S are the card's, not this build's.
	for (const uint32_t algorithm : {0u, 3u, 4u, 5u, 0xffffffffu})
		rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, 0, 0, 0, algorithm, 0}, unsupported));
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, key, key_at, 20, 3, hmac}, unsupported));
	rejected(send(mailbox, hash_op, {text, text_at, 34, out, out_at, key, key_at, 32, poly1305, hmac}, unsupported));
	// An empty message, a handle that was never allocated, or a range that does not fit.
	rejected(send(mailbox, hash_op, {text, text_at, 0, out, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	rejected(send(mailbox, hash_op, {0, text_at, 3, out, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	rejected(send(mailbox, hash_op, {invalid_handle, text_at, 3, out, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_at, 3, invalid_handle, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_size - 2, 3, out, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_size - 31, 0, 0, 0, sha256, 0}, bad_handle));
	// An offset and length whose sum wraps 32 bits.
	rejected(send(mailbox, hash_op, {text, text_at, 0xfffffffd, out, out_at, 0, 0, 0, sha256, 0}, bad_handle));
	// HMAC and Poly1305 keys.
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, invalid_handle, key_at, 20, sha1, hmac}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, key, key_at, 0, sha1, hmac}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, key, key_size - 19, 20, sha1, hmac}, bad_handle));
	rejected(send(mailbox, hash_op, {text, text_at, 3, out, out_at, key, key_size - 31, 32, poly1305, 0}, bad_handle));
	for (const uint32_t key_length : {1u, 31u, 33u})
		rejected(send(mailbox, hash_op, {text, text_at, 34, out, out_at, key, 0, key_length, poly1305, 0}, bad_request));

	// ChaCha20.
	rejected(send(mailbox, stream_op,
	              {invalid_handle, text_at, 0, invalid_handle, out_at, invalid_handle, key_at, invalid_handle, nonce_at, 1, chacha20, 1},
	              unsupported));
	for (const uint32_t algorithm : {0u, 2u, 0xffffffffu})
		rejected(send(mailbox, stream_op,
		              {text, text_at, 64, out, out_at, key, key_at, nonce, nonce_at, 1, algorithm, 0}, unsupported));
	rejected(send(mailbox, stream_op, {text, text_at, 0, out, out_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {invalid_handle, text_at, 64, out, out_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 64, invalid_handle, out_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 64, out, out_at, invalid_handle, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 64, out, out_at, key, key_at, invalid_handle, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 64, out, out_at, key, key_size - 31, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 64, out, out_at, key, key_at, nonce, nonce_size - 11, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 65, out, out_size - 64, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));
	rejected(send(mailbox, stream_op, {text, text_at, 0xfffffffd, out, out_at, key, key_at, nonce, nonce_at, 1, chacha20, 0}, bad_handle));

	// Unknown AEAD algorithms and flags are rejected before accessing any buffers.
	for (const uint32_t flags : {2u, 4u, 4u << 8, 0xffu << 8, decrypt | (0xffu << 8)})
		rejected(send(mailbox, aead_op,
		              {invalid_handle, text_at, 0, invalid_handle, out_at, invalid_handle, aad_at, 0, invalid_handle, key_at, invalid_handle, flags},
		              unsupported));
	for (const uint32_t length : {0u, 0xffffffffu})
		rejected(send(mailbox, aead_op,
		              {text, text_at, length, out, out_at, aad, aad_at, 12, key, key_at, nonce, 0}, bad_request));
	// One unknown handle per field.
	rejected(send(mailbox, aead_op, {invalid_handle, text_at, 114, out, out_at, aad, aad_at, 12, key, key_at, nonce, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, invalid_handle, out_at, aad, aad_at, 12, key, key_at, nonce, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, aad, aad_at, 12, invalid_handle, key_at, nonce, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, aad, aad_at, 12, key, key_at, invalid_handle, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, invalid_handle, aad_at, 12, key, key_at, nonce, 0}, bad_handle));
	// A nonce, key or associated-data buffer one byte too short.
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, aad, aad_at, 12, key, key_at, tiny, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, aad, aad_at, 12, tiny, 0, nonce, 0}, bad_handle));
	rejected(send(mailbox, aead_op, {text, text_at, 114, out, out_at, tiny, 0, 12, key, key_at, nonce, 0}, bad_handle));
	// A destination one byte short of the sealed record, or of the plaintext.
	rejected(send(mailbox, aead_op,
	              {text, text_at, 114, out, out_size - 129, aad, aad_at, 12, key, key_at, nonce, 0}, bad_handle));
	rejected(send(mailbox, aead_op,
	              {text, text_at, sunscreen_size, out, out_size - 113, aad, aad_at, 12, key, key_at, nonce, decrypt},
	              bad_handle));
	// A source with no room for the tag behind the ciphertext.
	rejected(send(mailbox, aead_op,
	              {text, text_size - sizeof(aead_cipher) + 1, sunscreen_size, out, out_at, aad, aad_at, 12, key, key_at, nonce, decrypt},
	              bad_handle));
	// Lengths whose offset plus size wraps 32 bits, before or after the tag is added.
	rejected(send(mailbox, aead_op, {text, text_at, 0xfffffffd, out, out_at, aad, aad_at, 12, key, key_at, nonce, 0}, bad_request));
	rejected(send(mailbox, aead_op, {text, text_at, 0xfffffff0, out, out_at, aad, aad_at, 12, key, key_at, nonce, decrypt}, bad_request));
	rejected(send(mailbox, aead_op, {text, text_at, 0xffffffef, out, out_at, aad, aad_at, 12, key, key_at, nonce, decrypt}, bad_handle));
	// Without an associated-data length the handle is not looked at, and the
	// record does not authenticate without its associated data.
	rejected(send(mailbox, aead_op,
	              {text, text_at, sunscreen_size, out, out_at, invalid_handle, aad_at, 0, key, key_at, nonce, decrypt},
	              io_error));

	// What does fit, to the last byte, is accepted.
	memory.write(text, text_at, bytes(abc), 3);
	clear_out();
	check_result(send(mailbox, hash_op, {text, text_at, 3, out, out_at, invalid_handle, 0xffffffffu, 0xffffffffu, sha256, 0}),
	             sizeof(sha256_abc), sha256, 0); // No HMAC flag: the key fields are ignored.
	memory.expect(out, out_at, sha256_abc, sizeof(sha256_abc));
	assert(memory.verify());
	clear_out();
	check_result(send(mailbox, hash_op, {text, text_at, 3, out, out_size - 32, 0, 0, 0, sha256, 0}),
	             sizeof(sha256_abc), sha256, 0);
	memory.expect(out, out_size - 32, sha256_abc, sizeof(sha256_abc));
	assert(memory.verify());
	memory.write(text, text_at, bytes(hi_there), sizeof(hi_there) - 1);
	memory.write(key, key_size - 20, hmac_key, sizeof(hmac_key));
	clear_out();
	check_result(send(mailbox, hash_op,
	                  {text, text_at, sizeof(hi_there) - 1, out, out_at, key, key_size - 20, sizeof(hmac_key), sha1, hmac}),
	             sizeof(hmac_sha1_hi_there), sha1, hmac);
	memory.expect(out, out_at, hmac_sha1_hi_there, sizeof(hmac_sha1_hi_there));
	assert(memory.verify());
	sealed();
	clear_out();
	check_result(send(mailbox, aead_op, {text, text_at, sunscreen_size, out, out_size - sizeof(aead_cipher), aad, aad_at, sizeof(aead_aad), key, key_at, nonce, 0}),
	             sizeof(aead_cipher), chacha20_poly1305, 0);
	memory.expect(out, out_size - sizeof(aead_cipher), aead_cipher, sizeof(aead_cipher));
	assert(memory.verify());
	memory.write(text, text_at, aead_cipher, sizeof(aead_cipher));
	clear_out();
	check_result(send(mailbox, aead_op, {text, text_at, sunscreen_size, out, out_size - sunscreen_size, aad, aad_at, sizeof(aead_aad), key, key_at, nonce, decrypt}),
	             sunscreen_size, chacha20_poly1305, decrypt);
	memory.expect(out, out_size - sunscreen_size, bytes(sunscreen), sunscreen_size);
	assert(memory.verify());

	// Modular exponentiation remains unimplemented.
	for (const uint16_t opcode : {uint16_t(0x0805), uint16_t(0x0806)})
		rejected(send(mailbox, opcode, {text, text_at, 3, out, out_at, key, key_at, 32, sha256, 0}, unsupported));
}

void check_aes_gcm(Memory &memory, const Set &set)
{
	constexpr uint32_t length = 16, tag_length = 16;
	constexpr struct {
		uint32_t algorithm, key_length, aad_length;
		uint8_t key[32], nonce[12], plaintext[length], aad[16];
		uint8_t sealed[length + tag_length];
	} vectors[] = {
		// NIST CAVP gcmEncryptExtIV128.rsp, Count 0:
		// 96-bit IV, 128-bit plaintext, AAD and tag.
		{aes128_gcm, 16, 16,
		 {0xc9, 0x39, 0xcc, 0x13, 0x39, 0x7c, 0x1d, 0x37, 0xde, 0x6a, 0xe0, 0xe1, 0xcb, 0x7c, 0x42, 0x3c},
		 {0xb3, 0xd8, 0xcc, 0x01, 0x7c, 0xbb, 0x89, 0xb3, 0x9e, 0x0f, 0x67, 0xe2},
		 {0xc3, 0xb3, 0xc4, 0x1f, 0x11, 0x3a, 0x31, 0xb7, 0x3d, 0x9a, 0x5c, 0xd4, 0x32, 0x10, 0x30, 0x69},
		 {0x24, 0x82, 0x56, 0x02, 0xbd, 0x12, 0xa9, 0x84, 0xe0, 0x09, 0x2d, 0x3e, 0x44, 0x8e, 0xda, 0x5f},
		 {0x93, 0xfe, 0x7d, 0x9e, 0x9b, 0xfd, 0x10, 0x34, 0x8a, 0x56, 0x06, 0xe5, 0xca, 0xfa, 0x73, 0x54,
		  0x00, 0x32, 0xa1, 0xdc, 0x85, 0xf1, 0xc9, 0x78, 0x69, 0x25, 0xa2, 0xe7, 0x1d, 0x82, 0x72, 0xdd}},
		// McGrew and Viega's NIST GCM submission, Test Case 14.
		{aes256_gcm, 32, 0, {}, {}, {}, {},
		 {0xce, 0xa7, 0x40, 0x3d, 0x4d, 0x60, 0x6b, 0x6e, 0x07, 0x4e, 0xc5, 0xd3, 0xba, 0xf3, 0x9d, 0x18,
		  0xd0, 0xd1, 0xc8, 0xa7, 0x99, 0x99, 0x6b, 0xf0, 0x26, 0x5b, 0x98, 0xb5, 0xd4, 0x8a, 0xb9, 0x19}},
	};
	for (const auto &vector : vectors) {
		for (const auto &region : memory.regions)
			memory.fill(region.handle, 0, region.length, sentinel);
		const uint32_t key_offset = key_size - vector.key_length;
		const uint32_t aad = vector.aad_length ? set.aad : invalid_handle;
		memory.write(set.key, key_offset, vector.key, vector.key_length);
		memory.write(set.nonce, 0, vector.nonce, sizeof(vector.nonce)); // AEAD has no nonce offset.
		if (vector.aad_length)
			memory.write(aad, aad_at, vector.aad, vector.aad_length);

		const auto run = [&](uint32_t dst, uint32_t dst_offset, uint32_t mode,
		                     uint32_t key_start, uint16_t status = 0) {
			const uint32_t flags = (vector.algorithm << 8) | mode;
			const uint8_t *reply = send(memory.mailbox, aead_op,
				{set.text, text_at, length, dst, dst_offset, aad, aad_at, vector.aad_length,
				 set.key, key_start, set.nonce, flags}, status);
			if (status) {
				assert(get16(reply + 10) == 0);
			} else {
				const uint32_t written = mode == decrypt ? length : sizeof(vector.sealed);
				check_result(reply, written, vector.algorithm, flags);
				memory.expect(dst, dst_offset, mode == decrypt ? vector.plaintext : vector.sealed, written);
			}
			assert(memory.verify());
		};

		memory.write(set.text, text_at, vector.plaintext, length);
		run(set.out, out_at, 0, key_offset + 1, bad_handle); // One byte short.
		run(set.out, out_at, 0, key_offset);

		// Open the published record, not the output of the preceding encryption.
		memory.write(set.text, text_at, vector.sealed, sizeof(vector.sealed));
		memory.fill(set.out, out_at, sizeof(vector.sealed), sentinel);
		const uint32_t tag_at = text_at + length;
		const uint8_t bad_tag_byte = vector.sealed[length] ^ 1;
		memory.write(set.text, tag_at, &bad_tag_byte, 1);
		run(set.out, out_at, decrypt, key_offset, io_error);
		memory.write(set.text, tag_at, vector.sealed + length, 1);
		run(set.out, out_at, decrypt, key_offset);

		memory.write(set.text, text_at, vector.plaintext, length);
		memory.fill(set.text, tag_at, tag_length, sentinel);
		run(set.text, text_at, 0, key_offset);
		memory.write(set.text, tag_at, &bad_tag_byte, 1);
		run(set.text, text_at, decrypt, key_offset, io_error);
		memory.write(set.text, tag_at, vector.sealed + length, 1);
		run(set.text, text_at, decrypt, key_offset);
	}
}

void check_x25519(Memory &memory, const Set &set)
{
	constexpr uint32_t length = 32;
	// RFC 7748 section 6.1: Alice's keypair, Bob's public key and their shared secret.
	constexpr uint8_t alice_private[length] = {
		0x77, 0x07, 0x6d, 0x0a, 0x73, 0x18, 0xa5, 0x7d, 0x3c, 0x16, 0xc1, 0x72, 0x51, 0xb2, 0x66, 0x45,
		0xdf, 0x4c, 0x2f, 0x87, 0xeb, 0xc0, 0x99, 0x2a, 0xb1, 0x77, 0xfb, 0xa5, 0x1d, 0xb9, 0x2c, 0x2a,
	};
	constexpr uint8_t alice_public[length] = {
		0x85, 0x20, 0xf0, 0x09, 0x89, 0x30, 0xa7, 0x54, 0x74, 0x8b, 0x7d, 0xdc, 0xb4, 0x3e, 0xf7, 0x5a,
		0x0d, 0xbf, 0x3a, 0x0d, 0x26, 0x38, 0x1a, 0xf4, 0xeb, 0xa4, 0xa9, 0x8e, 0xaa, 0x9b, 0x4e, 0x6a,
	};
	constexpr uint8_t bob_public[length] = {
		0xde, 0x9e, 0xdb, 0x7d, 0x7b, 0x7d, 0xc1, 0xb4, 0xd3, 0x5b, 0x61, 0xc2, 0xec, 0xe4, 0x35, 0x37,
		0x3f, 0x83, 0x43, 0xc8, 0x5b, 0x78, 0x67, 0x4d, 0xad, 0xfc, 0x7e, 0x14, 0x6f, 0x88, 0x2b, 0x4f,
	};
	constexpr uint8_t shared_secret[length] = {
		0x4a, 0x5d, 0x9d, 0x5b, 0xa4, 0xce, 0x2d, 0xe1, 0x72, 0x8e, 0x3b, 0xf4, 0x80, 0x35, 0x0f, 0x25,
		0xe0, 0x7e, 0x21, 0xc9, 0x47, 0xd1, 0x9e, 0x33, 0x76, 0xf0, 0x9b, 0x3c, 0x1e, 0x16, 0x17, 0x42,
	};
	constexpr uint8_t base_point[length] = {9}, small_order_one[length] = {1};
	const uint32_t scalar = set.key, point = set.text, out = set.out;
	Mailbox &mailbox = memory.mailbox;
	const auto derive = [&](uint32_t dst, uint32_t dst_at, const uint8_t *answer) {
		check_result(send(mailbox, kx_op, {scalar, key_at, point, text_at, dst, dst_at, x25519, 0}),
		             length, x25519, 0);
		memory.expect(dst, dst_at, answer, length);
		assert(memory.verify());
	};
	const auto rejected = [&](std::initializer_list<uint32_t> descriptor, uint16_t status,
	                          uint16_t request_length = 48) {
		assert(get16(words(mailbox, kx_op, request_length, descriptor, status) + 10) == 0);
		assert(memory.verify());
	};

	memory.fill(scalar, 0, key_size, sentinel);
	memory.fill(point, 0, text_size, sentinel);
	memory.fill(out, 0, out_size, sentinel);
	memory.write(scalar, key_at, alice_private, length);
	memory.write(point, text_at, bob_public, length);
	derive(out, out_at, shared_secret);
	memory.fill(out, out_at, length, sentinel);

	rejected({scalar, key_at, point, text_at, out, out_at, x25519, 0}, bad_request, 47);
	rejected({scalar, key_at, point, text_at, out, out_at, x25519, 1}, unsupported);
	rejected({scalar, key_at, point, text_at, out, out_at, 0xffffffffu, 0}, unsupported);
	rejected({0, key_at, point, text_at, out, out_at, x25519, 0}, bad_handle);
	rejected({scalar, key_at, invalid_handle, text_at, out, out_at, x25519, 0}, bad_handle);
	rejected({scalar, key_at, point, text_at, invalid_handle, out_at, x25519, 0}, bad_handle);
	// Each span has room for only 31 bytes; the last offset would wrap on addition.
	rejected({scalar, key_at + 1, point, text_at, out, out_at, x25519, 0}, bad_handle);
	rejected({scalar, key_at, point, text_size - length + 1, out, out_at, x25519, 0}, bad_handle);
	rejected({scalar, key_at, point, text_at, out, out_size - length + 1, x25519, 0}, bad_handle);
	rejected({scalar, key_at, point, 0xfffffff0u, out, out_at, x25519, 0}, bad_handle);

	// Both small-order points must fail without writing a secret or leaving host errors.
	ERR_clear_error();
	memory.write(point, text_at, zeros, length);
	rejected({scalar, key_at, point, text_at, out, out_at, x25519, 0}, bad_request);
	assert(ERR_peek_error() == 0);

	ERR_raise(ERR_LIB_USER, 1);
	memory.write(point, text_at, small_order_one, length);
	rejected({scalar, key_at, point, text_at, out, out_at, x25519, 0}, bad_request);
	assert(ERR_get_error() == ERR_PACK(ERR_LIB_USER, 0, 1));
	assert(ERR_peek_error() == 0);

	// AmiSSL uses the same operation with the base point to generate a public key.
	memory.write(point, text_at, base_point, length);
	derive(out, out_at, alice_public);
	memory.write(point, text_at, bob_public, length);
	derive(point, text_at + 1, shared_secret); // The destination partially overlaps the peer point.
}

// RFC 5903 §3.1: group order and generator with the SEC1 uncompressed prefix.
constexpr uint8_t p256_order[32] = {
	0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51,
};
constexpr uint8_t p256_generator[65] = {0x04,
	0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63, 0xa4, 0x40, 0xf2,
	0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96,
	0x4f, 0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f, 0x9b, 0x8e, 0xe7, 0xeb, 0x4a, 0x7c, 0x0f, 0x9e, 0x16,
	0x2b, 0xce, 0x33, 0x57, 0x6b, 0x31, 0x5e, 0xce, 0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5,
};

void check_p256(Memory &memory, const Set &set)
{
	constexpr uint32_t scalar_length = 32, point_length = 65;
	// RFC 5903 §8.1: the initiator's keypair, responder's public point and shared X.
	constexpr uint8_t initiator_private[scalar_length] = {
		0xc8, 0x8f, 0x01, 0xf5, 0x10, 0xd9, 0xac, 0x3f, 0x70, 0xa2, 0x92, 0xda, 0xa2, 0x31, 0x6d, 0xe5,
		0x44, 0xe9, 0xaa, 0xb8, 0xaf, 0xe8, 0x40, 0x49, 0xc6, 0x2a, 0x9c, 0x57, 0x86, 0x2d, 0x14, 0x33,
	};
	constexpr uint8_t initiator_public[point_length] = {0x04,
		0xda, 0xd0, 0xb6, 0x53, 0x94, 0x22, 0x1c, 0xf9, 0xb0, 0x51, 0xe1, 0xfe, 0xca, 0x57, 0x87, 0xd0,
		0x98, 0xdf, 0xe6, 0x37, 0xfc, 0x90, 0xb9, 0xef, 0x94, 0x5d, 0x0c, 0x37, 0x72, 0x58, 0x11, 0x80,
		0x52, 0x71, 0xa0, 0x46, 0x1c, 0xdb, 0x82, 0x52, 0xd6, 0x1f, 0x1c, 0x45, 0x6f, 0xa3, 0xe5, 0x9a,
		0xb1, 0xf4, 0x5b, 0x33, 0xac, 0xcf, 0x5f, 0x58, 0x38, 0x9e, 0x05, 0x77, 0xb8, 0x99, 0x0b, 0xb3,
	};
	constexpr uint8_t responder_public[point_length] = {0x04,
		0xd1, 0x2d, 0xfb, 0x52, 0x89, 0xc8, 0xd4, 0xf8, 0x12, 0x08, 0xb7, 0x02, 0x70, 0x39, 0x8c, 0x34,
		0x22, 0x96, 0x97, 0x0a, 0x0b, 0xcc, 0xb7, 0x4c, 0x73, 0x6f, 0xc7, 0x55, 0x44, 0x94, 0xbf, 0x63,
		0x56, 0xfb, 0xf3, 0xca, 0x36, 0x6c, 0xc2, 0x3e, 0x81, 0x57, 0x85, 0x4c, 0x13, 0xc5, 0x8d, 0x6a,
		0xac, 0x23, 0xf0, 0x46, 0xad, 0xa3, 0x0f, 0x83, 0x53, 0xe7, 0x4f, 0x33, 0x03, 0x98, 0x72, 0xab,
	};
	constexpr uint8_t shared_x[scalar_length] = {
		0xd6, 0x84, 0x0f, 0x6b, 0x42, 0xf6, 0xed, 0xaf, 0xd1, 0x31, 0x16, 0xe0, 0xe1, 0x25, 0x65, 0x20,
		0x2f, 0xef, 0x8e, 0x9e, 0xce, 0x7d, 0xce, 0x03, 0x81, 0x24, 0x64, 0xd0, 0x4b, 0x94, 0x42, 0xde,
	};
	const uint32_t scalar = set.key, peer = set.text, out = set.out;
	constexpr uint32_t peer_at = text_size - point_length;
	Mailbox &mailbox = memory.mailbox;
	const auto rejected = [&](std::initializer_list<uint32_t> descriptor, uint16_t status,
	                          uint16_t request_length = 48) {
		assert(get16(words(mailbox, kx_op, request_length, descriptor, status) + 10) == 0);
		assert(memory.verify());
	};

	memory.fill(scalar, 0, key_size, sentinel);
	memory.fill(peer, 0, text_size, sentinel);
	memory.fill(out, 0, out_size, sentinel);
	memory.write(scalar, key_at, initiator_private, scalar_length);
	memory.write(peer, peer_at, responder_public, point_length);

	rejected({scalar, key_at, peer, peer_at, out, out_at, p256, 0}, bad_request, 47);
	for (const uint32_t flags : {2u, p256_keygen_flag | 2u})
		rejected({scalar, key_at, peer, peer_at, out, out_at, p256, flags}, unsupported);

	// Each span falls one byte short, despite valid handles.
	rejected({scalar, key_at + 1, peer, peer_at, out, out_at, p256, 0}, bad_handle);
	rejected({scalar, key_at, peer, peer_at + 1, out, out_at, p256, 0}, bad_handle);
	rejected({scalar, key_at, peer, peer_at, out, out_size - scalar_length + 1, p256, 0}, bad_handle);
	rejected({scalar, key_at, invalid_handle, 0xffffffffu, out, out_at, p256, 0}, bad_handle);
	rejected({scalar, key_at + 1, invalid_handle, 0xffffffffu, out, out_at, p256, p256_keygen_flag}, bad_handle);
	rejected({scalar, key_at, invalid_handle, 0xffffffffu, out, out_size - point_length + 1, p256, p256_keygen_flag},
	         bad_handle);

	for (const uint8_t *invalid_scalar : {zero_key, p256_order}) {
		memory.write(scalar, key_at, invalid_scalar, scalar_length);
		rejected({scalar, key_at, peer, peer_at, out, out_at, p256, 0}, bad_request);
		rejected({scalar, key_at, invalid_handle, 0xffffffffu, out, out_at, p256, p256_keygen_flag}, bad_request);
	}
	memory.write(scalar, key_at, initiator_private, scalar_length);

	constexpr uint8_t compressed_prefix = 0x02;
	memory.write(peer, peer_at, &compressed_prefix, 1);
	rejected({scalar, key_at, peer, peer_at, out, out_at, p256, 0}, bad_request);
	memory.fill(peer, peer_at, point_length, 0); // SEC1 infinity byte, padded to the descriptor's fixed size.
	rejected({scalar, key_at, peer, peer_at, out, out_at, p256, 0}, bad_request);

	constexpr uint8_t off_curve[point_length] = {0x04}; // Uncompressed (0, 0) is not on P-256.
	memory.write(peer, peer_at, off_curve, point_length);
	ERR_clear_error();
	rejected({scalar, key_at, peer, peer_at, peer, peer_at + 1, p256, 0}, bad_request);
	assert(ERR_peek_error() == 0);
	ERR_raise(ERR_LIB_USER, 1);
	rejected({scalar, key_at, peer, peer_at, out, out_at, p256, 0}, bad_request);
	assert(ERR_get_error() == ERR_PACK(ERR_LIB_USER, 0, 1));
	assert(ERR_peek_error() == 0);

	memory.write(peer, peer_at, responder_public, point_length);
	const auto derive = [&](uint32_t dst, uint32_t dst_at) {
		check_result(send(mailbox, kx_op, {scalar, key_at, peer, peer_at, dst, dst_at, p256, 0}),
		             scalar_length, p256, 0);
		memory.expect(dst, dst_at, shared_x, scalar_length);
		assert(memory.verify());
	};
	derive(out, out_size - scalar_length);
	derive(peer, peer_at + 1); // The shared secret partially overlaps the peer point.

	const auto keygen = [&](uint32_t dst, uint32_t dst_at, const uint8_t *answer) {
		// Neither peer field is used for key generation.
		check_result(send(mailbox, kx_op, {scalar, key_at, invalid_handle, 0xffffffffu, dst, dst_at, p256, p256_keygen_flag}),
		             point_length, p256, p256_keygen_flag);
		memory.expect(dst, dst_at, answer, point_length);
		assert(memory.verify());
	};
	uint8_t one[scalar_length] = {};
	one[scalar_length - 1] = 1;
	memory.write(scalar, key_at, one, scalar_length);
	keygen(out, out_size - point_length, p256_generator);
	memory.write(scalar, key_at, initiator_private, scalar_length);
	keygen(scalar, key_size - point_length, initiator_public); // The public point overlaps the private scalar.
}

void check_ecdsa(Memory &memory, const Set &set)
{
	// The RC1 zz9k-cryptobench ECDSA known answer: SHA-256 digest, SEC1 point,
	// and fixed-width r || s (r needs a sign byte when encoded as DER).
	constexpr uint8_t digest[] = {
		0x00, 0xfe, 0x30, 0x42, 0x50, 0x29, 0x55, 0x24, 0xec, 0xe6, 0xc1, 0x8b, 0xad, 0x53, 0x0d, 0xab,
		0x60, 0xa5, 0xcb, 0x97, 0xca, 0x05, 0x39, 0xa4, 0x25, 0x7f, 0x81, 0x35, 0x65, 0x72, 0xc2, 0xdb,
	};
	constexpr uint8_t point[] = {0x04,
		0xee, 0x73, 0x55, 0x2a, 0x69, 0x91, 0xe6, 0xd2, 0x91, 0xda, 0x32, 0x92, 0xb3, 0xa9, 0xe7, 0xd5,
		0x43, 0x72, 0xb9, 0x60, 0x78, 0x94, 0xa2, 0xe8, 0x9c, 0xb3, 0x25, 0xd0, 0x8c, 0xd2, 0xe8, 0xcf,
		0x49, 0x29, 0xdb, 0x22, 0x0e, 0x29, 0x21, 0x17, 0xcb, 0xdc, 0xb8, 0x36, 0x9e, 0xa1, 0x26, 0x0b,
		0x40, 0xcd, 0x76, 0x85, 0x56, 0x20, 0xfb, 0x6e, 0x22, 0x9c, 0x2b, 0xc9, 0x26, 0x9a, 0x82, 0x0e,
	};
	constexpr uint8_t signature[] = {
		0xac, 0x4a, 0xb3, 0xaf, 0xcb, 0x78, 0xc0, 0xdb, 0x25, 0x9e, 0x12, 0x99, 0x75, 0x7c, 0x1c, 0x54,
		0x4b, 0xf0, 0x3b, 0xcf, 0xbd, 0x4b, 0x87, 0xae, 0x44, 0x41, 0xef, 0x57, 0x9f, 0xcc, 0x04, 0x7b,
		0x72, 0xe4, 0x4a, 0xe9, 0x51, 0xc0, 0x13, 0x9d, 0x58, 0xe4, 0xca, 0xb4, 0xfe, 0x65, 0xad, 0x69,
		0xd4, 0x48, 0x3f, 0x07, 0x8b, 0x7a, 0x57, 0xd8, 0x74, 0xac, 0x1b, 0x42, 0x38, 0xd8, 0x8a, 0xc3,
	};
	constexpr uint32_t hash_at = text_size - sizeof(digest);
	constexpr uint32_t sig_at = out_size - sizeof(signature);
	constexpr uint32_t point_at = key_size - sizeof(point);
	memory.write(set.text, hash_at, digest, sizeof(digest));
	memory.write(set.out, sig_at, signature, sizeof(signature));
	memory.write(set.key, point_at, point, sizeof(point));
	auto &mailbox = memory.mailbox;
	const auto verify = [&](uint32_t valid) {
		// The fixed-width ECDSA operation ignores all three descriptor lengths.
		check_result(send(mailbox, verify_op, {ecdsa_p256, set.text, hash_at, 0,
		                                     set.out, sig_at, 0xffffffffu, set.key, point_at, 1}),
		             valid, ecdsa_p256, 0);
		assert(memory.verify());
	};
	const auto request = [&](uint32_t algorithm, uint32_t hash, uint32_t sig, uint32_t key,
	                         uint16_t status, uint16_t length = 48) {
		const auto *reply = words(mailbox, verify_op, length,
		                          {algorithm, set.text, hash, 32, set.out, sig, 64, set.key, key, 65},
		                          status);
		assert(get16(reply + 10) == 0);
		assert(memory.verify());
	};

	verify(1); // The fixed-width reads end at the last byte of each buffer.
	request(ecdsa_p256, hash_at, sig_at, point_at, bad_request, 47);
	request(2, hash_at, sig_at, point_at, unsupported); // RC1 RSA is not implemented.
	request(ecdsa_p256, hash_at + 1, sig_at, point_at, bad_handle);
	request(ecdsa_p256, hash_at, sig_at + 1, point_at, bad_handle);
	request(ecdsa_p256, hash_at, sig_at, point_at + 1, bad_handle);
	request(ecdsa_p256, 0xffffffffu, sig_at, point_at, bad_handle);

	const uint8_t tampered = signature[63] ^ 1;
	memory.write(set.out, sig_at + 63, &tampered, 1);
	verify(0);
	memory.fill(set.out, sig_at, 32, 0); // r = 0
	verify(0);
	memory.write(set.out, sig_at, signature, sizeof(signature));
	memory.fill(set.out, sig_at + 32, 32, 0xff); // s is above the group order.
	verify(0);
	memory.write(set.out, sig_at, signature, sizeof(signature));
	memory.fill(set.text, hash_at, 1, 1);
	verify(0);
	memory.write(set.text, hash_at, digest, sizeof(digest));

	memory.fill(set.key, point_at, 1, 2); // Compressed prefix.
	verify(0);
	memory.fill(set.key, point_at, sizeof(point), 0); // Infinity.
	verify(0);
	memory.fill(set.key, point_at, 1, 4); // Uncompressed (0, 0) is off-curve.
	ERR_clear_error();
	ERR_raise(ERR_LIB_USER, 1);
	verify(0);
	assert(ERR_get_error() == ERR_PACK(ERR_LIB_USER, 0, 1));
	assert(ERR_peek_error() == 0);
	memory.fill(set.key, point_at + 1, 32, 0xff); // x is outside the P-256 field.
	verify(0);
	memory.write(set.key, point_at, point, sizeof(point));
	verify(1);

	// With Q = G, digest = n - 1 and r = s = 1, the verification point is
	// (n - 1)*G + G = infinity. RC1 reports an invalid signature, not an I/O fault.
	memory.write(set.key, point_at, p256_generator, sizeof(point));
	memory.write(set.text, hash_at, p256_order, sizeof(digest));
	memory.fill(set.text, hash_at + 31, 1, p256_order[31] - 1);
	memory.fill(set.out, sig_at, sizeof(signature), 0);
	memory.fill(set.out, sig_at + 31, 1, 1);
	memory.fill(set.out, sig_at + 63, 1, 1);
	verify(0);
}

// Sixteen records in sixteen request slots, the way zz9k_crypto_aead_batch() and
// the cryptobench submit them, with a dependent, a failing and a stream request
// behind them: all queued before one poll, and answered in order.
void check_batch(Mailbox &mailbox, Memory &memory, const Set &set)
{
	constexpr uint32_t records = 16, stride = 131; // A sealed record and a sentinel.
	std::vector<uint32_t> ids;
	std::vector<std::pair<uint16_t, uint16_t>> answers; // Opcode and status of each request.
	const auto queue = [&](uint16_t opcode, uint32_t cookie, uint16_t status,
	                       std::initializer_list<uint32_t> descriptor) {
		uint8_t request[48];
		pack(request, descriptor);
		ids.push_back(mailbox.enqueue(opcode, request, 48, cookie));
		answers.emplace_back(opcode, status);
	};
	for (const auto &region : memory.regions)
		memory.fill(region.handle, 0, region.length, sentinel);
	memory.write(set.text, text_at, bytes(sunscreen), sunscreen_size);
	memory.write(set.key, 0, chacha_key, sizeof(chacha_key));
	memory.write(set.key, key_at, aead_key, sizeof(aead_key));
	memory.write(set.nonce, 0, aead_nonce, sizeof(aead_nonce));
	memory.write(set.nonce, nonce_at, chacha_nonce, sizeof(chacha_nonce));
	memory.write(set.aad, aad_at, aead_aad, sizeof(aead_aad));
	// Leave six request slots before the ring's end, so that the batch wraps around it.
	for (uint32_t pads = (2 * mailbox.entries - 6 - get32(mailbox.mb + 24)) % mailbox.entries; pads; --pads)
		mailbox.call(0x0000, nullptr, 0);
	for (uint32_t i = 0; i < records; ++i) {
		const uint32_t at = 1 + i * stride;
		queue(aead_op, i, 0,
		      {set.text, text_at, sunscreen_size, set.out, at, set.aad, aad_at, sizeof(aead_aad), set.key, key_at, set.nonce, 0});
		memory.expect(set.out, at, aead_cipher, sizeof(aead_cipher));
	}
	// Record 7 is opened in the same batch, into the buffer it was sealed from...
	queue(aead_op, records, 0,
	      {set.out, 1 + 7 * stride, sunscreen_size, set.text, 120, set.aad, aad_at, sizeof(aead_aad), set.key, key_at, set.nonce, decrypt});
	memory.expect(set.text, 120, bytes(sunscreen), sunscreen_size);
	// ...the plaintext, read as a sealed record, never authenticates...
	queue(aead_op, records + 1, io_error,
	      {set.text, text_at, sunscreen_size, set.out, out_size - sunscreen_size, set.aad, aad_at, sizeof(aead_aad), set.key, key_at, set.nonce, decrypt});
	// ...and a stream cipher runs in place.
	queue(stream_op, records + 2, 0,
	      {set.text, text_at, sunscreen_size, set.text, text_at, set.key, 0, set.nonce, nonce_at, 1, chacha20, 0});
	memory.expect(set.text, text_at, sunscreen_cipher, sunscreen_size);

	assert(get32(mailbox.mb + 40) == mailbox.completion_head); // Nothing ran before the poll.
	assert(!mailbox.sdk.poll());
	for (size_t i = 0; i < ids.size(); ++i) {
		const uint8_t *reply = mailbox.complete(ids[i], answers[i].first, answers[i].second);
		assert(get32(reply + 12) == i); // The batch cookie, as the SDK maps its replies.
		if (i < records)
			check_result(reply, sizeof(aead_cipher), chacha20_poly1305, 0);
		else if (i == records)
			check_result(reply, sunscreen_size, chacha20_poly1305, decrypt);
		else if (i == records + 1)
			assert(get16(reply + 10) == 0);
		else
			check_result(reply, sunscreen_size, chacha20, 0);
	}
	assert(memory.verify());
}

// SHA-256 of a million 'a' (RFC 6234 8.5): a length no 16-bit field could carry.
void check_large(Memory &memory, const Set &set)
{
	constexpr uint32_t length = 1000000;
	const uint32_t big = memory.allocate(length + 2);
	memory.fill(big, 0, length + 2, 'a');
	memory.fill(set.out, 0, out_size, sentinel);
	check_result(send(memory.mailbox, hash_op, {big, 1, length, set.out, out_at, 0, 0, 0, sha256, 0}),
	             sizeof(sha256_million_a), sha256, 0);
	memory.expect(set.out, out_at, sha256_million_a, sizeof(sha256_million_a));
	assert(memory.verify());
	memory.release();
}

void check_unavailable_provider()
{
	Mailbox z2(4 * 1024 * 1024); // Probe the base service before restricting fetches.
	// Fail the optional algorithm probes without depending on installed providers.
	assert(EVP_set_default_properties(nullptr, "provider=zz9000_unavailable") == 1);
	check_service(z2, 1, 3);
	Memory window(z2, 0);
	const Set set = allocate(window);
	const uint8_t scalar[32] = {1}, base_point[32] = {9};
	window.write(set.key, key_at, scalar, sizeof(scalar));
	window.write(set.text, text_at, base_point, sizeof(base_point));
	window.fill(set.out, 0, out_size, sentinel);
	const auto *reply = send(z2, kx_op, {set.key, key_at, set.text, text_at, set.out, out_at, x25519, 0}, unsupported);
	assert(get16(reply + 10) == 0);
	assert(window.verify());
	for (const uint32_t flags : {0u, p256_keygen_flag}) {
		reply = send(z2, kx_op, {set.key, key_at, set.text, text_at, set.out, out_at, p256, flags}, unsupported);
		assert(get16(reply + 10) == 0);
		assert(window.verify());
	}
	reply = send(z2, verify_op, {ecdsa_p256, set.text, text_at, 32, set.out, out_at, 64,
	                            set.key, 0, 65}, unsupported);
	assert(get16(reply + 10) == 0);
	assert(window.verify());
}
} // namespace

int main(int argc, char **argv)
{
	if (argc == 2 && std::strcmp(argv[1], "provider-unavailable") == 0) {
		check_unavailable_provider();
		return 0;
	}
	Mailbox z2(4 * 1024 * 1024), z3(128 * 1024 * 1024);
	// The firmware's mailboxes: 22-entry rings ending at the audio scratch base
	// on Zorro II, 64-entry ones above the SDK heap on Zorro III.
	assert(zz9000_test_mailbox_arm(z2.sdk) == 0x005df480 && z2.entries == 22);
	assert(zz9000_test_mailbox_arm(z3.sdk) == 0x08100000 && z3.entries == 64);
	constexpr uint32_t flags =
		1u | x25519_service_flag | p256_service_flags | ecdsa_service_flag | aes_gcm_service_flag;
	check_service(z2, flags, 5);
	check_service(z3, flags, 5);
	{
		// What a Zorro II client maps: a few KiB of its 64 KiB host window.
		Memory window(z2, 0);
		const Set set = allocate(window);
		check_ops(window, set);
		check_aes_gcm(window, set);
		check_x25519(window, set);
		check_p256(window, set);
		check_ecdsa(window, set);
		check_batch(z2, window, set);
	}
	{
		// Beyond that window the card keeps the buffer, and the client copies in and out.
		Memory card(z2, card_only);
		const Set set = allocate(card);
		check_ops(card, set);
		check_aes_gcm(card, set);
		check_x25519(card, set);
		check_p256(card, set);
		check_ecdsa(card, set);
		check_batch(z2, card, set);
	}
	{
		Memory heap(z3, 0);
		const Set set = allocate(heap);
		check_ops(heap, set);
		check_aes_gcm(heap, set);
		check_x25519(heap, set);
		check_p256(heap, set);
		check_ecdsa(heap, set);
		check_batch(z3, heap, set);
		check_large(heap, set);
	}
}
#else
} // namespace

// Built without OpenSSL, the service does not exist: nothing advertises it, and
// a client that asks is told so instead of finding half of one.
int main()
{
	Mailbox z2(4 * 1024 * 1024), z3(128 * 1024 * 1024);
	for (Mailbox *mailbox : {&z2, &z3}) {
		assert(!(get32(mailbox->mb + 44) & capability));
		assert(!(get32(mailbox->call(0x0001, nullptr, 0) + 24) & capability));
		assert(get16(words(*mailbox, 0x0004, 4, {service}, not_found) + 10) == 0);
		for (const uint16_t opcode : {uint16_t(0x0800), uint16_t(0x0801), uint16_t(0x0802),
		                              uint16_t(0x0803), uint16_t(0x0804), uint16_t(0x0805)})
			assert(get16(words(*mailbox, opcode, 48, {1, text_at, 3, 1, out_at, 0, 0, 0, sha256, 0}, unsupported) + 10) == 0);
	}
}
#endif
