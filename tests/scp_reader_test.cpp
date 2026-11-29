#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "scp.h"
#include "zfile.h"

// Use the real decoder with an in-memory, read-only file.
struct zfile {
	std::vector<uae_u8> bytes;
	size_t pos = 0;
};

uae_s64 zfile_fseek(zfile *file, uae_s64 offset, int mode)
{
	if (mode != SEEK_SET || offset < 0 || offset > zfile_size(file))
		return -1;
	file->pos = static_cast<size_t>(offset);
	return 0;
}

uae_s64 zfile_size(zfile *file)
{
	return static_cast<uae_s64>(file->bytes.size());
}

size_t zfile_fread(void *dest, size_t size, size_t count, zfile *file)
{
	count = std::min(count, (file->bytes.size() - file->pos) / size);
	std::memcpy(dest, file->bytes.data() + file->pos, size * count);
	file->pos += size * count;
	return count;
}

void write_log(const TCHAR *, ...) {}

static zfile two_revolutions(unsigned int first, unsigned int second)
{
	constexpr size_t track = 16 + 168 * 4;
	constexpr size_t flux = track + 4 + 2 * 12;
	zfile file{std::vector<uae_u8>(flux + (first + second) * 2)};
	const auto put_le32 = [&](size_t pos, uae_u32 value) {
		for (int i = 0; i < 4; ++i) {
			file.bytes[pos + i] = static_cast<uae_u8>(value);
			value >>= 8;
		}
	};
	std::memcpy(file.bytes.data(), "SCP", 3);
	file.bytes[5] = 2;
	put_le32(16, track);
	std::memcpy(file.bytes.data() + track, "TRK", 3);
	put_le32(track + 4, first * 80);
	put_le32(track + 8, first);
	put_le32(track + 12, flux - track);
	put_le32(track + 16, second * 80);
	put_le32(track + 20, second);
	put_le32(track + 24, flux - track + first * 2);
	// 80 ticks at 25 ns: one flux transition per 2 us bit cell.
	for (size_t pos = flux + 1; pos < file.bytes.size(); pos += 2)
		file.bytes[pos] = 80;
	return file;
}

int main()
{
	constexpr uae_u16 sentinel = 0xdead;
	std::array<uae_u16, 2> mfm{sentinel, sentinel}, timing{sentinel, sentinel};
	int tracks = 0, bits = 0;

	auto file = two_revolutions(8, 9);
	assert(scp_open(&file, 0, &tracks));
	assert(scp_loadtrack(mfm.data(), timing.data(), 1, 0, 0, &bits));
	assert(bits == 8 && mfm[0] == 0xff00 && timing[0] == 1000);
	assert(!scp_loadrevolution(mfm.data(), timing.data(), 1, 0, &bits));
	assert(bits == 8 && mfm[1] == sentinel && timing[1] == sentinel);
	assert(scp_loadtrack(mfm.data(), timing.data(), 2, 0, 0, &bits));
	assert(scp_loadrevolution(mfm.data(), timing.data(), 2, 0, &bits));
	assert(bits == 9 && mfm[0] == 0xff80 && timing[1] == 1000);
	scp_close(0);

	file = two_revolutions(9, 8);
	assert(scp_open(&file, 0, &tracks));
	timing[1] = sentinel;
	bits = 0;
	assert(!scp_loadtrack(mfm.data(), timing.data(), 1, 0, 0, &bits));
	assert(bits == 0 && timing[1] == sentinel);
	scp_close(0);

	file.bytes.pop_back();
	file.pos = 0;
	assert(scp_open(&file, 0, &tracks));
	assert(!scp_loadtrack(mfm.data(), timing.data(), 2, 0, 0, &bits));
	assert(bits == 0);
	scp_close(0);
}
