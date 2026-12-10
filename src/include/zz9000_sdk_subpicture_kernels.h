/*
 * Subpicture engine of a media session: DVD SPU and INDEX8 units, colours,
 * the timelines that decide what a picture shows, RLE decoding and the blend
 * kernels. Pure computation: no firmware includes and no allocation. The
 * caller owns every buffer and passes it in.
 *
 * Times are raw 33-bit stream PTS values (90 kHz). A start or end that the
 * host sent as all ones is kept as "next picture" (start) or "until replaced"
 * (end). Comparisons are modulo 2^33: a time has been reached when the
 * difference from it is below 2^32.
 *
 * Colours are Y/Cb/Cr with an 8-bit alpha. A pixel with alpha a > 0 blends
 * into the picture with the weight w = a + 1 out of 256 (a = 0 leaves the
 * picture alone, a = 255 replaces it):
 *   out = (picture * (256 - w) + colour * w + 128) >> 8
 *
 * From BlitterStudio/zz9000-firmware v3.0.0-rc1 (be41f8ff515859d12693c902cd5c1d648565a7bf),
 * ZZ9000_proto.sdk/ZZ9000OS/src/zz9000_sdk_subpicture_kernels.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef AMIBERRY_ZZ9000_SDK_SUBPICTURE_KERNELS_H
#define AMIBERRY_ZZ9000_SDK_SUBPICTURE_KERNELS_H

#include <stdint.h>

/* Results. */
#define SDK_SUBPIC_OK 0
#define SDK_SUBPIC_BAD 1  /* malformed input; nothing was changed */
#define SDK_SUBPIC_FULL 2 /* a timeline has no free slot; nothing was changed */
#define SDK_SUBPIC_DATA 3 /* decode: the data cannot fill its area; not drawable */

/* Unit formats, as on the wire. */
#define SDK_SUBPIC_FORMAT_DVD_SPU 1U
#define SDK_SUBPIC_FORMAT_INDEX8 2U

#define SDK_SUBPIC_PTS_MASK 0x1FFFFFFFFULL

/* Limits. */
#define SDK_SUBPIC_MAX_STATES 32U    /* control sequences kept per DVD unit */
#define SDK_SUBPIC_MAX_UNITS 4U      /* units a selection looks at */
#define SDK_SUBPIC_CLUT_PENDING 2U
#define SDK_SUBPIC_HIGHLIGHT_PENDING 4U
#define SDK_SUBPIC_DVD_MAX_WIDTH 720U  /* largest DVD display area */
#define SDK_SUBPIC_DVD_MAX_HEIGHT 576U
#define SDK_SUBPIC_DELAY_TICKS 1024U /* ticks per control-sequence delay unit */
#define SDK_SUBPIC_INDEX8_PALETTE_BYTES 1024U
#define SDK_SUBPIC_CLUT_BYTES 64U    /* 16 big-endian 0x00YYCrCb words */

/* The raster is the plane unit and highlight coordinates live in; target
 * sizes and the raster stay below 4096 and 65536 pixels. */

/* ---- start kinds and PTS words ---------------------------------------- */

/* How an item's start is known. TIMED has a raw PTS in `start`. NEXT is the
 * all-ones value: it waits for the next committed picture. UNKNOWN is a NEXT
 * that was latched while the raw clock was unknown; it counts as started and
 * loses to every timed item. */
#define SDK_SUBPIC_START_TIMED 0U
#define SDK_SUBPIC_START_NEXT 1U
#define SDK_SUBPIC_START_UNKNOWN 2U

/* Reads a wire PTS pair (hi: bit 0 is PTS bit 32; lo). Returns SDK_SUBPIC_OK
 * with kind TIMED and the 33-bit value, or kind NEXT for the all-ones pair,
 * or SDK_SUBPIC_BAD when other bits of `hi` are set. */
int sdk_subpic_pts_from_words(uint32_t hi, uint32_t lo, uint8_t *kind,
	                          uint64_t *pts);

/* ---- colours ---------------------------------------------------------- */

struct SDKSubpicColor {
	uint8_t y;
	uint8_t cb;
	uint8_t cr;
	uint8_t a;
};

/* Entry i of the grey ramp used until a CLUT arrives: Y = 16 + i * 219 / 15,
 * Cb = Cr = 128, alpha 255. */
void sdk_subpic_grey_ramp(struct SDKSubpicColor clut[16]);

/* 16 big-endian 0x00YYCrCb words (SDK_SUBPIC_CLUT_BYTES) to colours. */
void sdk_subpic_clut_from_bytes(const uint8_t *be, struct SDKSubpicColor clut[16]);

