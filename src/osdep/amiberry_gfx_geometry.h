#ifndef AMIBERRY_GFX_GEOMETRY_H
#define AMIBERRY_GFX_GEOMETRY_H

#include <algorithm>
#include <cstdint>

struct AmiberryGfxRect
{
	int x;
	int y;
	int w;
	int h;
};

// Saved coordinates may belong to a monitor which is no longer connected.
// Compare offsets in a wider type before doing any arithmetic on them.
static inline AmiberryGfxRect amiberry_gfx_place_window(
	AmiberryGfxRect window, const AmiberryGfxRect& bounds)
{
	const int spare_w = bounds.w - window.w;
	const int spare_h = bounds.h - window.h;
	if (window.x < bounds.x || window.y < bounds.y
		|| static_cast<int64_t>(window.x) - bounds.x > spare_w
		|| static_cast<int64_t>(window.y) - bounds.y > spare_h) {
		window.x = bounds.x + std::max(0, spare_w / 2);
		window.y = bounds.y + std::max(0, spare_h / 2);
	}
	return window;
}

static inline bool amiberry_gfx_window_visible(
	const AmiberryGfxRect& window, const AmiberryGfxRect& bounds)
{
	const int64_t dx = static_cast<int64_t>(window.x) - bounds.x;
	const int64_t dy = static_cast<int64_t>(window.y) - bounds.y;
	return window.w > 0 && window.h > 0 && bounds.w > 0 && bounds.h > 0
		&& dx < bounds.w && dx + window.w > 0
		&& dy < bounds.h && dy + window.h > 0;
}

// A resize leaves a window straddling two displays alone, but selecting another
// display must bring it over even if it already overlaps that one.
static inline bool amiberry_gfx_window_needs_placement(
	const AmiberryGfxRect& window, const AmiberryGfxRect& bounds, const bool display_selected)
{
	return display_selected || !amiberry_gfx_window_visible(window, bounds);
}

static inline void amiberry_gfx_aspect_fit_dimensions(
	const int available_width, const int available_height,
	const float target_aspect, int& width, int& height)
{
	if (available_width <= 0 || available_height <= 0 || target_aspect <= 0.0f) {
		width = 1;
		height = 1;
		return;
	}

	width = available_width;
	height = static_cast<int>(available_width / target_aspect);
	if (height > available_height) {
		height = available_height;
		width = static_cast<int>(available_height * target_aspect);
	}
	if (width < 1) width = 1;
	if (height < 1) height = 1;
}

static inline AmiberryGfxRect amiberry_gfx_final_presentation_rect(
	const AmiberryGfxRect& available_area, const int presentation_width,
	const int presentation_height, const float fallback_aspect,
	const bool use_bounded_fallback)
{
	int width = presentation_width > 0 ? presentation_width : 1;
	int height = presentation_height > 0 ? presentation_height : 1;

	if (use_bounded_fallback
		&& (width > available_area.w || height > available_area.h)
		&& available_area.w > 0 && available_area.h > 0
		&& fallback_aspect > 0.0f) {
		amiberry_gfx_aspect_fit_dimensions(
			available_area.w, available_area.h, fallback_aspect, width, height);
	}

	return {
		available_area.x + (available_area.w - width) / 2,
		available_area.y + (available_area.h - height) / 2,
		width,
		height
	};
}

static inline bool amiberry_gfx_rect_covers_area(
	const AmiberryGfxRect& rect, const AmiberryGfxRect& area)
{
	return rect.x <= area.x && rect.y <= area.y
		&& rect.x + rect.w >= area.x + area.w
		&& rect.y + rect.h >= area.y + area.h;
}

// Move a presentation rect up out of a band of `bottom_inset` rows reserved at
// the bottom of `area` (the docked on-screen keyboard). The rect is centred in
// the space above the band when it fits there, else top-aligned so the band
// covers as little of it as possible. Size is kept and it never moves down.
static inline AmiberryGfxRect amiberry_gfx_lift_above_bottom_inset(
	const AmiberryGfxRect& rect, const AmiberryGfxRect& area, const int bottom_inset)
{
	if (bottom_inset <= 0) {
		return rect;
	}
	const int free_height = area.h - bottom_inset;
	const int y = free_height >= rect.h
		? area.y + (free_height - rect.h) / 2
		: area.y;
	return { rect.x, y < rect.y ? y : rect.y, rect.w, rect.h };
}

