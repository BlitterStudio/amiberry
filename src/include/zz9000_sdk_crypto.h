/*
 * ZZ9000 SDK crypto service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_CRYPTO_H
#define AMIBERRY_ZZ9000_SDK_CRYPTO_H

#include <cstdint>

namespace zz9000_sdk {

class Engine;

// SDK_SERVICE_CRYPTO as the firmware's service catalog describes it:
// SDK_CAP_CRYPTO, SDK_SERVICE_FLAG_FIRMWARE and no other flag, because none
// of the optional primitives (AES-GCM, key exchange, signature verification,
// modular exponentiation) is served.
constexpr uint16_t crypto_service = 0x0800;
constexpr uint16_t crypto_ops = 3;
constexpr uint32_t crypto_service_version = 0x00020000;
constexpr uint32_t crypto_capability = 1u << 8;
constexpr uint32_t crypto_service_flags = 1u;

#ifdef AMIBERRY_WITH_OPENSSL_CRYPTO
// True when the OpenSSL providers configured for this process serve every
// primitive of the service. Probed once per process; it never loads a
// provider, so a system crypto policy that withholds an algorithm withholds
// the service.
bool crypto_supported();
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
