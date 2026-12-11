/*
 * ZZ9000 SDK crypto service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_CRYPTO_H
#define AMIBERRY_ZZ9000_SDK_CRYPTO_H

#include <cstdint>

namespace zz9000_sdk {

class Engine;

// ZZ9000 SDK v2 crypto service and its optional service flags.
constexpr uint16_t crypto_service = 0x0800;
constexpr uint16_t crypto_base_ops = 3;
constexpr uint16_t crypto_kx_ops = crypto_base_ops + 1;
constexpr uint16_t crypto_ops = crypto_kx_ops + 1;
constexpr uint32_t crypto_service_version = 0x00020000;
constexpr uint32_t crypto_capability = 1u << 8;
constexpr uint32_t crypto_x25519_flag = 1u << 16;
constexpr uint32_t crypto_p256_flag = 1u << 17;
constexpr uint32_t crypto_ecdsa_p256_flag = 1u << 18;
constexpr uint32_t crypto_aes_gcm_flag = 1u << 20;
constexpr uint32_t crypto_p256_keygen_flag = 1u << 21;
constexpr uint32_t crypto_kx_service_flags = crypto_x25519_flag | crypto_p256_flag | crypto_p256_keygen_flag;

#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
// True when the configured OpenSSL providers serve the whole baseline.
// Probed once per process without explicitly loading a provider.
bool crypto_supported();
uint32_t crypto_service_flags();
// Serves one opcode of crypto_service from the engine's shared buffers.
uint16_t dispatch_crypto(Engine &engine, uint16_t opcode,
                         const uint8_t *request, uint16_t request_length,
                         uint8_t *reply, uint16_t *reply_length);
#endif

// ZZ9K_CAP_CRYPTO, and with it the service, only where OpenSSL serves the
// whole baseline.
inline uint32_t crypto_capability_bits()
{
#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
	return crypto_supported() ? crypto_capability : 0;
#else
	return 0;
#endif
}

} // namespace zz9000_sdk

#endif
