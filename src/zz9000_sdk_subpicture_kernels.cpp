/*
 * Subpicture engine of a media session. See zz9000_sdk_subpicture_kernels.h.
 *
 * A DVD unit is parsed once into display states; selection picks the unit,
 * state, CLUT and highlight a picture shows from raw PTS values; the RLE of a
 * state is decoded once into a 2-bit map with per-row extents; the blend
 * kernels then touch only the pixels the layer covers. Every read of caller
 * data is checked against the length the caller gave.
 *
 * From BlitterStudio/zz9000-firmware v3.0.0-rc1 (be41f8ff515859d12693c902cd5c1d648565a7bf),
 * ZZ9000_proto.sdk/ZZ9000OS/src/sdk_media_subpicture.c.
 * Unlike RC1, the nearest row mixers report pixel writes, not just a
 * nonempty candidate span.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "zz9000_sdk_subpicture_kernels.h"

#include <string.h>

#define PTS_MASK SDK_SUBPIC_PTS_MASK
#define PTS_HALF 0x100000000ULL

/* Control commands of an SPU display control sequence. */
#define SPU_FSTA_DSP 0x00U
#define SPU_STA_DSP 0x01U
#define SPU_STP_DSP 0x02U
#define SPU_SET_COLOR 0x03U
#define SPU_SET_CONTR 0x04U
#define SPU_SET_DAREA 0x05U
#define SPU_SET_DSPXA 0x06U
#define SPU_CHG_COLCON 0x07U
#define SPU_CMD_END 0xFFU

/* ---- times ------------------------------------------------------------ */

static int pts_reached(uint64_t now, uint64_t start)
{
	return ((now - start) & PTS_MASK) < PTS_HALF;
}

int sdk_subpic_pts_from_words(uint32_t hi, uint32_t lo, uint8_t *kind,
	                          uint64_t *pts)
{
	if (hi == 0xFFFFFFFFU && lo == 0xFFFFFFFFU) {
		*kind = SDK_SUBPIC_START_NEXT;
		*pts = 0;
		return SDK_SUBPIC_OK;
	}
	if (hi > 1U)
		return SDK_SUBPIC_BAD;
	*kind = SDK_SUBPIC_START_TIMED;
	*pts = ((uint64_t)hi << 32) | lo;
	return SDK_SUBPIC_OK;
}

/* ---- colours ---------------------------------------------------------- */

/* Y = 16 + i * 219 / 15 for i = 0..15, Cb = Cr = 128. */
static const struct SDKSubpicColor grey_ramp[16] = {
	{ 16U, 128U, 128U, 255U }, { 30U, 128U, 128U, 255U },
	{ 45U, 128U, 128U, 255U }, { 59U, 128U, 128U, 255U },
	{ 74U, 128U, 128U, 255U }, { 89U, 128U, 128U, 255U },
	{ 103U, 128U, 128U, 255U }, { 118U, 128U, 128U, 255U },
	{ 132U, 128U, 128U, 255U }, { 147U, 128U, 128U, 255U },
	{ 162U, 128U, 128U, 255U }, { 176U, 128U, 128U, 255U },
	{ 191U, 128U, 128U, 255U }, { 205U, 128U, 128U, 255U },
	{ 220U, 128U, 128U, 255U }, { 235U, 128U, 128U, 255U },
};

void sdk_subpic_grey_ramp(struct SDKSubpicColor clut[16])
{
	memcpy(clut, grey_ramp, 16U * sizeof(clut[0]));
}

void sdk_subpic_clut_from_bytes(const uint8_t *be, struct SDKSubpicColor clut[16])
{
	unsigned i;

	for (i = 0; i < 16U; i++) {
		clut[i].y = be[i * 4U + 1U];
		clut[i].cr = be[i * 4U + 2U];
		clut[i].cb = be[i * 4U + 3U];
		clut[i].a = 255U;
	}
}

uint8_t sdk_subpic_contrast_alpha(unsigned contrast)
{
	contrast &= 15U;
	return contrast ? (uint8_t)(contrast * 16U + 15U) : 0U;
}

/* Rounding, then the 128 offset of Cb and Cr folded into one shift so the sum
 * stays positive: 128 + ((v + 128) >> 8) = (v + 128 + 32768) >> 8. */
static uint8_t chroma(int32_t v)
{
	return (uint8_t)((v + 128 + 32768) >> 8);
}

struct SDKSubpicColor sdk_subpic_argb_to_ycc(uint32_t argb)
{
	int32_t r = (int32_t)((argb >> 16) & 255U);
	int32_t g = (int32_t)((argb >> 8) & 255U);
	int32_t b = (int32_t)(argb & 255U);
	struct SDKSubpicColor c;

	c.y = (uint8_t)(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
	c.cb = chroma(-38 * r - 74 * g + 112 * b);
	c.cr = chroma(112 * r - 94 * g - 18 * b);
	c.a = (uint8_t)(argb >> 24);
	return c;
}

void sdk_subpic_resolve_colors(const struct SDKSubpicColor clut[16],
	                           uint16_t colors, uint16_t contrast,
	                           struct SDKSubpicColor out[4])
{
	unsigned i;

	for (i = 0; i < 4U; i++) {
		out[i] = clut[(colors >> (4U * i)) & 15U];
		out[i].a = sdk_subpic_contrast_alpha(contrast >> (4U * i));
	}
}

void sdk_subpic_resolve_colcon(const struct SDKSubpicColor clut[16],
	                           uint32_t colcon, struct SDKSubpicColor out[4])
{
	sdk_subpic_resolve_colors(clut, (uint16_t)(colcon >> 16),
	                          (uint16_t)colcon, out);
}

void sdk_subpic_index8_palette(const uint8_t *argb_be,
	                           struct SDKSubpicColor out[256])
{
	unsigned i;

	for (i = 0; i < 256U; i++) {
		const uint8_t *w = argb_be + i * 4U;

		out[i] = sdk_subpic_argb_to_ycc(((uint32_t)w[0] << 24) |
		                                ((uint32_t)w[1] << 16) |
		                                ((uint32_t)w[2] << 8) | w[3]);
	}
}

/* ---- units ------------------------------------------------------------ */

static uint32_t be16(const uint8_t *p)
{
	return ((uint32_t)p[0] << 8) | p[1];
}

int sdk_subpic_parse_dvd(const uint8_t *data, uint32_t len,
	                     uint32_t raster_w, uint32_t raster_h,
	                     struct SDKSubpicUnit *unit)
{
	struct SDKSubpicState cur;
	uint32_t size, off;
	int have_area = 0, have_xa = 0, started = 0;