/* A DVD contrast 0..15 to alpha: 0 is transparent, c > 0 is (c + 1) / 16 of
 * opaque, so 15 is 255 and 7 weighs exactly one half. */
uint8_t sdk_subpic_contrast_alpha(unsigned contrast);

/* 0xAARRGGBB to Y/Cb/Cr/A with the BT.601 limited-range matrix:
 *   Y  = 16  + ( 66 R + 129 G +  25 B + 128) >> 8
 *   Cb = 128 + (-38 R -  74 G + 112 B + 128) >> 8
 *   Cr = 128 + (112 R -  94 G -  18 B + 128) >> 8 */
struct SDKSubpicColor sdk_subpic_argb_to_ycc(uint32_t argb);

/* Four-pixel-value colour table of a display state or a button: `colors` and
 * `contrast` hold four nibbles each, pixel value 0 (background) in bits 3..0,
 * then pattern, emphasis 1 and emphasis 2 (bits 15..12), the order SET_COLOR
 * and SET_CONTR use on the disc. A colour nibble picks a CLUT entry. */
void sdk_subpic_resolve_colors(const struct SDKSubpicColor clut[16],
	                           uint16_t colors, uint16_t contrast,
	                           struct SDKSubpicColor out[4]);

/* The same for a PCI btn_coli word: colours in bits 31..16, contrasts in
 * bits 15..0, nibbles in the same order. */
void sdk_subpic_resolve_colcon(const struct SDKSubpicColor clut[16],
	                           uint32_t colcon, struct SDKSubpicColor out[4]);

/* An INDEX8 palette of 256 big-endian 0xAARRGGBB words
 * (SDK_SUBPIC_INDEX8_PALETTE_BYTES) to colours. */
void sdk_subpic_index8_palette(const uint8_t *argb_be,
	                           struct SDKSubpicColor out[256]);

/* ---- units ------------------------------------------------------------ */

/* One display state: the unit as it looks from one control sequence until
 * the next. A DVD unit has one state per control sequence; an INDEX8 unit
 * has one. Parameters carry over from earlier sequences. */
struct SDKSubpicState {
	uint32_t delay;    /* ticks after the unit's start */
	uint16_t x, y;     /* display area on the raster */
	uint16_t w, h;
	uint16_t top;      /* RLE data of the top and bottom field, as byte */
	uint16_t bottom;   /* offsets from the start of the unit */
	uint16_t colors;   /* SET_COLOR nibbles */
	uint16_t contrast; /* SET_CONTR nibbles */
	uint8_t shown;     /* the subpicture is on from here */
	uint8_t reserved;
};

#define SDK_SUBPIC_UNIT_FORCED 0x01U     /* first display start was FSTA_DSP */
#define SDK_SUBPIC_UNIT_COLCON 0x02U     /* contains CHG_COLCON, which is skipped */
#define SDK_SUBPIC_UNIT_SUPERSEDED 0x04U /* latched: a later unit took over */

struct SDKSubpicUnit {
	uint32_t serial;  /* arrival number set by the caller: unique, rising */
	uint32_t length;  /* bytes the unit occupies: the SPU size word, or
	                   * bitmap plus palette for INDEX8 */
	uint64_t start;   /* raw PTS when start_kind is TIMED */
	uint8_t format;
	uint8_t start_kind;
	uint8_t flags;
	uint8_t n_states;
	struct SDKSubpicState states[SDK_SUBPIC_MAX_STATES];
};

/* Parses a whole DVD SPU unit of `len` bytes. Every read stays inside the
 * unit and its size word. Fails (SDK_SUBPIC_BAD) for a size word larger than
 * `len` or below 6, a control-sequence table or offset outside the unit, a
 * next offset that does not rise (the last sequence points at itself), more
 * than SDK_SUBPIC_MAX_STATES sequences, a truncated or unknown command, a
 * missing CMD_END, a display area outside the raster or larger than 720x576,
 * a field offset outside the unit, or a shown state without area or field
 * offsets. On success `unit` holds the states and flags and its start is
 * TIMED 0 with serial 0; the caller sets those. CHG_COLCON is skipped and
 * flagged. Returns SDK_SUBPIC_OK or SDK_SUBPIC_BAD, and zeroes `unit` first. */
int sdk_subpic_parse_dvd(const uint8_t *data, uint32_t len,
	                     uint32_t raster_w, uint32_t raster_h,
	                     struct SDKSubpicUnit *unit);

