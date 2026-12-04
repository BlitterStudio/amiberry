// Typing on the guest's keyboard layout (src/keymap_typing.cpp): the flat
// keymap the boot ROM reports, inverted into raw keys per character. The
// keymaps here are built the way the boot ROM's GetKeyMapData() lays them
// out; the Spanish PC keymap entries are the ones users reported for
// BlitterStudio/amiberry-mcp-server#6.

#include "sysconfig.h"
#include "sysdeps.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "keymap_typing.h"

static int failures;

static void check(bool ok, const char *name)
{
	if (!ok) {
		fprintf(stderr, "FAIL: %s\n", name);
		failures++;
	}
}

#define KCF_SHIFT 1
#define KCF_ALT 2
#define KCF_CONTROL 4
#define KCF_DOWNUP 8
#define KCF_DEAD 0x20
#define KCF_STRING 0x40
#define KCF_NOP 0x80
#define DPF_MOD 1
#define DPF_DEAD 8
#define S KEYMAP_QUAL_SHIFT
#define A KEYMAP_QUAL_ALT

struct flat_keymap {
	std::vector<uae_u8> data = std::vector<uae_u8>(KEYMAP_DATA_MIN, 0);

	flat_keymap(int deadable_size = 0)
	{
		data[0] = 1;
		data[1] = (uae_u8)deadable_size;
		for (int i = 0; i < 0x80; i++)
			data[2 + i] = KCF_NOP;
	}
	void key(int code, uae_u8 type, uae_u32 value)
	{
		data[2 + code] = type;
		for (int i = 0; i < 4; i++)
			data[0x82 + 4 * code + i] = (uae_u8)(value >> (24 - 8 * i));
	}
	// Characters in the order of the key's qualifier combinations.
	void chars(int code, uae_u8 type, std::vector<uae_u8> list)
	{
		uae_u32 value = 0;
		for (size_t i = 0; i < list.size(); i++)
			value |= (uae_u32)list[i] << (8 * i);
		key(code, type, value);
	}
	// A descriptor appended to the data; the key map holds its offset.
	size_t append(const std::vector<uae_u8> &bytes)
	{
		const size_t at = data.size();
		data.insert(data.end(), bytes.begin(), bytes.end());
		return at;
	}
	keymap_typing_table build(bool *ok = nullptr) const
	{
		keymap_typing_table table;
		const bool result = keymap_typing_build(data.data(), data.size(), &table);
		if (ok)
			*ok = result;
		return table;
	}
};

static bool types(const keymap_typing_table &table, unsigned char ch, int code, int quals)
{
	const keymap_chars &c = table.chars[ch];
	return c.count == 1 && c.strokes[0].code == code && c.strokes[0].quals == quals;
}

static bool types2(const keymap_typing_table &table, unsigned char ch, int code1, int quals1, int code2, int quals2)
{
	const keymap_chars &c = table.chars[ch];
	return c.count == 2 && c.strokes[0].code == code1 && c.strokes[0].quals == quals1
		&& c.strokes[1].code == code2 && c.strokes[1].quals == quals2;
}

