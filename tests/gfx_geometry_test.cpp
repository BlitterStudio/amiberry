#include <climits>
#include <iostream>

#include "amiberry_gfx_geometry.h"

static int failures;

static void expect_int_eq(const int actual, const int expected, const char* message)
{
	if (actual != expected) {
		std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
		failures++;
	}
}

static void expect_float_near(const float actual, const float expected, const float tolerance, const char* message)
{
	if (actual < expected - tolerance || actual > expected + tolerance) {
		std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
		failures++;
	}
}

static void test_ntsc_integer_scaling_without_aspect_uses_crop_geometry()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_auto_crop_presentation_dimensions(640, 400, true, false, width, height);

	expect_int_eq(width, 640,
		"uncorrected NTSC integer scaling must keep the normalized crop width");
	expect_int_eq(height, 400,
		"uncorrected NTSC integer scaling must not apply 6:5 vertical correction");
	expect_int_eq(amiberry_gfx_native_integer_scale(1440, 1136, width, height), 2,
		"uncorrected NTSC crop must scale uniformly to the largest whole-number fit");
}

static void test_ntsc_aspect_correction_applies_only_when_requested()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_auto_crop_presentation_dimensions(640, 400, true, true, width, height);
	expect_int_eq(width, 640, "corrected NTSC crop width must stay normalized");
	expect_int_eq(height, 480, "corrected NTSC crop height must apply 6:5 correction");

	amiberry_gfx_auto_crop_presentation_dimensions(640, 400, false, true, width, height);
	expect_int_eq(width, 640, "corrected PAL crop width must stay normalized");
	expect_int_eq(height, 400, "corrected PAL crop must not apply the NTSC 6:5 correction");
}

// Turning aspect correction off keeps the crop's own pixel aspect. It must not
// stretch the crop to the output: filling the window is the Stretch scaling
// method's job, and having both do it made the checkbox mean two things.
static void test_uncorrected_crop_keeps_its_own_aspect()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_auto_crop_presentation_dimensions(640, 400, true, false, width, height);
	expect_int_eq(width, 640, "uncorrected non-integer scaling must not stretch to the output width");
	expect_int_eq(height, 400, "uncorrected non-integer scaling must not stretch to the output height");
}

static void test_integer_scaling_never_fractionally_downscales()
{
	expect_int_eq(amiberry_gfx_native_integer_scale(600, 350, 640, 400), 1,
		"integer scaling must retain a 1x source when the render area is smaller");
}

static void test_exclusive_fullscreen_compensates_for_display_mode_stretch()
{
	expect_float_near(amiberry_gfx_fullscreen_framebuffer_aspect(
		4.0f / 3.0f, 800, 600, 1920, 1080), 1.0f, 0.0001f,
		"4:3 content in a stretched 800x600 mode must use a square framebuffer viewport");

	expect_float_near(amiberry_gfx_fullscreen_framebuffer_aspect(
		4.0f / 3.0f, 1280, 720, 1920, 1080), 4.0f / 3.0f, 0.0001f,
		"a fullscreen mode matching the desktop aspect must not change the content aspect");

	expect_float_near(amiberry_gfx_fullscreen_framebuffer_aspect(
		1.25f, 800, 600, 1920, 1080), 0.9375f, 0.0001f,
		"cropped content aspect must receive the same fullscreen stretch compensation");

	expect_float_near(amiberry_gfx_fullscreen_framebuffer_aspect(
		4.0f / 3.0f, 0, 600, 1920, 1080), 4.0f / 3.0f, 0.0001f,
		"invalid fullscreen dimensions must leave the requested aspect unchanged");
}

static void test_corrected_integer_scaling_stays_within_fullscreen_mode()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_correct_aspect_integer_dimensions(
		5120, 1440, 640, 480, 4.0f / 3.0f, width, height);
	expect_int_eq(width, 1920,
		"normalized 640x480 hires crop must retain its full 4:3 integer width");
	expect_int_eq(height, 1440,
		"normalized 640x480 hires crop must fill a 1440-line integer target");

	amiberry_gfx_correct_aspect_integer_dimensions(
		800, 600, 640, 640, 1.0f, width, height);
	expect_int_eq(width, 600,
		"compensated 640-wide content must fit within an 800x600 fullscreen mode");
	expect_int_eq(height, 600,
		"compensated 640-tall presentation must not be clipped by a 600-line mode");

	amiberry_gfx_correct_aspect_integer_dimensions(
		800, 600, 720, 720, 1.0f, width, height);
	expect_int_eq(width, 600,
		"compensated 720-wide content must use the bounded aspect fit");
	expect_int_eq(height, 600,
		"compensated 720-tall presentation must use the bounded aspect fit");

	amiberry_gfx_correct_aspect_integer_dimensions(
		800, 600, 640, 480, 1.0f, width, height);
	expect_int_eq(width, 600,
		"a compensated target narrower than 1x must retain the bounded width");
	expect_int_eq(height, 600,
		"a compensated target narrower than 1x must retain the target aspect");

	amiberry_gfx_correct_aspect_integer_dimensions(
		3840, 2160, 320, 270, 4.0f / 3.0f, width, height);
	expect_int_eq(width, 2880,
		"integer scaling must retain the closest bounded horizontal scale");
	expect_int_eq(height, 2160,
		"integer scaling must retain the largest bounded vertical scale");
}