	memset(unit, 0, sizeof(*unit));
	if (len < 6U || raster_w == 0 || raster_h == 0)
		return SDK_SUBPIC_BAD;
	size = be16(data);
	if (size < 6U || size > len)
		return SDK_SUBPIC_BAD;
	off = be16(data + 2);
	if (off < 4U || off + 4U > size)
		return SDK_SUBPIC_BAD;
	unit->format = SDK_SUBPIC_FORMAT_DVD_SPU;
	unit->length = size;
	memset(&cur, 0, sizeof(cur));

	for (;;) {
		uint32_t p = off + 4U, next;
		int end = 0;

		if (unit->n_states >= SDK_SUBPIC_MAX_STATES)
			return SDK_SUBPIC_BAD;
		next = be16(data + off + 2U);
		cur.delay = be16(data + off) * SDK_SUBPIC_DELAY_TICKS;
		while (!end) {
			uint32_t cmd;

			if (p >= size)
				return SDK_SUBPIC_BAD;
			cmd = data[p++];
			switch (cmd) {
			case SPU_FSTA_DSP:
			case SPU_STA_DSP:
				if (!started) {
					started = 1;
					if (cmd == SPU_FSTA_DSP)
						unit->flags |= SDK_SUBPIC_UNIT_FORCED;
				}
				cur.shown = 1;
				break;
			case SPU_STP_DSP:
				cur.shown = 0;
				break;
			case SPU_SET_COLOR:
			case SPU_SET_CONTR:
				if (size - p < 2U)
					return SDK_SUBPIC_BAD;
				if (cmd == SPU_SET_COLOR)
					cur.colors = (uint16_t)be16(data + p);
				else
					cur.contrast = (uint16_t)be16(data + p);
				p += 2U;
				break;
			case SPU_SET_DAREA: {
				uint32_t x1, x2, y1, y2;

				if (size - p < 6U)
					return SDK_SUBPIC_BAD;
				x1 = ((uint32_t)data[p] << 4) | (data[p + 1U] >> 4);
				x2 = ((uint32_t)(data[p + 1U] & 15U) << 8) | data[p + 2U];
				y1 = ((uint32_t)data[p + 3U] << 4) | (data[p + 4U] >> 4);
				y2 = ((uint32_t)(data[p + 4U] & 15U) << 8) | data[p + 5U];
				p += 6U;
				if (x2 < x1 || y2 < y1 || x2 >= raster_w || y2 >= raster_h ||
				    x2 - x1 + 1U > SDK_SUBPIC_DVD_MAX_WIDTH ||
				    y2 - y1 + 1U > SDK_SUBPIC_DVD_MAX_HEIGHT)
					return SDK_SUBPIC_BAD;
				cur.x = (uint16_t)x1;
				cur.y = (uint16_t)y1;
				cur.w = (uint16_t)(x2 - x1 + 1U);
				cur.h = (uint16_t)(y2 - y1 + 1U);
				have_area = 1;
				break;
			}
			case SPU_SET_DSPXA: {
				uint32_t top, bottom;

				if (size - p < 4U)
					return SDK_SUBPIC_BAD;
				top = be16(data + p);
				bottom = be16(data + p + 2U);
				p += 4U;
				if (top < 4U || top >= size || bottom < 4U || bottom >= size)
					return SDK_SUBPIC_BAD;
				cur.top = (uint16_t)top;
				cur.bottom = (uint16_t)bottom;
				have_xa = 1;
				break;
			}
			case SPU_CHG_COLCON: {
				uint32_t n;

				if (size - p < 2U)
					return SDK_SUBPIC_BAD;
				n = be16(data + p);
				if (n < 2U || n > size - p)
					return SDK_SUBPIC_BAD;
				p += n;
				unit->flags |= SDK_SUBPIC_UNIT_COLCON;
				break;
			}
			case SPU_CMD_END:
				end = 1;
				break;
			default:
				return SDK_SUBPIC_BAD;
			}
		}
		if (cur.shown && !(have_area && have_xa))
			return SDK_SUBPIC_BAD;
		unit->states[unit->n_states++] = cur;
		if (next == off)
			break;
		if (next < off || next + 4U > size)
			return SDK_SUBPIC_BAD;
		off = next;
	}
	return SDK_SUBPIC_OK;
}

int sdk_subpic_describe_index8(uint32_t xy, uint32_t wh, uint32_t length,
	                           uint32_t raster_w, uint32_t raster_h,
	                           struct SDKSubpicUnit *unit)
{
	uint32_t x = xy >> 16, y = xy & 0xFFFFU;
	uint32_t w = wh >> 16, h = wh & 0xFFFFU;