// Crop window a native surface is presented through. Its size is limited to
// the surface (a crop larger than the frame shows the whole frame), but its
// origin is kept, so manual crop offsets can move it past any surface edge:
// the picture then shifts and the uncovered part stays black. An unset crop,
// or one entirely outside the surface, presents the whole surface. Pointer
// mapping pairs this rect with render_quad, the area the window fills.
static inline AmiberryGfxRect amiberry_gfx_presented_source_rect(
	const AmiberryGfxRect& crop, const int surface_width, const int surface_height)
{
	const AmiberryGfxRect full{0, 0, surface_width, surface_height};
	if (crop.w <= 0 || crop.h <= 0) {
		return full;
	}
	const int w = crop.w < surface_width ? crop.w : surface_width;
	const int h = crop.h < surface_height ? crop.h : surface_height;
	if (crop.x >= surface_width || crop.y >= surface_height
		|| crop.x + w <= 0 || crop.y + h <= 0) {
		return full;
	}
	return {crop.x, crop.y, w, h};
}

// The part of a presented crop window that lies inside the surface: the
// pixels the renderers actually sample.
static inline AmiberryGfxRect amiberry_gfx_visible_source_rect(
	const AmiberryGfxRect& window, const int surface_width, const int surface_height)
{
	const int left = window.x > 0 ? window.x : 0;
	const int top = window.y > 0 ? window.y : 0;
	const int right = window.x + window.w < surface_width ? window.x + window.w : surface_width;
	const int bottom = window.y + window.h < surface_height ? window.y + window.h : surface_height;
	return {left, top, right > left ? right - left : 0, bottom > top ? bottom - top : 0};
}

// Where `visible` lands when the whole crop `window` is presented into `dest`.
// Edges are mapped separately so the picture and the black margin always tile
// `dest` without gaps.
static inline AmiberryGfxRect amiberry_gfx_visible_dest_rect(
	const AmiberryGfxRect& dest, const AmiberryGfxRect& window, const AmiberryGfxRect& visible)
{
	if (window.w <= 0 || window.h <= 0) {
		return dest;
	}
	auto map = [](const int offset, const int dest_size, const int window_size) {
		const long long scaled = static_cast<long long>(offset) * dest_size;
		return static_cast<int>((2 * scaled + window_size) / (2LL * window_size));
	};
	const int left = dest.x + map(visible.x - window.x, dest.w, window.w);
	const int top = dest.y + map(visible.y - window.y, dest.h, window.h);
	const int right = dest.x + map(visible.x + visible.w - window.x, dest.w, window.w);
	const int bottom = dest.y + map(visible.y + visible.h - window.y, dest.h, window.h);
	return {left, top, right - left, bottom - top};
}

struct AmiberryGfxInputOffset
{
	float dx;
	float dy;
	float mx;
	float my;
};

// getgfxoffset() terms for a source region presented into `quad`, where quad
// and the incoming pointer coordinates share one space (drawable pixels for
// OpenGL/Vulkan, logical presentation units for the SDL renderer). mx/my are
// presentation units per source pixel. Native callers recover the source pixel
// as x / mx - dx; RTG callers as (x + dx) / mx.
static inline AmiberryGfxInputOffset amiberry_gfx_input_offset(
	const AmiberryGfxRect& quad, const float src_x, const float src_y,
	const float src_w, const float src_h, const bool rtg)
{
	AmiberryGfxInputOffset offset{0.0f, 0.0f, 1.0f, 1.0f};
	if (quad.w <= 0 || quad.h <= 0) {
		return offset;
	}
	if (src_w > 0) offset.mx = static_cast<float>(quad.w) / src_w;
	if (src_h > 0) offset.my = static_cast<float>(quad.h) / src_h;
	if (rtg) {
		offset.dx = -static_cast<float>(quad.x) + src_x * offset.mx;
		offset.dy = -static_cast<float>(quad.y) + src_y * offset.my;
	} else {
		offset.dx = static_cast<float>(quad.x) / offset.mx - src_x;
		offset.dy = static_cast<float>(quad.y) / offset.my - src_y;
	}
	return offset;
}

static inline void amiberry_gfx_auto_crop_presentation_dimensions(
	int source_width, int source_height, bool is_ntsc, bool correct_aspect,
	int& display_width, int& display_height)
{
	display_width = source_width;
	display_height = source_height;

	// Aspect correction is the only adjustment made here. With it off the crop
	// keeps its own pixel aspect: filling the output is the Stretch scaling
	// method's job, not a side effect of unticking aspect correction.
	if (correct_aspect && is_ntsc) {
		display_height = display_height * 6 / 5;
	}
}

static inline int amiberry_gfx_content_grid_dimension(
	const int rendered_dimension, const int rendered_resolution,
	const int content_resolution)
{
	if (rendered_dimension <= 0 || rendered_resolution <= content_resolution) {
		return rendered_dimension;
	}

	const int resolution_delta = rendered_resolution - content_resolution;
	if (resolution_delta >= 30) {
		return 1;
	}
	const int pixel_repeat = 1 << resolution_delta;
	return rendered_dimension / pixel_repeat
		+ (rendered_dimension % pixel_repeat != 0 ? 1 : 0);
}