static void test_native_content_grid_ignores_configured_pixel_repetition()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_native_content_dimensions(
		640, 512, 1, 1, 0, 0, width, height);
	expect_int_eq(width, 320,
		"low-res content must use its 320-pixel grid inside a hires surface");
	expect_int_eq(height, 256,
		"non-interlaced content must use its 256-line grid inside a doubled surface");

	amiberry_gfx_native_content_dimensions(
		641, 513, 1, 1, 0, 0, width, height);
	expect_int_eq(width, 321,
		"odd crop widths must round up so edge content remains represented");
	expect_int_eq(height, 257,
		"odd crop heights must round up so edge content remains represented");

	amiberry_gfx_native_content_dimensions(
		640, 512, 1, 1, 1, 0, width, height);
	expect_int_eq(width, 640,
		"hires content must retain its horizontal source grid");
	expect_int_eq(height, 256,
		"non-interlaced hires content must still remove configured line doubling");
}

static void test_crop_rect_maps_across_autoswitch_resolutions()
{
	const AmiberryGfxRect hires_crop{ 76, 34, 640, 414 };
	const AmiberryGfxRect lores_crop = amiberry_gfx_scale_crop_rect(
		hires_crop, 1, 1, 0, 0);
	expect_int_eq(lores_crop.x, 38,
		"Autoswitch should map the crop's left edge to the lower-resolution surface");
	expect_int_eq(lores_crop.y, 17,
		"Autoswitch should map the crop's top edge to the lower-resolution surface");
	expect_int_eq(lores_crop.w, 320,
		"Autoswitch should retain the crop width in native content units");
	expect_int_eq(lores_crop.h, 207,
		"Autoswitch should retain the crop height in native content units");

	const AmiberryGfxRect restored = amiberry_gfx_scale_crop_rect(
		lores_crop, 0, 0, 1, 1);
	expect_int_eq(restored.x, hires_crop.x,
		"Mapping an aligned crop back to hires should restore its left edge");
	expect_int_eq(restored.y, hires_crop.y,
		"Mapping an aligned crop back to doubled lines should restore its top edge");
	expect_int_eq(restored.w, hires_crop.w,
		"Mapping an aligned crop back to hires should restore its width");
	expect_int_eq(restored.h, hires_crop.h,
		"Mapping an aligned crop back to doubled lines should restore its height");

	const AmiberryGfxRect odd_crop{ 73, 48, 643, 400 };
	const AmiberryGfxRect odd_lores = amiberry_gfx_scale_crop_rect(
		odd_crop, 1, 1, 0, 0);
	expect_int_eq(odd_lores.x, 36,
		"Downscaling should floor an odd crop origin");
	expect_int_eq(odd_lores.w, 322,
		"Downscaling should round up the far edge so no content is lost");
}

static void test_provisional_crop_preserves_last_real_geometry()
{
	expect_int_eq(amiberry_gfx_should_use_cached_crop(true, true, true), true,
		"A no-bitplane fallback must retain the last real crop during autoswitch");
	expect_int_eq(amiberry_gfx_should_use_cached_crop(false, false, true), true,
		"An invalid crop must retain the last real geometry");
	expect_int_eq(amiberry_gfx_should_use_cached_crop(true, false, true), false,
		"A real current crop must replace the cache");
	expect_int_eq(amiberry_gfx_should_use_cached_crop(true, true, false), false,
		"Startup without a real crop must keep using the provisional fallback");

	const AmiberryGfxRect cached_hires_crop{76, 17, 640, 200};
	const AmiberryGfxRect retained_lores_crop = amiberry_gfx_scale_crop_rect(
		cached_hires_crop, 1, 0, 0, 0);
	expect_int_eq(retained_lores_crop.w, 320,
		"The cached game crop must map to its 320-pixel low-resolution grid");
	expect_int_eq(retained_lores_crop.h, 200,
		"The cached game crop must retain its 200 active lines");

	int display_width = 0;
	int display_height = 0;
	amiberry_gfx_auto_crop_presentation_dimensions(
		retained_lores_crop.w, retained_lores_crop.h, true, true,
		display_width, display_height);
	int scaled_width = 0;
	int scaled_height = 0;
	expect_int_eq(amiberry_gfx_auto_integer_dimensions(
		5120, 1440, display_width, display_width, display_height, false,
		4.0f / 3.0f, 4.0f / 3.0f, scaled_width, scaled_height), true,
		"The retained 320x200 NTSC crop must select integer scaling immediately");
}