	memset(unit, 0, sizeof(*unit));
	if (w == 0 || h == 0 || x + w > raster_w || y + h > raster_h ||
	    (uint64_t)w * h + SDK_SUBPIC_INDEX8_PALETTE_BYTES != length)
		return SDK_SUBPIC_BAD;
	unit->format = SDK_SUBPIC_FORMAT_INDEX8;
	unit->length = length;
	unit->n_states = 1;
	unit->states[0].x = (uint16_t)x;
	unit->states[0].y = (uint16_t)y;
	unit->states[0].w = (uint16_t)w;
	unit->states[0].h = (uint16_t)h;
	unit->states[0].shown = 1;
	return SDK_SUBPIC_OK;
}

/* ---- timelines -------------------------------------------------------- */

int sdk_subpic_clut_add(struct SDKSubpicClutTimeline *t,
	                    const struct SDKSubpicColor clut[16],
	                    uint8_t start_kind, uint64_t start)
{
	struct SDKSubpicClutEntry *e = 0;
	unsigned i;

	if (start_kind == SDK_SUBPIC_START_NEXT) {
		sdk_subpic_clut_drop_pending(t);
		e = &t->pending[0];
	} else {
		for (i = 0; i < SDK_SUBPIC_CLUT_PENDING; i++) {
			if (!t->pending[i].used) {
				e = &t->pending[i];
				break;
			}
		}
		if (!e)
			return SDK_SUBPIC_FULL;
	}
	e->used = 1;
	e->start_kind = start_kind;
	e->start = start & PTS_MASK;
	e->serial = ++t->next_serial;
	memcpy(e->colors, clut, sizeof(e->colors));
	return SDK_SUBPIC_OK;
}

void sdk_subpic_clut_drop_pending(struct SDKSubpicClutTimeline *t)
{
	unsigned i;

	for (i = 0; i < SDK_SUBPIC_CLUT_PENDING; i++)
		t->pending[i].used = 0;
}

static void highlight_drop_pending(struct SDKSubpicHighlightTimeline *t)
{
	unsigned i;

	for (i = 0; i < SDK_SUBPIC_HIGHLIGHT_PENDING; i++)
		t->pending[i].used = 0;
}

int sdk_subpic_highlight_add(struct SDKSubpicHighlightTimeline *t,
	                         const struct SDKSubpicHighlight *h,
	                         uint8_t start_kind, uint64_t start,
	                         uint8_t end_kind, uint64_t end)
{
	struct SDKSubpicHighlightEntry *e = 0;
	unsigned i;

	if (h->x0 > h->x1 || h->y0 > h->y1)
		return SDK_SUBPIC_BAD;
	if (start_kind == SDK_SUBPIC_START_NEXT) {
		highlight_drop_pending(t);
		e = &t->pending[0];
	} else {
		for (i = 0; i < SDK_SUBPIC_HIGHLIGHT_PENDING; i++) {
			if (!t->pending[i].used) {
				e = &t->pending[i];
				break;
			}
		}
		if (!e)
			return SDK_SUBPIC_FULL;
	}
	e->used = 1;
	e->start_kind = start_kind;
	e->end_kind = end_kind;
	e->start = start & PTS_MASK;
	e->end = end & PTS_MASK;
	e->serial = ++t->next_serial;
	e->h = *h;
	return SDK_SUBPIC_OK;
}

void sdk_subpic_highlight_clear(struct SDKSubpicHighlightTimeline *t)
{
	t->active.used = 0;
	highlight_drop_pending(t);
}

/* ---- selection -------------------------------------------------------- */

/* The order of two items: a known start beats an unknown one, later starts
 * beat earlier ones, and arrival breaks ties. */
struct order_key {
	uint8_t known;
	uint64_t pts;
	uint32_t serial;
};

static int key_after(const struct order_key *a, const struct order_key *b)
{
	uint64_t d;

	if (!a->known || !b->known) {
		if (a->known != b->known)
			return a->known;
		return a->serial > b->serial;
	}
	d = (a->pts - b->pts) & PTS_MASK;
	if (d == 0)
		return a->serial > b->serial;
	return d < PTS_HALF;
}

/* Whether an item has started at the picture, and its order key. A NEXT item
 * starts at the picture itself. */
static int item_started(uint8_t kind, uint64_t start, int clock_known,
	                    uint64_t now, uint32_t serial, struct order_key *k)
{
	k->serial = serial;
	if (kind == SDK_SUBPIC_START_UNKNOWN) {
		k->known = 0;
		k->pts = 0;
		return 1;
	}
	if (kind == SDK_SUBPIC_START_NEXT) {
		k->known = clock_known != 0;
		k->pts = now;
		return 1;
	}
	if (!clock_known || !pts_reached(now, start))
		return 0;
	k->known = 1;
	k->pts = start;
	return 1;
}

/* The latest display state of a unit that has begun `elapsed` ticks after
 * its start, or -1. */
static int state_at(const struct SDKSubpicUnit *u, uint64_t elapsed)
{
	unsigned j = u->n_states;

	while (j-- > 0) {
		if (u->states[j].delay <= elapsed)
			return (int)j;
	}
	return -1;
}

static void select_unit(const struct SDKSubpicUnit *units, unsigned n,
	                    int clock_known, uint64_t pts, int forced_only,
	                    struct SDKSubpicSelection *sel)
{
	struct order_key best = { 0, 0, 0 };
	unsigned i;

	if (n > SDK_SUBPIC_MAX_UNITS)
		n = SDK_SUBPIC_MAX_UNITS;
	for (i = 0; i < n; i++) {
		const struct SDKSubpicUnit *u = &units[i];
		struct order_key k;
		int st;

		if (u->serial > sel->unit_limit)
			sel->unit_limit = u->serial;
		if (u->flags & SDK_SUBPIC_UNIT_SUPERSEDED)
			continue;
		if (u->start_kind == SDK_SUBPIC_START_NEXT)
			sel->latch_units[sel->n_latch_units++] = u->serial;
		if (forced_only && u->format == SDK_SUBPIC_FORMAT_DVD_SPU &&
		    !(u->flags & SDK_SUBPIC_UNIT_FORCED))
			continue;
		if (!item_started(u->start_kind, u->start, clock_known, pts,
		                  u->serial, &k))
			continue;
		st = k.known ? state_at(u, (pts - k.pts) & PTS_MASK) : 0;
		if (st < 0 || !u->states[st].shown)
			continue;
		if (sel->has_unit && !key_after(&k, &best))
			continue;
		best = k;
		sel->has_unit = 1;
		sel->unit = (int)i;
		sel->unit_serial = u->serial;
		sel->state = (uint32_t)st;
		sel->unit_start = k.pts;
		sel->unit_start_known = k.known;
	}
}

static void select_clut(const struct SDKSubpicClutTimeline *t, int clock_known,
	                    uint64_t pts, struct SDKSubpicSelection *sel)
{
	struct order_key best = { 0, 0, 0 };
	unsigned i;

	sel->clut = grey_ramp;
	sel->clut_src = SDK_SUBPIC_SRC_NONE;
	sel->clut_limit = t->next_serial;
	if (t->active.used) {
		/* The active entry applies at every picture. Its start only ranks
		 * it against pending entries, and only while the picture is past
		 * it, so an entry sent for a timeline that jumped back wins. */
		best.known = t->active.start_kind == SDK_SUBPIC_START_TIMED &&
		             clock_known && pts_reached(pts, t->active.start);
		best.pts = t->active.start;
		best.serial = t->active.serial;
		sel->clut = t->active.colors;
		sel->clut_src = SDK_SUBPIC_SRC_ACTIVE;
		sel->clut_serial = t->active.serial;
	}
	for (i = 0; i < SDK_SUBPIC_CLUT_PENDING; i++) {
		const struct SDKSubpicClutEntry *e = &t->pending[i];
		struct order_key k;

		if (!e->used)
			continue;
		if (e->start_kind == SDK_SUBPIC_START_NEXT)
			sel->latch_clut[sel->n_latch_clut++] = e->serial;
		if (!item_started(e->start_kind, e->start, clock_known, pts, e->serial, &k))
			continue;
		if (sel->clut_src != SDK_SUBPIC_SRC_NONE && !key_after(&k, &best))
			continue;
		best = k;
		sel->clut = e->colors;
		sel->clut_src = SDK_SUBPIC_SRC_PENDING;
		sel->clut_serial = e->serial;
	}
}

static int highlight_live(const struct SDKSubpicHighlightEntry *e,
	                      int clock_known, uint64_t pts, struct order_key *k)
{
	if (!item_started(e->start_kind, e->start, clock_known, pts, e->serial, k))
		return 0;
	if (e->end_kind == SDK_SUBPIC_END_TIMED && clock_known &&
	    pts_reached(pts, e->end))
		return 0;
	return 1;
}

static void select_highlight(const struct SDKSubpicHighlightTimeline *t,
	                         int clock_known, uint64_t pts,
	                         struct SDKSubpicSelection *sel)
{
	struct order_key best = { 0, 0, 0 };
	unsigned i;

