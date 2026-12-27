// The ZZ9000 card as the guest drives it: register and GFXData writes against
// the emulated board, checked against CPU references. The pixel vectors follow
// the card's test/rtg/rtg_regression.c.
#include "zz9000.cpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

// ------------------------------------------------------------ host stubs

uae_prefs currprefs{};
sound_device *sound_devices[MAX_SOUND_DEVICES]{};
sound_device *record_devices[MAX_SOUND_DEVICES]{};
picasso96_state_struct picasso96_state[MAX_AMIGAMONITORS]{};
picasso_vidbuf_description picasso_vidinfo[MAX_AMIGAMONITORS]{};
addrbank *mem_banks[MEMORY_BANKS]{};
uae_u8 *baseaddr[MEMORY_BANKS]{};
int special_mem;
uae_u16 dmacon;
bool ecs_agnus, ecs_denise;

static std::vector<uae_u8> host_surface, presented;

bool sound_paused() { return false; }
bool sound_muted() { return false; }
int enumerate_sound_devices() { return 0; }
void write_log(const TCHAR *, ...) {}
bool INTREQ_0(uae_u16) { return true; }
uae_u8 *REGPARAM2 default_xlate(uaecptr) { return nullptr; }
int REGPARAM2 default_check(uaecptr, uae_u32) { return 0; }
void map_banks(addrbank *, int, int, int) {}
bool mapped_malloc(addrbank *bank)
{
	bank->baseaddr = xcalloc(uae_u8, bank->reserved_size);
	return bank->baseaddr != nullptr;
}
void mapped_free(addrbank *bank) { xfree(bank->baseaddr); bank->baseaddr = nullptr; }
uae_u32 REGPARAM2 memory_get_long(uaecptr) { return 0; }
uae_u32 REGPARAM2 memory_get_word(uaecptr) { return 0; }
uae_u32 REGPARAM2 memory_get_byte(uaecptr) { return 0; }
uae_u32 REGPARAM2 memory_get_longi(uaecptr) { return 0; }
uae_u32 REGPARAM2 memory_get_wordi(uaecptr) { return 0; }
void REGPARAM2 memory_put_long(uaecptr, uae_u32) {}
void REGPARAM2 memory_put_word(uaecptr, uae_u32) {}
void REGPARAM2 memory_put_byte(uaecptr, uae_u32) {}
int REGPARAM2 memory_valid_address(uaecptr, uae_u32) { return 0; }
bool gfxboard_set(int, bool) { return true; }
int picasso_palette(MyCLUTEntry *, uae_u32 *) { return 0; }
uae_u8 *gfx_lock_picasso(int, bool) { return host_surface.data(); }
void gfx_unlock_picasso(int, bool) {}
void fb_copyrow(int, uae_u8 *src, uae_u8 *, int, int, int width, int srcpixbytes, int dy)
{
	const size_t line = static_cast<size_t>(width) * srcpixbytes;
	std::memcpy(presented.data() + dy * line, src, line);
}
bool picasso_uses_host_cursor(int) { return false; }
void picasso_clear_external_host_cursor(int) {}
void picasso_update_external_host_cursor(int, const uae_u32 *, int, int, int, int, int) {}
int ethernet_getdatalength(netdriverdata *) { return 0; }
netdriverdata *ethernet_find_driver(const TCHAR *) { return nullptr; }
int ethernet_open(netdriverdata *, void *, void *, ethernet_gotfunc, ethernet_getfunc, int,
	const uae_u8 *) { return 0; }
void ethernet_close(netdriverdata *, void *) {}
void ethernet_trigger(netdriverdata *, void *) {}
void ethernet_receive_poll(netdriverdata *, void *) {}

namespace {

// -------------------------------------------------------------- the board

struct Board {
	zz9000_state *data;
	uaecptr base;

	explicit Board(bool z3) : base(z3 ? 0x40000000 : 0x200000)
	{
		static uae_prefs prefs; // too large for the stack
		prefs.rtgboards[0].rtgmem_type = z3 ? GFXBOARD_ID_ZZ9000_Z3 : GFXBOARD_ID_ZZ9000_Z2;
		autoconfig_info aci{};
		aci.prefs = &prefs;
		aci.doinit = true;
		const bool initialised = zz9000_func.init(&aci);
		assert(initialised);
		data = static_cast<zz9000_state *>(aci.userdata);
		zz9000_func.configured(data, base);
		assert(data->memory);
	}
	~Board() { zz9000_func.free(data); }