static void test_native_content_grid_uses_the_largest_integer_fit()
{
	int content_width = 0;
	int content_height = 0;
	amiberry_gfx_native_content_dimensions(
		640, 400, 1, 1, 0, 0, content_width, content_height);

	int width = 0;
	int height = 0;
	amiberry_gfx_native_integer_dimensions(
		5120, 1440, content_width, content_width, content_height,
		true, 8.0f / 5.0f, width, height);
	expect_int_eq(width, 2240,
		"low-res content must scale from the native grid without resolution autoswitch");
	expect_int_eq(height, 1400,
		"native-grid scaling must use the largest whole vertical multiple");
}

static void test_auto_scaling_uses_integer_only_for_a_lossless_fit()
{
	int width = 0;
	int height = 0;
	bool use_integer = amiberry_gfx_auto_integer_dimensions(
		5120, 1440, 640, 640, 480, true,
		4.0f / 3.0f, 4.0f / 3.0f, width, height);
	expect_int_eq(use_integer, true,
		"auto scaling must use integer scaling for an exact 3x native fit");
	expect_int_eq(width, 1920,
		"auto integer scaling must retain the full lossless width");
	expect_int_eq(height, 1440,
		"auto integer scaling must retain the full lossless height");
	use_integer = amiberry_gfx_auto_integer_dimensions(
		5120, 1440, 640, 640, 480, false,
		4.0f / 3.0f, 4.0f / 3.0f, width, height);
	expect_int_eq(use_integer, true,
		"SDL logical presentation must recognize the same exact 3x fit");

	use_integer = amiberry_gfx_auto_integer_dimensions(
		1920, 1080, 640, 640, 480, true,
		4.0f / 3.0f, 4.0f / 3.0f, width, height);
	expect_int_eq(use_integer, false,
		"auto scaling must keep best fit when integer scaling would shrink the image");
	expect_int_eq(width, 1440,
		"fractional auto scaling must fill the available 4:3 width");
	expect_int_eq(height, 1080,
		"fractional auto scaling must fill the available height");
}

static void test_shader_render_size_resolves_to_compensated_viewport()
{
	int width = 0;
	int height = 0;
	amiberry_gfx_shader_render_dimensions(
		600, 600, 640, 480, width, height);
	expect_int_eq(width, 640,
		"shader rendering must retain at least the source width");
	expect_int_eq(height, 640,
		"shader rendering must preserve the compensated viewport aspect");

	amiberry_gfx_shader_render_dimensions(
		1440, 1080, 640, 480, width, height);
	expect_int_eq(width, 1440,
		"shader rendering must keep a sufficiently large destination width");
	expect_int_eq(height, 1080,
		"shader rendering must keep a sufficiently large destination height");
}

static void expect_rect_eq(const AmiberryGfxRect& actual,
	const int x, const int y, const int w, const int h, const char* message)
{
	expect_int_eq(actual.x, x, message);
	expect_int_eq(actual.y, y, message);
	expect_int_eq(actual.w, w, message);
	expect_int_eq(actual.h, h, message);
}

static void test_full_drawable_presentation_geometry_is_unchanged()
{
	const AmiberryGfxRect available_area{0, 0, 1920, 1080};
	int aspect_width = 0;
	int aspect_height = 0;
	amiberry_gfx_aspect_fit_dimensions(
		available_area.w, available_area.h, 4.0f / 3.0f,
		aspect_width, aspect_height);
	const AmiberryGfxRect aspect_fit = amiberry_gfx_final_presentation_rect(
		available_area, aspect_width, aspect_height, 4.0f / 3.0f, false);
	expect_rect_eq(aspect_fit, 240, 0, 1440, 1080,
		"full-drawable aspect fit must remain centered");

	const int scale = amiberry_gfx_native_integer_scale(1920, 1080, 640, 400);
	const AmiberryGfxRect integer_scaled = amiberry_gfx_final_presentation_rect(
		available_area, 640 * scale, 400 * scale, 640.0f / 400.0f, false);
	expect_rect_eq(integer_scaled, 320, 140, 1280, 800,
		"full-drawable integer scaling must retain its whole-number size");
}