// Whether the guest scans lines at about twice the 15 kHz TV rate (DblPAL, DblNTSC,
// Multiscan: 27-31 kHz). Its lines are half as tall and its pixels half as wide on
// screen as the same ones of a PAL or NTSC mode.
static inline bool amiberry_gfx_double_scan_timing(const float hsync_hz)
{
	return hsync_hz > 23000.0f;
}

static inline void amiberry_gfx_native_content_dimensions(
	const int rendered_width, const int rendered_height,
	const int rendered_hres, const int rendered_vres,
	const int content_hres, const int content_vres,
	int& content_width, int& content_height)
{
	content_width = amiberry_gfx_content_grid_dimension(
		rendered_width, rendered_hres, content_hres);
	content_height = amiberry_gfx_content_grid_dimension(
		rendered_height, rendered_vres, content_vres);
}

static inline int amiberry_gfx_scale_crop_edge(const int value,
	const int source_resolution, const int target_resolution,
	const bool round_up)
{
	if (value <= 0 || source_resolution == target_resolution) {
		return value;
	}

	if (target_resolution > source_resolution) {
		const int resolution_delta = target_resolution - source_resolution;
		return value << resolution_delta;
	}

	const int resolution_delta = source_resolution - target_resolution;
	const int divisor = 1 << resolution_delta;
	return value / divisor + (round_up && value % divisor != 0 ? 1 : 0);
}

static inline AmiberryGfxRect amiberry_gfx_scale_crop_rect(
	const AmiberryGfxRect& rect, const int source_hres, const int source_vres,
	const int target_hres, const int target_vres)
{
	const int right = rect.x + rect.w;
	const int bottom = rect.y + rect.h;
	const int x = amiberry_gfx_scale_crop_edge(
		rect.x, source_hres, target_hres, false);
	const int y = amiberry_gfx_scale_crop_edge(
		rect.y, source_vres, target_vres, false);
	const int scaled_right = amiberry_gfx_scale_crop_edge(
		right, source_hres, target_hres, true);
	const int scaled_bottom = amiberry_gfx_scale_crop_edge(
		bottom, source_vres, target_vres, true);
	return { x, y, scaled_right - x, scaled_bottom - y };
}

// Limit AutoCrop zoom without changing the measured content or input origin.
static inline AmiberryGfxRect amiberry_gfx_limit_auto_crop_zoom(
	AmiberryGfxRect rect, const int frame_width, const int frame_height)
{
	if (rect.w <= 0 || rect.h <= 0 || frame_width <= 0 || frame_height <= 0) {
		return rect;
	}

	const int min_width = frame_width * 33 / 100;
	const int min_height = frame_height * 33 / 100;
	if (rect.w < min_width) {
		rect.x = std::clamp(rect.x - (min_width - rect.w) / 2, 0, frame_width - min_width);
		rect.w = min_width;
	}
	if (rect.h < min_height) {
		rect.y = std::clamp(rect.y - (min_height - rect.h) / 2, 0, frame_height - min_height);
		rect.h = min_height;
	}
	return rect;
}

static inline bool amiberry_gfx_should_use_cached_crop(
	const bool raw_crop_valid, const bool raw_crop_provisional,
	const bool cached_crop_available)
{
	return cached_crop_available && (!raw_crop_valid || raw_crop_provisional);
}

static inline int amiberry_gfx_native_integer_scale(
	int render_width, int render_height, int display_width, int display_height)
{
	if (render_width <= 0 || render_height <= 0 || display_width <= 0 || display_height <= 0) {
		return 1;
	}

	const int horizontal_scale = render_width / display_width;
	const int vertical_scale = render_height / display_height;
	return horizontal_scale > 0 && vertical_scale > 0
		? (horizontal_scale < vertical_scale ? horizontal_scale : vertical_scale)
		: 1;
}

static inline float amiberry_gfx_fullscreen_framebuffer_aspect(
	const float content_aspect, const int framebuffer_width, const int framebuffer_height,
	const int desktop_width, const int desktop_height)
{
	if (content_aspect <= 0.0f || framebuffer_width <= 0 || framebuffer_height <= 0
		|| desktop_width <= 0 || desktop_height <= 0) {
		return content_aspect;
	}

	// Exclusive modes can be stretched to the desktop's physical output area.
	// Pre-compensate in framebuffer coordinates so the stretched result retains
	// the requested content aspect on the display.
	const float framebuffer_aspect = static_cast<float>(framebuffer_width) / framebuffer_height;
	const float desktop_aspect = static_cast<float>(desktop_width) / desktop_height;
	return content_aspect * framebuffer_aspect / desktop_aspect;
}

