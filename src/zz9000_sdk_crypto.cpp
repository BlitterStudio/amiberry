/*
 * ZZ9000 SDK crypto service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "zz9000_sdk_crypto.h"

#ifndef AMIBERRY_WITH_OPENSSL_CRYPTO
// Without OpenSSL the service is neither advertised nor served; the
// translation unit only has to compile on its own, which the SDK tests do.
typedef int zz9000_sdk_crypto_disabled;
#else

#include "zz9000_sdk.h"
#include "zz9000_sdk_internal.h"

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/opensslv.h>
#include <openssl/params.h>

#if OPENSSL_VERSION_NUMBER < 0x30000000L
#error "ZZ9000 SDK crypto offload needs OpenSSL 3"
#endif

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

namespace zz9000_sdk {
namespace {

// The request words, as the SDK's ZZ9KCrypto*Payload and its enums carry them.
constexpr uint16_t hash_payload_length = 40; // Its reserved tail may be left out.
constexpr uint16_t full_payload_length = 48;
constexpr uint32_t hash_sha1 = 1;
constexpr uint32_t hash_sha256 = 2;
constexpr uint32_t hash_poly1305 = 6;
constexpr uint32_t hash_flag_hmac = 1u << 0;
constexpr uint32_t stream_chacha20 = 1;
constexpr uint32_t aead_chacha20_poly1305 = 1;
constexpr uint32_t aead_aes128_gcm = 2;
constexpr uint32_t aead_aes256_gcm = 3;
constexpr uint32_t aead_flag_decrypt = 1u << 0;
constexpr uint32_t aead_alg_shift = 8;
constexpr uint32_t aead_alg_mask = 0xffu << aead_alg_shift;
constexpr uint32_t kx_x25519 = 1;
constexpr uint32_t kx_p256 = 2;
constexpr uint32_t kx_keygen = 1;
constexpr uint32_t sha1_digest_length = 20;
constexpr uint32_t sha256_digest_length = 32;
constexpr uint32_t max_digest_length = 32;
constexpr uint32_t mac_key_length = 32;
constexpr uint32_t tag_length = 16;
constexpr uint32_t chacha20_key_length = 32;
constexpr uint32_t chacha20_nonce_length = 12;
constexpr uint32_t chacha20_block_size = 64;
constexpr uint32_t aes128_key_length = 16;
constexpr uint32_t aes256_key_length = 32;
constexpr uint32_t x25519_length = 32;
constexpr uint32_t p256_scalar_length = 32;
constexpr uint32_t p256_point_length = 65;
constexpr char chacha20_poly1305_name[] = "ChaCha20-Poly1305";
constexpr char aes128_gcm_name[] = "AES-128-GCM";
constexpr char aes256_gcm_name[] = "AES-256-GCM";

enum class Compute { ok, unsupported, failed };

// An OpenSSL object, released with its own free function.
template <auto Free>
struct Freer {
	template <typename T>
	void operator()(T *pointer) const { Free(pointer); }
};
using Md = std::unique_ptr<EVP_MD, Freer<&EVP_MD_free>>;
using MdCtx = std::unique_ptr<EVP_MD_CTX, Freer<&EVP_MD_CTX_free>>;
using Mac = std::unique_ptr<EVP_MAC, Freer<&EVP_MAC_free>>;
using MacCtx = std::unique_ptr<EVP_MAC_CTX, Freer<&EVP_MAC_CTX_free>>;
using Cipher = std::unique_ptr<EVP_CIPHER, Freer<&EVP_CIPHER_free>>;
using CipherCtx = std::unique_ptr<EVP_CIPHER_CTX, Freer<&EVP_CIPHER_CTX_free>>;
using Key = std::unique_ptr<EVP_PKEY, Freer<&EVP_PKEY_free>>;
using KeyCtx = std::unique_ptr<EVP_PKEY_CTX, Freer<&EVP_PKEY_CTX_free>>;

// RC1 has one AES-GCM flag for both key sizes. Leave the base service
// available even if the configured OpenSSL provider offers neither.
bool aes_gcm_supported()
{
	static const bool supported = [] {
		Cipher aes128(EVP_CIPHER_fetch(nullptr, aes128_gcm_name, nullptr));
		Cipher aes256(EVP_CIPHER_fetch(nullptr, aes256_gcm_name, nullptr));
		return aes128 && aes256;
	}();
	return supported;
}

// Key material, wiped when it goes out of scope.
template <uint32_t Size>
struct Secret {
	uint8_t bytes[Size] = {};
	~Secret() { OPENSSL_cleanse(bytes, Size); }
};

// Keep handled EVP errors from leaking into other OpenSSL users on this thread.
class ErrorScope {
	const bool marked_ = ERR_set_mark() == 1;
public:
	~ErrorScope()
	{
		if (marked_)
			ERR_pop_to_mark();
		else
			ERR_clear_error();
	}
};

uint16_t x25519_derive(const uint8_t *scalar, const uint8_t *point, uint8_t *shared)
{
	const ErrorScope errors;
	Key private_key(EVP_PKEY_new_raw_private_key_ex(nullptr, "X25519", nullptr,
	                                              scalar, x25519_length));
	Key peer_key(EVP_PKEY_new_raw_public_key_ex(nullptr, "X25519", nullptr,
	                                          point, x25519_length));
	if (!private_key || !peer_key)
		return io_error;
	KeyCtx ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, private_key.get(), nullptr));
	if (!ctx || EVP_PKEY_derive_init(ctx.get()) != 1)
		return io_error;

	size_t length = x25519_length;
	// OpenSSL's default provider refuses small-order points during derive.
	// A provider returning an all-zero secret is also rejected by the card.
	if (EVP_PKEY_derive_set_peer(ctx.get(), peer_key.get()) != 1 ||
	    EVP_PKEY_derive(ctx.get(), shared, &length) != 1)
		return bad_request;
	if (length != x25519_length)
		return io_error;
	constexpr uint8_t zero[x25519_length] = {};
	return CRYPTO_memcmp(shared, zero, x25519_length) == 0 ? bad_request : ok;
}

bool x25519_supported()
{
	// Check raw key import and agreement together without loading a provider.
	static const bool supported = [] {
		constexpr uint8_t scalar[x25519_length] = {1};
		constexpr uint8_t base_point[x25519_length] = {9};
		Secret<x25519_length> shared;
		return x25519_derive(scalar, base_point, shared.bytes) == ok;
	}();
	return supported;
}

#ifndef OPENSSL_NO_EC
constexpr uint32_t verify_ecdsa_p256 = 1;

using Bn = std::unique_ptr<BIGNUM, Freer<&BN_clear_free>>;
using EcGroup = std::unique_ptr<EC_GROUP, Freer<&EC_GROUP_free>>;
using EcPoint = std::unique_ptr<EC_POINT, Freer<&EC_POINT_free>>;

KeyCtx p256_importer()
{
	KeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
	if (!ctx || EVP_PKEY_fromdata_init(ctx.get()) != 1)
		return {};
	return ctx;
}

Key p256_import(EVP_PKEY_CTX *ctx, int selection, const OSSL_PARAM &material)
{
	char group[] = "prime256v1";
	OSSL_PARAM params[] = {
		OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, group, 0),
		material,
		OSSL_PARAM_construct_end(),
	};
	EVP_PKEY *key = nullptr;
	if (EVP_PKEY_fromdata(ctx, &key, selection, params) != 1) {
		EVP_PKEY_free(key);
		return {};
	}
	return Key(key);
}

Key p256_import_peer(EVP_PKEY_CTX *ctx, const uint8_t *point)
{
	if (point[0] != POINT_CONVERSION_UNCOMPRESSED)
		return {};
	return p256_import(ctx, EVP_PKEY_PUBLIC_KEY,
	                   OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY,
	                       const_cast<uint8_t *>(point), p256_point_length));
}

uint16_t p256_derive(EVP_PKEY_CTX *importer, EVP_PKEY *peer,
                     const uint8_t *scalar, uint8_t *shared)
{
	Bn d(BN_bin2bn(scalar, p256_scalar_length, nullptr));
	// OSSL_PARAM's unsigned integers use native byte order, unlike the wire scalar.
	Secret<p256_scalar_length> native;
	if (!d || BN_bn2nativepad(d.get(), native.bytes, sizeof(native.bytes)) != p256_scalar_length)
		return io_error;
	Key key = p256_import(importer, EVP_PKEY_KEYPAIR,
	                      OSSL_PARAM_construct_BN(OSSL_PKEY_PARAM_PRIV_KEY, native.bytes,
	                                              sizeof(native.bytes)));
	if (!key)
		return bad_request;
	KeyCtx ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), nullptr));
	if (!ctx)
		return io_error;
	if (EVP_PKEY_private_check(ctx.get()) != 1)
		return bad_request;
	if (EVP_PKEY_derive_init(ctx.get()) != 1)
		return io_error;
	if (EVP_PKEY_derive_set_peer(ctx.get(), peer) != 1)
		return bad_request;
	size_t length = p256_scalar_length;
	return EVP_PKEY_derive(ctx.get(), shared, &length) == 1 && length == p256_scalar_length
		? ok : io_error;
}

uint16_t p256_public_key(const uint8_t *scalar, uint8_t *encoded)
{
	// EVP EC key generation chooses its own scalar. RC1 provides one for d*G.
	const EcGroup group(EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1));
	const Bn d(BN_bin2bn(scalar, p256_scalar_length, nullptr));
	if (!group || !d)
		return io_error;
	// EC_POINT_mul uses constant-time multiplication for a scalar in [1, n).
	if (BN_is_zero(d.get()) || BN_cmp(d.get(), EC_GROUP_get0_order(group.get())) >= 0)
		return bad_request;
	const EcPoint point(EC_POINT_new(group.get()));
	if (!point || EC_POINT_mul(group.get(), point.get(), d.get(), nullptr, nullptr, nullptr) != 1)
		return io_error;
	return EC_POINT_point2oct(group.get(), point.get(), POINT_CONVERSION_UNCOMPRESSED,
	                          encoded, p256_point_length, nullptr) == p256_point_length
		? ok : io_error;
}

KeyCtx ecdsa_verifier(EVP_PKEY *key)
{
	KeyCtx ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, key, nullptr));
	if (!ctx || EVP_PKEY_verify_init(ctx.get()) != 1 ||
	    EVP_PKEY_CTX_set_signature_md(ctx.get(), EVP_sha256()) != 1)
		return {};
	return ctx;
}

bool invalid_p256_point(const uint8_t *point)
{
	// Import/check failures don't say whether the key was invalid or the
	// provider failed. Prove an invalid uncompressed point independently.
	const EcGroup group(EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1));
	const Bn x(BN_bin2bn(point + 1, p256_scalar_length, nullptr));
	const Bn y(BN_bin2bn(point + 1 + p256_scalar_length, p256_scalar_length, nullptr));
	if (!group || !x || !y)
		return false;
	const BIGNUM *prime = EC_GROUP_get0_field(group.get());
	if (BN_cmp(x.get(), prime) >= 0 || BN_cmp(y.get(), prime) >= 0)
		return true;

	const std::unique_ptr<BN_CTX, Freer<&BN_CTX_free>> ctx(BN_CTX_new());
	if (!ctx)
		return false;
	BN_CTX_start(ctx.get());
	BIGNUM *a = BN_CTX_get(ctx.get()), *b = BN_CTX_get(ctx.get());
	BIGNUM *lhs = BN_CTX_get(ctx.get()), *rhs = BN_CTX_get(ctx.get());
	// P-256 has cofactor one, so a finite point with y² = (x² + a)x + b
	// modulo the field prime is a valid public point.
	const bool invalid = rhs && EC_GROUP_get_curve(group.get(), nullptr, a, b, ctx.get()) == 1 &&
	                     BN_mod_sqr(lhs, y.get(), prime, ctx.get()) == 1 &&
	                     BN_mod_sqr(rhs, x.get(), prime, ctx.get()) == 1 &&
	                     BN_mod_add(rhs, rhs, a, prime, ctx.get()) == 1 &&
	                     BN_mod_mul(rhs, rhs, x.get(), prime, ctx.get()) == 1 &&
	                     BN_mod_add(rhs, rhs, b, prime, ctx.get()) == 1 &&
	                     BN_cmp(lhs, rhs) != 0;
	BN_CTX_end(ctx.get());
	return invalid;
}

bool ecdsa_infinite_sum(const uint8_t *point, const uint8_t *digest, const BIGNUM *r)
{
	// OpenSSL can report an internal error when it cannot read the affine
	// coordinates of infinity. The sum is infinity iff digest*G + r*Q is:
	// multiplying by the inverse of s cannot change that.
	const EcGroup group(EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1));
	if (!group)
		return false;
	const EcPoint peer(EC_POINT_new(group.get())), sum(EC_POINT_new(group.get()));
	const Bn hash(BN_bin2bn(digest, sha256_digest_length, nullptr));
	return peer && sum && hash &&
	       EC_POINT_oct2point(group.get(), peer.get(), point, p256_point_length, nullptr) == 1 &&
	       EC_POINT_mul(group.get(), sum.get(), hash.get(), peer.get(), r, nullptr) == 1 &&
	       EC_POINT_is_at_infinity(group.get(), sum.get()) == 1;
}

struct Verification {
	uint16_t status;
	bool valid = false;
};

Verification ecdsa_p256_verify(const uint8_t *point, const uint8_t *digest,
                               const uint8_t *signature)
{
	const ErrorScope errors;
	if (point[0] != POINT_CONVERSION_UNCOMPRESSED)
		return {ok, false};
	KeyCtx importer = p256_importer();
	if (!importer)
		return {io_error};
	Key key = p256_import_peer(importer.get(), point);
	if (!key)
		return {invalid_p256_point(point) ? ok : io_error};
	KeyCtx ctx = ecdsa_verifier(key.get());
	if (!ctx)
		return {io_error};
	if (EVP_PKEY_public_check(ctx.get()) != 1)
		return {invalid_p256_point(point) ? ok : io_error};

	// The RC1 wire format is fixed-width r || s; EVP expects DER.
	std::unique_ptr<ECDSA_SIG, Freer<&ECDSA_SIG_free>> sig(ECDSA_SIG_new());
	Bn r(BN_bin2bn(signature, p256_scalar_length, nullptr));
	Bn s(BN_bin2bn(signature + p256_scalar_length, p256_scalar_length, nullptr));
	if (!sig || !r || !s || ECDSA_SIG_set0(sig.get(), r.get(), s.get()) != 1)
		return {io_error};
	r.release();
	s.release();
	// Each INTEGER can need a sign byte and a two-byte header; the sequence
	// adds two more bytes.
	uint8_t der[2 * (p256_scalar_length + 3) + 2];
	uint8_t *end = der;
	const int length = i2d_ECDSA_SIG(sig.get(), &end);
	if (length <= 0)
		return {io_error};

	const int status = EVP_PKEY_verify(ctx.get(), der, length, digest, sha256_digest_length);
	// Only replace a provider error if the signature is independently
	// proven invalid. Otherwise AmiSSL needs the error to fall back.
	if (status < 0 && !ecdsa_infinite_sum(point, digest, ECDSA_SIG_get0_r(sig.get())))
		return {io_error};
	return {ok, status == 1};
}

uint32_t p256_service_flags()
{
	static const uint32_t flags = []() -> uint32_t {
		const ErrorScope errors;
		KeyCtx importer = p256_importer();
		if (!importer)
			return 0;
		uint8_t scalar[p256_scalar_length] = {};
		scalar[p256_scalar_length - 1] = 1;
		uint8_t point[p256_point_length];
		if (p256_public_key(scalar, point) != ok)
			return 0;
		// Check the configured provider can import a P-256 point before advertising keygen.
		Key peer = p256_import_peer(importer.get(), point);
		if (!peer)
			return 0;
		Secret<p256_scalar_length> shared;
		const KeyCtx verifier = ecdsa_verifier(peer.get());
		return crypto_p256_keygen_flag |
		       (p256_derive(importer.get(), peer.get(), scalar, shared.bytes) == ok ? crypto_p256_flag : 0u) |
		       (verifier && EVP_PKEY_public_check(verifier.get()) == 1 ? crypto_ecdsa_p256_flag : 0u);
	}();
	return flags;
}

uint16_t p256_kx(const uint8_t *scalar, const uint8_t *point, uint8_t *output)
{
	const ErrorScope errors;
	if (!point)
		return p256_public_key(scalar, output);
	KeyCtx importer = p256_importer();
	if (!importer)
		return io_error;
	Key peer = p256_import_peer(importer.get(), point);
	return peer ? p256_derive(importer.get(), peer.get(), scalar, output) : bad_request;
}
#else
constexpr uint32_t p256_service_flags() { return 0; }
uint16_t p256_kx(const uint8_t *, const uint8_t *, uint8_t *) { return unsupported; }
#endif

// Uninitialised scratch, wiped when released: plaintext held back until its
// tag is verified, and input that an overlapping output would overwrite.
class Wiped {
public:
	explicit Wiped(uint32_t size) : size_(size), bytes_(new uint8_t[size]) {}
	~Wiped() { OPENSSL_cleanse(bytes_.get(), size_); }
	Wiped(const Wiped &) = delete;
	Wiped &operator=(const Wiped &) = delete;
	uint8_t *data() const { return bytes_.get(); }
private:
	const uint32_t size_;
	std::unique_ptr<uint8_t[]> bytes_;
};

// ZZ9KCryptoResult: what reached the destination, the algorithm and the
// request's flags, in one full payload.
void result(uint8_t *reply, uint16_t *reply_length, uint32_t bytes_written,
            uint32_t algorithm, uint32_t flags)
{
	std::memset(reply, 0, full_payload_length);
	put32(reply, bytes_written);
	put32(reply + 4, algorithm);
	put32(reply + 8, flags);
	*reply_length = full_payload_length;
}

// A shared buffer, or no storage for a handle that is not one.
struct Span {
	uint8_t *data = nullptr;
	uint32_t length = 0;
};

Span buffer_span(Engine &engine, uint32_t handle)
{
	Span span;
	span.data = engine.buffer_data(handle);
	span.length = engine.buffer_length(handle);
	return span;
}

// The card's buffer_range_valid().
bool range_valid(const Span &span, uint32_t offset, uint32_t length)
{
	return span.data && offset <= span.length && length <= span.length - offset;
}

// The provider refusing an algorithm is UNSUPPORTED, as it is on the card;
// any other OpenSSL failure is an I/O error.
uint16_t status_of(Compute compute)
{
	return compute == Compute::unsupported ? unsupported : io_error;
}

// EVP_CipherUpdate() takes an int.
Compute cipher_update(EVP_CIPHER_CTX *ctx, uint8_t *out, const uint8_t *in,
                      uint32_t length)
{
	for (uint32_t done = 0; done < length;) {
		const int chunk = static_cast<int>(std::min<uint32_t>(length - done, 1u << 30));
		int written = 0;
		if (EVP_CipherUpdate(ctx, out + done, &written, in + done, chunk) != 1 ||
		    written != chunk)
			return Compute::failed;
		done += static_cast<uint32_t>(written);
	}
	return Compute::ok;
}

// SHA-1 or SHA-256 of one range.
Compute digest(const char *name, const uint8_t *data, uint32_t length,
               uint8_t out[max_digest_length], std::size_t *out_length)
{
	Md md(EVP_MD_fetch(nullptr, name, nullptr));
	MdCtx ctx(EVP_MD_CTX_new());
	unsigned int size = 0;
	if (!md)
		return Compute::unsupported;
	if (!ctx || EVP_DigestInit_ex(ctx.get(), md.get(), nullptr) != 1 ||
	    EVP_DigestUpdate(ctx.get(), data, length) != 1 ||
	    EVP_DigestFinal_ex(ctx.get(), out, &size) != 1)
		return Compute::failed;
	*out_length = size;
	return Compute::ok;
}

// HMAC with SHA-1 or SHA-256.
Compute hmac(const char *name, const uint8_t *key, uint32_t key_length,
             const uint8_t *data, uint32_t length,
             uint8_t out[max_digest_length], std::size_t *out_length)
{
	Mac mac(EVP_MAC_fetch(nullptr, "HMAC", nullptr));
	MacCtx ctx(EVP_MAC_CTX_new(mac.get()));
	if (!mac)
		return Compute::unsupported;
	OSSL_PARAM params[] = {
		OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST,
		                                 const_cast<char *>(name), 0),
		OSSL_PARAM_construct_end()
	};
	if (!ctx || EVP_MAC_init(ctx.get(), key, key_length, params) != 1 ||
	    EVP_MAC_update(ctx.get(), data, length) != 1 ||
	    EVP_MAC_final(ctx.get(), out, out_length, max_digest_length) != 1)
		return Compute::failed;
	return Compute::ok;
}

// Poly1305 (RFC 8439 section 2.5) with a 32-byte key.
Compute poly1305(const uint8_t key[mac_key_length], const uint8_t *data,
                 uint32_t length, uint8_t tag[tag_length])
{
	Mac mac(EVP_MAC_fetch(nullptr, "Poly1305", nullptr));
	MacCtx ctx(EVP_MAC_CTX_new(mac.get()));
	std::size_t out_length = 0;
	if (!mac)
		return Compute::unsupported;
	if (!ctx || EVP_MAC_init(ctx.get(), key, mac_key_length, nullptr) != 1 ||
	    EVP_MAC_update(ctx.get(), data, length) != 1 ||
	    EVP_MAC_final(ctx.get(), tag, &out_length, tag_length) != 1 ||
	    out_length != tag_length)
		return Compute::failed;
	return Compute::ok;
}

// ChaCha20 (RFC 8439 section 2.4) as the card's sdk_chacha20_xor(): the
// keystream of one key, nonce and 32-bit block counter XORed into the output.
Compute chacha20_xor(const uint8_t key[chacha20_key_length],
                     const uint8_t nonce[chacha20_nonce_length],
                     uint32_t counter, const uint8_t *in, uint8_t *out,
                     uint32_t length)
{
	Cipher cipher(EVP_CIPHER_fetch(nullptr, "ChaCha20", nullptr));
	if (!cipher)
		return Compute::unsupported;
	// OpenSSL takes the counter and the nonce as one 16-byte little-endian IV.
	uint8_t iv[4 + chacha20_nonce_length] = {};
	std::memcpy(iv + 4, nonce, chacha20_nonce_length);
	while (length) {
		// The counter wraps at 2^32 back to 0 and leaves the nonce alone, as
		// `counter++` does on the card. OpenSSL would carry into the nonce's
		// first word instead, so the stream is cut where the counter wraps
		// and restarted at 0.
		const uint32_t segment = static_cast<uint32_t>(std::min<uint64_t>(
			length, (0x100000000ull - counter) * chacha20_block_size));
		iv[0] = static_cast<uint8_t>(counter);
		iv[1] = static_cast<uint8_t>(counter >> 8);
		iv[2] = static_cast<uint8_t>(counter >> 16);
		iv[3] = static_cast<uint8_t>(counter >> 24);
		CipherCtx ctx(EVP_CIPHER_CTX_new());
		if (!ctx || EVP_CipherInit_ex(ctx.get(), cipher.get(), nullptr, key, iv, 1) != 1)
			return Compute::failed;
		const Compute compute = cipher_update(ctx.get(), out, in, segment);
		if (compute != Compute::ok)
			return compute;
		in += segment;
		out += segment;
		length -= segment;
		counter = 0;
	}
	return Compute::ok;
}

// Seal with an appended tag. Consume the AAD before writing any output.
Compute aead_seal(const EVP_CIPHER *cipher, const uint8_t *key, const uint8_t *nonce,
                  const uint8_t *aad, uint32_t aad_length, const uint8_t *in,
                  uint8_t *out, uint32_t length)
{
	CipherCtx ctx(EVP_CIPHER_CTX_new());
	uint8_t tail[tag_length] = {};
	uint8_t tag[tag_length];
	int out_length = 0;
	if (!ctx || EVP_EncryptInit_ex(ctx.get(), cipher, nullptr, key, nonce) != 1)
		return Compute::failed;
	if (aad_length &&
	    EVP_EncryptUpdate(ctx.get(), nullptr, &out_length, aad, static_cast<int>(aad_length)) != 1)
		return Compute::failed;
	const Compute compute = cipher_update(ctx.get(), out, in, length);
	if (compute != Compute::ok)
		return compute;
	if (EVP_EncryptFinal_ex(ctx.get(), tail, &out_length) != 1 || out_length != 0 ||
	    EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_GET_TAG, tag_length, tag) != 1)
		return Compute::failed;
	std::memcpy(out + length, tag, tag_length);
	return Compute::ok;
}

// The same in reverse, over ciphertext with its appended tag. EVP_DecryptUpdate()
// writes plaintext before EVP_DecryptFinal_ex() checks the tag, so the
// plaintext is decrypted aside and reaches `out` only once the tag has been
// verified; a bad tag leaves `out` exactly as it was.
Compute aead_open(const EVP_CIPHER *cipher, const uint8_t *key, const uint8_t *nonce,
                  const uint8_t *aad, uint32_t aad_length, const uint8_t *in,
                  uint8_t *out, uint32_t length)
{
	Wiped plain(length);
	CipherCtx ctx(EVP_CIPHER_CTX_new());
	uint8_t tail[tag_length] = {};
	int out_length = 0;
	if (!ctx || EVP_DecryptInit_ex(ctx.get(), cipher, nullptr, key, nonce) != 1)
		return Compute::failed;
	if (aad_length &&
	    EVP_DecryptUpdate(ctx.get(), nullptr, &out_length, aad, static_cast<int>(aad_length)) != 1)
		return Compute::failed;
	const Compute compute = cipher_update(ctx.get(), plain.data(), in, length);
	if (compute != Compute::ok)
		return compute;
	if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_TAG, tag_length,
	                        const_cast<uint8_t *>(in + length)) != 1 ||
	    EVP_DecryptFinal_ex(ctx.get(), tail, &out_length) != 1 || out_length != 0)
		return Compute::failed;
	std::memcpy(out, plain.data(), length);
	return Compute::ok;
}

// The input for an output at `out`: itself, unless the output would overwrite
// it before it is read, in which case it is copied aside into `copy`.
const uint8_t *input_for(const uint8_t *in, uint8_t *out, uint32_t length,
                         std::unique_ptr<Wiped> &copy)
{
	const uintptr_t from = reinterpret_cast<uintptr_t>(in);
	const uintptr_t to = reinterpret_cast<uintptr_t>(out);
	if (in == out || (to < from ? to + length <= from : from + length <= to))
		return in;
	copy = std::make_unique<Wiped>(length);
	std::memcpy(copy->data(), in, length);
	return copy->data();
}

// CRYPTO_HASH (0x0800): SHA-1 or SHA-256, plain or as HMAC, or Poly1305 as a
// standalone MAC.
uint16_t crypto_hash(Engine &engine, const uint8_t *request,
                     uint16_t request_length, uint8_t *reply,
                     uint16_t *reply_length)
{
	if (request_length < hash_payload_length)
		return bad_request;
	const uint32_t algorithm = be32(request + 32);
	const uint32_t flags = be32(request + 36);
	if (flags & ~hash_flag_hmac)
		return unsupported;
	if (algorithm == hash_poly1305 && flags)
		return unsupported;
	const bool mac = algorithm == hash_poly1305;
	const uint32_t digest_length = algorithm == hash_sha1 ? sha1_digest_length :
		algorithm == hash_sha256 ? sha256_digest_length :
		mac ? tag_length : 0;
	if (!digest_length)
		return unsupported;

	const Span src = buffer_span(engine, be32(request + 0));
	const Span dst = buffer_span(engine, be32(request + 12));
	const uint32_t src_offset = be32(request + 4), src_length = be32(request + 8);
	const uint32_t dst_offset = be32(request + 16);
	if (!range_valid(src, src_offset, src_length) || !src_length ||
	    !range_valid(dst, dst_offset, digest_length))
		return bad_handle;
	// A plain hash ignores the key words, however invalid.
	const uint8_t *key = nullptr;
	uint32_t key_length = 0;
	if (mac || (flags & hash_flag_hmac)) {
		const Span key_span = buffer_span(engine, be32(request + 20));
		const uint32_t key_offset = be32(request + 24);
		key_length = be32(request + 28);
		if (!range_valid(key_span, key_offset, key_length) || !key_length)
			return bad_handle;
		if (mac && key_length != mac_key_length)
			return bad_request;
		key = key_span.data + key_offset;
	}

	// The digest is complete before any of it reaches the destination, so the
	// destination may lie inside the source.
	uint8_t value[max_digest_length] = {};
	std::size_t produced = 0;
	const uint8_t *data = src.data + src_offset;
	const char *name = algorithm == hash_sha1 ? "SHA1" : "SHA256";
	Compute compute = Compute::ok;
	if (mac) {
		compute = poly1305(key, data, src_length, value);
	} else {
		if (key)
			compute = hmac(name, key, key_length, data, src_length, value, &produced);
		else
			compute = digest(name, data, src_length, value, &produced);
		if (compute == Compute::ok && produced != digest_length)
			compute = Compute::failed;
	}
	if (compute != Compute::ok)
		return status_of(compute);
	std::memcpy(dst.data + dst_offset, value, digest_length);
	result(reply, reply_length, digest_length, algorithm, flags);
	return ok;
}

// CRYPTO_STREAM (0x0801): ChaCha20 from a caller's key, nonce and counter.
uint16_t crypto_stream(Engine &engine, const uint8_t *request,
                       uint16_t request_length, uint8_t *reply,
                       uint16_t *reply_length)
{
	if (request_length < full_payload_length)
		return bad_request;
	if (be32(request + 44))
		return unsupported; // flags
	if (be32(request + 40) != stream_chacha20)
		return unsupported;
	const Span src = buffer_span(engine, be32(request + 0));
	const Span dst = buffer_span(engine, be32(request + 12));
	const Span key = buffer_span(engine, be32(request + 20));
	const Span nonce = buffer_span(engine, be32(request + 28));
	const uint32_t src_offset = be32(request + 4), src_length = be32(request + 8);
	const uint32_t dst_offset = be32(request + 16);
	const uint32_t key_offset = be32(request + 24), nonce_offset = be32(request + 32);
	const uint32_t counter = be32(request + 36);
	if (!range_valid(src, src_offset, src_length) || !src_length ||
	    !range_valid(dst, dst_offset, src_length) ||
	    !range_valid(key, key_offset, chacha20_key_length) ||
	    !range_valid(nonce, nonce_offset, chacha20_nonce_length))
		return bad_handle;

	// Key and nonce are taken before anything is written: either may sit in
	// the output range.
	Secret<chacha20_key_length> chacha_key;
	Secret<chacha20_nonce_length> chacha_nonce;
	std::memcpy(chacha_key.bytes, key.data + key_offset, sizeof(chacha_key.bytes));
	std::memcpy(chacha_nonce.bytes, nonce.data + nonce_offset, sizeof(chacha_nonce.bytes));
	uint8_t *out = dst.data + dst_offset;
	std::unique_ptr<Wiped> copy;
	const Compute compute = chacha20_xor(chacha_key.bytes, chacha_nonce.bytes, counter,
	                                     input_for(src.data + src_offset, out, src_length, copy),
	                                     out, src_length);
	if (compute != Compute::ok)
		return status_of(compute);
	result(reply, reply_length, src_length, stream_chacha20, 0);
	return ok;
}

// CRYPTO_AEAD (0x0802): the tag follows the ciphertext for each algorithm.
uint16_t crypto_aead(Engine &engine, const uint8_t *request,
                     uint16_t request_length, uint8_t *reply,
                     uint16_t *reply_length)
{
	if (request_length < full_payload_length)
		return bad_request;
	const uint32_t flags = be32(request + 44);
	if (flags & ~(aead_flag_decrypt | aead_alg_mask))
		return unsupported;
	// Zero is the RC1 legacy encoding for ChaCha20-Poly1305.
	const uint32_t encoded_algorithm = (flags & aead_alg_mask) >> aead_alg_shift;
	const uint32_t algorithm = encoded_algorithm ? encoded_algorithm : aead_chacha20_poly1305;
	const char *cipher_name;
	uint32_t key_length;
	switch (algorithm) {
		case aead_chacha20_poly1305:
			cipher_name = chacha20_poly1305_name;
			key_length = chacha20_key_length;
			break;
		case aead_aes128_gcm:
		case aead_aes256_gcm:
			if (!aes_gcm_supported())
				return unsupported;
			cipher_name = algorithm == aead_aes128_gcm ? aes128_gcm_name : aes256_gcm_name;
			key_length = algorithm == aead_aes128_gcm ? aes128_key_length : aes256_key_length;
			break;
		default:
			return unsupported;
	}
	const bool decrypt = (flags & aead_flag_decrypt) != 0;

	const Span src = buffer_span(engine, be32(request + 0));
	const Span dst = buffer_span(engine, be32(request + 12));
	const Span aad = buffer_span(engine, be32(request + 20));
	const Span key = buffer_span(engine, be32(request + 32));
	const Span nonce = buffer_span(engine, be32(request + 40));
	const uint32_t src_offset = be32(request + 4), src_length = be32(request + 8);
	const uint32_t dst_offset = be32(request + 16);
	const uint32_t aad_offset = be32(request + 24), aad_length = be32(request + 28);
	const uint32_t key_offset = be32(request + 36);
	// Decryption reads the tag after the ciphertext, encryption writes it there.
	if (!src_length || src_length > 0xffffffffu - tag_length)
		return bad_request;
	const uint32_t src_total = decrypt ? src_length + tag_length : src_length;
	if (!range_valid(src, src_offset, src_total) ||
	    !range_valid(key, key_offset, key_length) ||
	    !range_valid(nonce, 0, chacha20_nonce_length) ||
	    !range_valid(dst, dst_offset, decrypt ? src_length : src_length + tag_length) ||
	    (aad_length && !range_valid(aad, aad_offset, aad_length)))
		return bad_handle;

	// Key and nonce are taken before anything is written: either may sit in
	// the output range.
	Cipher aead(EVP_CIPHER_fetch(nullptr, cipher_name, nullptr));
	if (!aead)
		return unsupported;
	Secret<std::max(chacha20_key_length, aes256_key_length)> aead_key;
	Secret<chacha20_nonce_length> aead_nonce;
	std::memcpy(aead_key.bytes, key.data + key_offset, key_length);
	std::memcpy(aead_nonce.bytes, nonce.data, sizeof(aead_nonce.bytes));
	const uint8_t *aad_bytes = aad_length ? aad.data + aad_offset : nullptr;
	const uint8_t *in = src.data + src_offset;
	uint8_t *out = dst.data + dst_offset;
	if (decrypt) {
		// Nothing reaches the destination until the tag is verified.
		const Compute compute = aead_open(aead.get(), aead_key.bytes, aead_nonce.bytes,
		                                  aad_bytes, aad_length, in, out, src_length);
		if (compute != Compute::ok)
			return status_of(compute);
		result(reply, reply_length, src_length, algorithm, flags);
		return ok;
	}
	std::unique_ptr<Wiped> copy;
	const Compute compute = aead_seal(aead.get(), aead_key.bytes, aead_nonce.bytes,
	                                  aad_bytes, aad_length, input_for(in, out, src_length, copy),
	                                  out, src_length);
	if (compute != Compute::ok)
		return status_of(compute);
	result(reply, reply_length, src_length + tag_length, algorithm, flags);
	return ok;
}

// CRYPTO_KX (0x0803): X25519 or P-256 key agreement and public-key derivation.
uint16_t crypto_kx(Engine &engine, const uint8_t *request,
                   uint16_t request_length, uint8_t *reply,
                   uint16_t *reply_length)
{
	if (request_length < full_payload_length)
		return bad_request;
	const uint32_t algorithm = be32(request + 24);
	const uint32_t flags = be32(request + 28);
	const bool keygen = algorithm == kx_p256 && flags == kx_keygen;
	if (algorithm == kx_x25519) {
		if (flags || !x25519_supported())
			return unsupported;
	} else if (algorithm == kx_p256) {
		const uint32_t required = keygen ? crypto_p256_keygen_flag : crypto_p256_flag;
		if ((flags && !keygen) || !(p256_service_flags() & required))
			return unsupported;
	} else {
		return unsupported;
	}

	const Span scalar = buffer_span(engine, be32(request));
	const Span dst = buffer_span(engine, be32(request + 16));
	const uint32_t scalar_offset = be32(request + 4);
	const uint32_t dst_offset = be32(request + 20);
	const uint32_t key_length = algorithm == kx_x25519 ? x25519_length : p256_scalar_length;
	const uint32_t written = keygen ? p256_point_length : key_length;
	if (!range_valid(scalar, scalar_offset, key_length) ||
	    !range_valid(dst, dst_offset, written))
		return bad_handle;

	const uint8_t *peer = nullptr;
	if (!keygen) {
		const Span point = buffer_span(engine, be32(request + 8));
		const uint32_t point_offset = be32(request + 12);
		const uint32_t point_length = algorithm == kx_x25519 ? x25519_length : p256_point_length;
		if (!range_valid(point, point_offset, point_length))
			return bad_handle;
		peer = point.data + point_offset;
	}

	// As on the card, don't touch even an overlapping destination on failure.
	Secret<p256_point_length> output;
	const auto *private_key = scalar.data + scalar_offset;
	const uint16_t status = algorithm == kx_x25519
		? x25519_derive(private_key, peer, output.bytes)
		: p256_kx(private_key, peer, output.bytes);
	if (status != ok)
		return status;
	std::memcpy(dst.data + dst_offset, output.bytes, written);
	result(reply, reply_length, written, algorithm, flags);
	return ok;
}

#ifndef OPENSSL_NO_EC
// CRYPTO_VERIFY (0x0804): the first result word is a boolean, not a byte count.
uint16_t crypto_verify(Engine &engine, const uint8_t *request,
                       uint16_t request_length, uint8_t *reply,
                       uint16_t *reply_length)
{
	if (!(p256_service_flags() & crypto_ecdsa_p256_flag))
		return unsupported;
	if (request_length < full_payload_length)
		return bad_request;
	const Span hash = buffer_span(engine, be32(request + 4));
	const uint32_t hash_offset = be32(request + 8);
	if (!range_valid(hash, hash_offset, sha256_digest_length))
		return bad_handle;
	const uint32_t algorithm = be32(request);
	if (algorithm != verify_ecdsa_p256)
		return unsupported;

	// RC1 uses fixed widths for ECDSA regardless of the three length fields.
	const Span signature = buffer_span(engine, be32(request + 16));
	const Span key = buffer_span(engine, be32(request + 28));
	const uint32_t sig_offset = be32(request + 20), key_offset = be32(request + 32);
	if (!range_valid(signature, sig_offset, 2 * p256_scalar_length) ||
	    !range_valid(key, key_offset, p256_point_length))
		return bad_handle;

	const auto verification = ecdsa_p256_verify(key.data + key_offset, hash.data + hash_offset,
	                                           signature.data + sig_offset);
	if (verification.status == ok)
		result(reply, reply_length, verification.valid ? 1u : 0u, algorithm, 0);
	return verification.status;
}
#endif

} // namespace

bool crypto_supported()
{
	// Probed once per process. Nothing here loads a provider: the service is
	// advertised only when what OpenSSL is already configured with serves all
	// of it.
	static const bool supported = [] {
		Md sha1(EVP_MD_fetch(nullptr, "SHA1", nullptr));
		Md sha256(EVP_MD_fetch(nullptr, "SHA256", nullptr));
		Mac hmac(EVP_MAC_fetch(nullptr, "HMAC", nullptr));
		Mac poly1305(EVP_MAC_fetch(nullptr, "Poly1305", nullptr));
		Cipher chacha20(EVP_CIPHER_fetch(nullptr, "ChaCha20", nullptr));
		Cipher aead(EVP_CIPHER_fetch(nullptr, chacha20_poly1305_name, nullptr));
		return sha1 && sha256 && hmac && poly1305 && chacha20 && aead;
	}();
	return supported;
}

uint32_t crypto_service_flags()
{
	return 1u | (aes_gcm_supported() ? crypto_aes_gcm_flag : 0u) |
	       (x25519_supported() ? crypto_x25519_flag : 0u) | p256_service_flags();
}

uint16_t dispatch_crypto(Engine &engine, uint16_t opcode, const uint8_t *request,
                         uint16_t request_length, uint8_t *reply,
                         uint16_t *reply_length)
{
	*reply_length = 0;
	try {
		switch (opcode) {
			case crypto_service + 0:
				return crypto_hash(engine, request, request_length, reply, reply_length);
			case crypto_service + 1:
				return crypto_stream(engine, request, request_length, reply, reply_length);
			case crypto_service + 2:
				return crypto_aead(engine, request, request_length, reply, reply_length);
			case crypto_service + 3:
				return crypto_kx(engine, request, request_length, reply, reply_length);
#ifndef OPENSSL_NO_EC
			case crypto_service + 4:
				return crypto_verify(engine, request, request_length, reply, reply_length);
#endif
			default:
				return unsupported;
		}
	} catch (const std::bad_alloc &) {
		return no_memory;
	}
}

} // namespace zz9000_sdk

#endif // AMIBERRY_WITH_OPENSSL_CRYPTO