static void test_bezel_area_centers_integer_scaled_presentation()
{
	const AmiberryGfxRect available_area{100, 50, 1000, 700};
	const int scale = amiberry_gfx_native_integer_scale(
		available_area.w, available_area.h, 320, 240);
	const AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		available_area, 320 * scale, 240 * scale, 4.0f / 3.0f, true);

	expect_rect_eq(final_rect, 280, 160, 640, 480,
		"integer-scaled presentation must be centered within the bezel hole origin");
}

static void test_rtg_center_remains_source_sized_inside_bezel_area()
{
	const AmiberryGfxRect available_area{250, 120, 640, 480};
	const AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		available_area, 800, 600, 4.0f / 3.0f, false);

	expect_rect_eq(final_rect, 170, 60, 800, 600,
		"RTG Center must remain source-sized even when it exceeds the bezel hole");
}

static void test_bezel_bounded_integer_scaling_falls_back_below_one_x()
{
	const AmiberryGfxRect available_area{100, 50, 300, 180};
	const AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		available_area, 640, 400, 640.0f / 400.0f, true);

	expect_rect_eq(final_rect, 106, 50, 288, 180,
		"sub-1x integer scaling must use a centered fractional aspect fit inside the bezel hole");
}

static void test_invalid_bounded_fallback_inputs_keep_presentation_size()
{
	AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		{10, 20, 0, 180}, 640, 400, 640.0f / 400.0f, true);
	expect_rect_eq(final_rect, -310, -90, 640, 400,
		"a zero-width fallback area must not resize the presentation");

	final_rect = amiberry_gfx_final_presentation_rect(
		{10, 20, 300, -10}, 640, 400, 640.0f / 400.0f, true);
	expect_rect_eq(final_rect, -160, -185, 640, 400,
		"a negative-height fallback area must not resize the presentation");

	final_rect = amiberry_gfx_final_presentation_rect(
		{10, 20, 300, 180}, 640, 400, 0.0f, true);
	expect_rect_eq(final_rect, -160, -90, 640, 400,
		"an invalid fallback aspect must not resize the presentation");
}

static void test_oversized_centered_presentation_covers_drawable()
{
	const AmiberryGfxRect drawable_area{0, 0, 1920, 1080};
	const AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		drawable_area, 2000, 1200, 5.0f / 3.0f, false);

	expect_int_eq(amiberry_gfx_rect_covers_area(final_rect, drawable_area), 1,
		"an oversized presentation centered on the drawable must cover every edge");
}

static void test_oversized_offset_presentation_leaves_drawable_uncovered()
{
	const AmiberryGfxRect drawable_area{0, 0, 1920, 1080};
	const AmiberryGfxRect offset_bezel_area{250, 120, 640, 480};
	const AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		offset_bezel_area, 2000, 1200, 5.0f / 3.0f, false);

	expect_int_eq(amiberry_gfx_rect_covers_area(final_rect, drawable_area), 0,
		"an oversized presentation shifted by its bezel hole must clear uncovered drawable edges");
}

static float native_source_x(const AmiberryGfxInputOffset& offset, const float x)
{
	// getgfxoffset() hands out 1/mx; get_mouse_position() computes x * fmx - fdx.
	return x * (1.0f / offset.mx) - offset.dx;
}

static float native_source_y(const AmiberryGfxInputOffset& offset, const float y)
{
	return y * (1.0f / offset.my) - offset.dy;
}

