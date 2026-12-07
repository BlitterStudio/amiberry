/*
 * Typing text on the guest's keyboard layout: inverts a keymap into the raw
 * keys that produce each character. See keymap_typing.h.
 */

#include "sysconfig.h"
#include "sysdeps.h"

#include <cstring>
#include <initializer_list>
#include <vector>

#include "keymap_typing.h"

namespace {

// Layout of the flat keymap: two header bytes, 0x80 key type bytes (Lo then
// Hi), 0x80 key map longwords.
constexpr size_t TYPES_OFFSET = 2;
constexpr size_t MAP_OFFSET = 0x82;
constexpr int KEY_COUNT = 0x80;

// devices/keymap.h
constexpr uae_u8 KCF_SHIFT = 0x01;
constexpr uae_u8 KCF_ALT = 0x02;
constexpr uae_u8 KCF_CONTROL = 0x04;
constexpr uae_u8 KCF_DEAD = 0x20;
constexpr uae_u8 KCF_STRING = 0x40;
constexpr uae_u8 KCF_NOP = 0x80;
constexpr uae_u8 DPF_MOD = 0x01;
constexpr uae_u8 DPF_DEAD = 0x08;
constexpr int DEAD_KEYS = 16;

constexpr uae_u8 KEY_SPACE = 0x40;
constexpr uae_u8 KEY_TAB = 0x42;
constexpr uae_u8 KEY_RETURN = 0x44;

bool is_keypad(uae_u8 code)
{
	return code == 0x0f || (code >= 0x1d && code <= 0x1f) || (code >= 0x2d && code <= 0x2f)
		|| (code >= 0x3c && code <= 0x3f) || code == 0x43 || code == 0x4a
		|| (code >= 0x5a && code <= 0x5e);
}

int qualifier_count(uae_u8 quals)
{
	return (quals & KEYMAP_QUAL_SHIFT ? 1 : 0) + (quals & KEYMAP_QUAL_ALT ? 1 : 0);
}

// Fewer strokes, then fewer qualifiers, then a key that is not on the
// numeric keypad, then the lower raw key.
bool better(const keymap_chars &a, const keymap_chars &b)
{
	if (a.count != b.count)
		return a.count < b.count;
	int quals_a = 0, quals_b = 0, keypad_a = 0, keypad_b = 0;
	for (int i = 0; i < a.count; i++) {
		quals_a += qualifier_count(a.strokes[i].quals);
		quals_b += qualifier_count(b.strokes[i].quals);
		keypad_a += is_keypad(a.strokes[i].code);
		keypad_b += is_keypad(b.strokes[i].code);
	}
	if (quals_a != quals_b)
		return quals_a < quals_b;
	if (keypad_a != keypad_b)
		return keypad_a < keypad_b;
	for (int i = 0; i < a.count; i++) {
		if (a.strokes[i].code != b.strokes[i].code)
			return a.strokes[i].code < b.strokes[i].code;
	}
	return false;
}

void offer(keymap_typing_table *table, uae_u8 ch, const keymap_chars &how)
{
	keymap_chars &current = table->chars[ch];
	if (ch && (!current.count || better(how, current)))
		current = how;
}

keymap_chars single(uae_u8 code, uae_u8 quals)
{
	keymap_chars how = {};
	how.count = 1;
	how.strokes[0] = { code, quals };
	return how;
}

// The qualifiers a key type lists, in the order its combinations are
// numbered: bit j of a combination index selects the j-th one. A "vanilla"
// character key (all three) lists none, shift, alt and shift+alt only; its
// Control characters are derived, not stored.
int combination_qualifiers(uae_u8 type, bool plain, uae_u8 listed[3])
{
	uae_u8 quals = type & (KCF_SHIFT | KCF_ALT | KCF_CONTROL);
	if (plain && quals == (KCF_SHIFT | KCF_ALT | KCF_CONTROL))
		quals = KCF_SHIFT | KCF_ALT;
	int n = 0;
	for (const uae_u8 bit : { KCF_SHIFT, KCF_ALT, KCF_CONTROL }) {
		if (quals & bit)
			listed[n++] = bit;
	}
	return n;
}

uae_u8 combination(const uae_u8 listed[3], int n, int index)
{
	uae_u8 quals = 0;
	for (int j = 0; j < n; j++) {
		if (index & (1 << j))
			quals |= listed[j];
	}
	return quals;
}

struct deadable_key {
	uae_u8 code;
	uae_u8 quals;
	size_t table;
};

} // namespace