	void write(uae_u32 reg, uae_u16 value) { zz9000_wput(base + reg, value); }
	uae_u16 read(uae_u32 reg) { return static_cast<uae_u16>(zz9000_wget(base + reg)); }
	uae_u8 *vram(uae_u32 offset) { return data->memory + offset; }

	// GFXData fields are big-endian; pens are little-endian, as the card's
	// ARM reads them.
	uae_u8 *gfx(uae_u32 offset) { return vram(ZZ9000_GFXDATA + offset); }
	void gfx_u8(uae_u32 offset, uae_u8 value) { *gfx(offset) = value; }
	void gfx_u16(uae_u32 offset, uae_u16 value)
	{
		gfx(offset)[0] = static_cast<uae_u8>(value >> 8);
		gfx(offset)[1] = static_cast<uae_u8>(value);
	}
	void gfx_u32(uae_u32 offset, uae_u32 value) { zz_write_be32(gfx(offset), value); }
	void gfx_pen(uae_u32 offset, uae_u32 value) { zz_write_le32(gfx(offset), value); }
};

enum : uae_u32 {
	GFX_DST = 0, GFX_SRC = 4, GFX_PEN0 = 8, GFX_PEN1 = 12, GFX_X = 16, GFX_Y = 24,
	GFX_USER = 32, GFX_PITCH = 40, GFX_MODE = 48, GFX_DRAWMODE = 49, GFX_VARIANT = 52,
	GFX_SUBCMD = 53, GFX_MASK = 57, GFX_MINTERM = 58, GFX_U32 = 60
};

constexpr int color_modes[] = { ZZ_COLOR_CLUT, ZZ_COLOR_RGB565, ZZ_COLOR_BGRA32,
	ZZ_COLOR_RGB555 };

int pixel_bytes(int mode) { return mode == ZZ_COLOR_CLUT ? 1 : mode == ZZ_COLOR_BGRA32 ? 4 : 2; }

uae_u32 get_pixel(const uae_u8 *p, int bpp)
{
	uae_u32 value = 0;
	for (int i = bpp - 1; i >= 0; --i)
		value = (value << 8) | p[i];
	return value;
}

void put_pixel(uae_u8 *p, int bpp, uae_u32 value)
{
	for (int i = 0; i < bpp; ++i)
		p[i] = static_cast<uae_u8>(value >> (8 * i));
}

// The pixel a pen of the fill layout stands for.
uae_u32 pen_pixel(int mode, uae_u32 pen)
{
	return mode == ZZ_COLOR_CLUT ? pen >> 24 : mode == ZZ_COLOR_BGRA32 ? pen : pen & 0xffff;
}

void seed(uae_u8 *p, size_t length, uae_u32 state)
{
	for (size_t i = 0; i < length; ++i) {
		state = state * 1103515245u + 12345u;
		p[i] = static_cast<uae_u8>(state >> 16);
	}
}

// ------------------------------------------------------------ registers

void expect_key(Board &board, uae_u16 key, uae_u16 value, bool present)
{
	board.write(ZZ_REG_CONFIG_KEY, key);
	const uae_u16 got = board.read(ZZ_REG_CONFIG_KEY);
	const uae_u16 flag = board.read(ZZ_REG_CONFIG_PRESENT);
	if (got != value || flag != (present ? 1 : 0))
		fprintf(stderr, "key %u: value %04x present %u\n", key, got, flag);
	assert(got == value && flag == (present ? 1 : 0));
}

void check_config_keys(bool z3)
{
	Board board(z3);
	// The build id of the firmware the card follows, unmodified.
	expect_key(board, 42, 0x5e6d, true);
	expect_key(board, 43, 0x867e, true);
	expect_key(board, 44, 0x28bd, true);
	expect_key(board, 45, 0, true);
	// Masked and transparent blits use the DMA mailbox of Zorro III.
	expect_key(board, 41, z3, z3);
	expect_key(board, 49, z3, z3);
	// Scroll profile, RasterIX and ARM clocks: no such hardware. 50 is not
	// in the firmware yet.
	for (uae_u16 key : { 46, 47, 48, 50, 0x1234 })
		expect_key(board, key, 0, false);
}

void check_absent_registers(bool z3)
{
	Board board(z3);
	seed(board.vram(0), 4096, 7);
	std::vector<uae_u8> before(board.vram(0), board.vram(0) + 4096);
	for (uae_u32 reg = 0x130; reg <= 0x146; reg += 2) {
		for (uae_u16 value : { 0x0001, 0x4241, 0xffff }) {
			board.write(reg, value);
			assert(board.read(reg) == 0);
		}
	}
	// The blit queue probe reads one longword; so does the beam countdown.
	assert(zz9000_lget(board.base + 0x144) == 0);
	assert(zz9000_lget(board.base + 0x140) == 0);
	assert(zz9000_lget(board.base + 0x130) == 0);
	for (uae_u16 value : { 0x5354, 0x5355 }) {
		board.write(0xfe, value);
		assert(board.read(0xfe) == 0);
	}
	assert(board.read(ZZ_REG_CONFIG) == 0);
	assert(std::memcmp(before.data(), board.vram(0), before.size()) == 0);
}

// ----------------------------------------------------------- copy blits

constexpr uae_u32 fb_offset = 0x100000;
constexpr uae_u32 fb_pitch = 400; // 100 words
constexpr int fb_rows = 32;
constexpr size_t fb_bytes = static_cast<size_t>(fb_pitch) * fb_rows;

void copy_op(Board &board, int op, int mode, uae_u32 source, uae_u32 source_pitch,
	uae_u32 destination, uae_u32 destination_pitch, int sx, int sy, int dx, int dy,
	int w, int h, uae_u8 minterm, uae_u32 pen)
{
	board.gfx_u32(GFX_DST, destination);
	board.gfx_u32(GFX_SRC, source);
	board.gfx_pen(GFX_PEN0, pen);
	board.gfx_u16(GFX_X, static_cast<uae_u16>(dx));
	board.gfx_u16(GFX_X + 2, static_cast<uae_u16>(w));
	board.gfx_u16(GFX_X + 4, static_cast<uae_u16>(sx));
	board.gfx_u16(GFX_Y, static_cast<uae_u16>(dy));
	board.gfx_u16(GFX_Y + 2, static_cast<uae_u16>(h));
	board.gfx_u16(GFX_Y + 4, static_cast<uae_u16>(sy));
	board.gfx_u16(GFX_PITCH, static_cast<uae_u16>(destination_pitch / 4));
	board.gfx_u16(GFX_PITCH + 2, static_cast<uae_u16>(source_pitch / 4));
	board.gfx_u8(GFX_MODE, static_cast<uae_u8>(mode));
	board.gfx_u8(GFX_MASK, 0xff);
	board.gfx_u8(GFX_MINTERM, minterm);
	board.write(ZZ_REG_DMA_OP, static_cast<uae_u16>(op));
}

// Every format, row width, alignment and overlap direction against a copy
// that reads the whole source first. A third of the source has the key.
void check_transparent_overlap(Board &board)
{
	static const uae_u32 pens[] = { 0x5a123456, 0xffff1234, 0x80112233, 0x00004321 };
	static const int shifts[][2] = { { 0, 6 }, { 0, 1 }, { 0, -1 }, { 1, 0 }, { -1, 0 },
		{ 5, 0 }, { -5, 0 }, { 17, 0 }, { -17, 0 }, { 3, 1 }, { -3, -1 } };
	uae_u8 *fb = board.vram(fb_offset);
	std::vector<uae_u8> expected(fb_bytes), before(fb_bytes);
	unsigned cases = 0;

	for (int k = 0; k < 4; ++k) {
		const int mode = color_modes[k], bpp = pixel_bytes(mode);
		const uae_u32 key = pen_pixel(mode, pens[k]);
		for (const auto &shift : shifts)
		for (int x = 18; x < 27; x += 2)
		for (int w = 1; w <= 50; w += w < 20 ? 1 : 3) {
			const int dx = x + shift[0], dy = 9 + shift[1];
			seed(fb, fb_bytes, 0x7300 + cases++);
			for (int row = 9; row < 12; ++row)
				for (int column = 0; column < 90; ++column)
					if ((column * 7 + row * 5 + static_cast<int>(cases)) % 3 == 0)
						put_pixel(fb + row * fb_pitch + column * bpp, bpp, key);
			std::memcpy(before.data(), fb, fb_bytes);
			expected = before;
			for (int row = 0; row < 3; ++row)
				for (int column = 0; column < w; ++column) {
					const uae_u32 value = get_pixel(&before[(9 + row) * fb_pitch +
						(x + column) * bpp], bpp);
					if (value != key)
						put_pixel(&expected[(dy + row) * fb_pitch + (dx + column) * bpp],
							bpp, value);
				}
			copy_op(board, 21, mode, fb_offset, fb_pitch, fb_offset, fb_pitch,
				x, 9, dx, dy, w, 3, 0, pens[k]);
			if (std::memcmp(fb, expected.data(), fb_bytes) != 0) {
				fprintf(stderr, "transparent: mode %d x %d w %d shift %d,%d\n",
					mode, x, w, shift[0], shift[1]);
				assert(false);
			}
		}
	}
}

void check_transparent_bounds(Board &board)
{
	uae_u8 *fb = board.vram(fb_offset);
	std::vector<uae_u8> before(fb_bytes);
	const uae_u32 memory_size = board.data->card_size - ZZ9000_MEMORY_BASE;
	const uae_u32 source = 0x200000;
	seed(board.vram(source), fb_bytes, 3);
	seed(fb, fb_bytes, 4);
	std::memcpy(before.data(), fb, fb_bytes);
	const auto unchanged = [&] { return std::memcmp(fb, before.data(), fb_bytes) == 0; };

	// A pixel differing from the key in the unused byte only is copied.
	const uae_u32 key = 0x00112233;
	put_pixel(board.vram(source), 4, key);
	put_pixel(board.vram(source + 4), 4, key | 0xff000000);
	copy_op(board, 21, ZZ_COLOR_BGRA32, source, fb_pitch, fb_offset, fb_pitch,
		0, 0, 0, 0, 2, 1, 0, key);
	assert(get_pixel(fb, 4) == get_pixel(before.data(), 4));
	assert(get_pixel(fb + 4, 4) == (key | 0xff000000));
	std::memcpy(fb, before.data(), fb_bytes);

	// Source rows outside the card memory refuse the whole blit.
	copy_op(board, 21, ZZ_COLOR_BGRA32, memory_size - fb_pitch, fb_pitch, fb_offset,
		fb_pitch, 0, 0, 0, 0, 4, 2, 0, key);
	assert(unchanged());
	// Coordinates are unsigned: -1 is far outside the row.
	copy_op(board, 21, ZZ_COLOR_BGRA32, source, fb_pitch, fb_offset, fb_pitch,
		0, 0, -1, 0, 4, 1, 0, key);
	assert(unchanged());
	// No such colour mode.
	copy_op(board, 21, 4, source, fb_pitch, fb_offset, fb_pitch, 0, 0, 0, 0, 4, 1, 0, key);
	assert(unchanged());
	// The width is clipped to the destination row.
	copy_op(board, 21, ZZ_COLOR_BGRA32, source, fb_pitch, fb_offset, fb_pitch,
		0, 0, 98, 0, 8, 1, 0, 0xdeadbeef);
	assert(std::memcmp(fb + 98 * 4, board.vram(source), 8) == 0);
	assert(std::memcmp(fb + fb_pitch, before.data() + fb_pitch, fb_bytes - fb_pitch) == 0);
	// Rows past the end of the card memory are not drawn.
	uae_u8 *last = board.vram(memory_size - fb_pitch);
	copy_op(board, 21, ZZ_COLOR_BGRA32, source, fb_pitch, memory_size - fb_pitch,
		fb_pitch, 0, 0, 0, 0, 100, 4, 0, 0xdeadbeef);
	assert(std::memcmp(last, board.vram(source), fb_pitch) == 0);
}

// Picasso96 numbers a minterm by the four results: bit 3 = src & dst,
// bit 2 = src & ~dst, bit 1 = ~src & dst, bit 0 = ~src & ~dst.
uae_u8 minterm_byte(int op, uae_u8 s, uae_u8 d)
{
	uae_u8 r = 0;
	if (op & 8) r |= s & d;
	if (op & 4) r |= s & static_cast<uae_u8>(~d);
	if (op & 2) r |= static_cast<uae_u8>(~s) & d;
	if (op & 1) r |= static_cast<uae_u8>(~s) & static_cast<uae_u8>(~d);
	return r;
}

// BlitRectNoMaskComplete: every minterm on every byte of the pixel.
void check_copy_minterms(Board &board)
{
	uae_u8 *fb = board.vram(fb_offset);
	std::vector<uae_u8> expected(fb_bytes), before(fb_bytes);
	static const int cases[][6] = { // dx, dy, w, h, sx, sy
		{ 13, 3, 9, 5, 2, 12 }, { 15, 6, 7, 4, 3, 6 } };
	for (int mode : color_modes)
		for (int op = 0; op < 16; ++op)
			for (const auto &c : cases) {
				const int bpp = pixel_bytes(mode);
				seed(fb, fb_bytes, 0x2100 + mode * 16 + op);
				std::memcpy(before.data(), fb, fb_bytes);
				expected = before;
				for (int row = 0; row < c[3]; ++row)
					for (int i = 0; i < c[2] * bpp; ++i) {
						const size_t s = (c[5] + row) * fb_pitch + c[4] * bpp + i;
						const size_t d = (c[1] + row) * fb_pitch + c[0] * bpp + i;
						expected[d] = minterm_byte(op, before[s], before[d]);
					}
				copy_op(board, 4, mode, fb_offset, fb_pitch, fb_offset, fb_pitch,
					c[4], c[5], c[0], c[1], c[2], c[3], static_cast<uae_u8>(op), 0);
				assert(std::memcmp(fb, expected.data(), fb_bytes) == 0);
			}
}

// ---------------------------------------------------------- planar blits

constexpr int p_w = 37, p_h = 12, p_pitch = 8, p_x = 9, p_y = 5, p_sx = 3;

uae_u8 planar_pixel(const uae_u8 *planes, int depth, int x, int y)
{
	uae_u8 value = 0;
	const int bit = p_sx + x;
	for (int plane = 0; plane < depth; ++plane)
		if (planes[plane * p_pitch * p_h + y * p_pitch + bit / 8] & (0x80 >> (bit & 7)))
			value |= 1 << plane;
	return value;
}

// The logic minterms combine colour table indexes of the source's depth;
// INVERT works on the pixel value and DST draws nothing.
void check_planar_minterms(Board &board)
{
	uae_u8 *table = board.vram(ZZ9000_TEMPLATE);
	uae_u8 *planes = table + 256 * 4;
	uae_u8 *fb = board.vram(fb_offset);
	std::vector<uae_u8> expected(fb_bytes);
	uae_u32 pal[256];

	for (int mode : { ZZ_COLOR_RGB565, ZZ_COLOR_RGB555, ZZ_COLOR_BGRA32 }) {
		const int bpp = pixel_bytes(mode);
		const uae_u32 color_mask = mode == ZZ_COLOR_BGRA32 ? 0x00ffffffu : 0xffffu;
		// At 15 and 16 bits only the low half of an entry is the pixel.
		for (uae_u32 i = 0; i < 256; ++i) {
			pal[i] = mode == ZZ_COLOR_BGRA32 ? 0xff000000u | i * 0x00010307u :
				(0xa5c3u ^ i) << 16 | (0x1000u + i * 37u);
			put_pixel(table + i * 4, 4, pal[i]);
		}
		const uae_u32 pixel_mask = bpp == 2 ? 0xffffu : ~0u;
		for (int depth : { 1, 4, 8 })
		for (int layers : { 0xff, 0x05 })
		for (int op = 0; op < 16; ++op) {
			const uae_u8 depth_mask = static_cast<uae_u8>((1 << depth) - 1);
			const uae_u8 enabled = depth_mask & layers;
			seed(planes, static_cast<size_t>(depth) * p_pitch * p_h, 0x5200 + depth);
			seed(fb, fb_bytes, 0x5300 + op);
			expected.assign(fb, fb + fb_bytes);
			for (int y = 0; y < p_h; ++y)
				for (int x = 0; x < p_w; ++x) {
					const size_t at = (p_y + y) * fb_pitch + (p_x + x) * bpp;
					uae_u8 dst = static_cast<uae_u8>(x * 7 + y * 3) & depth_mask;
					uae_u32 pixel = pal[dst] & pixel_mask;
					// One destination colour is not in the table: index 0.
					if (x == 1) {
						pixel = 0x0badf00du & pixel_mask;
						dst = 0;
					}
					put_pixel(fb + at, bpp, pixel);
					const uae_u8 src = planar_pixel(planes, depth, x, y) & layers;
					const uae_u8 inverted = src ^ enabled;
					uae_u8 index = 0;
					switch (op) {
						case 3: index = inverted; break;
						case 12: index = src; break;
						case 0: index = 0; break;
						case 15: index = depth_mask; break;
						case 2: index = dst & inverted; break;
						case 11: index = dst | inverted; break;
						default: index = minterm_byte(op, src, dst) & depth_mask; break;
					}
					if (op == 10)
						put_pixel(&expected[at], bpp, pixel);
					else if (op == 5)
						put_pixel(&expected[at], bpp, pixel ^ color_mask);
					else
						put_pixel(&expected[at], bpp, pal[index] & pixel_mask);
				}
			board.gfx_u32(GFX_DST, fb_offset);
			board.gfx_u32(GFX_SRC, ZZ9000_TEMPLATE);
			board.gfx_pen(GFX_PEN0, color_mask);
			board.gfx_u16(GFX_X, p_sx);
			board.gfx_u16(GFX_X + 2, p_x);
			board.gfx_u16(GFX_X + 4, p_w);
			board.gfx_u16(GFX_Y + 2, p_y);
			board.gfx_u16(GFX_Y + 4, p_h);
			board.gfx_u16(GFX_USER, static_cast<uae_u16>(layers));
			board.gfx_u16(GFX_USER + 2, static_cast<uae_u16>(depth));
			board.gfx_u16(GFX_PITCH, fb_pitch / 4);
			board.gfx_u16(GFX_PITCH + 2, p_pitch);
			board.gfx_u8(GFX_MODE, static_cast<uae_u8>(mode));
			board.gfx_u8(GFX_MASK, 0xff);
			board.gfx_u8(GFX_MINTERM, static_cast<uae_u8>(op));
			board.write(ZZ_REG_DMA_OP, ZZ_OP_P2D);
			if (std::memcmp(fb, expected.data(), fb_bytes) != 0) {
				fprintf(stderr, "p2d: mode %d depth %d layers %02x minterm %d\n",
					mode, depth, layers, op);
				assert(false);
			}
		}
	}
}

// ------------------------------------------------------------- templates

// Glyph-sized templates in every draw mode and format.
void check_narrow_templates(Board &board)
{
	constexpr int rows = 5, pitch = 4;
	uae_u8 *tmpl = board.vram(ZZ9000_TEMPLATE);
	uae_u8 *fb = board.vram(fb_offset);
	std::vector<uae_u8> expected(fb_bytes);
	seed(tmpl, rows * pitch, 0x61);
	const uae_u32 fg = 0xa5112233, bg = 0x5a556677;
	for (int mode : color_modes)
	for (int draw_mode : { 0, 1, 2, 4, 5, 6 })
	for (int w = 1; w <= 17; ++w)
	for (int off = 0; off < 8; off += 3)
	for (int x : { 0, 13 }) {
		const int bpp = pixel_bytes(mode);
		seed(fb, fb_bytes, 0x6100 + w);
		expected.assign(fb, fb + fb_bytes);
		for (int row = 0; row < rows; ++row)
			for (int column = 0; column < w; ++column) {
				const int bit = off + column;
				bool set = (tmpl[row * pitch + bit / 8] & (0x80 >> (bit & 7))) != 0;
				if (draw_mode & 4)
					set = !set;
				uae_u8 *p = &expected[(5 + row) * fb_pitch + (x + column) * bpp];
				if ((draw_mode & 3) == 2) {
					if (set)
						put_pixel(p, bpp, ~get_pixel(p, bpp));
				} else if (set) {
					put_pixel(p, bpp, pen_pixel(mode, fg));
				} else if ((draw_mode & 3) == 1) {
					put_pixel(p, bpp, pen_pixel(mode, bg));
				}
			}
		board.gfx_u32(GFX_DST, fb_offset);
		board.gfx_u32(GFX_SRC, ZZ9000_TEMPLATE);
		board.gfx_pen(GFX_PEN0, fg);
		board.gfx_pen(GFX_PEN1, bg);
		board.gfx_u16(GFX_X, static_cast<uae_u16>(x));
		board.gfx_u16(GFX_X + 2, static_cast<uae_u16>(w));
		board.gfx_u16(GFX_X + 4, static_cast<uae_u16>(off));
		board.gfx_u16(GFX_Y, 5);
		board.gfx_u16(GFX_Y + 2, rows);
		board.gfx_u16(GFX_PITCH, fb_pitch);
		board.gfx_u16(GFX_PITCH + 2, pitch);
		board.gfx_u8(GFX_MODE, static_cast<uae_u8>(mode));
		board.gfx_u8(GFX_DRAWMODE, static_cast<uae_u8>(draw_mode));
		board.gfx_u8(GFX_MASK, 0xff);
		board.write(ZZ_REG_DMA_OP, ZZ_OP_RECT_TEMPLATE);
		assert(std::memcmp(fb, expected.data(), fb_bytes) == 0);
	}
}

// ------------------------------------------------------ planar PIP source

struct Pip {
	int w, h, pitch, dx, dy, dw, dh, variant;
	uae_u32 y, u, v;
	bool key;
};

uae_u32 set_pip(Board &board, const Pip &pip, uae_u32 key)
{
	board.gfx_u32(GFX_SRC, pip.y);
	board.gfx_u16(GFX_PITCH + 2, static_cast<uae_u16>(pip.pitch));
	board.gfx_u16(GFX_X, static_cast<uae_u16>(pip.dx));
	board.gfx_u16(GFX_X + 2, static_cast<uae_u16>(pip.dw));
	board.gfx_u16(GFX_X + 4, static_cast<uae_u16>(pip.w));
	board.gfx_u16(GFX_Y, static_cast<uae_u16>(pip.dy));
	board.gfx_u16(GFX_Y + 2, static_cast<uae_u16>(pip.dh));
	board.gfx_u16(GFX_Y + 4, static_cast<uae_u16>(pip.h));
	board.gfx_u16(GFX_USER, pip.key ? 3 : 2);
	board.gfx_u8(GFX_VARIANT, static_cast<uae_u8>(pip.variant));
	board.gfx_u8(GFX_SUBCMD, 0);
	board.gfx_u32(GFX_U32, 0xffffffff);
	board.gfx_pen(GFX_U32 + 4, key);
	board.gfx_u32(GFX_U32 + 8, pip.u);
	board.gfx_u32(GFX_U32 + 12, pip.v);
	board.write(ZZ_REG_DMA_OP, ZZ_OP_VIDEO_OVERLAY);
	return zz_read_be32(board.gfx(GFX_U32));
}

gfxboard_mode *board_mode()
{
	static gfxboard_mode mode;
	return &mode;
}

void check_planar_pip()
{
	Board board(true);
	zz9000_func.toggle(board.data, 1);
	board.write(ZZ_REG_USER1, 3); // CARD_FEATURE_VIDEO_OVERLAY
	board.write(ZZ_REG_SET_FEATURE, 1);
	const uae_u32 y_plane = 0x400000, u_plane = 0x500000, v_plane = 0x580000;
	const Pip good{ 64, 48, 80, 17, 9, 100, 60, 8, y_plane, u_plane, v_plane, false };
	seed(board.vram(y_plane), 80 * 48, 1);
	seed(board.vram(u_plane), 40 * 24, 2);
	seed(board.vram(v_plane), 40 * 24, 3);

	for (int mode : { ZZ_COLOR_BGRA32, ZZ_COLOR_RGB565 }) {
		const int bpp = pixel_bytes(mode);
		board.write(ZZ_REG_MODE, static_cast<uae_u16>((mode << 8) | 2)); // 640x480
		picasso96_state[0].Width = 640;
		picasso96_state[0].Height = 480;
		picasso96_state[0].RGBFormat = mode == ZZ_COLOR_BGRA32 ? RGBFB_B8G8R8A8 : RGBFB_R5G6B5;
		host_surface.assign(640 * 480 * 4, 0);
		presented.assign(640 * 480 * bpp, 0);
		uae_u8 *fb = board.vram(0);
		seed(fb, 640 * 480 * bpp, 9);
		// A block of key colour in the window.
		const uae_u32 key = bpp == 4 ? 0x00ff00fe : 0x1ff8;
		for (int y = 20; y < 40; ++y)
			for (int x = 30; x < 90; ++x)
				put_pixel(fb + (y * 640 + x) * bpp, bpp, key);
		for (bool keyed : { false, true }) {
			Pip pip = good;
			pip.key = keyed;
			// The key arrives as the pen: in the top half at 16 bits.
			assert(set_pip(board, pip, bpp == 4 ? key : key << 16) == 0);
			const bool shown = zz9000_func.vsync(board.data, board_mode());
			assert(shown);
			for (int y = 0; y < 480; ++y)
				for (int x = 0; x < 640; ++x) {
					const uae_u8 *screen = fb + (y * 640 + x) * bpp;
					uae_u32 expected = get_pixel(screen, bpp);
					if (x >= pip.dx && x < pip.dx + pip.dw && y >= pip.dy &&
					    y < pip.dy + pip.dh && (!keyed || expected == key)) {
						const int sx = std::min(((x - pip.dx) * ((pip.w << 8) / pip.dw)) >> 8,
							pip.w - 1);
						const int sy = std::min(((y - pip.dy) * ((pip.h << 8) / pip.dh)) >> 8,
							pip.h - 1);
						const int c = 298 * (board.vram(pip.y)[sy * pip.pitch + sx] - 16);
						const int chroma = (sy / 2) * (pip.pitch / 2) + sx / 2;
						const int d = board.vram(pip.u)[chroma] - 128;
						const int e = board.vram(pip.v)[chroma] - 128;
						const int r = std::clamp((c + 409 * e + 128) >> 8, 0, 255);
						const int g = std::clamp((c - 100 * d - 208 * e + 128) >> 8, 0, 255);
						const int b = std::clamp((c + 516 * d + 128) >> 8, 0, 255);
						if (bpp == 4) {
							expected = 0xff000000u | (r << 16) | (g << 8) | b;
						} else {
							// 565 is big-endian in memory.
							const int v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
							expected = static_cast<uae_u16>((v >> 8) | (v << 8));
						}
					}
					assert(get_pixel(&presented[(y * 640 + x) * bpp], bpp) == expected);
				}
		}
	}

	// Refused as the card refuses them, leaving no window.
	const uae_u32 memory_size = board.data->card_size - ZZ9000_MEMORY_BASE;
	const auto refused = [&](const Pip &pip) {
		return set_pip(board, pip, 0) == 1 && !board.data->overlay.configured;
	};
	for (int variant : { 5, 6, 7, 9 }) {
		Pip bad = good;
		bad.variant = variant;
		assert(refused(bad));
	}
	Pip bad = good;
	bad.w = 63;
	assert(refused(bad));
	bad = good;
	bad.h = 47;
	assert(refused(bad));
	bad = good;
	bad.pitch = 81;
	assert(refused(bad));
	bad = good;
	bad.pitch = 62;
	assert(refused(bad));
	bad = good;
	bad.w = 4098;
	bad.pitch = 4098;
	assert(refused(bad));
	bad = good;
	bad.u = memory_size - 16;
	assert(refused(bad));
	bad = good;
	bad.v = memory_size - 16;
	assert(refused(bad));
	bad = good;
	bad.v = 0xfffffff0;
	assert(refused(bad));
	bad = good;
	bad.y = memory_size - 80 * 16;
	assert(refused(bad));
	board.write(ZZ_REG_MODE, (ZZ_COLOR_CLUT << 8) | 2);
	assert(refused(good));
}

// ----------------------------------------------------------- vblank source

// Picasso96 arms one vblank at a time. The card's vblank runs whether or not
// it is listened to, so arming waits for the next one, not a whole period.
void check_vblank_phase()
{
	Board board(true);
	const auto period = ZZ_VBLANK_PERIOD;
	const auto phase = std::chrono::steady_clock::now() - std::chrono::milliseconds(115);
	board.data->next_vblank = phase;
	const auto before = std::chrono::steady_clock::now();
	board.write(ZZ_REG_CONFIG, 0x82);
	const auto after = std::chrono::steady_clock::now();
	const auto next = board.data->next_vblank;
	assert(next > before && next - after <= period);
	assert((next - phase) % period == std::chrono::steady_clock::duration::zero());
	assert((board.read(ZZ_REG_CONFIG) & 4) == 0);
	board.data->next_vblank = after - std::chrono::milliseconds(1);
	zz9000_func.hsync(board.data);
	assert((board.read(ZZ_REG_CONFIG) & 4) != 0);
	board.write(ZZ_REG_CONFIG, 0x80);
	assert((board.read(ZZ_REG_CONFIG) & 4) == 0);
}

} // namespace

int main()
{
	check_config_keys(true);
	check_config_keys(false);
	check_absent_registers(true);
	check_absent_registers(false);
	{
		Board board(true);
		check_transparent_overlap(board);
		check_transparent_bounds(board);
		check_copy_minterms(board);
		check_planar_minterms(board);
		check_narrow_templates(board);
	}
	check_planar_pip();
	check_vblank_phase();
	return 0;
}