/* Describes an INDEX8 unit from the wire words (x << 16) | y and
 * (w << 16) | h. `length` must be w * h + SDK_SUBPIC_INDEX8_PALETTE_BYTES and
 * the area must lie inside the raster. The bitmap starts at byte 0 of the
 * unit (packed rows of w bytes) and the palette at byte w * h. */
int sdk_subpic_describe_index8(uint32_t xy, uint32_t wh, uint32_t length,
	                           uint32_t raster_w, uint32_t raster_h,
	                           struct SDKSubpicUnit *unit);

/* ---- timelines -------------------------------------------------------- */

struct SDKSubpicClutEntry {
	uint8_t used;
	uint8_t start_kind;
	uint32_t serial;
	uint64_t start;
	struct SDKSubpicColor colors[16];
};

/* One active entry and SDK_SUBPIC_CLUT_PENDING pending ones. A zeroed
 * timeline is empty. The active entry applies at every picture; a pending
 * entry applies from its start. */
struct SDKSubpicClutTimeline {
	uint32_t next_serial;
	struct SDKSubpicClutEntry active;
	struct SDKSubpicClutEntry pending[SDK_SUBPIC_CLUT_PENDING];
};

/* A PCI-style button: rectangle (inclusive) on the raster and btn_coli word. */
struct SDKSubpicHighlight {
	uint16_t x0, x1;
	uint16_t y0, y1;
	uint32_t colcon;
};

#define SDK_SUBPIC_END_TIMED 0U
#define SDK_SUBPIC_END_NEVER 1U /* all ones: until replaced */

struct SDKSubpicHighlightEntry {
	uint8_t used;
	uint8_t start_kind;
	uint8_t end_kind;
	uint32_t serial;
	uint64_t start;
	uint64_t end;
	struct SDKSubpicHighlight h;
};

/* One active entry and SDK_SUBPIC_HIGHLIGHT_PENDING pending ones. */
struct SDKSubpicHighlightTimeline {
	uint32_t next_serial;
	struct SDKSubpicHighlightEntry active;
	struct SDKSubpicHighlightEntry pending[SDK_SUBPIC_HIGHLIGHT_PENDING];
};

/* Adds a CLUT (16 colours) to the timeline. A NEXT start first drops every
 * pending entry. Returns SDK_SUBPIC_FULL, changing nothing, when a timed
 * start finds both pending slots used. */
int sdk_subpic_clut_add(struct SDKSubpicClutTimeline *t,
	                    const struct SDKSubpicColor clut[16],
	                    uint8_t start_kind, uint64_t start);

/* Drops the pending CLUTs and keeps the active one (CLEAR). */
void sdk_subpic_clut_drop_pending(struct SDKSubpicClutTimeline *t);

/* Adds a highlight; same rules as the CLUT. SDK_SUBPIC_BAD for an inverted
 * rectangle. */
int sdk_subpic_highlight_add(struct SDKSubpicHighlightTimeline *t,
	                         const struct SDKSubpicHighlight *h,
	                         uint8_t start_kind, uint64_t start,
	                         uint8_t end_kind, uint64_t end);

/* Removes the active and every pending highlight. */
void sdk_subpic_highlight_clear(struct SDKSubpicHighlightTimeline *t);

/* ---- selection -------------------------------------------------------- */

#define SDK_SUBPIC_SRC_NONE 0U    /* no unit, no highlight, or the grey ramp */
#define SDK_SUBPIC_SRC_ACTIVE 1U
#define SDK_SUBPIC_SRC_PENDING 2U

/* What one picture shows, and the latches a commit of that picture would
 * consume. Pointers refer into the timelines passed to the selection and are
 * valid until they change. */
struct SDKSubpicSelection {
	uint64_t pts;        /* the picture's raw PTS (when clock_known) */
	uint8_t clock_known;
	uint8_t has_unit;
	uint8_t has_highlight;
	uint8_t unit_start_known;
	int unit;            /* index into the unit array */
	uint32_t unit_serial;
	uint32_t state;      /* display state of the unit */
	uint64_t unit_start; /* effective start (latched start for a NEXT unit) */
	const struct SDKSubpicColor *clut; /* 16 entries: timeline or grey ramp */
	uint8_t clut_src;
	uint8_t highlight_src;
	uint32_t clut_serial;
	uint32_t highlight_serial;
	/* Highest serial each list held when the selection was made; the update
	 * step leaves later additions alone. */
	uint32_t unit_limit;
	uint32_t clut_limit;
	uint32_t highlight_limit;
	struct SDKSubpicHighlight highlight;
	/* Serials of the NEXT items this picture would latch. */
	uint32_t latch_units[SDK_SUBPIC_MAX_UNITS];
	uint32_t latch_clut[SDK_SUBPIC_CLUT_PENDING];
	uint32_t latch_highlight[SDK_SUBPIC_HIGHLIGHT_PENDING];
	uint8_t n_latch_units;
	uint8_t n_latch_clut;
	uint8_t n_latch_highlight;
};

