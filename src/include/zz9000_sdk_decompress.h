/*
 * ZZ9000 SDK decompression service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_DECOMPRESS_H
#define AMIBERRY_ZZ9000_SDK_DECOMPRESS_H

#include <array>
#include <cstdint>
#include <memory>

namespace zz9000_sdk {

class Engine;

class Decompression {
public:
	Decompression();
	~Decompression();

	uint16_t dispatch(Engine &engine, uint16_t owner, uint16_t opcode,
	                  const uint8_t *request, uint16_t length,
	                  uint8_t *reply, uint16_t *reply_length);
	void release_client(uint16_t owner);

private:
	struct Session;
	std::unique_ptr<Session> *find_session(uint32_t id);
	std::array<std::unique_ptr<Session>, 4> sessions_{};
	uint32_t last_session_ = 0;
};

} // namespace zz9000_sdk

#endif