	sel->highlight_limit = t->next_serial;
	for (i = 0; i <= SDK_SUBPIC_HIGHLIGHT_PENDING; i++) {
		const struct SDKSubpicHighlightEntry *e =
		    i == 0 ? &t->active : &t->pending[i - 1U];
		struct order_key k;

		if (!e->used)
			continue;
		if (i != 0 && e->start_kind == SDK_SUBPIC_START_NEXT)
			sel->latch_highlight[sel->n_latch_highlight++] = e->serial;
		if (!highlight_live(e, clock_known, pts, &k))
			continue;
		if (sel->has_highlight && !key_after(&k, &best))
			continue;
		best = k;
		sel->has_highlight = 1;
		sel->highlight = e->h;
		sel->highlight_src = i == 0 ? SDK_SUBPIC_SRC_ACTIVE : SDK_SUBPIC_SRC_PENDING;
		sel->highlight_serial = e->serial;
	}
}

void sdk_subpic_select(const struct SDKSubpicUnit *units, unsigned n_units,
	                   const struct SDKSubpicClutTimeline *clut,
	                   const struct SDKSubpicHighlightTimeline *highlight,
	                   int clock_known, uint64_t pts, int forced_only,
	                   struct SDKSubpicSelection *sel)
{
	memset(sel, 0, sizeof(*sel));
	sel->clock_known = clock_known != 0;
	sel->pts = pts & PTS_MASK;
	sel->unit = -1;
	select_unit(units, n_units, sel->clock_known, sel->pts, forced_only, sel);
	select_clut(clut, sel->clock_known, sel->pts, sel);
	select_highlight(highlight, sel->clock_known, sel->pts, sel);
}

/* A NEXT item takes the picture's PTS as its start, or an unknown start
 * without a clock. */
static void latch(uint8_t *kind, uint64_t *start, int clock_known, uint64_t now)
{
	if (*kind != SDK_SUBPIC_START_NEXT)
		return;
	if (clock_known) {
		*kind = SDK_SUBPIC_START_TIMED;
		*start = now;
	} else {
		*kind = SDK_SUBPIC_START_UNKNOWN;
	}
}

static int pending_started(uint8_t kind, uint64_t start, int clock_known,
	                       uint64_t now)
{
	struct order_key k;

	return kind != SDK_SUBPIC_START_NEXT &&
	       item_started(kind, start, clock_known, now, 0, &k);
}

void sdk_subpic_update(struct SDKSubpicUnit *units, unsigned n_units,
	                   struct SDKSubpicClutTimeline *clut,
	                   struct SDKSubpicHighlightTimeline *highlight,
	                   const struct SDKSubpicSelection *sel)
{
	int known = sel->clock_known;
	uint64_t now = sel->pts;
	unsigned i, j;

	if (n_units > SDK_SUBPIC_MAX_UNITS)
		n_units = SDK_SUBPIC_MAX_UNITS;

	/* latches */
	for (i = 0; i < sel->n_latch_units; i++) {
		for (j = 0; j < n_units; j++) {
			if (units[j].serial == sel->latch_units[i])
				latch(&units[j].start_kind, &units[j].start, known, now);
		}
	}
	for (i = 0; i < sel->n_latch_clut; i++) {
		for (j = 0; j < SDK_SUBPIC_CLUT_PENDING; j++) {
			if (clut->pending[j].used &&
			    clut->pending[j].serial == sel->latch_clut[i])
				latch(&clut->pending[j].start_kind, &clut->pending[j].start,
				      known, now);
		}
	}
	for (i = 0; i < sel->n_latch_highlight; i++) {
		for (j = 0; j < SDK_SUBPIC_HIGHLIGHT_PENDING; j++) {
			if (highlight->pending[j].used &&
			    highlight->pending[j].serial == sel->latch_highlight[i])
				latch(&highlight->pending[j].start_kind,
				      &highlight->pending[j].start, known, now);
		}
	}

	/* units: a picture before a unit's start frees it to show again; the unit
	 * that was selected supersedes the started units that began earlier */
	for (j = 0; j < n_units; j++) {
		if (known && (units[j].flags & SDK_SUBPIC_UNIT_SUPERSEDED) &&
		    units[j].start_kind == SDK_SUBPIC_START_TIMED &&
		    !pts_reached(now, units[j].start))
			units[j].flags &= (uint8_t)~SDK_SUBPIC_UNIT_SUPERSEDED;
	}
	if (sel->has_unit) {
		const struct SDKSubpicUnit *w = 0;
		struct order_key kw;

		for (j = 0; j < n_units; j++) {
			if (units[j].serial == sel->unit_serial)
				w = &units[j];
		}
		if (w && item_started(w->start_kind, w->start, known, now, w->serial, &kw)) {
			for (j = 0; j < n_units; j++) {
				struct order_key k;

				if (&units[j] == w || units[j].serial > sel->unit_limit ||
				    units[j].start_kind == SDK_SUBPIC_START_NEXT)
					continue;
				if (item_started(units[j].start_kind, units[j].start, known,
				                 now, units[j].serial, &k) &&
				    key_after(&kw, &k))
					units[j].flags |= SDK_SUBPIC_UNIT_SUPERSEDED;
			}
		}
	}

	/* CLUT and highlight: the winning pending entry becomes the active one
	 * and the pending entries that have started are finished with */
	if (sel->clut_src == SDK_SUBPIC_SRC_PENDING) {
		for (j = 0; j < SDK_SUBPIC_CLUT_PENDING; j++) {
			if (clut->pending[j].used &&
			    clut->pending[j].serial == sel->clut_serial)
				clut->active = clut->pending[j];
		}
	}
	for (j = 0; j < SDK_SUBPIC_CLUT_PENDING; j++) {
		struct SDKSubpicClutEntry *e = &clut->pending[j];

		if (e->used && e->serial <= sel->clut_limit &&
		    pending_started(e->start_kind, e->start, known, now))
			e->used = 0;
	}
	if (sel->highlight_src == SDK_SUBPIC_SRC_PENDING) {
		for (j = 0; j < SDK_SUBPIC_HIGHLIGHT_PENDING; j++) {
			if (highlight->pending[j].used &&
			    highlight->pending[j].serial == sel->highlight_serial)
				highlight->active = highlight->pending[j];
		}
	}
	for (j = 0; j < SDK_SUBPIC_HIGHLIGHT_PENDING; j++) {
		struct SDKSubpicHighlightEntry *e = &highlight->pending[j];

		if (e->used && e->serial <= sel->highlight_limit &&
		    pending_started(e->start_kind, e->start, known, now))
			e->used = 0;
	}
}

int sdk_subpic_unit_victim(const struct SDKSubpicUnit *units, unsigned n_units,
	                       int clock_known, uint64_t pts)
{
	int best = -1;
	unsigned i;

	pts &= PTS_MASK;
	for (i = 0; i < n_units; i++) {
		const struct SDKSubpicUnit *u = &units[i];
		int dead = (u->flags & SDK_SUBPIC_UNIT_SUPERSEDED) != 0;

		if (!dead && clock_known && u->start_kind == SDK_SUBPIC_START_TIMED &&
		    pts_reached(pts, u->start)) {
			const struct SDKSubpicState *last = &u->states[u->n_states - 1U];

			dead = !last->shown && ((pts - u->start) & PTS_MASK) >= last->delay;
		}
		if (dead && (best < 0 || u->serial < units[best].serial))
			best = (int)i;
	}
	return best;
}

/* ---- decode ----------------------------------------------------------- */

static uint32_t map_stride(uint32_t w)
{
	return (w + 3U) / 4U;
}

uint32_t sdk_subpic_map_bytes(uint32_t w, uint32_t h)
{
	return map_stride(w) * h;
}

/* Nibble reader over [pos, end), both counted in nibbles. */
struct nibreader {
	const uint8_t *d;
	uint32_t pos;
	uint32_t end;
};

static int nib(struct nibreader *r, unsigned *v)
{
	uint8_t byte;

	if (r->pos >= r->end)
		return 0;
	byte = r->d[r->pos >> 1];
	*v = (r->pos & 1U) ? (byte & 15U) : (byte >> 4);
	r->pos++;
	return 1;
}

/* One run code: 1, 2, 3 or 4 nibbles, the value's low two bits the pixel
 * value and the rest the length (0 means to the end of the row). */
static int read_run(struct nibreader *r, unsigned *len, unsigned *col)
{
	unsigned v, n;

	if (!nib(r, &v))
		return 0;
	if (v < 4U) {
		if (!nib(r, &n))
			return 0;
		v = (v << 4) | n;
		if (v < 0x10U) {
			if (!nib(r, &n))
				return 0;
			v = (v << 4) | n;
			if (v < 0x40U) {
				if (!nib(r, &n))
					return 0;
				v = (v << 4) | n;
			}
		}
	}
	*len = v >> 2;
	*col = v & 3U;
	return 1;
}

/* Sets pixels [x, x + n) of a zeroed row to c. */
static void fill_run(uint8_t *row, uint32_t x, uint32_t n, unsigned c)
{
	uint32_t end = x + n;

	while (x < end && (x & 3U)) {
		row[x >> 2] |= (uint8_t)(c << (6U - 2U * (x & 3U)));
		x++;
	}
	while (end - x >= 4U) {
		row[x >> 2] = (uint8_t)(c * 0x55U);
		x += 4U;
	}
	while (x < end) {
		row[x >> 2] |= (uint8_t)(c << (6U - 2U * (x & 3U)));
		x++;
	}
}

static int decode_row(struct nibreader *r, uint8_t *row, uint32_t w,
	                  int zero_present, struct SDKSubpicExtent *e)
{
	uint32_t x = 0, lo = 0, hi = 0;
	int any = 0;

	while (x < w) {
		unsigned len, col;

		if (!read_run(r, &len, &col))
			return 0;
		if (len == 0U)
			len = w - x;
		else if (len > w - x)
			return 0;
		if (col != 0U)
			fill_run(row, x, len, col);
		if (col != 0U || zero_present) {
			if (!any) {
				lo = x;
				any = 1;
			}
			hi = x + len;
		}
		x += len;
	}
	r->pos = (r->pos + 1U) & ~1U; /* rows start on a byte */
	e->x0 = (uint16_t)(any ? lo : 0U);
	e->x1 = (uint16_t)(any ? hi : 0U);
	return 1;
}

/* Decodes `nrows` rows of one field starting at byte `off`. Rows go to
 * first, first + 2, ...; with `dup` each also fills the row below it. */
static int decode_field(const uint8_t *unit, uint32_t len, uint32_t off,
	                    uint32_t nrows, uint32_t first, int dup, uint8_t *bits,
	                    uint32_t stride, struct SDKSubpicExtent *rows, uint32_t w,
	                    uint32_t h, int zero_present)
{
	struct nibreader r;
	uint32_t k;

	r.d = unit;
	r.pos = off * 2U;
	r.end = len * 2U;
	for (k = 0; k < nrows; k++) {
		uint32_t row = first + 2U * k;

		if (!decode_row(&r, bits + (size_t)row * stride, w, zero_present,
		                &rows[row]))
			return 0;
		if (dup && row + 1U < h) {
			memcpy(bits + (size_t)(row + 1U) * stride,
			       bits + (size_t)row * stride, stride);
			rows[row + 1U] = rows[row];
		}
	}
	return 1;
}

int sdk_subpic_decode(const uint8_t *unit, uint32_t len,
	                  const struct SDKSubpicState *st, uint8_t *bits,
	                  struct SDKSubpicExtent *rows,
	                  struct SDKSubpicSurface *out)
{
	uint32_t w = st->w, h = st->h, stride = map_stride(w);
	int zero_present = (st->contrast & 15U) != 0U;
	int ok = w != 0U && h != 0U && st->top < len && st->bottom < len;

