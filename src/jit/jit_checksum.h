#ifndef AMIBERRY_JIT_CHECKSUM_H
#define AMIBERRY_JIT_CHECKSUM_H

#include <cstdint>

class jit_checksum {
public:
	void add_range(const void* data, std::int32_t length, std::int32_t max_length)
	{
		const auto start = reinterpret_cast<std::uintptr_t>(data);
		auto remaining = static_cast<std::int64_t>(length) + static_cast<std::int32_t>(start & 3);
		if (remaining < 0 || remaining > max_length)
			return;

		const auto* pos = reinterpret_cast<const std::uint32_t*>(start & ~std::uintptr_t{3});
		while (remaining > 0) {
			// With a multiplier of 5 mod 8, even words that differ only in
			// bit 31 cannot swap undetected at JIT trace lengths.
			value = value * 0x9e3779b97f4a7c15ULL + *pos++;
			remaining -= 4;
		}
	}

	std::uint32_t low() const { return static_cast<std::uint32_t>(value); }
	std::uint32_t high() const { return static_cast<std::uint32_t>(value >> 32); }

private:
	std::uint64_t value = 0;
};

#endif /* AMIBERRY_JIT_CHECKSUM_H */
