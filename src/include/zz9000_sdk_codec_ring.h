/*
 * ZZ9000AX SDK direct-ring codec timeline (zz9000-firmware v3.0.0-rc1).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_CODEC_RING_H
#define AMIBERRY_ZZ9000_SDK_CODEC_RING_H

#include "sysconfig.h"

#include <cstdint>
#include <memory>

namespace zz9000_sdk {

#if defined(AHI) && !defined(LIBRETRO) && defined(HAVE_MPG123) && defined(AMIBERRY_WITH_FFMPEG)
inline constexpr bool codec_ring_supported = true;
#else
inline constexpr bool codec_ring_supported = false;
#endif

class CodecRing {
public:
	struct Marker { uint32_t serial, codec, flags, param, gain; uint64_t start; };
	struct Status { uint32_t serial, state, error, rate, channels; };
	enum class Update { accepted, flush, fault_cursor };

	CodecRing(const uint8_t *ring, uint32_t capacity);
	~CodecRing();
	CodecRing(const CodecRing &) = delete;
	CodecRing &operator=(const CodecRing &) = delete;

	// A flush resets only the PCM timeline; the encoded byte credit is monotonic.
	Update publish(uint64_t written, const Marker &marker);
	void poll(uint64_t pcm_retired);
	uint64_t input_credit() const;
	uint64_t pcm_written() const;
	Status status() const;
	// Returns one device-independent 3840-byte PCM period, valid until retirement
	// or flush. The cursor is absolute within the current PCM timeline.
	const uint8_t *period(uint64_t cursor) const;
	float period_scale(uint64_t cursor) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace zz9000_sdk

#endif