// Issue #2367: with Manual Crop and offsets the renderer presents only the
// crop rect, so the pointer must map against it rather than the full surface.
static void test_manual_crop_pointer_maps_to_presented_source()
{
	const AmiberryGfxRect source = amiberry_gfx_presented_source_rect(
		{100, 40, 400, 300}, 720, 568);
	expect_int_eq(source.x, 100, "manual crop source must keep its horizontal offset");
	expect_int_eq(source.y, 40, "manual crop source must keep its vertical offset");
	expect_int_eq(source.w, 400, "manual crop source must keep its width");
	expect_int_eq(source.h, 300, "manual crop source must keep its height");

	// 4x presentation, letterboxed 160 px from the left edge.
	const AmiberryGfxRect quad{160, 0, 1600, 1200};
	const AmiberryGfxInputOffset offset = amiberry_gfx_input_offset(quad,
		static_cast<float>(source.x), static_cast<float>(source.y),
		static_cast<float>(source.w), static_cast<float>(source.h), false);

	expect_float_near(native_source_x(offset, 160.0f), 100.0f, 0.001f,
		"the left edge of the presented crop must map to the crop's first source column");
	expect_float_near(native_source_y(offset, 0.0f), 40.0f, 0.001f,
		"the top edge of the presented crop must map to the crop's first source row");
	expect_float_near(native_source_x(offset, 160.0f + 4.0f * 50.0f), 150.0f, 0.001f,
		"host motion inside the crop must advance one source pixel per presented pixel");
	expect_float_near(native_source_x(offset, 1760.0f), 500.0f, 0.001f,
		"the right edge of the presented crop must map to the crop's right source edge");
	expect_float_near(native_source_y(offset, 1200.0f), 340.0f, 0.001f,
		"the bottom edge of the presented crop must map to the crop's bottom source edge");
}

static void test_presented_source_rect_keeps_crop_window_position()
{
	const AmiberryGfxRect overflow = amiberry_gfx_presented_source_rect(
		{600, 500, 400, 300}, 720, 568);
	expect_int_eq(overflow.x, 600, "an overflowing crop keeps its origin");
	expect_int_eq(overflow.w, 400, "an overflowing crop keeps its width");
	expect_int_eq(overflow.h, 300, "an overflowing crop keeps its height");

	const AmiberryGfxRect negative = amiberry_gfx_presented_source_rect(
		{-20, -10, 400, 300}, 720, 568);
	expect_int_eq(negative.x, -20, "a negative horizontal offset keeps the crop window left of the surface");
	expect_int_eq(negative.y, -10, "a negative vertical offset keeps the crop window above the surface");
	expect_int_eq(negative.w, 400, "a negative offset keeps the crop width");
	expect_int_eq(negative.h, 300, "a negative offset keeps the crop height");

	const AmiberryGfxRect oversized = amiberry_gfx_presented_source_rect(
		{0, 0, 754, 576}, 720, 568);
	expect_int_eq(oversized.w, 720, "a crop wider than the surface presents the surface width");
	expect_int_eq(oversized.h, 568, "a crop taller than the surface presents the surface height");

	const AmiberryGfxRect empty = amiberry_gfx_presented_source_rect({0, 0, 0, 0}, 720, 568);
	expect_int_eq(empty.w, 720, "an unset crop presents the whole surface width");
	expect_int_eq(empty.h, 568, "an unset crop presents the whole surface height");

	const AmiberryGfxRect outside = amiberry_gfx_presented_source_rect(
		{800, 0, 100, 100}, 720, 568);
	expect_int_eq(outside.x, 0, "a crop entirely outside the surface falls back to the whole surface");
	expect_int_eq(outside.w, 720, "a crop entirely outside the surface presents the whole width");
	const AmiberryGfxRect above = amiberry_gfx_presented_source_rect(
		{0, -300, 720, 300}, 720, 568);
	expect_int_eq(above.y, 0, "a crop entirely above the surface falls back to the whole surface");
	expect_int_eq(above.h, 568, "a crop entirely above the surface presents the whole height");
}

// Issue #2752: a negative manual crop offset must move the picture right or
// down instead of being ignored, and an offset that pushes the window past the
// far edge must move the picture instead of stretching what is left of it.
static void test_crop_window_past_surface_edge_shifts_picture()
{
	// A 720x568 frame presented 2x into 1440x1136; the window moved 20 px up
	// and 35 px right of the frame.
	const AmiberryGfxRect dest{0, 0, 1440, 1136};
	const AmiberryGfxRect window = amiberry_gfx_presented_source_rect(
		{35, -20, 754, 576}, 720, 568);
	const AmiberryGfxRect visible = amiberry_gfx_visible_source_rect(window, 720, 568);
	expect_int_eq(visible.x, 35, "the visible part starts at the window's left edge");
	expect_int_eq(visible.y, 0, "the visible part starts at the surface top");
	expect_int_eq(visible.w, 685, "the visible part ends at the surface's right edge");
	expect_int_eq(visible.h, 548, "the visible part loses the rows above the surface");

	const AmiberryGfxRect picture = amiberry_gfx_visible_dest_rect(dest, window, visible);
	expect_int_eq(picture.x, 0, "the picture's left edge stays at the window's left edge");
	expect_int_eq(picture.y, 40, "the picture moves down by the negative offset, at presentation scale");
	expect_int_eq(picture.w, 1370, "the picture keeps its scale; the right margin stays black");
	expect_int_eq(picture.h, 1096, "the picture keeps its scale vertically");

	const AmiberryGfxRect whole = amiberry_gfx_visible_dest_rect(dest,
		{0, 0, 720, 568}, {0, 0, 720, 568});
	expect_int_eq(whole.x, dest.x, "a window inside the surface fills the destination");
	expect_int_eq(whole.w, dest.w, "a window inside the surface keeps the destination width");
	expect_int_eq(whole.h, dest.h, "a window inside the surface keeps the destination height");
}