static inline void amiberry_gfx_correct_aspect_integer_dimensions(
	const int render_width, const int render_height, const int source_width,
	const int display_height, const float target_aspect,
	int& dest_width, int& dest_height)
{
	if (render_width <= 0 || render_height <= 0 || source_width <= 0
		|| display_height <= 0 || target_aspect <= 0.0f) {
		dest_width = 1;
		dest_height = 1;
		return;
	}

	// Start with a bounded aspect-correct fit. If even 1x integer scaling does
	// not fit, retain this fractional fallback instead of clipping the viewport.
	amiberry_gfx_aspect_fit_dimensions(
		render_width, render_height, target_aspect, dest_width, dest_height);

	const int vertical_scale = dest_height / display_height;
	if (vertical_scale < 1 || source_width > render_width) {
		return;
	}

	const float ideal_width = display_height * vertical_scale * target_aspect;
	const int lower_scale = static_cast<int>(ideal_width / source_width);
	if (lower_scale < 1) {
		return;
	}
	const int upper_scale = lower_scale + 1;
	const float lower_aspect = static_cast<float>(source_width * lower_scale)
		/ (display_height * vertical_scale);
	const float upper_aspect = static_cast<float>(source_width * upper_scale)
		/ (display_height * vertical_scale);
	const float lower_delta = lower_aspect > target_aspect
		? lower_aspect - target_aspect : target_aspect - lower_aspect;
	const float upper_delta = upper_aspect > target_aspect
		? upper_aspect - target_aspect : target_aspect - upper_aspect;

	int horizontal_scale = lower_scale;
	if (source_width * upper_scale <= render_width && upper_delta < lower_delta) {
		horizontal_scale = upper_scale;
	}
	while (source_width * horizontal_scale > render_width && horizontal_scale > 1) {
		horizontal_scale--;
	}

	dest_width = source_width * horizontal_scale;
	dest_height = display_height * vertical_scale;
}

static inline void amiberry_gfx_native_integer_dimensions(
	const int render_width, const int render_height, const int source_width,
	const int display_width, const int display_height, const bool correct_aspect,
	const float target_aspect, int& dest_width, int& dest_height)
{
	if (correct_aspect) {
		amiberry_gfx_correct_aspect_integer_dimensions(
			render_width, render_height, source_width, display_height,
			target_aspect, dest_width, dest_height);
		return;
	}

	const int scale = amiberry_gfx_native_integer_scale(
		render_width, render_height, display_width, display_height);
	dest_width = display_width * scale;
	dest_height = display_height * scale;
}

static inline bool amiberry_gfx_auto_integer_dimensions(
	const int render_width, const int render_height, const int source_width,
	const int display_width, const int display_height, const bool correct_aspect,
	const float fit_aspect, const float integer_target_aspect,
	int& dest_width, int& dest_height)
{
	amiberry_gfx_aspect_fit_dimensions(
		render_width, render_height, fit_aspect, dest_width, dest_height);

	int integer_width = 0;
	int integer_height = 0;
	amiberry_gfx_native_integer_dimensions(
		render_width, render_height, source_width, display_width, display_height,
		correct_aspect, integer_target_aspect, integer_width, integer_height);

	const int horizontal_unit = correct_aspect ? source_width : display_width;
	const bool valid_integer_fit = horizontal_unit > 0 && display_height > 0
		&& integer_width > 0 && integer_height > 0
		&& integer_width <= render_width && integer_height <= render_height
		&& integer_width % horizontal_unit == 0
		&& integer_height % display_height == 0;
	const int width_delta = integer_width > dest_width
		? integer_width - dest_width : dest_width - integer_width;
	const int height_delta = integer_height > dest_height
		? integer_height - dest_height : dest_height - integer_height;

	// Auto adopts integer scaling only when it produces the same largest
	// aspect-fit rectangle. The one-pixel tolerance absorbs float truncation.
	if (!valid_integer_fit || width_delta > 1 || height_delta > 1) {
		return false;
	}

	dest_width = integer_width;
	dest_height = integer_height;
	return true;
}

static inline void amiberry_gfx_shader_render_dimensions(
	const int dest_width, const int dest_height,
	const int source_width, const int source_height,
	int& render_width, int& render_height)
{
	render_width = dest_width;
	render_height = dest_height;
	if (dest_width <= 0 || dest_height <= 0 || source_width <= 0 || source_height <= 0
		|| (dest_width >= source_width && dest_height >= source_height)) {
		return;
	}

	const float width_scale = static_cast<float>(source_width) / dest_width;
	const float height_scale = static_cast<float>(source_height) / dest_height;
	const float scale = width_scale > height_scale ? width_scale : height_scale;
	render_width = static_cast<int>(dest_width * scale);
	render_height = static_cast<int>(dest_height * scale);
}

#endif // AMIBERRY_GFX_GEOMETRY_H