	memset(bits, 0, (size_t)stride * h);
	memset(rows, 0, (size_t)h * sizeof(rows[0]));
	if (ok) {
		if (st->top == st->bottom) {
			ok = decode_field(unit, len, st->top, (h + 1U) / 2U, 0, 1, bits,
			                  stride, rows, w, h, zero_present);
		} else {
			ok = decode_field(unit, len, st->top, (h + 1U) / 2U, 0, 0, bits,
			                  stride, rows, w, h, zero_present) &&
			     decode_field(unit, len, st->bottom, h / 2U, 1, 0, bits, stride,
			                  rows, w, h, zero_present);
		}
	}
	out->x = st->x;
	out->y = st->y;
	out->w = st->w;
	out->h = st->h;
	out->format = SDK_SUBPIC_FORMAT_DVD_SPU;
	out->pixels = bits;
	out->rows = rows;
	out->palette = 0;
	out->drawable = (uint8_t)ok;
	if (!ok) {
		memset(bits, 0, (size_t)stride * h);
		memset(rows, 0, (size_t)h * sizeof(rows[0]));
		return SDK_SUBPIC_DATA;
	}
	return SDK_SUBPIC_OK;
}

void sdk_subpic_index8_surface(const struct SDKSubpicState *st,
	                           const uint8_t *pixels,
	                           const struct SDKSubpicColor *palette,
	                           struct SDKSubpicExtent *rows,
	                           struct SDKSubpicSurface *out)
{
	uint32_t x, y, w = st->w;

