/*
 * Subpicture layer commands and state, adapted from the synchronous parts
 * of BlitterStudio/zz9000-firmware v3.0.0-rc1 (be41f8ff515859d12693c902cd5c1d648565a7bf),
 * ZZ9000_proto.sdk/ZZ9000OS/src/sdk_media_layer.c and sdk_mailbox.h.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "zz9000_sdk_subpicture.h"
#include "zz9000_sdk_internal.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <utility>

namespace zz9000_sdk {
namespace {

enum : uint32_t {
	cmd_config = 1,
	cmd_clut = 2,
	cmd_highlight = 3,
	cmd_unit = 4,
	cmd_clear = 5,

	source_off = 0,
	source_stream = 1,
	source_host = 2,
	flag_forced_only = 1u << 0,
	flag_hold_last = 1u << 1,
	flag_filter = 1u << 2,
	flag_highlight_off = 1u << 0,
	flag_unit_replace = 1u << 0,
};

constexpr uint32_t status_configured = 1u << 0;
constexpr uint32_t status_showing = 1u << 1;
constexpr uint32_t status_highlight = 1u << 2;
constexpr uint32_t status_held_copy = 1u << 3;
constexpr uint32_t status_nomem = 1u << 5;
constexpr uint32_t status_pts_unknown = 1u << 6;
constexpr uint32_t status_supported = 0x70302;

constexpr uint32_t fragment_max = 65536;
constexpr uint32_t map_bytes = ((SDK_SUBPIC_DVD_MAX_WIDTH + 3) / 4) * SDK_SUBPIC_DVD_MAX_HEIGHT;
// The card's media pool caps the space available to even one layer. Keep
// that ceiling and page accounting here so large fragmented INDEX8 units
// can't reserve gigabytes of host memory based on the raster word alone.
constexpr uint32_t media_pool_limit = 128u << 20;
constexpr uint64_t pool_page = 65536;

uint64_t pool_bytes(uint64_t bytes)
{
	return (bytes + pool_page - 1) & ~(pool_page - 1);
}

bool words_zero(const uint32_t arg[10], unsigned first)
{
	return std::all_of(arg + first, arg + 10, [](uint32_t word) { return word == 0; });
}

} // namespace

uint16_t MediaSubpicture::command(uint32_t command, const uint32_t arg[10],
                                 const uint8_t *data, uint32_t coded_w, uint32_t coded_h)
{
	prepared_ = false;
	switch (command) {
	case cmd_config:
		return config(arg, coded_w, coded_h);
	case cmd_clut:
		return clut(arg, data);
	case cmd_highlight:
		return highlight(arg);
	case cmd_unit:
		return unit(arg, data);
	case cmd_clear:
		if (!configured() || !words_zero(arg, 0))
			return bad_request;
		drop_partial();
		units_drop_all();
		sdk_subpic_clut_drop_pending(&clut_);
		sdk_subpic_highlight_clear(&highlight_);
		return ok;
	default:
		return bad_request;
	}
}

bool MediaSubpicture::configured() const
{
	return raster_w_ != 0;
}

bool MediaSubpicture::hold_last() const
{
	return (config_flags_ & flag_hold_last) != 0;
}

uint16_t MediaSubpicture::config(const uint32_t arg[10], uint32_t coded_w, uint32_t coded_h)
{
	const uint32_t source = arg[0], flags = arg[2];
	uint32_t w = arg[3] >> 16, h = arg[3] & 0xffff;
	if (!words_zero(arg, 4) || source > source_host ||
	    (flags & ~(flag_forced_only | flag_hold_last | flag_filter)) || (w == 0) != (h == 0))
		return bad_request;
	if (source == source_stream)
		return unsupported;
	if (source == source_off) {
		off();
		return ok;
	}
	if (w == 0) {
		w = coded_w;
		h = coded_h;
	}
	if (!w || !h || w > 0xffff || h > 0xffff)
		return bad_request;
	if (raster_w_ != w || raster_h_ != h) {
		drop_partial();
		units_drop_all();
	}
	raster_w_ = w;
	raster_h_ = h;
	config_flags_ = flags;
	ensure_map();
	return ok;
}

void MediaSubpicture::off()
{
	drop_partial();
	units_drop_all();
	map_.reset();
	rows_.reset();
	n_rows_ = 0;
	surface_serial_ = 0;
	clut_ = {};
	highlight_ = {};
	raster_w_ = raster_h_ = config_flags_ = 0;
	received_ = shown_ = dropped_ = 0;
	clock_ = shown_pts_ = UINT64_MAX;
	last_shown_ = last_highlight_ = false;
	blend_us_ = 0;
}

uint16_t MediaSubpicture::clut(const uint32_t arg[10], const uint8_t *data)
{
	uint8_t kind;
	uint64_t pts;
	if (!configured() || !words_zero(arg, 4) || (arg[1] & 3) ||
	    sdk_subpic_pts_from_words(arg[2], arg[3], &kind, &pts) != SDK_SUBPIC_OK)
		return bad_request;
	SDKSubpicColor colors[16];
	sdk_subpic_clut_from_bytes(data, colors);
	return sdk_subpic_clut_add(&clut_, colors, kind, pts) == SDK_SUBPIC_OK ? ok : busy;
}

uint16_t MediaSubpicture::highlight(const uint32_t arg[10])
{
	if (!configured() || !words_zero(arg, 8) || (arg[7] & ~flag_highlight_off))
		return bad_request;
	if (arg[7] & flag_highlight_off) {
		sdk_subpic_highlight_clear(&highlight_);
		return ok;
	}
	uint8_t start_kind, end_kind;
	uint64_t start, end;
	if (sdk_subpic_pts_from_words(arg[3], arg[4], &start_kind, &start) != SDK_SUBPIC_OK ||
	    sdk_subpic_pts_from_words(arg[5], arg[6], &end_kind, &end) != SDK_SUBPIC_OK)
		return bad_request;
	const SDKSubpicHighlight h{
		static_cast<uint16_t>(arg[0] >> 16), static_cast<uint16_t>(arg[0]),
		static_cast<uint16_t>(arg[1] >> 16), static_cast<uint16_t>(arg[1]), arg[2],
	};
	const int result = sdk_subpic_highlight_add(&highlight_, &h, start_kind, start,
		end_kind == SDK_SUBPIC_START_NEXT ? SDK_SUBPIC_END_NEVER : SDK_SUBPIC_END_TIMED, end);
	return result == SDK_SUBPIC_OK ? ok : result == SDK_SUBPIC_BAD ? bad_request : busy;
}

void MediaSubpicture::drop_partial()
{
	partial_.bytes.reset();
}

int MediaSubpicture::unit_victim() const
{
	return sdk_subpic_unit_victim(units_, n_units_, clock_ != UINT64_MAX, clock_);
}

void MediaSubpicture::unit_drop(unsigned i)
{
	if (!unit_shown_[i] && !(units_[i].flags & SDK_SUBPIC_UNIT_COLCON))
		++dropped_;
	if (surface_serial_ == units_[i].serial)
		surface_serial_ = 0;
	for (; i + 1 < n_units_; ++i) {
		units_[i] = units_[i + 1];
		unit_bytes_[i] = std::move(unit_bytes_[i + 1]);
		unit_shown_[i] = unit_shown_[i + 1];
	}
	unit_bytes_[--n_units_].reset();
}

void MediaSubpicture::units_drop_all()
{
	while (n_units_)
		unit_drop(n_units_ - 1);
}

uint64_t MediaSubpicture::unit_pool_bytes() const
{
	uint64_t bytes = partial_.bytes ? pool_bytes(partial_.unit.length) : 0;
	for (unsigned i = 0; i < n_units_; ++i)
		bytes += pool_bytes(units_[i].length);
	return bytes;
}

void MediaSubpicture::ensure_map()
{
	const uint32_t rows = std::max(raster_h_, SDK_SUBPIC_DVD_MAX_HEIGHT);
	if (rows_ && n_rows_ == rows)
		return;
	rows_.reset();
	map_.reset();
	n_rows_ = 0;
	surface_serial_ = 0;
	if (unit_pool_bytes() + pool_bytes(map_bytes + rows * sizeof(SDKSubpicExtent)) > media_pool_limit)
		return;
	rows_.reset(new (std::nothrow) SDKSubpicExtent[rows]);
	if (rows_)
		map_.reset(new (std::nothrow) uint8_t[map_bytes]);
	if (!map_)
		rows_.reset();
	else
		n_rows_ = rows;
}

uint16_t MediaSubpicture::unit_first(const uint32_t arg[10], const uint8_t *data)
{
	const uint32_t length = arg[2], format = arg[3];
	uint8_t start_kind;
	uint64_t start;
	if ((arg[9] & ~flag_unit_replace) || !length || length > fragment_max ||
	    sdk_subpic_pts_from_words(arg[4], arg[5], &start_kind, &start) != SDK_SUBPIC_OK)
		return bad_request;
	auto &u = partial_.unit;
	if (format == SDK_SUBPIC_FORMAT_DVD_SPU) {
		if (arg[6] || arg[7] || length < 2)
			return bad_request;
		u.format = SDK_SUBPIC_FORMAT_DVD_SPU;
		u.length = be16(data);
		if (u.length < 6)
			return bad_request;
	} else if (format == SDK_SUBPIC_FORMAT_INDEX8) {
		const uint32_t w = arg[7] >> 16, h = arg[7] & 0xffff;
		const uint32_t total = w * h + SDK_SUBPIC_INDEX8_PALETTE_BYTES;
		if (sdk_subpic_describe_index8(arg[6], arg[7], total, raster_w_, raster_h_, &u) != SDK_SUBPIC_OK)
			return bad_request;
	} else {
		return bad_request;
	}
	if (length > u.length)
		return bad_request;
	partial_.replace = (arg[9] & flag_unit_replace) != 0;
	if (!partial_.replace && n_units_ == SDK_SUBPIC_MAX_UNITS && unit_victim() < 0)
		return busy;
	ensure_map();
	const uint64_t map_space = rows_ ? pool_bytes(map_bytes + n_rows_ * sizeof(SDKSubpicExtent)) : 0;
	if (unit_pool_bytes() + map_space + pool_bytes(u.length) > media_pool_limit)
		return no_memory;
	partial_.bytes.reset(new (std::nothrow) uint8_t[u.length]);
	if (!partial_.bytes)
		return no_memory;
	u.start_kind = start_kind;
	u.start = start;
	std::memcpy(partial_.bytes.get(), data, length);
	partial_.received = length;
	return length == u.length ? unit_complete() : ok;
}

uint16_t MediaSubpicture::unit(const uint32_t arg[10], const uint8_t *data)
{
	if (!configured())
		return bad_request;
	if (!arg[8]) {
		// Offset zero abandons an unfinished unit, even if the new one is invalid.
		drop_partial();
		return unit_first(arg, data);
	}
	const uint32_t length = arg[2];
	if (!partial_.bytes || arg[8] != partial_.received || !length || length > fragment_max ||
	    length > partial_.unit.length - partial_.received) {
		drop_partial();
		return bad_request;
	}
	std::memcpy(partial_.bytes.get() + partial_.received, data, length);
	partial_.received += length;
	return partial_.received == partial_.unit.length ? unit_complete() : ok;
}

uint16_t MediaSubpicture::unit_complete()
{
	auto &u = partial_.unit;
	if (u.format == SDK_SUBPIC_FORMAT_DVD_SPU) {
		const uint8_t kind = u.start_kind;
		const uint64_t start = u.start;
		if (sdk_subpic_parse_dvd(partial_.bytes.get(), u.length, raster_w_, raster_h_, &u) != SDK_SUBPIC_OK) {
			drop_partial();
			return bad_request;
		}
		u.start_kind = kind;
		u.start = start;
	}
	if (partial_.replace) {
		units_drop_all();
	} else if (n_units_ == SDK_SUBPIC_MAX_UNITS) {
		// The clock may have moved since the first fragment found a victim.
		const int victim = unit_victim();
		if (victim < 0) {
			drop_partial();
			return busy;
		}
		unit_drop(static_cast<unsigned>(victim));
	}
	if (++next_serial_ == 0)
		++next_serial_;
	u.serial = next_serial_;
	units_[n_units_] = u;
	unit_bytes_[n_units_] = std::move(partial_.bytes);
	unit_shown_[n_units_++] = false;
	++received_;
	if (u.flags & SDK_SUBPIC_UNIT_COLCON)
		++dropped_;
	return ok;
}

bool MediaSubpicture::prepare(uint64_t pts, uint32_t target_w, uint32_t target_h, SDKSubpicBlend &blend)
{
	blend.surface.drawable = 0;
	if (!configured())
		return false;
	prepared_ = true;
	draw_highlight_ = false;
	const bool known = pts != UINT64_MAX;
	sdk_subpic_select(units_, n_units_, &clut_, &highlight_, known, known ? pts : 0,
	                  (config_flags_ & flag_forced_only) != 0, &selection_);
	ensure_map();
	if (!rows_ || !selection_.has_unit)
		return false;

	const unsigned i = selection_.unit;
	const auto &u = units_[i];
	const auto &state = u.states[selection_.state];
	const bool dvd = u.format == SDK_SUBPIC_FORMAT_DVD_SPU;
	if (surface_serial_ != u.serial || surface_state_ != selection_.state) {
		const uint8_t *bytes = unit_bytes_[i].get();
		if (dvd) {
			sdk_subpic_decode(bytes, u.length, &state, map_.get(), rows_.get(), &surface_);
		} else {
			sdk_subpic_index8_palette(bytes + u.length - SDK_SUBPIC_INDEX8_PALETTE_BYTES, palette_);
			sdk_subpic_index8_surface(&state, bytes, palette_, rows_.get(), &surface_);
		}
		surface_serial_ = u.serial;
		surface_state_ = selection_.state;
	}
	draw_highlight_ = dvd && selection_.has_highlight;
	sdk_subpic_blend_init(&blend, &surface_, &state, selection_.clut,
	                     draw_highlight_ ? &selection_.highlight : nullptr,
	                     raster_w_, raster_h_, target_w, target_h);
	blend.filter = (config_flags_ & flag_filter) != 0;
	return blend.surface.drawable != 0;
}

bool MediaSubpicture::presented(bool shown, uint32_t blend_us)
{
	if (!prepared_)
		return false;
	prepared_ = false;
	sdk_subpic_update(units_, n_units_, &clut_, &highlight_, &selection_);
	clock_ = selection_.clock_known ? selection_.pts : UINT64_MAX;
	const bool selected = rows_ && selection_.has_unit;
	last_shown_ = shown && selected;
	last_highlight_ = last_shown_ && draw_highlight_;
	shown_pts_ = last_shown_ && selection_.unit_start_known ? selection_.unit_start : UINT64_MAX;
	blend_us_ = blend_us;
	if (selected && !unit_shown_[selection_.unit]) {
		unit_shown_[selection_.unit] = true;
		++shown_;
	}
	return selected;
}

void MediaSubpicture::status(bool held, bool capture_nomem, bool pts_known, uint32_t &flags,
                            uint64_t value[4]) const
{
	if (!configured()) {
		flags = 0;
		std::fill_n(value, 4, 0);
		return;
	}
	flags = status_configured |
	        (last_shown_ ? status_showing : 0) |
	        (last_highlight_ ? status_highlight : 0) |
	        (held ? status_held_copy : 0) |
	        (!rows_ || capture_nomem ? status_nomem : 0) |
	        (!pts_known ? status_pts_unknown : 0);
	value[0] = (static_cast<uint64_t>(received_) << 32) | shown_;
	value[1] = shown_pts_;
	value[2] = (static_cast<uint64_t>(blend_us_) << 32) | dropped_;
	value[3] = status_supported;
}

} // namespace zz9000_sdk
