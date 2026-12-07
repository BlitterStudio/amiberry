#ifndef UAE_KEYMAP_TYPING_H
#define UAE_KEYMAP_TYPING_H

#include "uae/types.h"

#include <cstddef>

// Typing text on the guest's keyboard layout.
//
// The boot ROM reports every keymap the guest makes the default one
// (SetKeyMapDefault, CD_SETDEFAULTKEYMAP) as a flat copy of the struct
// KeyMap: a two byte header (version, size of a deadable key's table), the
// Lo and Hi key types (0x40 bytes each), the Lo and Hi key maps (0x40 big
// endian longwords each), then the capsable and repeatable bits and the
// string and dead key descriptors, which the key maps address by offset
// from the start of the data. keymap_typing_build() inverts it: for each
// ISO-8859-1 character, which raw keys produce it.

#define KEYMAP_QUAL_SHIFT 1
#define KEYMAP_QUAL_ALT 2

struct keymap_stroke {
	uae_u8 code;  // raw key
	uae_u8 quals; // KEYMAP_QUAL_* held while the key is pressed
};

struct keymap_chars {
	uae_u8 count; // 0: the keymap has no way to type this character
	keymap_stroke strokes[2]; // a dead key first, then the key it composes with
};

struct keymap_typing_table {
	keymap_chars chars[256];
};

// Smallest size of a flat keymap (header, key types and maps, capsable and
// repeatable bits) and the largest one accepted.
#define KEYMAP_DATA_MIN 0x2a2
#define KEYMAP_DATA_MAX 0x10000

// False when the data is not a flat keymap.
bool keymap_typing_build(const uae_u8 *data, size_t size, keymap_typing_table *table);

#endif /* UAE_KEYMAP_TYPING_H */
