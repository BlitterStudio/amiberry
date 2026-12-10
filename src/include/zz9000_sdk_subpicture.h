/*
 * Host-fed subpicture layer of a ZZ9000 media session.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AMIBERRY_ZZ9000_SDK_SUBPICTURE_H
#define AMIBERRY_ZZ9000_SDK_SUBPICTURE_H

#include "zz9000_sdk_subpicture_kernels.h"

#include <memory>

namespace zz9000_sdk {

class MediaSubpicture {
public:
	MediaSubpicture() = default;
	MediaSubpicture(const MediaSubpicture &) = delete;
	MediaSubpicture &operator=(const MediaSubpicture &) = delete;

	// The caller resolves the guest handle and validates the byte range.
	uint16_t command(uint32_t command, const uint32_t arg[10], const uint8_t *data,
	                 uint32_t coded_w, uint32_t coded_h);
	void drop_partial();
	bool configured() const;
	bool hold_last() const;

	// UINT64_MAX is unknown PTS. The blend borrows storage from this layer;
	// use it before another prepare or command.
	bool prepare(uint64_t pts, uint32_t target_w, uint32_t target_h, SDKSubpicBlend &blend);
	// Commit after a successful PRESENT/REFRESH, even if no rows were drawn.
	// Return whether a unit was selected; `shown` reports actual drawing.
	bool presented(bool shown, uint32_t blend_us);
	void status(bool held, bool capture_nomem, bool pts_known, uint32_t &flags,
	            uint64_t value[4]) const;

private:
	struct Partial {
		std::unique_ptr<uint8_t[]> bytes;
		SDKSubpicUnit unit{};
		uint32_t received = 0;
		bool replace = false;
	};

	uint16_t config(const uint32_t arg[10], uint32_t coded_w, uint32_t coded_h);
	uint16_t clut(const uint32_t arg[10], const uint8_t *data);
	uint16_t highlight(const uint32_t arg[10]);
	uint16_t unit(const uint32_t arg[10], const uint8_t *data);
	uint16_t unit_first(const uint32_t arg[10], const uint8_t *data);
	uint16_t unit_complete();
	int unit_victim() const;
	void unit_drop(unsigned i);
	void units_drop_all();
	void off();
	uint64_t unit_pool_bytes() const;
	void ensure_map();

	Partial partial_;
	SDKSubpicUnit units_[SDK_SUBPIC_MAX_UNITS]{};
	std::unique_ptr<uint8_t[]> unit_bytes_[SDK_SUBPIC_MAX_UNITS];
	bool unit_shown_[SDK_SUBPIC_MAX_UNITS]{};
	unsigned n_units_ = 0;
	uint32_t next_serial_ = 0;
	SDKSubpicClutTimeline clut_{};
	SDKSubpicHighlightTimeline highlight_{};
	uint32_t raster_w_ = 0, raster_h_ = 0;
	uint32_t config_flags_ = 0;
	uint32_t received_ = 0, shown_ = 0, dropped_ = 0;
	uint64_t clock_ = UINT64_MAX;

	std::unique_ptr<uint8_t[]> map_;
	std::unique_ptr<SDKSubpicExtent[]> rows_;
	uint32_t n_rows_ = 0;
	SDKSubpicSurface surface_{};
	SDKSubpicColor palette_[256];
	uint32_t surface_serial_ = 0, surface_state_ = 0;

	SDKSubpicSelection selection_{};
	bool prepared_ = false, draw_highlight_ = false;
	bool last_shown_ = false, last_highlight_ = false;
	uint64_t shown_pts_ = UINT64_MAX;
	uint32_t blend_us_ = 0;
};

} // namespace zz9000_sdk

#endif