	for (y = 0; y < st->h; y++) {
		const uint8_t *row = pixels + (size_t)y * w;
		uint32_t lo = 0, hi = 0;
		int any = 0;

		for (x = 0; x < w; x++) {
			if (palette[row[x]].a == 0U)
				continue;
			if (!any) {
				lo = x;
				any = 1;
			}
			hi = x + 1U;
		}
		rows[y].x0 = (uint16_t)lo;
		rows[y].x1 = (uint16_t)hi;
	}
	out->x = st->x;
	out->y = st->y;
	out->w = st->w;
	out->h = st->h;
	out->format = SDK_SUBPIC_FORMAT_INDEX8;
	out->drawable = 1;
	out->pixels = pixels;
	out->rows = rows;
	out->palette = palette;
}

/* ---- scale and blend -------------------------------------------------- */

void sdk_subpic_blend_init(struct SDKSubpicBlend *b,
	                       const struct SDKSubpicSurface *surface,
	                       const struct SDKSubpicState *st,
	                       const struct SDKSubpicColor clut[16],
	                       const struct SDKSubpicHighlight *highlight,
	                       uint32_t raster_w, uint32_t raster_h,
	                       uint32_t target_w, uint32_t target_h)
{
	memset(b, 0, sizeof(*b));
	b->surface = *surface;
	b->raster_w = (uint16_t)raster_w;
	b->raster_h = (uint16_t)raster_h;
	b->target_w = (uint16_t)target_w;
	b->target_h = (uint16_t)target_h;
	if (raster_w == 0U || raster_h == 0U || target_w == 0U || target_h == 0U)
		b->surface.drawable = 0;
	if (surface->format != SDK_SUBPIC_FORMAT_DVD_SPU)
		return;
	sdk_subpic_resolve_colors(clut, st->colors, st->contrast, b->colors);
	if (highlight) {
		b->hl_on = 1;
		b->hl_x0 = highlight->x0;
		b->hl_x1 = highlight->x1;
		b->hl_y0 = highlight->y0;
		b->hl_y1 = highlight->y1;
		sdk_subpic_resolve_colcon(clut, highlight->colcon, b->hl_colors);
	}
}

/* The first target index whose source index (2 t + 1) * rs / (2 ts), rounded
 * down, is at least r; ts when there is none. */
static uint32_t first_target(uint32_t r, uint32_t rs, uint32_t ts)
{
	uint32_t num, t;

	if (r == 0U)
		return 0;
	num = 2U * ts * r;
	if (num <= rs)
		return 0;
	t = (num + rs - 1U) / (2U * rs);
	return t > ts ? ts : t;
}

/* Filtered scaling only changes the result when the sizes differ. When the
 * raster equals the target on both axes, every target pixel covers exactly one
 * raster pixel and the nearest kernels give the same bytes. */
static int use_filter(const struct SDKSubpicBlend *b)
{
	return b->filter && (b->raster_w != b->target_w ||
	                     b->raster_h != b->target_h);
}

int sdk_subpic_blend_rows(const struct SDKSubpicBlend *b, uint32_t *first,
	                      uint32_t *end)
{
	const struct SDKSubpicSurface *s = &b->surface;
	uint32_t f, e;

	if (!s->drawable)
		return 0;
	if (use_filter(b)) {
		/* the target rows whose footprint touches a row of the area */
		f = ((uint32_t)s->y * b->target_h) / b->raster_h;
		e = (((uint32_t)s->y + s->h) * b->target_h + b->raster_h - 1U) /
		    b->raster_h;
		if (e > b->target_h)
			e = b->target_h;
	} else {
		f = first_target(s->y, b->raster_h, b->target_h);
		e = first_target((uint32_t)s->y + s->h, b->raster_h, b->target_h);
	}
	if (f >= e)
		return 0;
	*first = f;
	*end = e;
	return 1;
}

/* Walks the source index of consecutive target indices without a division
 * per step. */
struct xmap {
	uint32_t rx, rem, q, r, den;
};

static void xmap_init(struct xmap *m, uint32_t t, uint32_t rs, uint32_t ts)
{
	uint32_t pos = (2U * t + 1U) * rs;

	m->den = 2U * ts;
	m->rx = pos / m->den;
	m->rem = pos % m->den;
	m->q = (2U * rs) / m->den;
	m->r = (2U * rs) % m->den;
}

static void xmap_next(struct xmap *m)
{
	m->rx += m->q;
	m->rem += m->r;
	if (m->rem >= m->den) {
		m->rem -= m->den;
		m->rx++;
	}
}

/* One target row: where it reads and which target columns it can write. */
struct rowctx {
	const uint8_t *prow;
	int hl_row;
	uint32_t t0, t1;
};

/* The raster columns of raster row ry that can draw, [*lo, *hi) on the
 * raster: the union of the row's extent and the highlight rectangle. Sets
 * the row context's pixel row and highlight state. Returns 0 for a row
 * outside the area or with nothing to draw. */
static int row_span(const struct SDKSubpicBlend *b, uint32_t ry,
	                struct rowctx *rc, uint32_t *lo_out, uint32_t *hi_out)
{
	const struct SDKSubpicSurface *s = &b->surface;
	uint32_t ar, lo, hi, stride;

	if (ry < s->y || ry >= (uint32_t)s->y + s->h)
		return 0;
	ar = ry - s->y;
	lo = s->rows[ar].x0;
	hi = s->rows[ar].x1;
	if (hi <= lo)
		lo = hi = 0;
	rc->hl_row = b->hl_on && ry >= b->hl_y0 && ry <= b->hl_y1;
	if (rc->hl_row) {
		/* the rectangle matters where it overlaps the area */
		uint32_t hx0 = b->hl_x0 > s->x ? (uint32_t)b->hl_x0 - s->x : 0U;
		uint32_t hx1 = (uint32_t)b->hl_x1 + 1U;

		if (hx1 > (uint32_t)s->x + s->w)
			hx1 = (uint32_t)s->x + s->w;
		hx1 = hx1 > s->x ? hx1 - s->x : 0U;
		if (hx1 > hx0) {
			if (hi <= lo) {
				lo = hx0;
				hi = hx1;
			} else {
				if (hx0 < lo)
					lo = hx0;
				if (hx1 > hi)
					hi = hx1;
			}
		}
	}
	if (hi <= lo)
		return 0;
	stride = s->format == SDK_SUBPIC_FORMAT_INDEX8 ? s->w : map_stride(s->w);
	rc->prow = s->pixels + (size_t)ar * stride;
	*lo_out = lo + s->x;
	*hi_out = hi + s->x;
	return 1;
}

static int row_prepare(const struct SDKSubpicBlend *b, uint32_t ty,
	                   struct rowctx *rc)
{
	const struct SDKSubpicSurface *s = &b->surface;
	uint32_t ry, lo, hi;