static void spanish_tests()
{
	flat_keymap km(3);
	km.chars(0x39, KCF_SHIFT | KCF_ALT, { '.', ':', 0xb7, 0xb7 });
	km.chars(0x3a, KCF_SHIFT | KCF_ALT, { '-', '_', 0xad, 0xad });
	km.chars(0x07, KCF_SHIFT | KCF_ALT, { '7', '/', '{', '{' });
	km.chars(0x02, KCF_SHIFT | KCF_ALT, { '2', '"', '@', '@' });
	km.chars(0x0a, KCF_SHIFT | KCF_ALT, { '0', '*', '}', '}' });
	km.chars(0x29, KCF_SHIFT | KCF_ALT, { 0xf1, 0xd1, 0xf1, 0xd1 });
	// Letters are "vanilla" keys: four stored characters, Control derived.
	km.chars(0x20, KCF_SHIFT | KCF_ALT | KCF_CONTROL, { 'a', 'A', 0xe1, 0xc1 });
	km.chars(0x08, KCF_SHIFT | KCF_ALT, { '8', '(', '[', '[' });
	km.chars(0x3e, 0, { '8' });
	km.chars(0x5d, 0, { '*' });
	km.chars(0x09, KCF_SHIFT | KCF_ALT, { '9', ')', ']', ']' });

	// Dead keys: acute on the unshifted key 0x2a, diaeresis on the shifted one.
	// The key e is deadable: a table of its character after each dead key.
	{
		const size_t dead = km.append({ DPF_DEAD, 1, DPF_DEAD, 2 });
		km.key(0x2a, KCF_DEAD | KCF_SHIFT, (uae_u32)dead);
		const size_t e = km.append({ DPF_MOD, 4, DPF_MOD, 8,
			'e', 0xe9, 0xeb, 0, 'E', 0xc9, 0xcb, 0 });
		km.key(0x12, KCF_DEAD | KCF_SHIFT, (uae_u32)e);
	}
	// A single character string, and a longer one that cannot be typed.
	{
		const size_t lt = km.append({ 1, 2, '<' });
		km.key(0x30, KCF_STRING, (uae_u32)lt);
		const size_t cursor = km.append({ 3, 2, 0x9b, 'A', '~' });
		km.key(0x4c, KCF_STRING, (uae_u32)cursor);
	}
	// The space key as a deadable key; its table gives the accent itself.
	{
		const size_t space = km.append({ DPF_MOD, 2, ' ', 0xb4, 0xa8, 0 });
		km.key(0x40, KCF_DEAD, (uae_u32)space);
	}

	bool ok = false;
	const keymap_typing_table t = km.build(&ok);
	check(ok, "keymap accepted");
	check(types(t, ':', 0x39, S), "Spanish ':' is Shift+0x39");
	check(types(t, '-', 0x3a, 0), "Spanish '-' is 0x3a");
	check(types(t, '/', 0x07, S), "Spanish '/' is Shift+0x07");
	check(types(t, '"', 0x02, S), "Spanish '\"' is Shift+0x02");
	check(types(t, 0xf1, 0x29, 0), "n with tilde is 0x29");
	check(types(t, 0xd1, 0x29, S), "capital N with tilde is Shift+0x29");
	check(types(t, '.', 0x39, 0) && types(t, '{', 0x07, A), "plain and Alt characters");
	check(types(t, 'a', 0x20, 0) && types(t, 'A', 0x20, S) && types(t, 0xe1, 0x20, A) && types(t, 0xc1, 0x20, S | A),
		"vanilla key: none, shift, alt, shift+alt");
	check(t.chars[1].count == 0 && t.chars[0].count == 0, "control characters are not typable");
	check(types(t, '8', 0x08, 0), "main row preferred over the keypad for equal qualifiers");
	check(types(t, '*', 0x5d, 0), "keypad preferred when it needs fewer qualifiers");
	check(types(t, '<', 0x30, 0), "single character string key");
	check(t.chars[0x9b].count == 0, "longer strings are not typable");
	check(types2(t, 0xe9, 0x2a, 0, 0x12, 0), "e acute: dead acute, then e");
	check(types2(t, 0xc9, 0x2a, 0, 0x12, S), "E acute: dead acute, then Shift+e");
	check(types2(t, 0xeb, 0x2a, S, 0x12, 0), "e diaeresis: Shift+dead key, then e");
	check(types(t, 'e', 0x12, 0) && types(t, 'E', 0x12, S), "deadable key alone");
	check(types2(t, 0xb4, 0x2a, 0, 0x40, 0), "the accent itself: dead key, then space");
	check(types(t, ' ', 0x40, 0) && types(t, '\t', 0x42, 0) && types(t, '\n', 0x44, 0), "space, tab and Return");
}