static void test_rtg_pointer_mapping_removes_letterbox()
{
	const AmiberryGfxInputOffset offset = amiberry_gfx_input_offset(
		{240, 0, 1440, 1080}, 0.0f, 0.0f, 640.0f, 480.0f, true);
	// get_mouse_position(): (x * fmx) + (dx * fmx).
	const float x = 240.0f + 2.25f * 320.0f;
	expect_float_near(x / offset.mx + offset.dx / offset.mx, 320.0f, 0.001f,
		"RTG pointer mapping must subtract the letterbox offset before scaling");
}

// Phone portrait 1080x2400 with the keyboard docked over the bottom 55%
// (1320 rows): the 1080x810 picture, centred at y=795 and mostly covered,
// is centred in the 1080 free rows above the keyboard instead.
static void test_osk_dock_centres_picture_above_keyboard()
{
	const AmiberryGfxRect drawable{0, 0, 1080, 2400};
	const AmiberryGfxRect centred = amiberry_gfx_final_presentation_rect(
		drawable, 1080, 810, 4.0f / 3.0f, false);
	expect_rect_eq(centred, 0, 795, 1080, 810, "portrait picture starts centred");
	const AmiberryGfxRect lifted = amiberry_gfx_lift_above_bottom_inset(centred, drawable, 1320);
	expect_rect_eq(lifted, 0, 135, 1080, 810,
		"docked keyboard must centre the picture in the free space above it");
	// Pointer mapping follows the moved quad: the top-left source pixel sits
	// at the lifted origin.
	const AmiberryGfxInputOffset offset = amiberry_gfx_input_offset(
		lifted, 0.0f, 0.0f, 720.0f, 540.0f, false);
	expect_float_near(135.0f / offset.my - offset.dy, 0.0f, 0.001f,
		"pointer mapping must use the lifted picture origin");
}

// A picture taller than the free space is top-aligned, so the keyboard covers
// as little of it as possible; a zero inset (keyboard hidden or landscape)
// leaves it untouched; the rect never moves down.
static void test_osk_dock_top_aligns_tall_picture_and_never_moves_down()
{
	const AmiberryGfxRect drawable{0, 0, 1600, 2560};
	const AmiberryGfxRect centred{0, 680, 1600, 1200};
	expect_rect_eq(amiberry_gfx_lift_above_bottom_inset(centred, drawable, 1408),
		0, 0, 1600, 1200, "picture taller than the free space must be top-aligned");
	expect_rect_eq(amiberry_gfx_lift_above_bottom_inset(centred, drawable, 0),
		0, 680, 1600, 1200, "no inset must keep the centred picture");
	const AmiberryGfxRect high{0, 10, 1600, 400};
	expect_rect_eq(amiberry_gfx_lift_above_bottom_inset(high, drawable, 100),
		0, 10, 1600, 400, "a picture already above the keyboard must not move down");
}

static void test_auto_crop_zoom_preserves_content_and_stays_inside_frame()
{
	expect_rect_eq(amiberry_gfx_limit_auto_crop_zoom({300, 240, 40, 20}, 640, 500),
		215, 168, 211, 165, "a tiny picture expands around its center");
	expect_rect_eq(amiberry_gfx_limit_auto_crop_zoom({620, 0, 20, 200}, 640, 500),
		429, 0, 211, 200, "a narrow picture at the edge expands inward only");
	expect_rect_eq(amiberry_gfx_limit_auto_crop_zoom({5, 490, 400, 10}, 640, 500),
		5, 335, 400, 165, "a short picture at the bottom expands inward only");
	expect_rect_eq(amiberry_gfx_limit_auto_crop_zoom({20, 10, 400, 300}, 640, 500),
		20, 10, 400, 300, "a normal crop is unchanged");
	expect_rect_eq(amiberry_gfx_limit_auto_crop_zoom({0, 0, 0, 0}, 640, 500),
		0, 0, 0, 0, "an empty crop stays empty");
}