	if (!s->drawable || ty >= b->target_h)
		return 0;
	ry = ((2U * ty + 1U) * b->raster_h) / (2U * b->target_h);
	if (!row_span(b, ry, rc, &lo, &hi))
		return 0;
	rc->t0 = first_target(lo, b->raster_w, b->target_w);
	rc->t1 = first_target(hi, b->raster_w, b->target_w);
	return rc->t0 < rc->t1;
}

/* The colour at raster column rx of the prepared row. Returns 0 when the
 * pixel is outside the area or transparent. */
static int fetch(const struct SDKSubpicBlend *b, const struct rowctx *rc,
	             uint32_t rx, struct SDKSubpicColor *c)
{
	const struct SDKSubpicSurface *s = &b->surface;
	uint32_t ax;

	if (rx < s->x || rx >= (uint32_t)s->x + s->w)
		return 0;
	ax = rx - s->x;
	if (s->format == SDK_SUBPIC_FORMAT_INDEX8) {
		*c = s->palette[rc->prow[ax]];
	} else {
		unsigned v = (rc->prow[ax >> 2] >> (6U - 2U * (ax & 3U))) & 3U;

		*c = (rc->hl_row && rx >= b->hl_x0 && rx <= b->hl_x1) ?
		     b->hl_colors[v] : b->colors[v];
	}
	return c->a != 0U;
}

static uint8_t mix(unsigned p, unsigned s, unsigned a)
{
	unsigned w = a + 1U;

	return (uint8_t)((p * (256U - w) + s * w + 128U) >> 8);
}

/* ---- filtered scaling ---- */

/* Walks G(b) = floor(256 * b * T / R) over consecutive raster boundaries b
 * without a division per step: the position of boundary b in 1/256 target
 * pixels, for R raster pixels shown at T target pixels. 256 * T = q * R + r,
 * so each step adds q and carries when the remainder reaches R. */
struct gwalk {
	uint32_t g, rem, q, r, den;
};

/* Starts the walk at boundary b. R and T are 16-bit, so b * T stays below 2^32
 * (b is at most R) and 256 * (b * T mod R) below 2^24: the start value
 * (b * T) / R * 256 + ((b * T) % R * 256) / R needs no 64-bit arithmetic.
 * With 256 * T = q * R + r it is b * q + floor(b * r / R). */
static void gwalk_init(struct gwalk *w, uint32_t b, uint32_t t, uint32_t den)
{
	uint32_t q = (256U * t) / den, r = (256U * t) % den;

	w->g = b * q + (b * r) / den;
	w->rem = (b * r) % den;
	w->q = q;
	w->r = r;
	w->den = den;
}

/* The first target pixel whose footprint reaches raster pixel r, and the
 * first after those whose footprint starts before r: the target span that
 * can draw. */
static uint32_t target_start(uint32_t r, uint32_t rs, uint32_t ts)
{
	return (r * ts) / rs;
}

static uint32_t target_end(uint32_t r, uint32_t rs, uint32_t ts)
{
	uint32_t t = (r * ts + rs - 1U) / rs;

	return t > ts ? ts : t;
}

/* Steps a quotient/remainder walk to its next value. */
static void step(struct gwalk *w)
{
	w->g += w->q;
	w->rem += w->r;
	if (w->rem >= w->den) {
		w->rem -= w->den;
		w->g++;
	}
}

/* The raster rows of the area under one target row, with their weights: the
 * overlap of raster row [G(j), G(j + 1)) with the target row
 * [256 ty, 256 (ty + 1)). Rows with no overlap are skipped. */
struct rowiter {
	struct gwalk g; /* at raster row ry */
	uint32_t ry, end, lo_g, hi_g;
};

static void rowiter_init(struct rowiter *it, const struct SDKSubpicBlend *b,
	                     uint32_t ty)
{
	const struct SDKSubpicSurface *s = &b->surface;
	uint32_t ry;

	/* G(floor(ty * R / T)) is at or below 256 ty: no earlier row overlaps */
	ry = target_start(ty, b->target_h, b->raster_h);

	if (ry < s->y)
		ry = s->y;
	gwalk_init(&it->g, ry, b->target_h, b->raster_h);
	it->ry = ry;
	it->end = (uint32_t)s->y + s->h;
	it->lo_g = 256U * ty;
	it->hi_g = it->lo_g + 256U;
}

/* The next raster row under the target row and its weight, or 0 when the
 * footprint is used up. */
static uint32_t rowiter_next(struct rowiter *it, uint32_t *ry)
{
	while (it->ry < it->end && it->g.g < it->hi_g) {
		uint32_t g0 = it->g.g, g1, from, to;

		step(&it->g);
		g1 = it->g.g;
		*ry = it->ry++;
		from = g0 > it->lo_g ? g0 : it->lo_g;
		to = g1 < it->hi_g ? g1 : it->hi_g;
		if (to > from)
			return to - from;
	}
	return 0;
}

/* One filtered target row: its raster rows, the target columns [t0, t1) it can
 * write and the first raster column any of its rows reads. */
struct frow {
	struct rowiter rows; /* at the first row */
	uint32_t t0, t1, lo;
};

static int frow_prepare(const struct SDKSubpicBlend *b, uint32_t ty,
	                    struct frow *fr)
{
	struct rowiter it;
	struct rowctx rc;
	uint32_t ry, lo = 0xFFFFFFFFU, hi = 0;

