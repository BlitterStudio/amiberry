#include <cstdint>
#include <iostream>

#include "rtg_present_state.h"

static int failures;

static void expect_true(bool condition, const char *message)
{
	if (!condition) {
		std::cerr << message << '\n';
		failures++;
	}
}

static RtgFrameState frame(std::uint32_t render_generation)
{
	RtgFrameState state;
	state.render_generation = render_generation;
	return state;
}

static RtgCursorOverlayState cursor(int x, int y, std::uint32_t image_generation)
{
	RtgCursorOverlayState state;
	state.active = true;
	state.x = x;
	state.y = y;
	state.width = 16;
	state.height = 16;
	state.image_generation = image_generation;
	return state;
}

static void test_first_frame_presents()
{
	const RtgPresentTracker tracker;
	expect_true(rtg_frame_needs_present(tracker, frame(0)),
		"nothing has been presented yet, so the first frame must present");
}

static void test_unchanged_frame_is_skipped()
{
	RtgPresentTracker tracker;
	rtg_frame_presented(tracker, frame(7));
	expect_true(!rtg_frame_needs_present(tracker, frame(7)),
		"a frame identical to the presented one must be skipped");
}

static void test_changed_surface_presents()
{
	RtgPresentTracker tracker;
	rtg_frame_presented(tracker, frame(7));
	expect_true(rtg_frame_needs_present(tracker, frame(8)),
		"a surface change after the presented frame must present");
}

static void test_change_during_render_presents_again()
{
	// The frame records the generation it rendered, taken before rendering.
	// A change while it renders bumps the generation past that snapshot.
	RtgPresentTracker tracker;
	const RtgFrameState rendered = frame(7);
	rtg_frame_presented(tracker, rendered);
	expect_true(rtg_frame_needs_present(tracker, frame(8)),
		"a change made while the previous frame rendered must present");
}

static void test_mid_render_dirty_rect_is_not_cleared()
{
	// Frame 7 starts rendering. While it renders and presents, another thread
	// appends a dirty rect and bumps the live generation to 8.
	// Presenting frame 7 must not clear the dirty state belonging to 8,
	// otherwise a subsequent rect (generation 9) would leave rect 8 missing.
	RtgPresentTracker tracker;
	const RtgFrameState rendered = frame(7);
	const std::uint32_t live_generation = 8;
	expect_true(!rtg_can_clear_dirty_state(live_generation, rendered),
		"dirty rects added after the render snapshot must not be cleared");
	rtg_frame_presented(tracker, rendered);
	expect_true(rtg_frame_needs_present(tracker, frame(live_generation)),
		"the mid-render dirty rect must trigger another present");

	// When no newer dirty rect arrived during rendering, clearing is safe.
	const RtgFrameState retry = frame(live_generation);
	expect_true(rtg_can_clear_dirty_state(live_generation, retry),
		"dirty rects may be cleared when live generation matches presented");
	rtg_frame_presented(tracker, retry);
	expect_true(!rtg_frame_needs_present(tracker, retry),
		"once presented with no newer generation, the frame must be skipped");
}

static void test_failed_present_is_retried()
{
	RtgPresentTracker tracker;
	rtg_frame_presented(tracker, frame(7));
	// Frame 8 is rendered but the renderer reports that it was not presented,
	// so it is not recorded.
	expect_true(rtg_frame_needs_present(tracker, frame(8)),
		"the frame must need presenting before the failed attempt");
	expect_true(rtg_frame_needs_present(tracker, frame(8)),
		"a frame that failed to present must be presented again");
	rtg_frame_presented(tracker, frame(8));
	expect_true(!rtg_frame_needs_present(tracker, frame(8)),
		"once presented, the frame must be skipped");
}

static void test_generation_wraparound_presents()
{
	RtgPresentTracker tracker;
	rtg_frame_presented(tracker, frame(0xffffffffu));
	expect_true(rtg_frame_needs_present(tracker, frame(0)),
		"a generation that wrapped around must still compare as changed");
}

static void test_active_overlay_always_presents()
{
	RtgPresentTracker tracker;
	RtgFrameState state = frame(3);
	state.overlay_active = true;
	rtg_frame_presented(tracker, state);
	expect_true(rtg_frame_needs_present(tracker, state),
		"an active overlay must present every frame");
}