static void edge_tests()
{
	// A key listing Control combinations: only the others are used. The
	// order is none, shift, control, shift+control.
	{
		flat_keymap km;
		km.chars(0x10, KCF_SHIFT | KCF_CONTROL, { 'q', 'Q', 0x11, 0x11 });
		const keymap_typing_table t = km.build();
		check(types(t, 'q', 0x10, 0) && types(t, 'Q', 0x10, S) && t.chars[0x11].count == 0, "Control combinations skipped");
	}
	// A character on two keys: fewer qualifiers, then the lower key.
	{
		flat_keymap km;
		km.chars(0x30, KCF_SHIFT, { 'x', 'y' });
		km.chars(0x31, 0, { 'y' });
		km.chars(0x25, 0, { 'x' });
		const keymap_typing_table t = km.build();
		check(types(t, 'y', 0x31, 0), "fewer qualifiers win");
		check(types(t, 'x', 0x25, 0), "lower key wins on a tie");
	}
	// Direct characters beat composed ones.
	{
		flat_keymap km(2);
		const size_t dead = km.append({ DPF_DEAD, 1 });
		km.key(0x2a, KCF_DEAD, (uae_u32)dead);
		const size_t e = km.append({ DPF_MOD, 2, 'e', 0xe9 });
		km.key(0x12, KCF_DEAD, (uae_u32)e);
		km.chars(0x28, 0, { 0xe9 });
		const keymap_typing_table t = km.build();
		check(types(t, 0xe9, 0x28, 0), "a key of its own beats dead key composition");
	}
	// Double dead keys (the German keymap): the high nibble of a dead key's
	// value is a factor, and the table of a deadable key goes on after the
	// single dead key entries with the ones for two dead keys in a row. A
	// dead key followed by a character is still entry n of the table.
	{
		flat_keymap km(18);
		const size_t acute = km.append({ DPF_DEAD, 0x61 });
		km.key(0x0c, KCF_DEAD, (uae_u32)acute);
		const size_t grave = km.append({ DPF_DEAD, 0x62 });
		km.key(0x0d, KCF_DEAD, (uae_u32)grave);
		std::vector<uae_u8> e = { DPF_MOD, 2, 'e', 0xe9, 0xe8, 0xea, 'e', 0xeb,
			0xe9, 0xe9, 0xea, 0xe9, 0xe9, 0xe9, 0xe8, 0xea, 0xe8, 0xe8, 0xe8, 0xe8 };
		km.key(0x12, KCF_DEAD, (uae_u32)km.append(e));
		const keymap_typing_table t = km.build();
		check(types(t, 'e', 0x12, 0) && types2(t, 0xe9, 0x0c, 0, 0x12, 0) && types2(t, 0xe8, 0x0d, 0, 0x12, 0),
			"double dead keys: a single dead key composes");
		check(t.chars[0xea].count == 0 && t.chars[0xeb].count == 0, "double dead keys: the two dead key entries are not used");
	}
	// Keys the type marks as no operation, and an empty keymap.
	{
		flat_keymap km;
		km.chars(0x10, KCF_NOP | KCF_SHIFT, { 'q', 'Q' });
		bool ok = false;
		const keymap_typing_table t = km.build(&ok);
		check(ok && t.chars['q'].count == 0 && types(t, '\n', 0x44, 0), "no-op keys skipped");
	}
	// Not a keymap.
	{
		keymap_typing_table t;
		std::vector<uae_u8> small(KEYMAP_DATA_MIN - 1, 0);
		small[0] = 1;
		check(!keymap_typing_build(small.data(), small.size(), &t), "short data refused");
		flat_keymap km;
		km.data[0] = 2;
		bool ok = true;
		km.build(&ok);
		check(!ok, "unknown version refused");
		check(!keymap_typing_build(nullptr, 0, &t), "no data refused");
	}
	// Descriptors that point outside the data are ignored, not followed.
	{
		flat_keymap km(255);
		km.key(0x10, KCF_STRING, 0xfffffff0);
		km.key(0x11, KCF_DEAD, (uae_u32)km.data.size());
		km.key(0x12, KCF_DEAD | KCF_SHIFT, (uae_u32)km.append({ DPF_MOD, 0xff, DPF_MOD, 0xff }));
		km.key(0x13, KCF_STRING | KCF_SHIFT, (uae_u32)km.append({ 1, 0xff, 1, 0xfe }));
		bool ok = false;
		const keymap_typing_table t = km.build(&ok);
		check(ok && t.chars['a'].count == 0, "wild descriptors survive");
	}
	// Random data never reads outside the buffer (run under AddressSanitizer).
	{
		srand(1);
		for (int round = 0; round < 2000; round++) {
			flat_keymap km(rand() % 256);
			for (auto &b : km.data)
				b = (uae_u8)rand();
			km.data[0] = 1;
			km.data.resize(KEYMAP_DATA_MIN + rand() % 64);
			keymap_typing_table t;
			keymap_typing_build(km.data.data(), km.data.size(), &t);
		}
	}
}

int main()
{
	spanish_tests();
	edge_tests();
	if (!failures)
		puts("Keymap typing tests passed");
	return failures ? 1 : 0;
}