// Issue #2980: after standby a stored window position can lie off every
// display, leaving the client unreachable.
static void test_window_placement_recovers_reporter_geometry()
{
	const AmiberryGfxRect display{0, 0, 1920, 1080};
	const AmiberryGfxRect stored{-696, 1080, 720, 568};
	expect_int_eq(amiberry_gfx_window_visible(stored, display), false,
		"the reported window position must count as off-screen");
	expect_rect_eq(amiberry_gfx_place_window(stored, display),
		600, 256, 720, 568, "the reported window must be centred on the display");
}

static void test_window_placement_keeps_only_fully_fitting_positions()
{
	const AmiberryGfxRect display{0, 0, 1920, 1080};
	expect_rect_eq(amiberry_gfx_place_window({37, 41, 720, 568}, display),
		37, 41, 720, 568, "a fully visible window must keep its position");
	expect_rect_eq(amiberry_gfx_place_window({1200, 512, 720, 568}, display),
		1200, 512, 720, 568, "a window flush with the far edges still fits");
	expect_rect_eq(amiberry_gfx_place_window({1201, 100, 720, 568}, display),
		600, 256, 720, 568, "overflowing the right edge must centre both axes");
	expect_rect_eq(amiberry_gfx_place_window({100, 513, 720, 568}, display),
		600, 256, 720, 568, "overflowing the bottom edge must centre both axes");

	const AmiberryGfxRect partial{-100, -50, 720, 568};
	expect_int_eq(amiberry_gfx_window_visible(partial, display), true,
		"a partially visible window must count as visible");
	expect_rect_eq(amiberry_gfx_place_window(partial, display),
		600, 256, 720, 568, "a partially visible window must be brought fully on screen");
}

static void test_window_placement_respects_display_origin()
{
	const AmiberryGfxRect left{-1920, 0, 1920, 1080};
	expect_rect_eq(amiberry_gfx_place_window({-1800, 100, 720, 568}, left),
		-1800, 100, 720, 568, "negative coordinates on a left-hand display are legitimate");
	const AmiberryGfxRect above{0, -1080, 1920, 1080};
	expect_rect_eq(amiberry_gfx_place_window({100, -900, 720, 568}, above),
		100, -900, 720, 568, "negative coordinates on an upper display are legitimate");

	const AmiberryGfxRect primary{0, 0, 1920, 1080};
	expect_rect_eq(amiberry_gfx_place_window({2400, 200, 720, 568}, primary),
		600, 256, 720, 568, "coordinates from a removed monitor must move to the primary");

	const AmiberryGfxRect offset_usable{1920, 40, 1280, 984};
	expect_rect_eq(amiberry_gfx_place_window({100, 100, 720, 568}, offset_usable),
		2200, 248, 720, 568, "centring must be relative to the display origin");
}

static void test_window_placement_pins_oversized_axes_to_origin()
{
	const AmiberryGfxRect display{-1920, 30, 1920, 1050};
	expect_rect_eq(amiberry_gfx_place_window({-1800, 100, 2560, 720}, display),
		-1920, 195, 2560, 720, "a too wide window pins x and centres y");
	expect_rect_eq(amiberry_gfx_place_window({-1800, 100, 720, 1440}, display),
		-1320, 30, 720, 1440, "a too tall window centres x and pins y");
	expect_rect_eq(amiberry_gfx_place_window({500, 500, 2560, 1440}, display),
		-1920, 30, 2560, 1440, "a window too large on both axes moves to the display origin");
}

static void test_window_visibility_requires_positive_overlap()
{
	const AmiberryGfxRect display{0, 0, 1920, 1080};
	expect_int_eq(amiberry_gfx_window_visible({-720, 100, 720, 568}, display), false,
		"touching the left edge is not visible");
	expect_int_eq(amiberry_gfx_window_visible({1920, 100, 720, 568}, display), false,
		"touching the right edge is not visible");
	expect_int_eq(amiberry_gfx_window_visible({100, -568, 720, 568}, display), false,
		"touching the top edge is not visible");
	expect_int_eq(amiberry_gfx_window_visible({100, 1080, 720, 568}, display), false,
		"touching the bottom edge is not visible");
	expect_int_eq(amiberry_gfx_window_visible({-719, -567, 720, 568}, display), true,
		"one pixel at the top-left corner is visible");
	expect_int_eq(amiberry_gfx_window_visible({1919, 1079, 720, 568}, display), true,
		"one pixel at the bottom-right corner is visible");
	expect_int_eq(amiberry_gfx_window_visible({-100, -100, 2560, 1440}, display), true,
		"a window covering the whole display is visible");
	expect_int_eq(amiberry_gfx_window_visible({100, 100, 0, 568}, display), false,
		"an empty window has no visible area");
}