static void test_overlay_turning_off_presents_once()
{
	RtgPresentTracker tracker;
	RtgFrameState with_overlay = frame(3);
	with_overlay.overlay_active = true;
	rtg_frame_presented(tracker, with_overlay);

	const RtgFrameState without_overlay = frame(3);
	expect_true(rtg_frame_needs_present(tracker, without_overlay),
		"the frame after an overlay turns off must present to remove it");
	expect_true(rtg_frame_needs_present(tracker, without_overlay),
		"the removal must be retried until it is presented");
	rtg_frame_presented(tracker, without_overlay);
	expect_true(!rtg_frame_needs_present(tracker, without_overlay),
		"once the overlay removal is presented, frames must be skipped");
}

static void test_cursor_changes_present()
{
	RtgPresentTracker tracker;
	RtgFrameState state = frame(1);
	state.cursor = cursor(10, 20, 4);
	rtg_frame_presented(tracker, state);
	expect_true(!rtg_frame_needs_present(tracker, state),
		"an unchanged cursor must not present");

	RtgFrameState moved = state;
	moved.cursor.x = 11;
	expect_true(rtg_frame_needs_present(tracker, moved),
		"a moved cursor must present");

	RtgFrameState resized = state;
	resized.cursor.height = 32;
	expect_true(rtg_frame_needs_present(tracker, resized),
		"a resized cursor must present");

	RtgFrameState new_image = state;
	new_image.cursor.image_generation = 5;
	expect_true(rtg_frame_needs_present(tracker, new_image),
		"a new cursor image at the same place and size must present");

	RtgFrameState hidden = state;
	hidden.cursor.active = false;
	expect_true(rtg_frame_needs_present(tracker, hidden),
		"hiding the cursor must present");
}

static void test_cursor_image_change_survives_failed_present()
{
	RtgPresentTracker tracker;
	RtgFrameState state = frame(1);
	state.cursor = cursor(10, 20, 4);
	rtg_frame_presented(tracker, state);

	// The renderer uploads the new image while rendering, then fails to
	// present. The image generation keeps the change visible to the tracker.
	RtgFrameState new_image = state;
	new_image.cursor.image_generation = 5;
	expect_true(rtg_frame_needs_present(tracker, new_image),
		"a cursor image change must be retried after a failed present");
}

static void test_inactive_cursor_ignores_stale_geometry()
{
	RtgPresentTracker tracker;
	RtgFrameState state = frame(1);
	state.cursor = cursor(10, 20, 4);
	state.cursor.active = false;
	rtg_frame_presented(tracker, state);

	RtgFrameState other = state;
	other.cursor.x = 50;
	other.cursor.image_generation = 9;
	expect_true(!rtg_frame_needs_present(tracker, other),
		"an inactive cursor is not drawn, so its geometry must not present");
}

static void test_tracker_reset_presents_same_generation()
{
	RtgPresentTracker tracker;
	const RtgFrameState state = frame(7);
	rtg_frame_presented(tracker, state);
	expect_true(!rtg_frame_needs_present(tracker, state),
		"an unchanged frame before reset must be skipped");

	rtg_present_tracker_reset(tracker);
	expect_true(rtg_frame_needs_present(tracker, state),
		"a reset tracker must present even when the generation is unchanged");
	rtg_frame_presented(tracker, state);
	expect_true(!rtg_frame_needs_present(tracker, state),
		"once presented after reset, unchanged frames must be skipped again");
}

int main()
{
	test_first_frame_presents();
	test_unchanged_frame_is_skipped();
	test_changed_surface_presents();
	test_change_during_render_presents_again();
	test_mid_render_dirty_rect_is_not_cleared();
	test_failed_present_is_retried();
	test_generation_wraparound_presents();
	test_active_overlay_always_presents();
	test_overlay_turning_off_presents_once();
	test_cursor_changes_present();
	test_cursor_image_change_survives_failed_present();
	test_inactive_cursor_ignores_stale_geometry();
	test_tracker_reset_presents_same_generation();
	return failures == 0 ? 0 : 1;
}
