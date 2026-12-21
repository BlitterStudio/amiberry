#pragma once

#include <cstdint>

struct RtgCursorOverlayState {
	bool active = false;
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	std::uint32_t image_generation = 0;
};

struct RtgFrameState {
	std::uint32_t render_generation = 0;
	bool overlay_active = false;
	RtgCursorOverlayState cursor{};
};

struct RtgPresentTracker {
	bool valid = false;
	RtgFrameState last{};
};

static inline bool rtg_frame_needs_present(const RtgPresentTracker& tracker, const RtgFrameState& current)
{
	if (!tracker.valid)
		return true;
	if (current.overlay_active || tracker.last.overlay_active)
		return true;
	if (current.render_generation != tracker.last.render_generation)
		return true;
	if (current.cursor.active != tracker.last.cursor.active)
		return true;
	if (current.cursor.active) {
		if (current.cursor.x != tracker.last.cursor.x
			|| current.cursor.y != tracker.last.cursor.y
			|| current.cursor.width != tracker.last.cursor.width
			|| current.cursor.height != tracker.last.cursor.height
			|| current.cursor.image_generation != tracker.last.cursor.image_generation) {
			return true;
		}
	}
	return false;
}

static inline bool rtg_can_clear_dirty_state(std::uint32_t live_render_generation,
	const RtgFrameState& presented)
{
	return live_render_generation == presented.render_generation;
}

static inline void rtg_frame_presented(RtgPresentTracker& tracker, const RtgFrameState& presented)
{
	tracker.last = presented;
	tracker.valid = true;
}

static inline void rtg_present_tracker_reset(RtgPresentTracker& tracker)
{
	tracker = {};
}