static void test_selected_display_moves_a_straddling_window()
{
	const AmiberryGfxRect second{1920, 0, 1920, 1080};
	const AmiberryGfxRect straddling{1201, 100, 720, 568};
	expect_int_eq(amiberry_gfx_window_needs_placement(straddling, second, false), false,
		"a resize must leave a window with one column on the display alone");
	expect_int_eq(amiberry_gfx_window_needs_placement(straddling, second, true), true,
		"selecting a display must move a window straddling onto it");
	expect_rect_eq(amiberry_gfx_place_window(straddling, second),
		2520, 256, 720, 568, "the straddling window must end up on the selected display");
	expect_rect_eq(amiberry_gfx_place_window({2000, 100, 720, 568}, second),
		2000, 100, 720, 568, "a window already inside the selected display stays put");
	expect_int_eq(amiberry_gfx_window_needs_placement({1200, 100, 720, 568}, second, false), true,
		"a window entirely off the display needs placing without a selection");
}

static void test_window_placement_survives_extreme_stored_offsets()
{
	const AmiberryGfxRect display{0, 0, 1920, 1080};
	const AmiberryGfxRect far_positive{INT_MAX, INT_MAX, 720, 568};
	const AmiberryGfxRect far_negative{INT_MIN, INT_MIN, 720, 568};
	expect_int_eq(amiberry_gfx_window_visible(far_positive, display), false,
		"an INT_MAX position is off-screen");
	expect_int_eq(amiberry_gfx_window_visible(far_negative, display), false,
		"an INT_MIN position is off-screen");
	expect_rect_eq(amiberry_gfx_place_window(far_positive, display),
		600, 256, 720, 568, "an INT_MAX position must be recovered without overflow");
	expect_rect_eq(amiberry_gfx_place_window(far_negative, display),
		600, 256, 720, 568, "an INT_MIN position must be recovered without overflow");
}

int main()
{
	test_auto_crop_zoom_preserves_content_and_stays_inside_frame();
	test_ntsc_integer_scaling_without_aspect_uses_crop_geometry();
	test_ntsc_aspect_correction_applies_only_when_requested();
	test_uncorrected_crop_keeps_its_own_aspect();
	test_native_content_grid_ignores_configured_pixel_repetition();
	test_crop_rect_maps_across_autoswitch_resolutions();
	test_provisional_crop_preserves_last_real_geometry();
	test_native_content_grid_uses_the_largest_integer_fit();
	test_integer_scaling_never_fractionally_downscales();
	test_exclusive_fullscreen_compensates_for_display_mode_stretch();
	test_corrected_integer_scaling_stays_within_fullscreen_mode();
	test_auto_scaling_uses_integer_only_for_a_lossless_fit();
	test_shader_render_size_resolves_to_compensated_viewport();
	test_full_drawable_presentation_geometry_is_unchanged();
	test_bezel_area_centers_integer_scaled_presentation();
	test_rtg_center_remains_source_sized_inside_bezel_area();
	test_bezel_bounded_integer_scaling_falls_back_below_one_x();
	test_invalid_bounded_fallback_inputs_keep_presentation_size();
	test_oversized_centered_presentation_covers_drawable();
	test_oversized_offset_presentation_leaves_drawable_uncovered();
	test_manual_crop_pointer_maps_to_presented_source();
	test_presented_source_rect_keeps_crop_window_position();
	test_crop_window_past_surface_edge_shifts_picture();
	test_rtg_pointer_mapping_removes_letterbox();
	test_osk_dock_centres_picture_above_keyboard();
	test_osk_dock_top_aligns_tall_picture_and_never_moves_down();
	test_window_placement_recovers_reporter_geometry();
	test_window_placement_keeps_only_fully_fitting_positions();
	test_window_placement_respects_display_origin();
	test_window_placement_pins_oversized_axes_to_origin();
	test_window_visibility_requires_positive_overlap();
	test_window_placement_survives_extreme_stored_offsets();
	test_selected_display_moves_a_straddling_window();
	return failures == 0 ? 0 : 1;
}
