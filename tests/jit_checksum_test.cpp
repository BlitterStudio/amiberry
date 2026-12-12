#include <array>
#include <cstdint>
#include <cstdio>
#include <utility>

#include "jit/jit_checksum.h"

static constexpr int max_checksum_len = 2048;
static int failures;

static void expect(bool condition, const char* message)
{
	if (!condition) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		++failures;
	}
}

static auto stored_checksum(const jit_checksum& checksum)
{
	return std::pair{checksum.low(), checksum.high()};
}

template <std::size_t N>
static auto block_checksum(const std::array<std::uint32_t, N>& words)
{
	jit_checksum checksum;
	checksum.add_range(words.data(), N * sizeof(std::uint32_t), max_checksum_len);
	return stored_checksum(checksum);
}

int main()
{
	const std::array<std::uint32_t, 4> words{0x11223344, 0x10203040, 0x55667788, 0x90a0b0c0};
	const auto original = block_checksum(words);
	auto reordered = words;
	expect(block_checksum(reordered) == original, "identical words retain the checksum");
	std::swap(reordered[1], reordered[2]);
	expect(block_checksum(reordered) != original, "swapping adjacent words changes the checksum");
	reordered = words;
	std::swap(reordered[1], reordered[3]);
	expect(block_checksum(reordered) != original, "swapping non-adjacent words changes the checksum");

	std::array<std::uint32_t, 33> high_bits{};
	high_bits[0] = 0x01234567;
	high_bits[32] = 0x81234567;
	const auto before = block_checksum(high_bits);
	std::swap(high_bits[0], high_bits[32]);
	expect(block_checksum(high_bits) != before, "words differing only in bit 31 are detected 32 words apart");

	jit_checksum split;
	split.add_range(words.data(), 8, max_checksum_len);
	split.add_range(words.data() + 2, 8, max_checksum_len);
	expect(stored_checksum(split) == original, "range boundaries do not reset the checksum");

	const auto* unaligned = reinterpret_cast<const unsigned char*>(words.data()) + 2;
	jit_checksum partial;
	partial.add_range(unaligned, 5, max_checksum_len);
	expect(stored_checksum(partial) == block_checksum(std::array{words[0], words[1]}),
		"unaligned ranges include both boundary words but not later words");

	jit_checksum unavailable;
	unavailable.add_range(words.data(), 0, max_checksum_len);
	unavailable.add_range(words.data(), -4, max_checksum_len);
	unavailable.add_range(unaligned, 5, 6);
	expect(unavailable.low() == 0 && unavailable.high() == 0, "empty and skipped ranges leave the checksum unavailable");

	if (failures)
		return 1;
	std::puts("jit_checksum_test: all tests passed");
	return 0;
}