	if (!b->surface.drawable || ty >= b->target_h)
		return 0;
	rowiter_init(&fr->rows, b, ty);
	it = fr->rows;
	while (rowiter_next(&it, &ry) != 0U) {
		uint32_t l, h;

		if (!row_span(b, ry, &rc, &l, &h))
			continue;
		if (l < lo)
			lo = l;
		if (h > hi)
			hi = h;
	}
	if (hi <= lo)
		return 0;
	fr->lo = lo;
	fr->t0 = target_start(lo, b->raster_w, b->target_w);
	fr->t1 = target_end(hi, b->raster_w, b->target_w);
	return fr->t0 < fr->t1;
}

/* Target columns summed at a time; even, so a YUY2 pair never straddles two
 * chunks. */
#define FILTER_CHUNK 64U

/* Per target column of a chunk: A = sum(wx * wy * W) and the three channel sums
 * C = sum(wx * wy * W * c). The weights wx and wy each add to at most 256 over
 * a footprint and W is at most 256, so A is at most 2^24 and C at most
 * 255 * 2^24, which fit uint32. */
struct facc {
	uint32_t a[FILTER_CHUNK], y[FILTER_CHUNK], cb[FILTER_CHUNK],
	         cr[FILTER_CHUNK];
};

/* Sums the footprints of target columns [c0, c1) of the prepared row. Every
 * raster row of the footprint is walked across the chunk's raster columns,
 * split into per-target-column segments by the boundary function; the walk
 * only reads inside each row's own extent. */
static void filter_chunk(const struct SDKSubpicBlend *b, const struct frow *fr,
	                     uint32_t c0, uint32_t c1, struct facc *acc)
{
	struct rowiter it = fr->rows;
	struct gwalk gx0;
	uint32_t lo_g = 256U * c0, hi_g = 256U * c1;
	uint32_t ix, ry, wy;

	memset(acc, 0, sizeof(*acc));
	/* the first raster column that reaches the chunk */
	ix = (c0 * b->raster_w) / b->target_w;
	if (ix < fr->lo)
		ix = fr->lo;
	gwalk_init(&gx0, ix, b->target_w, b->raster_w);
	while ((wy = rowiter_next(&it, &ry)) != 0U) {
		struct rowctx rc;
		struct gwalk gx = gx0;
		uint32_t l, h, i;

		if (!row_span(b, ry, &rc, &l, &h))
			continue;
		/* a row that starts to the right of the chunk adds nothing */
		if (l * b->target_w >= c1 * b->raster_w)
			continue;
		for (i = ix; i < h; i++) {
			struct SDKSubpicColor c;
			uint32_t g0 = gx.g, g1, pos, stop, wyw;

			if (g0 >= hi_g)
				break;
			step(&gx);
			g1 = gx.g;
			if (i < l || g1 <= g0 || !fetch(b, &rc, i, &c))
				continue;
			pos = g0 > lo_g ? g0 : lo_g;
			stop = g1 < hi_g ? g1 : hi_g;
			wyw = wy * (c.a + 1U);
			while (pos < stop) {
				uint32_t col = pos >> 8, e = (col + 1U) << 8;
				uint32_t m, k = col - c0;

				if (e > stop)
					e = stop;
				m = wyw * (e - pos);
				acc->a[k] += m;
				acc->y[k] += m * c.y;
				acc->cb[k] += m * c.cb;
				acc->cr[k] += m * c.cr;
				pos = e;
			}
		}
	}
}

/* The picture value p blended with the averaged colour: (p * (2^24 - A) + C +
 * 2^23) >> 24. With p at most 255 and C at most 255 * A, the sum is at most
 * 255 * 2^24 + 2^23 = 4,286,578,688, below 2^32, so uint32 arithmetic is
 * exact. */
static uint8_t fmix(uint32_t p, uint32_t a, uint32_t c)
{
	return (uint8_t)((p * (0x1000000U - a) + c + 0x800000U) >> 24);
}

static int filtered_yuy2_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                          uint8_t *row)
{
	struct frow fr;
	struct facc acc;
	uint32_t c0, wrote = 0U;

	if (!frow_prepare(b, ty, &fr))
		return 0;
	for (c0 = fr.t0 & ~1U; c0 < fr.t1; c0 += FILTER_CHUNK) {
		uint32_t c1 = c0 + FILTER_CHUNK, t;

		if (c1 > fr.t1)
			c1 = fr.t1;
		filter_chunk(b, &fr, c0, c1, &acc);
		for (t = c0; t < c1; t += 2U) {
			uint8_t *px = row + 2U * t;
			uint32_t k = t - c0;

			/* chroma and its weight come from the even pixel */
			if (acc.a[k]) {
				px[0] = fmix(px[0], acc.a[k], acc.y[k]);
				px[1] = fmix(px[1], acc.a[k], acc.cb[k]);
				px[3] = fmix(px[3], acc.a[k], acc.cr[k]);
				wrote = 1U;
			}
			if (t + 1U < c1 && acc.a[k + 1U]) {
				px[2] = fmix(px[2], acc.a[k + 1U], acc.y[k + 1U]);
				wrote = 1U;
			}
		}
	}
	return wrote != 0U;
}

static int filtered_ycc_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                         uint8_t *y, uint8_t *cb, uint8_t *cr)
{
	struct frow fr;
	struct facc acc;
	uint32_t c0, wrote = 0U;

	if (!frow_prepare(b, ty, &fr))
		return 0;
	for (c0 = fr.t0; c0 < fr.t1; c0 += FILTER_CHUNK) {
		uint32_t c1 = c0 + FILTER_CHUNK, t;

		if (c1 > fr.t1)
			c1 = fr.t1;
		filter_chunk(b, &fr, c0, c1, &acc);
		for (t = c0; t < c1; t++) {
			uint32_t k = t - c0;

			if (acc.a[k]) {
				y[t] = fmix(y[t], acc.a[k], acc.y[k]);
				cb[t] = fmix(cb[t], acc.a[k], acc.cb[k]);
				cr[t] = fmix(cr[t], acc.a[k], acc.cr[k]);
				wrote = 1U;
			}
		}
	}
	return wrote != 0U;
}

int sdk_subpic_blend_yuy2_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                           uint8_t *row)
{
	struct rowctx rc;
	struct xmap m;
	uint32_t t, wrote = 0U;

	if (use_filter(b))
		return filtered_yuy2_row(b, ty, row);

	if (!row_prepare(b, ty, &rc))
		return 0;
	t = rc.t0 & ~1U;
	xmap_init(&m, t, b->raster_w, b->target_w);
	for (; t < rc.t1; t += 2U) {
		uint8_t *px = row + 2U * t;
		struct SDKSubpicColor ce, co;
		int ve, vo = 0;

		ve = fetch(b, &rc, m.rx, &ce);
		xmap_next(&m);
		if (t + 1U < b->target_w)
			vo = fetch(b, &rc, m.rx, &co);
		xmap_next(&m);
		if (ve) {
			px[0] = mix(px[0], ce.y, ce.a);
			px[1] = mix(px[1], ce.cb, ce.a);
			px[3] = mix(px[3], ce.cr, ce.a);
			wrote = 1U;
		}
		if (vo) {
			px[2] = mix(px[2], co.y, co.a);
			wrote = 1U;
		}
	}
	return wrote != 0U;
}

int sdk_subpic_blend_ycc_row(const struct SDKSubpicBlend *b, uint32_t ty,
	                          uint8_t *y, uint8_t *cb, uint8_t *cr)
{
	struct rowctx rc;
	struct xmap m;
	uint32_t t, wrote = 0U;

	if (use_filter(b))
		return filtered_ycc_row(b, ty, y, cb, cr);

	if (!row_prepare(b, ty, &rc))
		return 0;
	xmap_init(&m, rc.t0, b->raster_w, b->target_w);
	for (t = rc.t0; t < rc.t1; t++) {
		struct SDKSubpicColor c;

		if (fetch(b, &rc, m.rx, &c)) {
			y[t] = mix(y[t], c.y, c.a);
			cb[t] = mix(cb[t], c.cb, c.a);
			cr[t] = mix(cr[t], c.cr, c.a);
			wrote = 1U;
		}
		xmap_next(&m);
	}
	return wrote != 0U;
}