/* Chooses what the picture shows. Nothing is changed. `units` holds
 * `n_units` complete units (at most SDK_SUBPIC_MAX_UNITS are looked at).
 * `clock_known` is zero while the session has no raw PTS; then `pts` is
 * ignored, timed items are not selected, and NEXT items count as started with
 * an unknown start (a unit shows its first display state only).
 * For each kind the started item with the latest start wins, a later arrival
 * winning a tie. A unit needs its display state to be shown at `pts`, must
 * not be superseded, and with `forced_only` a DVD unit must be forced (INDEX8
 * units are not filtered). A highlight must not have ended. The CLUT winner
 * is a started pending entry that beats the active one, else the active one,
 * else the grey ramp. */
void sdk_subpic_select(const struct SDKSubpicUnit *units, unsigned n_units,
	                   const struct SDKSubpicClutTimeline *clut,
	                   const struct SDKSubpicHighlightTimeline *highlight,
	                   int clock_known, uint64_t pts, int forced_only,
	                   struct SDKSubpicSelection *sel);

/* Applies the effects of presenting the picture `sel` was made for: latches
 * the NEXT items it lists (start becomes the picture's PTS, or UNKNOWN
 * without a clock), marks the units the selected one supersedes, clears the
 * superseded flag of units whose start the picture precedes, and promotes a
 * winning pending CLUT or highlight to active while dropping the pending
 * entries that have started. Items added after the selection are untouched. */
void sdk_subpic_update(struct SDKSubpicUnit *units, unsigned n_units,
	                   struct SDKSubpicClutTimeline *clut,
	                   struct SDKSubpicHighlightTimeline *highlight,
	                   const struct SDKSubpicSelection *sel);

/* The oldest unit that is superseded or whose stop has passed at `pts`
 * (a space-needed reclaim candidate), or -1. */
int sdk_subpic_unit_victim(const struct SDKSubpicUnit *units, unsigned n_units,
	                       int clock_known, uint64_t pts);

/* ---- decode ----------------------------------------------------------- */

struct SDKSubpicExtent {
	uint16_t x0; /* first present pixel, relative to the area */
	uint16_t x1; /* one past the last; x1 <= x0 means none */
};

/* What the blend reads: the decoded pixels of one display state of a unit. */
struct SDKSubpicSurface {
	uint16_t x, y, w, h;               /* area on the raster */
	uint8_t format;
	uint8_t drawable;                  /* zero: draw nothing */
	const uint8_t *pixels;             /* DVD_SPU: 2-bit map, pixel 0 in the
	                                    * top bits, (w + 3) / 4 bytes a row;
	                                    * INDEX8: w bytes a row */
	const struct SDKSubpicExtent *rows; /* h entries */
	const struct SDKSubpicColor *palette; /* INDEX8: 256 entries */
};

/* Bytes of the 2-bit map of a w x h area. */
uint32_t sdk_subpic_map_bytes(uint32_t w, uint32_t h);

/* Decodes the RLE data of display state `st` of the DVD unit `unit` (`len`
 * bytes) into `bits` (sdk_subpic_map_bytes(st->w, st->h) bytes) and `rows`
 * (st->h entries). The top field fills the even rows of the area and the
 * bottom field the odd rows; when both field offsets are equal one decoded
 * row fills two rows. A row's extent covers its present pixels: pixel values
 * 1 to 3, and value 0 when the state's background contrast is above 0 (a
 * highlight can still show other background pixels, but only inside its
 * rectangle, which the blend adds). Every run and every nibble is bounded by
 * the unit and the area, whatever the parse said. On data that ends early, a
 * run longer than its row, or a field offset outside the unit, decoding
 * stops, `rows` are all empty, `out->drawable` is zero and SDK_SUBPIC_DATA
 * is returned. */
int sdk_subpic_decode(const uint8_t *unit, uint32_t len,
	                  const struct SDKSubpicState *st, uint8_t *bits,
	                  struct SDKSubpicExtent *rows,
	                  struct SDKSubpicSurface *out);

/* Describes an INDEX8 unit's surface and fills `rows` (st->h entries) with
 * the extents of pixels whose palette alpha is above 0. `pixels` points at
 * the w * h bitmap bytes and `palette` at the converted palette. */