bool keymap_typing_build(const uae_u8 *data, size_t size, keymap_typing_table *table)
{
	memset(table, 0, sizeof *table);
	if (!data || size < KEYMAP_DATA_MIN || size > KEYMAP_DATA_MAX || data[0] != 1)
		return false;
	const auto has = [size](size_t offset, size_t length) {
		return offset <= size && length <= size - offset;
	};
	const size_t deadable_size = data[1];

	keymap_chars dead[DEAD_KEYS] = {};
	std::vector<deadable_key> deadable;

	for (int code = 0; code < KEY_COUNT; code++) {
		const uae_u8 type = data[TYPES_OFFSET + code];
		if (type & KCF_NOP)
			continue;
		const uae_u8 *map = data + MAP_OFFSET + 4 * code;
		const uae_u32 value = ((uae_u32)map[0] << 24) | ((uae_u32)map[1] << 16) | (map[2] << 8) | map[3];
		const bool string = type & KCF_STRING;
		const bool dead_type = !string && (type & KCF_DEAD);
		if (!string && !dead_type && (type & ~(KCF_SHIFT | KCF_ALT | KCF_CONTROL)))
			continue;

		uae_u8 listed[3];
		const int n = combination_qualifiers(type, !string && !dead_type, listed);
		const int combinations = 1 << n;
		if ((string || dead_type) && !has(value, 2 * (size_t)combinations))
			continue;

		for (int i = 0; i < combinations; i++) {
			const uae_u8 quals = combination(listed, n, i);
			if (quals & KCF_CONTROL)
				continue;
			if (string) {
				// Only a string of one character can be typed.
				const uae_u8 length = data[value + 2 * i];
				const size_t offset = (size_t)value + data[value + 2 * i + 1];
				if (length == 1 && has(offset, 1))
					offer(table, data[offset], single(code, quals));
			} else if (dead_type) {
				const uae_u8 flag = data[value + 2 * i];
				const uae_u8 arg = data[value + 2 * i + 1];
				if (flag & DPF_DEAD) {
					// The low nibble is the dead key's number. The high nibble
					// is the factor of a double dead key, which matters only
					// when it follows another dead key.
					if (arg & 0x0f) {
						keymap_chars how = single(code, quals);
						if (!dead[arg & 0x0f].count || better(how, dead[arg & 0x0f]))
							dead[arg & 0x0f] = how;
					}
				} else if (flag & DPF_MOD) {
					deadable.push_back({ (uae_u8)code, quals, (size_t)value + arg });
				} else {
					offer(table, arg, single(code, quals));
				}
			} else {
				offer(table, (uae_u8)(value >> (8 * i)), single(code, quals));
			}
		}
	}

	// A deadable key's table holds the character the key gives alone (entry
	// 0) and after each dead key. With double dead keys the table goes on
	// with the characters after two dead keys in a row; those are not used.
	for (const deadable_key &key : deadable) {
		for (size_t n = 0; n < deadable_size && n < DEAD_KEYS; n++) {
			if (!has(key.table + n, 1))
				break;
			const uae_u8 ch = data[key.table + n];
			if (n == 0) {
				offer(table, ch, single(key.code, key.quals));
			} else if (dead[n].count) {
				keymap_chars how = {};
				how.count = 2;
				how.strokes[0] = dead[n].strokes[0];
				how.strokes[1] = { key.code, key.quals };
				offer(table, ch, how);
			}
		}
	}

	// The keymap does not carry these (Return is a Hi key the boot ROM
	// leaves out), or may give them on odd keys.
	table->chars[' '] = single(KEY_SPACE, 0);
	table->chars['\t'] = single(KEY_TAB, 0);
	table->chars['\n'] = single(KEY_RETURN, 0);
	return true;
}