void sdk_subpic_index8_surface(const struct SDKSubpicState *st,
	                           const uint8_t *pixels,
	                           const struct SDKSubpicColor *palette,
	                           struct SDKSubpicExtent *rows,
	                           struct SDKSubpicSurface *out);

/* ---- scale and blend -------------------------------------------------- */

/* Everything a row blend reads. Fill it with sdk_subpic_blend_init. */
struct SDKSubpicBlend {
	struct SDKSubpicSurface surface;
	uint16_t raster_w, raster_h;
	uint16_t target_w, target_h;
	uint16_t hl_x0, hl_x1, hl_y0, hl_y1; /* inclusive, raster */
	uint8_t hl_on;
	uint8_t filter;                     /* non-zero: area-averaged scaling; zero
	                                     * after init, callers set it */
	struct SDKSubpicColor colors[4];    /* DVD_SPU pixel values */
	struct SDKSubpicColor hl_colors[4]; /* the same inside the highlight */
};

/* Prepares a blend of `surface` onto a picture of target_w x target_h pixels.
 * Raster pixel (rx, ry) is shown at the target pixels that map to it by
 * nearest sampling: target (tx, ty) reads raster
 * ((2 tx + 1) * raster_w / (2 target_w), (2 ty + 1) * raster_h /
 * (2 target_h)), rounded down. For DVD_SPU, `st` and `clut` give the pixel
 * colours and `highlight` (NULL for none) recolours the pixels inside its
 * rectangle with its own colours and contrasts, background pixels included.
 * INDEX8 surfaces use their own palette and ignore the other three.
 * A zero raster or target size makes the blend draw nothing.
 *
 * With `filter` set after the call the blend averages instead. On an axis of
 * R raster pixels shown at T target pixels, raster boundary b lies at
 * G(b) = floor(256 * b * T / R), in 1/256 target pixels. The weight of raster
 * pixel i for target pixel t is
 *   max(0, min(G(i + 1), 256 (t + 1)) - max(G(i), 256 t)),
 * so the weights of one target pixel add to 256. A raster pixel's W is alpha
 * plus 1, or 0 when alpha is 0. Over the raster pixels under a target pixel,
 * A = sum(wx * wy * W) and C = sum(wx * wy * W * c) for each channel c, and the
 * result is (p * (2^24 - A) + C + 2^23) >> 24 for picture value p, written
 * only where A > 0. The highlight recolours raster pixels before they are
 * averaged. When the raster and target sizes are equal on both axes the result
 * is the nearest one. Above a 256:1 reduction weights below 1/256 round to 0,
 * so the blend samples there instead of averaging. */
void sdk_subpic_blend_init(struct SDKSubpicBlend *b,
	                       const struct SDKSubpicSurface *surface,
	                       const struct SDKSubpicState *st,
	                       const struct SDKSubpicColor clut[16],
	                       const struct SDKSubpicHighlight *highlight,
	                       uint32_t raster_w, uint32_t raster_h,
	                       uint32_t target_w, uint32_t target_h);

/* The target rows [*first, *end) a blend can write. Returns 0 when it draws
 * nothing. With `filter` set (and the sizes unequal) these are the rows from
 * floor(y * target_h / raster_h) to ceil((y + h) * target_h / raster_h) for
 * the surface's area, clipped to target_h. */
int sdk_subpic_blend_rows(const struct SDKSubpicBlend *b, uint32_t *first,
	                      uint32_t *end);

/* Blends target row `ty` into a YUY2 row (Y0 Cb Y1 Cr, one pair is 4 bytes
 * and an odd last pixel completes its pair) over the union of the unit's
 * extent in the row and the highlight rectangle, and writes only pixels whose
 * alpha is above 0. Each pair takes its chroma weight from the even pixel;
 * with `filter` that is the even pixel's filtered value, and the odd pixel
 * contributes luma only. Works at the coded size and at the half-size pack:
 * only target_w and target_h differ. Returns 1 when it wrote a pixel; with
 * `filter` set, a row in the range from sdk_subpic_blend_rows can still have
 * no pixel with a nonzero weight, and then nothing is written. */
int sdk_subpic_blend_yuy2_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                      uint8_t *row);

/* The same for per-pixel planar rows of target_w samples, for the converter:
 * every pixel blends all three channels with its own alpha. Returns 1 when it
 * wrote a pixel. */
int sdk_subpic_blend_ycc_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                         uint8_t *y, uint8_t *cb, uint8_t *cr);

#endif /* AMIBERRY_ZZ9000_SDK_SUBPICTURE_KERNELS_H */
