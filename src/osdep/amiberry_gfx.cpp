/*
* Amiberry Amiga Emulator
*
* SDL3 interface
* 
* Copyright 2025 Dimitris Panokostas
* 
*/

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <unistd.h>
#endif
#if defined(__unix__) && !defined(__ANDROID__)
#include <dlfcn.h>
#endif
#include <cstdio>
#include <cmath>
#include <iostream>
#include <random>

#include "sysdeps.h"
#include "osdep/minigl_display.h"
#include "options.h"
#include "uae.h"
#include "custom.h"
#include "xwin.h"
#include "drawing.h"
#include "picasso96.h"
#include "amiberry_gfx.h"
#include "perf_monitor.h"
#include "inputdevice.h"
#ifdef WITH_MIDI
#include "midi.h"
#endif
#include "gfxboard.h"
#include "statusline.h"
#include "devices.h"

#include "threaddep/thread.h"
// imgui_osk.h included for vkbd_allowed() - no old vkbd dependency
#include "uae/types.h"

#ifdef WITH_MIDIEMU
#include "midiemu.h"
#endif

#include "registry.h"
#include "target.h"
#include "gfx_window.h"
#include "gl_overlays.h"
#include "gfx_colors.h"
#include "display_modes.h"
#include "renderer_factory.h"
#include "amiberry_input_helpers.h"
#include "amiberry_autocrop_helpers.h"
#include "amiberry_gfx_geometry.h"
#include "amiberry_gui_geometry.h"
#include "amiberry_whd_splash.h"
#include "imgui_osk.h"
#include "on_screen_joystick.h"
#include "rtg_present_state.h"

#ifdef USE_OPENGL
#include "gl_platform.h"
#include "crtemu.h"
#include "crt_frame.h"
#include "external_shader.h"
#include "shader_preset.h"
#include "opengl_renderer.h"
#include "dmabuf_surface.h"
#include <SDL3_image/SDL_image.h>

#ifdef LIBRETRO
#include "libretro_shared.h"
#endif

#ifndef GL_BGRA
#ifdef GL_BGRA_EXT
#define GL_BGRA GL_BGRA_EXT
#else
#define GL_BGRA 0x80E1
#endif
#endif

#else // !USE_OPENGL
#include "sdl_renderer.h"
#endif // USE_OPENGL

#ifdef AMIBERRY
bool force_auto_crop = false;
SDL_DisplayMode sdl_mode;
SDL_Surface* amiga_surface = nullptr;

// Cached pixel format details for SYSTEM_*_SHIFT/MASK macros (SDL3: surface->format is enum, not pointer)
int system_red_shift = 0, system_green_shift = 0, system_blue_shift = 0;
uint32_t system_red_mask = 0, system_green_mask = 0, system_blue_mask = 0;

void update_system_pixel_format()
{	if (amiga_surface) {
		const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(amiga_surface->format);
		if (details) {
			system_red_shift = details->Rshift;
			system_green_shift = details->Gshift;
			system_blue_shift = details->Bshift;
			system_red_mask = details->Rmask;
			system_green_mask = details->Gmask;
			system_blue_mask = details->Bmask;
		}
	}
}

constexpr int auto_crop_base_width = 320;
constexpr int auto_crop_normal_min_height = 180;
constexpr int auto_crop_cinematic_min_height = 120;
constexpr int auto_crop_pal_guard_height = 240;
constexpr int auto_crop_ntsc_guard_height = 216;
constexpr int auto_crop_full_width_tolerance = 4;
constexpr int auto_crop_guard_top_base_tolerance = 8;
constexpr int auto_crop_wide_aspect_w = 21;
constexpr int auto_crop_wide_aspect_h = 9;
constexpr int auto_crop_shrink_stable_frames = 6;
// Lores single-line pixels; see amiberry_auto_crop_surface_pixels().
constexpr int auto_crop_min_outside_pixels = 16;
constexpr int auto_crop_horizontal_jitter_tolerance = 2;
// After a trigger-initiated scan that does not move the crop rect, pause
// trigger checks for this many frames so animated outside content (copper
// borders) cannot force a full scan every frame. New content is picked up on
// the first check after the pause; the periodic scan interval bounds any
// delay regardless.
constexpr int auto_crop_trigger_backoff = 8;

// Frames a smaller scan result must persist (with an unchanged register base
// and surface) before the presented crop shrinks to it. Absorbs rect
// alternation from software that strobes full-surface effect frames between
// smaller pictures; growth and base changes are not delayed by this. Kept
// short: a delayed settle is visible for the whole hold, while a wrong shrink
// during effect strobing is masked by the strobing itself.
constexpr int auto_crop_shrink_hold_frames = 6;
// About a second. A register base that changes is followed at once; only one
// that goes back and forth faster than this is held (AmiberryAutoCropBaseHold).
constexpr int auto_crop_base_hold_frames = 50;
// Content-scan duty cycle for auto-crop. The DIW/DDF register window is the
// crop base; the scan only expands beyond it for border effects, so it runs
// when the base changes or every Nth frame. Odd so that successive periodic
// scans on interlaced content alternate field parity.
constexpr int auto_crop_scan_interval = 25;
// Content outside the register window (see AmiberryAutoCropOutsideRetention):
// a side grows once looks spanning persist_frames, at most gap_frames apart,
// kept finding content past it, so effects shorter than that (Pinball
// Illusions' 0.3 s full-width flashes) never resize the picture; a side lets
// go after expiry_frames without content past the register window, which
// bridges the word gaps of a scroller in the side borders (#2758). gap_frames
// covers the trigger back-off plus the check interval between looks at
// animated content.
constexpr AmiberryAutoCropOutsideTiming auto_crop_outside_timing = { 25, 15, 75 };
// The outside-region change check runs on every third frame only. Growth waits
// for outside content to persist and shrinking for it to stay gone, so a
// check on every frame bought no earlier crop change, only cost. Odd, so
// successive checks alternate interlace field parity.
constexpr unsigned auto_crop_outside_check_interval = 3;

struct AutoCropVisibleState {
	const SDL_Surface* surface = nullptr;
	int surface_w = 0;
	int surface_h = 0;
	SDL_Rect source_rect{};
	SDL_Rect visible_rect{};
	int hres = 0;
	int vres = 0;
	AmiberryAutoCropBorderColors border{};
	bool source_left_is_sprite = false;
	bool source_right_is_sprite = false;
	AmiberryAutoCropHorizontalEvidence sprite_zero{};
	AmiberryAutoCropOutsideRetention retention{};
	bool valid = false;
};

static int auto_crop_source_origin_x;
static int auto_crop_source_origin_y;
static bool auto_crop_source_origin_valid;

static int auto_crop_rect_right(const SDL_Rect& rect)
{
	return rect.x + rect.w;
}

static int auto_crop_rect_bottom(const SDL_Rect& rect)
{
	return rect.y + rect.h;
}

static bool auto_crop_rect_equals(const SDL_Rect& a, const SDL_Rect& b)
{
	return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool auto_crop_rect_contains(const SDL_Rect& outer, const SDL_Rect& inner)
{
	return outer.x <= inner.x
		&& outer.y <= inner.y
		&& auto_crop_rect_right(outer) >= auto_crop_rect_right(inner)
		&& auto_crop_rect_bottom(outer) >= auto_crop_rect_bottom(inner);
}

static bool auto_crop_rect_grows_beyond(const SDL_Rect& rect, const SDL_Rect& previous)
{
	return auto_crop_rect_contains(rect, previous) && !auto_crop_rect_equals(rect, previous);
}

static bool auto_crop_rect_reveals_new_edges(const SDL_Rect& rect, const SDL_Rect& previous)
{
	return rect.x < previous.x
		|| rect.y < previous.y
		|| auto_crop_rect_right(rect) > auto_crop_rect_right(previous)
		|| auto_crop_rect_bottom(rect) > auto_crop_rect_bottom(previous);
}

static SDL_Rect auto_crop_rect_union(const SDL_Rect& a, const SDL_Rect& b)
{
	const int x = std::min(a.x, b.x);
	const int y = std::min(a.y, b.y);
	const int right = std::max(auto_crop_rect_right(a), auto_crop_rect_right(b));
	const int bottom = std::max(auto_crop_rect_bottom(a), auto_crop_rect_bottom(b));
	return { x, y, right - x, bottom - y };
}

static void clamp_auto_crop_rect(const SDL_Surface* surface, SDL_Rect& rect)
{
	if (!surface || surface->w <= 0 || surface->h <= 0) {
		rect = {};
		return;
	}

	if (rect.w <= 0 || rect.h <= 0 || rect.x >= surface->w || rect.y >= surface->h) {
		rect = { 0, 0, surface->w, surface->h };
		return;
	}

	if (rect.x < 0) {
		rect.w += rect.x;
		rect.x = 0;
	}
	if (rect.y < 0) {
		rect.h += rect.y;
		rect.y = 0;
	}
	if (rect.w <= 0 || rect.h <= 0) {
		rect = { 0, 0, surface->w, surface->h };
		return;
	}
	if (auto_crop_rect_right(rect) > surface->w) {
		rect.w = surface->w - rect.x;
	}
	if (auto_crop_rect_bottom(rect) > surface->h) {
		rect.h = surface->h - rect.y;
	}
}

static bool get_auto_crop_pixel_buffer(const SDL_Surface* surface,
	AmiberryAutoCropPixelBuffer& buffer)
{
	if (!surface || !surface->pixels || surface->w <= 0 || surface->h <= 0) {
		return false;
	}
	const int bytes_per_pixel = SDL_BYTESPERPIXEL(surface->format);
	if (bytes_per_pixel <= 0 || bytes_per_pixel > static_cast<int>(sizeof(uint32_t))) {
		return false;
	}
	const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(surface->format);
	if (!details) {
		return false;
	}
	buffer = {
		static_cast<const uint8_t*>(surface->pixels),
		surface->w,
		surface->h,
		surface->pitch,
		bytes_per_pixel,
		details->Rmask | details->Gmask | details->Bmask
	};
	return true;
}

static void expand_auto_crop_rect_to_visible_content(const SDL_Surface* surface,
	SDL_Rect& rect, const int hres, const int vres, const bool interlaced,
	AmiberryAutoCropScanState& scan_state)
{
	clamp_auto_crop_rect(surface, rect);
	if (rect.w <= 0 || rect.h <= 0) {
		return;
	}

	AmiberryAutoCropPixelBuffer buffer;
	if (!get_auto_crop_pixel_buffer(surface, buffer)) {
		return;
	}
	AmiberryAutoCropRect visible_rect = { rect.x, rect.y, rect.w, rect.h };
	if (amiberry_auto_crop_expand_to_visible_content(buffer,
		amiberry_auto_crop_surface_pixels(auto_crop_min_outside_pixels, hres, vres),
		interlaced, visible_rect, scan_state)) {
		rect = { visible_rect.x, visible_rect.y, visible_rect.w, visible_rect.h };
	}
}

static void preserve_auto_crop_visible_content(const SDL_Surface* surface,
	const SDL_Rect& source_rect, SDL_Rect& visible_rect, const int hres,
	const int vres, const AmiberryAutoCropBorderColors& border,
	const bool source_left_is_sprite, const bool source_right_is_sprite,
	const AmiberryAutoCropHorizontalEvidence& sprite_zero,
	AutoCropVisibleState& state, const bool reset, const unsigned frame)
{
	if (!surface || surface->w <= 0 || surface->h <= 0
		|| source_rect.w <= 0 || source_rect.h <= 0
		|| visible_rect.w <= 0 || visible_rect.h <= 0) {
		state = {};
		return;
	}

	const bool presentation_changed = state.surface != surface
		|| state.surface_w != surface->w
		|| state.surface_h != surface->h
		|| state.hres != hres
		|| state.vres != vres;
	const bool border_changed = amiberry_auto_crop_border_state_changed(
		state.border, border);
	if (!reset && state.valid && !presentation_changed && !border_changed) {
		const AmiberryAutoCropRect previous_source = {
			state.source_rect.x, state.source_rect.y,
			state.source_rect.w, state.source_rect.h
		};
		const AmiberryAutoCropRect current_source = {
			source_rect.x, source_rect.y, source_rect.w, source_rect.h
		};
		const AmiberryAutoCropRect previous_rect = {
			state.visible_rect.x, state.visible_rect.y,
			state.visible_rect.w, state.visible_rect.h
		};
		AmiberryAutoCropRect current_rect = {
			visible_rect.x, visible_rect.y, visible_rect.w, visible_rect.h
		};
		const int horizontal_tolerance = auto_crop_horizontal_jitter_tolerance
			<< std::clamp(hres, RES_LORES, RES_SUPERHIRES);
		const int vertical_tolerance = auto_crop_guard_top_base_tolerance
			<< std::clamp(vres, VRES_NONDOUBLE, VRES_DOUBLE);
		AmiberryAutoCropPixelBuffer buffer;
		if (amiberry_auto_crop_should_preserve_vertical_translation(
			current_source, previous_rect, current_rect, vertical_tolerance)) {
			// A prior frame established a same-size vertical translation. Do not
			// union it back with the unchanged source on the following frame.
			visible_rect = state.visible_rect;
			return;
		}
		if (auto_crop_rect_equals(state.source_rect, source_rect)
			&& border.count > 0 && get_auto_crop_pixel_buffer(surface, buffer)
			&& amiberry_auto_crop_stabilize_vertical_transition(
				buffer,
				amiberry_auto_crop_surface_pixels(auto_crop_min_outside_pixels, hres, vres),
				previous_rect, current_rect, border, vertical_tolerance)) {
			visible_rect = { current_rect.x, current_rect.y,
				current_rect.w, current_rect.h };
			state.visible_rect = visible_rect;
			amiberry_auto_crop_retention_reset(state.retention, current_rect, frame);
			state.source_left_is_sprite = source_left_is_sprite;
			state.source_right_is_sprite = source_right_is_sprite;
			state.sprite_zero = sprite_zero;
			return;
		}
		if (amiberry_auto_crop_should_preserve_horizontal_jitter(
			previous_source, current_source, previous_rect, current_rect,
			state.source_left_is_sprite, state.source_right_is_sprite,
			source_left_is_sprite, source_right_is_sprite, horizontal_tolerance)
			|| amiberry_auto_crop_should_preserve_sprite_zero_scan_jitter(
				previous_source, current_source, previous_rect, current_rect,
				state.sprite_zero, sprite_zero, horizontal_tolerance)) {
			// Hardware sprites can move a crop edge by a pixel or two as they
			// reach or leave a screen edge. Keep the previous final crop so
			// pointer motion does not pan or resize the presentation.
			visible_rect = state.visible_rect;
			return;
		}
	}

	const bool source_changed = presentation_changed
		|| !auto_crop_rect_equals(state.source_rect, source_rect)
		|| border_changed;
	if (reset || source_changed || !state.valid) {
		state = {};
		state.surface = surface;
		state.surface_w = surface->w;
		state.surface_h = surface->h;
		state.source_rect = source_rect;
		state.visible_rect = visible_rect;
		state.hres = hres;
		state.vres = vres;
		state.border = border;
		state.source_left_is_sprite = source_left_is_sprite;
		state.source_right_is_sprite = source_right_is_sprite;
		state.sprite_zero = sprite_zero;
		state.valid = true;
		amiberry_auto_crop_retention_reset(state.retention,
			{ visible_rect.x, visible_rect.y, visible_rect.w, visible_rect.h }, frame);
		return;
	}

	// Pixel content beyond DIW/bitplane limits may be intermittent (sprites,
	// raster effects, scrollers in the border, blank frames between screens).
	// Keep a side once content past it persisted, until that side has shown
	// nothing past the register window for a while or the hardware geometry
	// or border color changes.
	AmiberryAutoCropRect kept = {
		visible_rect.x, visible_rect.y, visible_rect.w, visible_rect.h
	};
	amiberry_auto_crop_retain_outside_content(state.retention,
		{ source_rect.x, source_rect.y, source_rect.w, source_rect.h }, kept, frame,
		auto_crop_outside_timing);
	visible_rect = { kept.x, kept.y, kept.w, kept.h };
	clamp_auto_crop_rect(surface, visible_rect);
	state.visible_rect = visible_rect;
	state.source_left_is_sprite = source_left_is_sprite;
	state.source_right_is_sprite = source_right_is_sprite;
	state.sprite_zero = sprite_zero;
	if (border.count > 0) {
		state.border = border;
	}
}

static int auto_crop_minimum_width(const int hres)
{
	const int clamped_hres = std::clamp(hres, RES_LORES, RES_SUPERHIRES);
	return auto_crop_base_width << clamped_hres;
}

void auto_crop_display_dimensions(const int w, const int h, const int hres,
	const int vres, const bool is_ntsc, int& display_w, int& display_h)
{
	display_w = w;
	display_h = h;

	if (vres == VRES_NONDOUBLE) {
		if (hres == RES_HIRES || hres == RES_SUPERHIRES) {
			display_h *= 2;
		}
	} else {
		if (hres == RES_LORES) {
			display_w *= 2;
		}
	}

	if (is_ntsc) {
		display_h = display_h * 6 / 5;
	}
}

static bool auto_crop_uses_cinematic_minimum(const SDL_Rect& rect,
	const int hres, const int vres, const bool is_ntsc)
{
	const int clamped_hres = std::clamp(hres, RES_LORES, RES_SUPERHIRES);
	const int min_w = auto_crop_base_width << clamped_hres;
	const int width_tolerance = auto_crop_full_width_tolerance << clamped_hres;
	if (rect.w < min_w - width_tolerance || rect.h <= 0) {
		return false;
	}

	int display_w, display_h;
	auto_crop_display_dimensions(rect.w, rect.h, hres, vres, is_ntsc, display_w, display_h);
	return display_h > 0 && display_w * auto_crop_wide_aspect_h >= display_h * auto_crop_wide_aspect_w;
}

static int auto_crop_minimum_height(const bool use_cinematic_minimum, const int vres)
{
	const int base_height = use_cinematic_minimum ? auto_crop_cinematic_min_height : auto_crop_normal_min_height;
	return vres > VRES_NONDOUBLE ? base_height << 1 : base_height;
}

static int auto_crop_guard_height(const int vres, const bool is_ntsc)
{
	const int base_height = is_ntsc ? auto_crop_ntsc_guard_height : auto_crop_pal_guard_height;
	return vres > VRES_NONDOUBLE ? base_height << 1 : base_height;
}

static int auto_crop_guard_top_tolerance(const int vres)
{
	return vres > VRES_NONDOUBLE ? auto_crop_guard_top_base_tolerance << 1 : auto_crop_guard_top_base_tolerance;
}

static int auto_crop_expanded_origin(const int pos, const int size, const int min_size,
	const int limit, const int preferred_pos, const bool has_preferred)
{
	if (min_size <= size || limit <= 0) {
		return pos;
	}

	const int expanded_size = std::min(min_size, limit);
	const int min_origin = pos + size - expanded_size;
	const int max_origin = pos;
	const int centered_origin = pos - (expanded_size - size) / 2;
	const int wanted_origin = has_preferred ? preferred_pos : centered_origin;
	int origin = std::clamp(wanted_origin, min_origin, max_origin);
	origin = std::clamp(origin, 0, limit - expanded_size);
	return origin;
}

static void expand_auto_crop_rect_to_minimum(const SDL_Surface* surface, SDL_Rect& rect,
	const int hres, const int vres, const bool is_ntsc, const SDL_Rect* preferred_rect)
{
	if (!surface || surface->w <= 0 || surface->h <= 0 || rect.w <= 0 || rect.h <= 0) {
		return;
	}

	const int surface_w = surface->w;
	const int surface_h = surface->h;
	const int min_w = std::min(auto_crop_minimum_width(hres), surface_w);
	const bool use_cinematic_minimum = auto_crop_uses_cinematic_minimum(rect, hres, vres, is_ntsc);
	const int min_h = std::min(auto_crop_minimum_height(use_cinematic_minimum, vres), surface_h);
	const int preferred_x = preferred_rect ? preferred_rect->x : 0;
	const int preferred_y = preferred_rect ? preferred_rect->y : 0;
	const bool has_preferred = preferred_rect && preferred_rect->w > 0 && preferred_rect->h > 0;

	const int x = auto_crop_expanded_origin(rect.x, rect.w, min_w, surface_w, preferred_x, has_preferred);
	const int y = auto_crop_expanded_origin(rect.y, rect.h, min_h, surface_h, preferred_y,
		has_preferred && !use_cinematic_minimum);
	rect.x = x;
	rect.y = y;
	rect.w = std::max(rect.w, min_w);
	rect.h = std::max(rect.h, min_h);
	clamp_auto_crop_rect(surface, rect);
}

static void preserve_auto_crop_bottom_edge(const SDL_Surface* surface, SDL_Rect& rect,
	const int vres, const bool is_ntsc, const SDL_Rect& guard_rect, const bool guard_valid)
{
	if (!surface || surface->h <= 0 || rect.h <= 0 || !guard_valid || guard_rect.h <= 0) {
		return;
	}

	const int surface_h = surface->h;
	if (rect.y > guard_rect.y + auto_crop_guard_top_tolerance(vres)) {
		return;
	}

	const int guard_h = std::min(auto_crop_guard_height(vres, is_ntsc), surface_h);
	if (rect.h >= guard_h) {
		return;
	}

	const int previous_bottom = auto_crop_rect_bottom(guard_rect);
	const int rect_bottom = auto_crop_rect_bottom(rect);
	if (rect_bottom >= previous_bottom) {
		return;
	}

	const int guarded_bottom = std::min({ previous_bottom, surface_h, rect.y + guard_h });
	if (guarded_bottom > rect_bottom) {
		rect.h = guarded_bottom - rect.y;
		clamp_auto_crop_rect(surface, rect);
	}
}

void apply_auto_crop_policy(const SDL_Surface* surface, SDL_Rect& rect,
	const int hres, const int vres, const bool is_ntsc, AutoCropState& state, const bool reset)
{
	clamp_auto_crop_rect(surface, rect);
	if (rect.w <= 0 || rect.h <= 0) {
		return;
	}

	const int surface_w = surface->w;
	const int surface_h = surface->h;
	const bool surface_changed = state.surface != surface
		|| state.surface_w != surface_w
		|| state.surface_h != surface_h;
	if (reset || surface_changed || !state.valid) {
		state = {};
		state.surface = surface;
		state.surface_w = surface_w;
		state.surface_h = surface_h;
		expand_auto_crop_rect_to_minimum(surface, rect, hres, vres, is_ntsc, nullptr);
		state.rect = rect;
		state.guard_rect = rect;
		state.valid = true;
		state.guard_valid = true;
		return;
	}

	expand_auto_crop_rect_to_minimum(surface, rect, hres, vres, is_ntsc, &state.rect);
	preserve_auto_crop_bottom_edge(surface, rect, vres, is_ntsc, state.guard_rect, state.guard_valid);
	if (auto_crop_rect_equals(rect, state.rect)) {
		state.shrink_frames = 0;
		state.pending_valid = false;
		return;
	}

	if (auto_crop_rect_grows_beyond(rect, state.rect)) {
		state.rect = rect;
		state.guard_rect = rect;
		state.guard_valid = true;
		state.shrink_frames = 0;
		state.pending_valid = false;
		return;
	}

	if (auto_crop_rect_reveals_new_edges(rect, state.rect)) {
		rect = auto_crop_rect_union(rect, state.rect);
		clamp_auto_crop_rect(surface, rect);
		state.rect = rect;
		state.guard_rect = rect;
		state.guard_valid = true;
		state.shrink_frames = 0;
		state.pending_valid = false;
		return;
	}

	if (!state.pending_valid || !auto_crop_rect_equals(rect, state.pending_rect)) {
		state.pending_rect = rect;
		state.pending_valid = true;
		state.shrink_frames = 1;
	} else {
		state.shrink_frames++;
	}

	if (state.shrink_frames >= auto_crop_shrink_stable_frames) {
		state.rect = rect;
		state.shrink_frames = 0;
		state.pending_valid = false;
	} else {
		rect = state.rect;
	}
}

static int dx = 0, dy = 0;
const char* sdl_video_driver;
bool gl_renderer_demoted = false;
bool kmsdrm_detected = false;
bool no_wm_detected = false;

#if defined(__unix__) && !defined(__ANDROID__)
namespace {
// Leading fields of Xlib's XErrorEvent; declared here so the probe below
// needs no X11 headers at build time.
struct XErrorEventHead {
	int type;
	void* display;
	unsigned long resourceid;
	unsigned long serial;
	unsigned char error_code;
	unsigned char request_code;
	unsigned char minor_code;
};

int x11_wm_probe_error = 0;

int x11_wm_probe_error_handler(void*, XErrorEventHead* event)
{
	x11_wm_probe_error = event->error_code;
	return 0;
}

// Returns 1 when a window manager runs on $DISPLAY, 0 when none does, and
// -1 when the probe can't tell (libX11 or the display unavailable).
// A window manager is the client holding SubstructureRedirect on the root
// window, and the X server grants that selection to one client only, so
// asking for it fails with BadAccess whenever any WM is active (EWMH or
// not, including XWayland's). The probe uses its own connection; closing
// it drops the selection again when no WM was running. libX11 is resolved
// at runtime because SDL's x11 driver has already loaded it.
int probe_x11_window_manager()
{
	void* lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
	if (!lib) lib = dlopen("libX11.so.6", RTLD_LAZY);
	if (!lib) return -1;

	using ErrorHandler = int (*)(void*, XErrorEventHead*);
	const auto open_display = reinterpret_cast<void* (*)(const char*)>(dlsym(lib, "XOpenDisplay"));
	const auto close_display = reinterpret_cast<int (*)(void*)>(dlsym(lib, "XCloseDisplay"));
	const auto default_root_window = reinterpret_cast<unsigned long (*)(void*)>(dlsym(lib, "XDefaultRootWindow"));
	const auto select_input = reinterpret_cast<int (*)(void*, unsigned long, long)>(dlsym(lib, "XSelectInput"));
	const auto sync = reinterpret_cast<int (*)(void*, int)>(dlsym(lib, "XSync"));
	const auto set_error_handler = reinterpret_cast<ErrorHandler (*)(ErrorHandler)>(dlsym(lib, "XSetErrorHandler"));
	if (!open_display || !close_display || !default_root_window || !select_input || !sync || !set_error_handler)
		return -1;

	void* display = open_display(nullptr);
	if (!display) return -1;

	constexpr long substructure_redirect_mask = 1L << 20;
	constexpr int bad_access = 10;
	x11_wm_probe_error = 0;
	const ErrorHandler previous_handler = set_error_handler(x11_wm_probe_error_handler);
	select_input(display, default_root_window(display), substructure_redirect_mask);
	sync(display, 0);
	set_error_handler(previous_handler);
	close_display(display);

	if (x11_wm_probe_error == 0) return 0;
	return x11_wm_probe_error == bad_access ? 1 : -1;
}
}
#endif

// Detect when we're running without a window manager. This covers two cases:
//   1. KMSDRM — inherently WM-less (console framebuffer / direct-to-display)
//   2. x11 without a WM — e.g. kiosk-style setups like Batocera
// Without a WM, separate windows can't be properly focus/stacking-managed,
// so we must reuse a single shared window for both emulation and GUI
// (see #1962).
//
// Self-contained: probes SDL's current video driver itself, so callers
// don't need to set kmsdrm_detected first. Sets BOTH kmsdrm_detected and
// no_wm_detected when KMSDRM is the driver. Idempotent — once a definitive
// detection has been made, subsequent calls are no-ops. If SDL video isn't
// initialized yet (driver is null), the call is a no-op so a later call
// can retry.
//
// Override via AMIBERRY_NO_WM env var: "1" forces on, "0" forces off.
// KMSDRM is never overridable.
void detect_no_wm()
{
	static bool already_detected = false;
	if (already_detected) return;

	const char* driver = SDL_GetCurrentVideoDriver();
	if (!driver) {
		// SDL video not yet initialized — don't lock in a (false) result;
		// allow a subsequent call to do real detection.
		return;
	}

	// KMSDRM is always WM-less by definition — not overridable, as the
	// emulator physically cannot run with separate windows under KMSDRM.
	if (strcmpi(driver, "KMSDRM") == 0) {
		kmsdrm_detected = true;
		no_wm_detected = true;
		already_detected = true;
		return;
	}

	already_detected = true;

	// Explicit override for non-KMSDRM platforms. Useful when the heuristic
	// below gets it wrong (e.g. a user wants to test shared-window mode on
	// a standard desktop, or Batocera ships a build that does export some
	// session env var).
	const char* override_env = getenv("AMIBERRY_NO_WM");
	if (override_env) {
		if (strcmp(override_env, "1") == 0) {
			no_wm_detected = true;
			write_log("AMIBERRY_NO_WM=1: forcing shared-window mode (driver=%s)\n", driver);
			return;
		}
		if (strcmp(override_env, "0") == 0) {
			write_log("AMIBERRY_NO_WM=0: skipping no-WM auto-detection (driver=%s)\n", driver);
			return;
		}
	}

	// Auto-detection only applies to the x11 driver; macOS, Windows and
	// Wayland always have a window manager.
	if (strcmpi(driver, "x11") != 0)
		return;

#if defined(__unix__) && !defined(__ANDROID__)
	// Ask the X server whether a window manager is running. Session env
	// vars are not reliable for this: startx/xinit sessions with a plain WM
	// (Openbox, twm, ...) often export none of them (#2621).
	const int wm_probe = probe_x11_window_manager();
	if (wm_probe >= 0) {
		no_wm_detected = wm_probe == 0;
		if (no_wm_detected)
			write_log("x11 without window manager detected (driver=%s) — using shared-window mode for GUI (set AMIBERRY_NO_WM=0 to disable)\n", driver);
		return;
	}
	write_log("x11 window manager probe unavailable — falling back to desktop session env vars\n");
#endif

	// Fallback heuristic when the X server can't be queried: assume no WM
	// unless a desktop-session env var is set.
	auto env_set = [](const char* name) {
		const char* v = getenv(name);
		return v && *v;
	};

	// Common desktop-session / WM env vars.
	if (env_set("XDG_CURRENT_DESKTOP") || env_set("DESKTOP_SESSION")
		|| env_set("GNOME_DESKTOP_SESSION_ID") || env_set("KDE_FULL_SESSION")
		|| env_set("XFCE4_SESSION") || env_set("MATE_DESKTOP_SESSION_ID")
		|| env_set("LXQT_SESSION_CONFIG") || env_set("SWAYSOCK")
		|| env_set("I3SOCK") || env_set("HYPRLAND_INSTANCE_SIGNATURE")) {
		return;
	}

	no_wm_detected = true;
	write_log("x11 without window manager detected (driver=%s) — using shared-window mode for GUI (set AMIBERRY_NO_WM=0 to disable)\n", driver);
}

bool get_kmsdrm_drawable_size(SDL_Window* window, int* width, int* height)
{
	if (!kmsdrm_detected)
		return false;

	int window_width = 0;
	int window_height = 0;
	SDL_GetWindowSize(window, &window_width, &window_height);

	// SDL's KMSDRM pixel size can include a display scale that must not be
	// applied to the direct-to-display output. Check once per window so the
	// diagnostic does not add another SDL query to every rendered frame.
	static SDL_Window* checked_window = nullptr;
	if (checked_window != window) {
		int pixel_width = 0;
		int pixel_height = 0;
		SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height);
		if ((pixel_width != 0 && pixel_width != window_width) ||
			(pixel_height != 0 && pixel_height != window_height)) {
			write_log("KMSDRM: using window size as drawable size (window=%dx%d pixels=%dx%d)\n",
				window_width, window_height, pixel_width, pixel_height);
		}
		checked_window = window;
	}

	*width = window_width;
	*height = window_height;
	return true;
}

SDL_PixelFormat pixel_format = SDL_PIXELFORMAT_ABGR8888;

SDL_Surface* create_native_surface(const int width, const int height)
{
#ifdef USE_OPENGL
	if (get_opengl_renderer()) {
		if (SDL_Surface* surface = dmabuf_surface_create(width, height, pixel_format))
			return surface;
	}
#endif
	return SDL_CreateSurface(width, height, pixel_format);
}

static frame_time_t last_synctime;

std::unique_ptr<IRenderer> g_renderer;

static SDL_Surface* current_screenshot = nullptr;
std::string screenshot_filename;
FILE* screenshot_file = nullptr;
int delay_savestate_frame = 0;

static std::string make_gui_runtime_id()
{
	const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
	const auto random = std::random_device{}();
	return std::to_string(now) + "-" + std::to_string(random);
}

static AmiberryGuiGeometryState gui_geometry_state(make_gui_runtime_id());
static std::atomic<std::uint64_t> gui_capture_sequence{0};
#endif

struct MultiDisplay Displays[MAX_DISPLAYS + 1];
struct AmigaMonitor AMonitors[MAX_AMIGAMONITORS];

void updatepicasso96(struct AmigaMonitor* mon);

#include "gfx_platform_internal.h"

int window_led_drives, window_led_drives_end;
int window_led_hd, window_led_hd_end;
int window_led_joys, window_led_joys_end, window_led_joy_start;
int window_led_msg, window_led_msg_end, window_led_msg_start;

int wasfs[2];
const TCHAR* wasfsname[2] = { _T("FullScreenMode"), _T("FullScreenModeRTG") };

int default_freq = 60;

int vsync_activeheight, vsync_totalheight;
float vsync_vblank, vsync_hblank;
bool beamracer_debug;
bool gfx_hdr;

// TODO: These are WinUAE stubs. With threaded Vulkan rendering, surface
// lifecycle in doInit should be protected if concurrent access is possible.
// Currently mitigated by skipping surface recreation when dimensions match.
void gfx_lock()
{
}
void gfx_unlock()
{
}

#ifdef AMIBERRY
float amiberry_getrefreshrate(const int monid)
{
	int count = 0;
	SDL_DisplayID* displays = SDL_GetDisplays(&count);
	if (!displays || monid >= count)
	{
		SDL_free(displays);
		write_log("SDL_GetDisplays failed or monid out of range\n");
		return 0;
	}
	const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displays[monid]);
	SDL_free(displays);
	if (!mode)
	{
		write_log("SDL_GetCurrentDisplayMode failed: %s\n", SDL_GetError());
		return 0;
	}
	return mode->refresh_rate;
}

// Returns the SDL_DisplayID (as uint32_t) of the display hosting the emulator
// window (tracks window drags across monitors), falling back to the configured
// display, then to SDL display 0. Returns 0 if nothing is usable yet.
uint32_t amiberry_get_active_display_id(const int monid)
{
	if (monid >= 0 && monid < MAX_AMIGAMONITORS) {
		const AmigaMonitor* mon = &AMonitors[monid];
		if (mon->amiga_window) {
			const SDL_DisplayID id = SDL_GetDisplayForWindow(mon->amiga_window);
			if (id)
				return static_cast<uint32_t>(id);
		}
	}
	const struct MultiDisplay* md = getdisplay(&currprefs, monid >= 0 ? monid : 0);
	if (md && md->display_id)
		return static_cast<uint32_t>(md->display_id);
	return 0;
}

// Returns the current refresh rate for the given SDL_DisplayID, or 0.0f if
// the display isn't known to SDL. Separated from id resolution so callers can
// key a cache on the display id cheaply without re-probing the refresh.
float amiberry_get_refreshrate_for_display_id(const uint32_t display_id)
{
	if (!display_id)
		return 0.0f;
	const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(static_cast<SDL_DisplayID>(display_id));
	return mode ? mode->refresh_rate : 0.0f;
}

// Returns the current refresh rate of the display actually hosting the
// emulator window. Retained for callers that don't track the display id.
float amiberry_get_active_display_refreshrate(const int monid)
{
	return amiberry_get_refreshrate_for_display_id(amiberry_get_active_display_id(monid));
}

void GetWindowRect(SDL_Window* window, SDL_Rect* rect)
{
	SDL_GetWindowPosition(window, &rect->x, &rect->y);
	SDL_GetWindowSize(window, &rect->w, &rect->h);
}

bool MonitorFromPoint(const SDL_Point pt)
{
	SDL_Rect display_bounds;
	bool point_in_display = false;
	int count = 0;
	SDL_DisplayID* displays = SDL_GetDisplays(&count);
	if (displays) {
		for (int i = 0; i < count; ++i) {
			if (SDL_GetDisplayBounds(displays[i], &display_bounds)) {
				if (SDL_PointInRect(&pt, &display_bounds)) {
					point_in_display = true;
					break;
				}
			}
		}
		SDL_free(displays);
	}
	return point_in_display;
}

#endif

#ifdef AMIBERRY
bool vkbd_allowed(const int monid)
{
	return currprefs.vkbd_enabled;
}

static bool zero_copy_saw_overlay[MAX_AMIGAMONITORS];

static bool amiberry_renderframe(const int monid, int mode, int immediate)
{
	// Skip all rendering if in headless mode
	if (currprefs.headless) {
		return amiga_surface != nullptr;
	}
	if (gfx_platform_skip_renderframe(monid, mode, immediate))
		return amiga_surface != nullptr;

	const amigadisplay* ad = &adisplays[monid];
	// Unified OSD update: handle both native (CHIPSET) and RTG modes
	if (((currprefs.leds_on_screen & STATUSLINE_CHIPSET) && !ad->picasso_on) ||
		((currprefs.leds_on_screen & STATUSLINE_RTG) && ad->picasso_on))
	{
		update_leds(monid);
	}
	// A feature overlay starts and stops without a mode change. Rebind the
	// surface so zero-copy gives way to the copy path while it is shown.
	if (AMonitors[monid].screen_is_picasso && p96_is_zero_copy_enabled(monid)) {
		const bool overlay = p96_overlay_active();
		if (overlay != zero_copy_saw_overlay[monid]) {
			zero_copy_saw_overlay[monid] = overlay;
			const_cast<amigadisplay*>(ad)->picasso_zero_copy_update_needed = true;
		}
	}
	// Consume the zero-copy refresh request. The flag is set by picasso96
	// state changes (SetGC, SetDisplay, SetPanning, SetSplitPosition) and by
	// the overlay check above, and forces the host surface binding to follow
	// the current Amiga VRAM address. This is orthogonal to the threaded CPU.
	if (ad->picasso_zero_copy_update_needed) {
		const_cast<amigadisplay*>(ad)->picasso_zero_copy_update_needed = false;
		if (p96_is_zero_copy_enabled(monid)) {
			target_graphics_buffer_update(monid, true);
		}
	}
	IRenderer* renderer = get_renderer(monid);
	return renderer ? renderer->render_frame(monid, mode, immediate) : false;
}

void flush_screen(struct vidbuffer* vb, int y_start, int y_end)
{
	AmigaMonitor* mon = &AMonitors[vb->monitor_id];
	amiberry_mark_rtg_full_render(mon);
}

static void amiberry_refresh(const int monid)
{
	amiberry_renderframe(monid, 1, 1);
	IRenderer* renderer = get_renderer(monid);
	if (renderer)
		renderer->present_frame(monid, 0);
}
#endif //AMIBERRY

void getgfxoffset(const int monid, float* dxp, float* dyp, float* mxp, float* myp)
{
	const amigadisplay* ad = &adisplays[monid];
	float dx = 0, dy = 0, mx = 1.0f, my = 1.0f;
	float src_w = 0, src_h = 0;
	float src_x = 0, src_y = 0;

	IRenderer* renderer = get_renderer(monid);
	SDL_Surface* surface = get_amiga_surface(monid);
	if (surface) {
		AmiberryGfxRect source{0, 0, surface->w, surface->h};
		if (!ad->picasso_on && renderer) {
			// Map against the region actually presented. Manual crop and the
			// full-window nominal crop sample a sub-rect just like auto-crop;
			// using the whole surface there skews pointer scale and origin.
			const SDL_Rect& cr = renderer->crop_rect;
			source = amiberry_gfx_presented_source_rect({cr.x, cr.y, cr.w, cr.h},
				surface->w, surface->h);
		}
		src_x = static_cast<float>(source.x);
		src_y = static_cast<float>(source.y);
		src_w = static_cast<float>(source.w);
		src_h = static_cast<float>(source.h);
	}

	if (renderer)
		renderer->get_gfx_offset(monid, src_w, src_h, src_x, src_y, &dx, &dy, &mx, &my);

	*dxp = dx;
	*dyp = dy;
	*mxp = 1.0f / mx;
	*myp = 1.0f / my;
}

bool getgfxwindowscale(const int monid, float* sxp, float* syp)
{
	*sxp = 1.0f;
	*syp = 1.0f;
	float dx, dy, mx, my;
	getgfxoffset(monid, &dx, &dy, &mx, &my);
	if (!(mx > 0.0f) || !(my > 0.0f))
		return false;
	// getgfxoffset() yields source pixels per presentation unit; pointer input
	// reaches presentation units the same way as below.
	float sx = 1.0f / mx;
	float sy = 1.0f / my;
	const AmigaMonitor* mon = &AMonitors[monid];
	if (mon->amiga_renderer) {
		float x0, y0, x1, y1;
		if (!SDL_RenderCoordinatesToWindow(mon->amiga_renderer, 0.0f, 0.0f, &x0, &y0)
			|| !SDL_RenderCoordinatesToWindow(mon->amiga_renderer, 1.0f, 1.0f, &x1, &y1))
			return false;
		sx *= x1 - x0;
		sy *= y1 - y0;
	} else {
		sx /= mon->hidpi_scale_x;
		sy /= mon->hidpi_scale_y;
	}
	if (!(sx > 0.0f) || !(sy > 0.0f))
		return false;
	*sxp = sx;
	*syp = sy;
	return true;
}

bool getgfxsourceorigin(const int monid, int* xp, int* yp)
{
	*xp = 0;
	*yp = 0;
#ifdef AMIBERRY
	const amigadisplay* ad = &adisplays[monid];
	if (monid == 0 && amiberry_gfx_auto_crop_active() && !ad->picasso_on
		&& auto_crop_source_origin_valid) {
		// Mousehack needs the native display origin before auto-crop policy
		// expansion. The final renderer crop may include extra guard area,
		// which is presentation padding rather than part of the Amiga screen.
		*xp = auto_crop_source_origin_x;
		*yp = auto_crop_source_origin_y;
		return true;
	}
#endif
	return false;
}


bool render_screen(const int monid, const int mode, const bool immediate)
{
	// Skip if headless mode
	if (currprefs.headless) {
		return true;
	}

	struct AmigaMonitor* mon = &AMonitors[monid];
	const struct amigadisplay* ad = &adisplays[monid];
	int cnt;

	mon->render_ok = false;
	if (ad->picasso_on || monitor_off) {
		return mon->render_ok;
	}
	cnt = 0;
	while (mon->wait_render) {
		sleep_millis(1);
		cnt++;
		if (cnt > 500) {
			return mon->render_ok;
		}
	}
	const frame_time_t perf_t0 = read_processor_time();
	mon->render_ok = amiberry_renderframe(monid, mode, immediate);
	perf_monitor_add_render(read_processor_time() - perf_t0);
	return mon->render_ok;
}

bool show_screen_maybe(const int monid, const bool show)
{
	const struct amigadisplay* ad = &adisplays[monid];
	const struct apmode* ap = ad->picasso_on ? &currprefs.gfx_apmode[APMODE_RTG] : &currprefs.gfx_apmode[APMODE_NATIVE];
	if (!ap->gfx_vflip || ap->gfx_vsyncmode == 0 || ap->gfx_vsync <= 0) {
		if (show)
			show_screen(monid, 0);
		return false;
	}
	return false;
}

float target_adjust_vblank_hz(const int monid, float hz)
{
	const struct AmigaMonitor* mon = &AMonitors[monid];
	int maxrate;
	if (!currprefs.lightboost_strobo)
		return hz;
	if (isfullscreen() > 0) {
		maxrate = mon->currentmode.freq;
	} else {
		maxrate = deskhz;
	}
	double nhz = hz * 2.0;
	if (nhz >= maxrate - 1 && nhz < maxrate + 1)
		hz -= 0.5f;
	return hz;
}

float calculate_desired_aspect(const AmigaMonitor* mon)
{
	SDL_Surface* surface = get_amiga_surface(mon->monitor_id);

	if (mon->screen_is_picasso && surface) {
		return (float)surface->w / (float)surface->h;
	}

	if (currprefs.gfx_correct_aspect) {
		return 4.0f / 3.0f;
	}

	if (surface) {
		return (float)surface->w / (float)surface->h;
	}

	return 4.0f / 3.0f;
}

float calculate_rtg_integer_scale(int render_width, int render_height,
	int src_width, int src_height, int scale_limit)
{
	if (render_width <= 0 || render_height <= 0 || src_width <= 0 || src_height <= 0) {
		return 1.0f;
	}

	if (scale_limit < 0) {
		scale_limit = 0;
	} else if (scale_limit > 3) {
		scale_limit = 3;
	}

	const int scale_unit = 1 << scale_limit;
	const float fdivx = static_cast<float>(render_width) / static_cast<float>(src_width);
	const float fdivy = static_cast<float>(render_height) / static_cast<float>(src_height);
	float scale = (fdivx < 1.0f || fdivy < 1.0f) ? 1.0f : std::min(fdivx, fdivy);

	const int scale_steps = static_cast<int>(scale * scale_unit);
	scale = static_cast<float>(scale_steps) / static_cast<float>(scale_unit);

	if (fdivx < 1.0f || fdivy < 1.0f) {
		float adjust = 0.5f / static_cast<float>(scale_unit);
		scale = 1.0f;
		float previous_scale = scale;

		for (;;) {
			if (scale <= adjust) {
				adjust /= 2.0f;
				if (adjust < 0.10f) {
					break;
				}
			}
			scale -= adjust;
			if (scale < 0.10f) {
				scale = 0.10f;
				break;
			}
			if (fdivx > 2.0f * scale || fdivy > 2.0f * scale) {
				scale = previous_scale;
				break;
			}
			previous_scale = scale;
		}
	}

	return scale;
}

void show_screen(const int monid, int mode)
{
	// Skip all rendering if headless mode
	if (currprefs.headless) {
		return;
	}

	AmigaMonitor* mon = &AMonitors[monid];
	if (gfx_platform_requires_window() && !mon->amiga_window) {
		return;
	}

	if (mode >= 0 && !mon->render_ok) {
		return;
	}

	IRenderer* renderer = get_renderer(monid);
	if (renderer && !renderer->has_valid_shader()) {
		return;
	}

	if (!renderer) {
		return;
	}

	const frame_time_t perf_t0 = read_processor_time();
	const bool presented = renderer->present_frame(monid, mode);
	perf_monitor_add_present(read_processor_time() - perf_t0);
	if (presented) {
		mon->render_ok = false;
	}
}

int lockscr(struct vidbuffer* vb, bool fullupdate, bool skip)
{
	const struct AmigaMonitor* mon = &AMonitors[vb->monitor_id];
	int ret = 0;

	SDL_Surface* surface = get_amiga_surface(vb->monitor_id);

	// Headless mode has no window but still draws into the frame surface.
	if ((gfx_platform_requires_window() && !mon->amiga_window && !currprefs.headless) || !surface)
		return ret;

	// Ensure blanking limits are open and synchronized at the start of frame locking
	set_custom_limits(-1, -1, -1, -1);

	// A zero-copy RTG surface's pixels are the guest's VRAM. Handing that to the
	// chipset renderer would draw native frames into the RTG screen's bitmap
	// (issue #2392), so refuse the lock until the surface has been rebuilt for
	// native output.
	if (vb->vram_buffer && p96_is_vram_pointer(surface->pixels))
		return ret;

	if (vb->vram_buffer) {
		// Benchmarks have shown that Locking and Unlocking the Texture is slower than just calling UpdateTexture
		// Therefore, this is disabled in Amiberry.
		//
		//SDL_LockTexture(amiga_texture, nullptr, reinterpret_cast<void**>(&vb->bufmem), &vb->rowbytes);

		vb->bufmem = static_cast<uae_u8*>(surface->pixels);
		vb->rowbytes = surface->pitch;
		vb->width_allocated = surface->w;
		vb->height_allocated = surface->h;
		if (vb->bufmem) {
			vb->bufmemend = vb->bufmem + static_cast<size_t>(vb->rowbytes) * vb->height_allocated;
			ret = 1;
		}
	} else {
		ret = 1;
	}
	if (ret) {
		vb->locked = true;
	}
	return ret;
}

static void add_dirty_rect(struct AmigaMonitor* mon, const SDL_Rect& new_rect)
{
	std::lock_guard<std::mutex> lock(mon->dirty_rects_mutex);

	if (!mon->full_render_needed) {
		bool merged = false;
		// Attempt to merge with the last rectangle if they are contiguous.
		if (!mon->dirty_rects.empty()) {
			SDL_Rect& last_rect = mon->dirty_rects.back();
			// Check if new_rect starts exactly where last_rect ends and they have the same width.
			if (last_rect.x == new_rect.x && last_rect.w == new_rect.w && (last_rect.y + last_rect.h) == new_rect.y) {
				// Merge by extending the height of the last rectangle.
				last_rect.h += new_rect.h;
				merged = true;
			}
		}

		if (!merged) {
			// If we have too many separate rectangles, it's more efficient to just do a full update.
			if (mon->dirty_rects.size() > 32) {
				mon->full_render_needed = true;
				mon->dirty_rects.clear();
			} else {
				mon->dirty_rects.push_back(new_rect);
			}
		}
	}

	mon->rtg_render_generation.fetch_add(1, std::memory_order_release);
}

void unlockscr(struct vidbuffer* vb, int y_start, int y_end)
{
	vb->locked = false;
	if (vb->vram_buffer) {
		vb->bufmem = nullptr;
		vb->bufmemend = nullptr;
		// Not using SDL_UnlockTexture due to performance reasons, see lockscr for details
		//SDL_UnlockTexture(amiga_texture);

		// Record the dirty rectangle if y_start and y_end are valid.
		if (y_start >= 0 && y_end >= y_start) {
			AmigaMonitor* mon = &AMonitors[vb->monitor_id];
			SDL_Surface* surface = get_amiga_surface(vb->monitor_id);
			
			int clamped_y_end = y_end;
			if (surface && clamped_y_end >= surface->h) {
				clamped_y_end = surface->h - 1;
			}

			// Clamp width to the current surface width as well.  width_allocated
			// is set by lockscr from the surface that was current at lock time; if
			// the surface has since been recreated (e.g. RTG→native switch in
			// doInit), width_allocated may still reflect the old, larger surface.
			// An unclamped dirty_rect.w feeds SDL_UpdateTexture / glTexSubImage2D
			// which read past the end of the new surface's pixel buffer.
			int clamped_w = vb->width_allocated;
			if (surface && clamped_w > surface->w) {
				clamped_w = surface->w;
			}

			if (clamped_y_end >= y_start) {
				SDL_Rect dirty_rect;
				dirty_rect.x = 0;
				dirty_rect.y = y_start;
				dirty_rect.w = clamped_w;
				dirty_rect.h = clamped_y_end - y_start + 1;

				add_dirty_rect(mon, dirty_rect);
			}
		}
	}
}

void flush_clear_screen(struct vidbuffer* vb)
{
	if (!vb)
		return;

	// Early exit if buffer is not properly initialized
	if (!vb->bufmem || vb->width_allocated <= 0 || vb->height_allocated <= 0)
		return;

	if (lockscr(vb, true, false)) {
		// Use memset for better performance on aligned memory
		const size_t bytes_per_row = vb->width_allocated * vb->pixbytes;
		const size_t total_bytes = bytes_per_row * vb->height_allocated;

		if (vb->rowbytes == bytes_per_row) {
			// Buffer is contiguous, clear it all at once.
			memset(vb->bufmem, 0, total_bytes);
		} else {
			// Buffer is not contiguous, clear row by row.
			for (int y = 0; y < vb->height_allocated; y++)
				memset(static_cast<uae_u8*>(vb->bufmem) + y * vb->rowbytes, 0, bytes_per_row);
		}
		unlockscr(vb, -1, -1);
	}
}

float filterrectmult(int v1, float v2, int dmode)
{
	const float v = v1 / v2;
	const int vv = static_cast<int>(v + 0.5f);
	if (v > 1.5f && vv * v2 <= v1 && vv * (v2 + vv - 1) >= v1) {
		return static_cast<float>(vv);
	}
	if (!dmode) {
		return v;
	}
	if (v > 0.2f && v < 0.3f) {
		return 0.25f;
	}
	if (v > 0.4f && v < 0.6f) {
		return 0.5f;
	}
	return static_cast<float>(static_cast<int>(v + 0.5f));
}

static uae_u8* gfx_lock_picasso2(int monid, bool fullupdate)
{
	struct picasso_vidbuf_description* vidinfo = &picasso_vidinfo[monid];
	uae_u8* p;

	SDL_Surface* surface = get_amiga_surface(monid);
	if (surface == nullptr) {
		return nullptr;
	}

	if (p96_is_zero_copy_surface(monid, surface->pixels)) {
		return nullptr;
	}


	const auto* fmt = SDL_GetPixelFormatDetails(surface->format);
	if (!fmt) {
		write_log("gfx_lock_picasso: SDL_GetPixelFormatDetails failed\n");
		return nullptr;
	}
	vidinfo->pixbytes = fmt->bytes_per_pixel;
	vidinfo->rowbytes = surface->pitch;
	vidinfo->maxwidth = surface->w;
	vidinfo->maxheight = surface->h;
	p = static_cast<uae_u8*>(surface->pixels);
	return p;
}
uae_u8* gfx_lock_picasso(const int monid, bool fullupdate)
{
	struct AmigaMonitor* mon = &AMonitors[monid];
	const SDL_ThreadID self = uae_thread_get_id(nullptr);
	if (mon->rtg_lock_owner.load(std::memory_order_acquire) == self) {
		return mon->rtg_locked_ptr;
	}
	uae_u8* p = gfx_lock_picasso2(monid, fullupdate);
	if (p) {
		mon->rtg_locked = true;
		mon->rtg_locked_ptr = p;
		mon->rtg_lock_owner.store(self, std::memory_order_release);
	}
	return p;
}

void gfx_unlock_picasso(const int monid, const bool dorender)
{
	if (monid < 0 || monid >= MAX_AMIGAMONITORS)
		return;
	struct AmigaMonitor* mon = &AMonitors[monid];

	const SDL_ThreadID self = uae_thread_get_id(nullptr);
	if (mon->rtg_lock_owner.load(std::memory_order_acquire) == self) {
		mon->rtg_locked = false;
		mon->rtg_lock_owner.store(0, std::memory_order_release);
		mon->rtg_render_generation.fetch_add(1, std::memory_order_release);
	}
	if (dorender) {
		if (mon->p96_double_buffer_needs_flushing) {
			//D3D_flushtexture(monid, mon->p96_double_buffer_first, mon->p96_double_buffer_last);
			mon->p96_double_buffer_needs_flushing = 0;
		}
	}
	//SDL_UnlockTexture(amiga_texture);
	if (dorender) {
		const amigadisplay* ad = &adisplays[monid];
		const apmode* ap = &currprefs.gfx_apmode[APMODE_RTG];
		const IRenderer* renderer = get_renderer(monid);
		if (ad->picasso_zero_copy_update_needed) {
			amiberry_mark_rtg_full_render(mon);
		}
		RtgFrameState current_frame;
		current_frame.render_generation = mon->rtg_render_generation.load(std::memory_order_acquire);
		current_frame.overlay_active = p96_overlay_active()
			|| minigl_display_active()
			|| (renderer && renderer->has_active_shader(monid))
			|| (currprefs.leds_on_screen & STATUSLINE_RTG) != 0
			|| (vkbd_allowed(monid) && imgui_osk_should_render())
			|| on_screen_joystick_is_enabled();
		p96_get_cursor_overlay_state(&current_frame.cursor);
		const bool needs_present = !gfx_platform_requires_window()
			|| ap->gfx_vsync > 0
			|| ad->picasso_zero_copy_update_needed
			|| zero_copy_saw_overlay[monid]
			|| (renderer && renderer->needs_present_retry())
			|| rtg_frame_needs_present(mon->rtg_present_tracker, current_frame);
		if (needs_present && amiberry_renderframe(monid, true, false)) {
			mon->render_ok = true;
			show_screen_maybe(monid, true);
			if (!mon->render_ok) {
				{
					std::lock_guard<std::mutex> lock(mon->dirty_rects_mutex);
					if (rtg_can_clear_dirty_state(
						mon->rtg_render_generation.load(std::memory_order_acquire),
						current_frame)) {
						mon->dirty_rects.clear();
						mon->full_render_needed = false;
					}
				}
				rtg_frame_presented(mon->rtg_present_tracker, current_frame);
			}
		}
	}
}

#ifdef PICASSO96

void DX_Invalidate(struct AmigaMonitor* mon, int x, int y, int width, int height)
{
	const struct picasso_vidbuf_description* vidinfo = &picasso_vidinfo[mon->monitor_id];
	int last, lastx;

	if (width == 0 || height == 0)
		return;
	if (y < 0 || height < 0) {
		y = 0;
		height = vidinfo->height;
	}
	if (x < 0 || width < 0) {
		x = 0;
		width = vidinfo->width;
	}

	// Performance Optimization: Bridge Picasso96 invalidation to the SDL dirty rect system.
	// This allows the renderer to only upload the modified portion of the RTG screen.
	SDL_Rect dirty_rect;
	dirty_rect.x = x;
	dirty_rect.y = y;
	dirty_rect.w = width;
	dirty_rect.h = height;
	add_dirty_rect(mon, dirty_rect);

	last = y + height - 1;
	lastx = x + width - 1;
	mon->p96_double_buffer_first = y;
	mon->p96_double_buffer_last = last;
	mon->p96_double_buffer_firstx = x;
	mon->p96_double_buffer_lastx = lastx;
	mon->p96_double_buffer_needs_flushing = 1;
}

#endif

bool vsync_switchmode(const int monid, int hz)
{
	const struct AmigaMonitor* mon = &AMonitors[monid];
	
	// In Full-Window mode or if using Adaptive VSync options, 
	// we do not need to strictly match/switch resolution refresh rates.
	// We accept the current state as valid.
	if (isfullscreen() < 0 || currprefs.gfx_apmode[APMODE_NATIVE].gfx_vsync > 1) {
		return true;
	}

	static struct PicassoResolution* oldmode[MAX_AMIGAMONITORS];
	static int oldhz[MAX_AMIGAMONITORS];
	int w = mon->currentmode.native_width;
	int h = mon->currentmode.native_height;
	struct MultiDisplay* md = getdisplay(&currprefs, monid);
	struct PicassoResolution* found;
	int newh, cnt;
	bool preferdouble = false, preferlace = false;
	bool lace = false;

	if (currprefs.gfx_apmode[APMODE_NATIVE].gfx_refreshrate > 85) {
		preferdouble = true;
	} else if (currprefs.gfx_apmode[APMODE_NATIVE].gfx_interlaced) {
		preferlace = true;
	}

	if (hz >= 55)
		hz = 60;
	else
		hz = 50;

	newh = h * (currprefs.ntscmode ? 60 : 50) / hz;

	found = nullptr;
	for (cnt = 0; cnt <= abs(newh - h) + 1 && !found; cnt++) {
		for (int dbl = 0; dbl < 2 && !found; dbl++) {
			bool doublecheck = false;
			bool lacecheck = false;
			if (preferdouble && dbl == 0)
				doublecheck = true;
			else if (preferlace && dbl == 0)
				lacecheck = true;

			for (int extra = 1; extra >= -1 && !found; extra--) {
				for (int i = 0; md->DisplayModes[i].inuse && !found; i++) {
					struct PicassoResolution* r = &md->DisplayModes[i];
					if (r->res.width == w && (r->res.height == newh + cnt || r->res.height == newh - cnt)) {
						for (int j = 0; r->refresh[j] > 0; j++) {
							if (doublecheck) {
								if (r->refreshtype[j] & REFRESH_RATE_LACE)
									continue;
								if (r->refresh[j] == hz * 2 + extra) {
									found = r;
									hz = r->refresh[j];
									break;
								}
							} else if (lacecheck) {
								if (!(r->refreshtype[j] & REFRESH_RATE_LACE))
									continue;
								if (r->refresh[j] * 2 == hz + extra) {
									found = r;
									lace = true;
									hz = r->refresh[j];
									break;
								}
							} else {
								if (r->refresh[j] == hz + extra) {
									found = r;
									hz = r->refresh[j];
									break;
								}
							}
						}
					}
				}
			}
		}
	}
	if (found == oldmode[monid] && hz == oldhz[monid])
		return true;
	oldmode[monid] = found;
	oldhz[monid] = hz;
	if (!found) {
		changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_vsync = 0;
		if (currprefs.gfx_apmode[APMODE_NATIVE].gfx_vsync != changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_vsync) {
			set_config_changed();
		}
		write_log(_T("refresh rate changed to %d%s but no matching screenmode found, vsync disabled\n"), hz, lace ? _T("i") : _T("p"));
		return false;
	} else {
		newh = static_cast<int>(found->res.height);
		changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_fs.height = newh;
		changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_refreshrate = hz;
		changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_interlaced = lace;
		if (changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_fs.height != currprefs.gfx_monitor[mon->monitor_id].gfx_size_fs.height ||
			changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_refreshrate != currprefs.gfx_apmode[APMODE_NATIVE].gfx_refreshrate) {
			write_log(_T("refresh rate changed to %d%s, new screenmode %dx%d\n"), hz, lace ? _T("i") : _T("p"), w, newh);
			set_config_changed();
		}
		return true;
	}
}

void vsync_clear()
{
	IRenderer* renderer = get_renderer(0);
	if (renderer)
		renderer->vsync_state().active = false;
}

int vsync_isdone(frame_time_t* dt)
{
	if (isvsync() == 0)
		return -1;
	IRenderer* renderer = get_renderer(0);
	if (!renderer || renderer->vsync_state().waitvblankthread_mode <= 0)
		return -2;
	if (dt)
		*dt = renderer->vsync_state().wait_vblank_timestamp;
	return renderer->vsync_state().active ? 1 : 0;
}

#ifdef PICASSO96

static int modeswitchneeded(const struct AmigaMonitor* mon, const struct winuae_currentmode* wc)
{
	struct vidbuf_description* avidinfo = &adisplays[mon->monitor_id].gfxvidinfo;
	struct picasso96_state_struct* state = &picasso96_state[mon->monitor_id];

	if (isfullscreen() > 0) {
		/* fullscreen to fullscreen */
		if (mon->screen_is_picasso) {
			if (state->Width < wc->current_width && state->Height < wc->current_height) {
				if (currprefs.gf[GF_RTG].gfx_filter_autoscale == 1 || (currprefs.gf[GF_RTG].gfx_filter_autoscale == 2 && currprefs.rtgallowscaling))
					return 0;
			}
			if (state->Width != wc->current_width ||
				state->Height != wc->current_height)
				return 1;
			if (state->Width == wc->current_width &&
				state->Height == wc->current_height) {
			}
			return 1;
		} else {
			if (mon->currentmode.current_width != wc->current_width ||
				mon->currentmode.current_height != wc->current_height)
				return -1;
		}
	} else if (isfullscreen () == 0) {
		/* windowed to windowed */
		return -2;
	} else {
		/* fullwindow to fullwindow */
		if (mon->screen_is_picasso) {
			if (currprefs.gf[GF_RTG].gfx_filter_autoscale && ((wc->native_width > state->Width && wc->native_height >= state->Height) || (wc->native_height > state->Height && wc->native_width >= state->Width)))
				return -1;
			if (currprefs.rtgallowscaling && (state->Width != wc->native_width || state->Height != wc->native_height))
				return -1;
		}
		return -1;
	}
	return 0;
}

void gfx_set_picasso_state(const int monid, const int on)
{
	struct AmigaMonitor* mon = &AMonitors[monid];
	struct winuae_currentmode wc;
	struct apmode* newmode, * oldmode;
	struct gfx_filterdata* newf, * oldf;
	int mode;

	if (mon->screen_is_picasso == on)
		return;
	amiberry_gui_geometry_invalidate(monid);
	rtg_present_tracker_reset(mon->rtg_present_tracker);
	amiberry_mark_rtg_full_render(mon);
	// Absolute coordinates from the previous display mode use a different coordinate space.
	input_mousehack_invalidate_last_abs_position();
	mon->screen_is_picasso = on;
#ifdef RETROPLATFORM
	rp_rtg_switch();
#endif
	memcpy(&wc, &mon->currentmode, sizeof(wc));

	newmode = &currprefs.gfx_apmode[on ? 1 : 0];
	oldmode = &currprefs.gfx_apmode[on ? 0 : 1];

	newf = &currprefs.gf[on ? 1 : 0];
	oldf = &currprefs.gf[on ? 0 : 1];

	updatemodes(mon);
	update_gfxparams(mon);

	// if filter changes, need to reset
	mode = 0;
	if (newf->gfx_filter != oldf->gfx_filter)
		mode = -1;
	for (int i = 0; i <= 2 * MAX_FILTERSHADERS; i++) {
		if (_tcscmp(newf->gfx_filtershader[i], oldf->gfx_filtershader[i]))
			mode = -1;
		if (_tcscmp(newf->gfx_filtermask[i], oldf->gfx_filtermask[i]))
			mode = -1;
	}
	const bool differentmonitor = getdisplay2(&currprefs, newmode->gfx_display - 1) != getdisplay2(&currprefs, oldmode->gfx_display - 1);
	// if screen parameter changes, need to reopen window
	if (newmode->gfx_fullscreen != oldmode->gfx_fullscreen ||
		(newmode->gfx_fullscreen && (
			newmode->gfx_backbuffers != oldmode->gfx_backbuffers ||
			differentmonitor ||
			newmode->gfx_refreshrate != oldmode->gfx_refreshrate ||
			newmode->gfx_strobo != oldmode->gfx_strobo ||
			newmode->gfx_vflip != oldmode->gfx_vflip ||
			newmode->gfx_vsync != oldmode->gfx_vsync))) {
		mode = 1;
	}
	if (mode <= 0) {
		const int m = modeswitchneeded(mon, &wc);
		if (m > 0)
			mode = m;
		if (m < 0 && !mode)
			mode = m;
		if (!mode)
			return;
	}
	if (mode < 0) {
		open_windows(mon, true, true);
	} else {
		open_screen(mon); // reopen everything
	}

#ifdef RETROPLATFORM
	rp_set_hwnd_delayed();
#endif
}

void updatepicasso96(struct AmigaMonitor* mon)
{
	struct picasso_vidbuf_description* vidinfo = &picasso_vidinfo[mon->monitor_id];
	vidinfo->rowbytes = 0;
	vidinfo->pixbytes = 32 / 8;
	vidinfo->rgbformat = 0;
	vidinfo->extra_mem = 1;
	vidinfo->height = mon->currentmode.current_height;
	vidinfo->width = mon->currentmode.current_width;
	vidinfo->offset = 0;
	vidinfo->splitypos = mon->screen_is_picasso ? picasso_get_splitypos(mon->monitor_id) : -1;
}

void gfx_set_picasso_modeinfo(const int monid, const RGBFTYPE rgbfmt)
{
	struct AmigaMonitor* mon = &AMonitors[monid];
	struct picasso96_state_struct* state = &picasso96_state[mon->monitor_id];
	if (!mon->screen_is_picasso)
		return;
	gfx_set_picasso_colors(monid, rgbfmt);
	const int need = modeswitchneeded(mon, &mon->currentmode);
	update_gfxparams(mon);
	updatemodes(mon);
	if (need > 0) {
		open_screen(mon);
	} else if (need < 0) {
		open_windows(mon, true, true);
	}
	state->ModeChanged = false;
#ifdef RETROPLATFORM
	rp_set_hwnd_delayed();
#endif
	target_graphics_buffer_update(monid, false);
}


static void gfxmode_reset(int monid)
{
}
#endif

int machdep_init()
{
	for (int i = 0; i < MAX_AMIGAMONITORS; i++) {
		struct AmigaMonitor* mon = &AMonitors[i];
		struct amigadisplay* ad = &adisplays[i];
		mon->monitor_id = i;
		ad->picasso_requested_on = false;
		ad->picasso_on = false;
		mon->screen_is_picasso = 0;
		memset(&mon->currentmode, 0, sizeof(mon->currentmode));
	}
#ifdef LOGITECHLCD
	lcd_open();
#endif
	return 1;
}

void machdep_free()
{
#ifdef LOGITECHLCD
	lcd_close();
#endif
}

int graphics_init(bool mousecapture)
{
	// Create the renderer backend if it doesn't exist yet
	if (!g_renderer) {
		g_renderer = create_renderer();
	}

	// Headless: no window or renderer setup, but open_windows still creates
	// the frame surface and buffers so the chipset renderer can lock them.
	if (currprefs.headless) {
		write_log("Headless mode: Skipping graphics initialization.\n");
		g_renderer->vsync_state().wait_vblank_timestamp = read_processor_time();
		update_pixel_format(0);
		return open_windows(&AMonitors[0], mousecapture, false);
	}

	g_renderer->vsync_state().wait_vblank_timestamp = read_processor_time();
	update_pixel_format(0);
	AMonitors[0].active = true;
	gfxmode_reset(0);
	if (open_windows(&AMonitors[0], mousecapture, false)) {
		if (currprefs.monitoremu_mon > 0 && currprefs.monitoremu) {
			gfxmode_reset(currprefs.monitoremu_mon);
			open_windows(&AMonitors[currprefs.monitoremu_mon], mousecapture, false);
		}
		// Prime the hw VSync pacing cache on the main thread — the emulator
		// thread reads the cached value but must not call SDL video APIs
		// directly (SDL3 documents them as main-thread-only).
		amiberry_hw_vsync_pacing_invalidate();
		return true;
	}
	return false;
}

int graphics_setup()
{
#ifdef PICASSO96
	InitPicasso96(0);
#endif
	return 1;
}

void graphics_leave()
{
	amiberry_gui_geometry_invalidate();
	for (int i = 0; i < MAX_AMIGAMONITORS; i++)
	{
		close_windows(&AMonitors[i], true);
	}
	g_renderer.reset();
}



bool amiberry_gfx_auto_crop_active()
{
	return currprefs.gfx_auto_crop || amiberry_whd_splash_active();
}

bool amiberry_gfx_manual_crop_active()
{
	return currprefs.gfx_manual_crop && !amiberry_whd_splash_active();
}

// Helper: Compute scaled dimensions for aspect ratio correction
// RTG modes use 1:1 scaling, Native modes scale based on resolution settings
static void compute_scaled_dimensions(const int w, const int h, const bool is_rtg, int& scaled_w, int& scaled_h)
{
	if (is_rtg) {
		scaled_w = w;
		scaled_h = h;
		return;
	}

	scaled_w = w;
	scaled_h = h;

	if (currprefs.gfx_vresolution == VRES_NONDOUBLE) {
		if (currprefs.gfx_resolution == RES_HIRES || currprefs.gfx_resolution == RES_SUPERHIRES)
			scaled_h *= 2;
	} else {
		if (currprefs.gfx_resolution == RES_LORES)
			scaled_w *= 2;
	}

	if (vblank_hz > 55.0f)
		scaled_h = scaled_h * 6 / 5;
}

// Helper: Configure render_quad and crop_rect based on mode and crop settings
// For RTG: direct 1:1 mapping
// For Native: respects manual crop settings, auto_crop is handled elsewhere
static void configure_render_rects(const int monid, const int w, const int h, const int scaled_w, const int scaled_h, const bool is_rtg)
{
	IRenderer* renderer = get_renderer(monid);
	auto& rq = renderer->render_quad;
	auto& cr = renderer->crop_rect;

	if (is_rtg) {
		rq = { dx, dy, w, h };
		cr = { dx, dy, w, h };
		return;
	}

	if (amiberry_gfx_manual_crop_active()) {
		rq = { dx, dy, scaled_w, scaled_h };
		cr = {
			currprefs.gfx_horizontal_offset,
			currprefs.gfx_vertical_offset,
			(currprefs.gfx_manual_crop_width > 0) ? currprefs.gfx_manual_crop_width : w,
			(currprefs.gfx_manual_crop_height > 0) ? currprefs.gfx_manual_crop_height : h
		};
		int crop_scaled_w, crop_scaled_h;
		if (currprefs.gfx_correct_aspect) {
			compute_scaled_dimensions(cr.w, cr.h, false, crop_scaled_w, crop_scaled_h);
		} else {
			// Uncorrected means the crop's own pixel aspect, matching
			// calculate_desired_aspect(). Filling the window is Stretch's job,
			// and sdl_mode is the display mode, which is wrong in a window anyway.
			crop_scaled_w = cr.w;
			crop_scaled_h = cr.h;
		}
		renderer->crop_aspect = (crop_scaled_h > 0)
			? static_cast<float>(crop_scaled_w) / static_cast<float>(crop_scaled_h) : 0.0f;
	}
	else if (!amiberry_gfx_auto_crop_active()) {
		rq = { dx, dy, scaled_w, scaled_h };
		cr = { dx, dy, w, h };
		renderer->crop_aspect = 0.0f;
		// WinUAE parity (od-win32/win32_scaler.cpp, AUTOSCALE_STATIC_NOMINAL):
		// in full-window mode scale from the nominal visible area instead of
		// the full overscan frame, presented at 4:3. WinUAE applies these
		// insets to a fixed nominal drawbuffer; the Amiberry output buffer is
		// the dynamic visible frame, whose size also changes with doubled
		// modes (e.g. AmigaOS DBLPAL/DBLNTSC doublescan screens) and overscan.
		// Scale the insets by the ratio between the actual frame and the
		// nominal PAL/NTSC frame so the crop stays on the nominal visible
		// area instead of swallowing the extra doubled/border lines.
		if (isfullscreen() < 0 && currprefs.gfx_overscanmode < OVERSCANMODE_ULTRA) {
			const int hs = currprefs.gfx_resolution;
			const int vs = currprefs.gfx_vresolution;
			const bool ntsc = vblank_hz > 55.0f;
			const int nominal_w = AMIGA_WIDTH_MAX << hs;
			const int nominal_h = (ntsc ? AMIGA_HEIGHT_MAX_NTSC : AMIGA_HEIGHT_MAX_PAL) << vs;
			if (nominal_w > 0 && nominal_h > 0 && w > 0 && h > 0) {
				const float sx = static_cast<float>(w) / static_cast<float>(nominal_w);
				const float sy = static_cast<float>(h) / static_cast<float>(nominal_h);
				auto inset = [](const int base, const float scale) {
					return static_cast<int>(base * scale + 0.5f);
				};
				int cx = inset(28 << hs, sx);
				int cy = inset(10 << vs, sy);
				int cw = w - inset(40 << hs, sx);
				int ch = h - inset(20 << vs, sy);
				if (currprefs.gfx_overscanmode == OVERSCANMODE_BROADCAST) {
					cx -= inset(4 << hs, sx);
					cy -= inset(2 << vs, sy);
					cw += inset(8 << hs, sx);
					ch += inset(4 << vs, sy);
				} else if (currprefs.gfx_overscanmode == OVERSCANMODE_EXTREME) {
					cx -= inset(7 << hs, sx);
					cy -= inset(10 << vs, sy);
					cw += inset(14 << hs, sx);
					ch += inset(20 << vs, sy);
				}
				if (cx >= 0 && cy >= 0 && cw > 0 && ch > 0 && cx + cw <= w && cy + ch <= h) {
					cr = { cx, cy, cw, ch };
					renderer->crop_aspect = 4.0f / 3.0f;
				}
			}
		}
	}
}

void amiberry_gfx_update_crop_presentation()
{
	static bool splash;
	const bool active = amiberry_whd_splash_active();
	if (active == splash)
		return;
	splash = active;
	force_auto_crop = true;
	// Entering, auto_crop_image() sets the rects; leaving, the preferences'
	// crop has to be configured again.
	const AmigaMonitor* mon = &AMonitors[0];
	IRenderer* renderer = get_renderer(0);
	SDL_Surface* surface = get_amiga_surface(0);
	if (active || mon->screen_is_picasso || !renderer || !surface || surface->w <= 0 || surface->h <= 0)
		return;
	int scaled_width, scaled_height;
	compute_scaled_dimensions(surface->w, surface->h, false, scaled_width, scaled_height);
	configure_render_rects(0, surface->w, surface->h, scaled_width, scaled_height, false);
	renderer->set_scaling(0, &currprefs, scaled_width, scaled_height);
}

bool target_graphics_buffer_update(const int monid, const bool force)
{
	struct AmigaMonitor* mon = &AMonitors[monid];
	struct vidbuf_description* avidinfo = &adisplays[monid].gfxvidinfo;
	const struct picasso96_state_struct* state = &picasso96_state[monid];
	struct vidbuffer *vb = NULL, *vbout = NULL;

	// Use per-monitor surface for monid > 0, global for monid == 0
	SDL_Surface*& surface_ref = (monid > 0) ? mon->amiga_surface : amiga_surface;

	int w, h;

	if (mon->screen_is_picasso) {
		w = state->Width;
		h = state->Height;
		update_pixel_format(monid);
	} else {
		update_pixel_format(monid);
		vb = avidinfo->inbuffer;
		vbout = avidinfo->outbuffer;
		if (!vb) {
			return false;
		}
		w = vb->outwidth;
		h = vb->outheight;
	}

	if (!force && oldtex_w[monid] == w && oldtex_h[monid] == h && oldtex_rtg[monid] == mon->screen_is_picasso && surface_ref && surface_ref->format == pixel_format) {
		bool skip_update = true;
		if (mon->screen_is_picasso && p96_is_zero_copy_enabled(mon->monitor_id)) {
			uae_u8* rtg_ptr = p96_get_render_buffer_pointer(mon->monitor_id);
			if (rtg_ptr && surface_ref->pixels != rtg_ptr) {
				skip_update = false;
			} else {
				// write_log("GFX: Skipping update. Pointers match: %p\n", rtg_ptr);
			}
		}

		if (skip_update) {
			IRenderer* renderer = get_renderer(mon->monitor_id);
			if (renderer && renderer->alloc_texture(mon->monitor_id, -w, -h))
			{
				//osk_setup(monid, -2);
				if (vbout) {
					vbout->width_allocated = w;
					vbout->height_allocated = h;
				}
				return false;
			}
		}
	}

	if (!w || !h) {
		oldtex_w[monid] = w;
		oldtex_h[monid] = h;
		oldtex_rtg[monid] = mon->screen_is_picasso;
		oldtex_zero_copy[monid] = 0;

		// Even if buffer dimensions aren't ready yet, we need to ensure the shader is created
		// for native mode. Use the surface dimensions that doInit already set up.
		// This is critical for RTG→Native switches where the shader must be recreated for native mode.
		IRenderer* shader_renderer = get_renderer(mon->monitor_id);
		if (shader_renderer && !mon->screen_is_picasso && surface_ref) {
			shader_renderer->alloc_texture(mon->monitor_id, surface_ref->w, surface_ref->h);
		}
		return false;
	}

	// Ensure surface is in sync with the texture size and format
	// Zero-Copy Eligibility Check
	uae_u8* rtg_render_ptr = p96_get_render_buffer_pointer(mon->monitor_id);
	bool is_zero_copy_eligible = false;
	
	if (mon->screen_is_picasso && p96_is_zero_copy_enabled(mon->monitor_id)) {
		int p96_bpp = state->BytesPerPixel;

		int host_bpp = SDL_BYTESPERPIXEL(pixel_format);

		if (rtg_render_ptr != nullptr && p96_bpp == host_bpp &&
			p96_rgbformat_matches_host_pixel_format(state->RGBFormat, pixel_format) &&
			p96_screen_fits_board_memory(mon->monitor_id) &&
			picasso_vidinfo[mon->monitor_id].splitypos < 0 &&
			!p96_overlay_active()) {
			// A wrapped (SetPanning past the end of VRAM) or split screen
			// must go through the copying path: a zero-copy surface is the
			// board memory itself and cannot wrap or compose rows. Neither
			// can it show the feature overlay, which is composited into the
			// copied frame.
			is_zero_copy_eligible = true;
		}
	}

	// Ensure surface is in sync with the texture size, format, and memory pointer (if zero-copy)
	bool recreate_surface = (surface_ref == nullptr || surface_ref->w != w || surface_ref->h != h || surface_ref->format != pixel_format);

	// For zero-copy, also check if pitch matches the RTG state
	if (!recreate_surface && is_zero_copy_eligible && surface_ref->pitch != state->BytesPerRow) {
		recreate_surface = true;
	}
	if (surface_ref && is_zero_copy_eligible && surface_ref->pixels != (void*)rtg_render_ptr) {
		recreate_surface = true;
	}
	// If Zero-Copy is disabled, but we are still pointing to VRAM, we must recreate the surface.
	// The current-pointer check catches "surface still points at the current RTG base"; the
	// last-zero-copy check catches the transition where we previously bound the surface to a
	// *different* screen's VRAM (e.g. 32-bit Workbench) and are now switching to a format/screen
	// that is not zero-copy eligible (e.g. a promoted 8-bit screen at the same resolution). Without
	// this, the surface would stay bound to the old screen's VRAM and picasso_flushpixels would
	// corrupt it by converting the new screen's pixels into the old screen's backing bitmap.
	if (surface_ref && !is_zero_copy_eligible && rtg_render_ptr && surface_ref->pixels == rtg_render_ptr) {
		recreate_surface = true;
	}
	if (surface_ref && !is_zero_copy_eligible && oldtex_zero_copy[monid]) {
		recreate_surface = true;
		// The fresh copying surface starts empty; force the repaint that
		// fills it (wrapping rows past the end of the board memory).
		picasso_vidinfo[mon->monitor_id].full_refresh = 1;
	}

	if (recreate_surface) {
		if (surface_ref) {
			SDL_DestroySurface(surface_ref);
			surface_ref = nullptr;
		}
		if (is_zero_copy_eligible) {
			// Zero-Copy: Create surface from existing memory (rtg_render_ptr guaranteed non-null)
			surface_ref = SDL_CreateSurfaceFrom(w, h, pixel_format, rtg_render_ptr, state->BytesPerRow);
		} else if (mon->screen_is_picasso) {
			// Normal copy: Create fresh surface
			surface_ref = SDL_CreateSurface(w, h, pixel_format);
		} else {
			surface_ref = create_native_surface(w, h);
		}

		if (surface_ref) {
			SDL_SetSurfaceBlendMode(surface_ref, SDL_BLENDMODE_NONE);
			update_system_pixel_format();
		} else {
			write_log("!!! Failed to create surface for monid %d.\n", monid);
			return false;
		}
		amiberry_mark_rtg_full_render(mon);
		struct picasso_vidbuf_description* vidinfo = &picasso_vidinfo[mon->monitor_id];
		const auto* fmt = SDL_GetPixelFormatDetails(surface_ref->format);
		vidinfo->pixbytes = fmt ? fmt->bytes_per_pixel : 4;
#ifndef PICASSO_STATE_SETDAC
#define PICASSO_STATE_SETDAC 8
#endif
		atomic_or(&vidinfo->picasso_state_change, PICASSO_STATE_SETDAC);
	}

	// Allocate/update texture (single call regardless of surface recreation)
	IRenderer* texture_renderer = get_renderer(mon->monitor_id);
	if (!texture_renderer || !texture_renderer->alloc_texture(mon->monitor_id, w, h)) {
		return false;
	}
	if (!recreate_surface) {
		amiberry_mark_rtg_full_render(mon);
	}

	// Update video buffer dimensions (consolidated)
	if (vbout) {
		vbout->width_allocated = w;
		vbout->height_allocated = h;
	}

	if (avidinfo->inbuffer != avidinfo->outbuffer) {
		if (avidinfo->outbuffer) {
			avidinfo->outbuffer->inwidth = w;
			avidinfo->outbuffer->inheight = h;
			avidinfo->outbuffer->width_allocated = w;
			avidinfo->outbuffer->height_allocated = h;
		}
	}

	oldtex_w[monid] = w;
	oldtex_h[monid] = h;
	oldtex_rtg[monid] = mon->screen_is_picasso;
	oldtex_zero_copy[monid] = is_zero_copy_eligible ? 1 : 0;
	//osk_setup(monid, -2);

	write_log(_T("Buffer %d size (%d*%d) %s\n"), monid, w, h, mon->screen_is_picasso ? _T("RTG") : _T("Native"));

	// Compute scaled dimensions for aspect ratio correction
	int scaled_width, scaled_height;
	compute_scaled_dimensions(w, h, mon->screen_is_picasso, scaled_width, scaled_height);

	configure_render_rects(monid, w, h, scaled_width, scaled_height, mon->screen_is_picasso);
	IRenderer* renderer = get_renderer(monid);
	if (renderer) {
		renderer->set_scaling(monid, &currprefs, scaled_width, scaled_height);
	}

	return true;
}

static void updatedisplayarea2(const int monid)
{
	const struct AmigaMonitor* mon = &AMonitors[monid];
	if (!mon->screen_is_initialized)
		return;
	amiberry_refresh(monid);
}

void updatedisplayarea(const int monid)
{
	set_custom_limits(-1, -1, -1, -1);
	if (monid >= 0) {
		updatedisplayarea2(monid);
	} else {
		for (int i = 0; i < MAX_AMIGAMONITORS; i++) {
			updatedisplayarea2(i);
		}
	}
}

void redraw_display(const int monid)
{
	updatedisplayarea2(monid);
}

void updatewinfsmode(const int monid, struct uae_prefs* p)
{
	struct MultiDisplay* md;
	struct amigadisplay* ad = &adisplays[monid];

	p->gfx_apmode[APMODE_NATIVE].gfx_fullscreen = amiberry_normalize_gfx_fullscreen_mode(
		p->gfx_apmode[APMODE_NATIVE].gfx_fullscreen);
	p->gfx_apmode[APMODE_RTG].gfx_fullscreen = amiberry_normalize_gfx_fullscreen_mode(
		p->gfx_apmode[APMODE_RTG].gfx_fullscreen);
	fixup_prefs_dimensions(p);
	int fs = isfullscreen_2(p);
	if (fs != 0) {
		p->gfx_monitor[monid].gfx_size = p->gfx_monitor[monid].gfx_size_fs;
	} else {
		p->gfx_monitor[monid].gfx_size = p->gfx_monitor[monid].gfx_size_win;
	}

	int* wfw = &wasfs[ad->picasso_on ? 1 : 0];
	const TCHAR* wfwname = wasfsname[ad->picasso_on ? 1 : 0];
	if (fs != *wfw && fs != 0) {
		*wfw = fs;
		regsetint(NULL, wfwname, *wfw);
	}

	md = getdisplay(p, monid);
	set_config_changed();

#ifdef AMIBERRY
	const AmigaMonitor* mon = &AMonitors[monid];
	if (!mon->screen_is_picasso) {
		force_auto_crop = true;
		// Mode switches (windowed <-> full-window) do not change the buffer
		// size, so target_graphics_buffer_update() would keep stale rects.
		if (mon->screen_is_initialized && get_renderer(monid)) {
			SDL_Surface* surf = get_amiga_surface(monid);
			if (surf && surf->w > 0 && surf->h > 0) {
				int sw = 0, sh = 0;
				compute_scaled_dimensions(surf->w, surf->h, false, sw, sh);
				configure_render_rects(monid, surf->w, surf->h, sw, sh, false);
			}
		}
	}
#endif
}

bool toggle_3d_debug(void)
{
	if (isvsync_chipset() < 0) {
		beamracer_debug = !beamracer_debug;
		//if (D3D_debug) {
		//	D3D_debug(0, beamracer_debug);
		//}
		reset_drawing();
		return true;
	}
	return false;
}

int rtg_index = -1;

// -2 = default
// -1 = prev
// 0 = chipset
// 1..4 = rtg
// 5 = next
bool toggle_rtg(const int monid, const int mode)
{
	struct amigadisplay* ad = &adisplays[monid];

	int old_index = rtg_index;

	if (monid > 0) {
		return true;
	}

	if (mode < -1 && rtg_index >= 0)
		return true;

	for (;;) {
		if (mode == -1) {
			rtg_index--;
		} else if (mode >= 0 && mode <= MAX_RTG_BOARDS) {
			rtg_index = mode - 1;
		} else {
			rtg_index++;
		}
		if (rtg_index >= MAX_RTG_BOARDS) {
			rtg_index = -1;
		} else if (rtg_index < -1) {
			rtg_index = MAX_RTG_BOARDS - 1;
		}
		if (rtg_index < 0) {
			if (ad->picasso_on) {
				gfxboard_rtg_disable(monid, old_index);
				ad->picasso_requested_on = false;
				statusline_add_message(STATUSTYPE_DISPLAY, _T("Chipset display"));
				set_config_changed();
				return false;
			}
			return false;
		}
		struct rtgboardconfig* r = &currprefs.rtgboards[rtg_index];
		if (r->rtgmem_size > 0 && r->monitor_id == monid) {
			if (r->rtgmem_type >= GFXBOARD_HARDWARE) {
				int idx = gfxboard_toggle(r->monitor_id, rtg_index, mode >= -1);
				if (idx >= 0) {
					rtg_index = idx;
					return true;
				}
				if (idx < -1) {
					rtg_index = -1;
					return false;
				}
			} else {
				gfxboard_toggle(r->monitor_id, -1, -1);
				if (mode < -1)
					return true;
				devices_unsafeperiod();
				gfxboard_rtg_disable(monid, old_index);
				// can always switch from RTG to custom
				if (ad->picasso_requested_on && ad->picasso_on) {
					ad->picasso_requested_on = false;
					rtg_index = -1;
					set_config_changed();
					return true;
				}
				if (ad->picasso_on)
					return false;
				// can only switch from custom to RTG if there is some mode active
				if (picasso_is_active(r->monitor_id)) {
					picasso_enablescreen(r->monitor_id, 1);
					ad->picasso_requested_on = true;
					statusline_add_message(STATUSTYPE_DISPLAY, _T("RTG %d: %s"), rtg_index + 1, _T("UAEGFX"));
					set_config_changed();
					return true;
				}
			}
		}
		if (mode >= 0 && mode <= MAX_RTG_BOARDS) {
			rtg_index = old_index;
			return false;
		}
	}
	//return false;
}

void close_rtg(const int monid, const bool reset)
{
	struct AmigaMonitor* mon = &AMonitors[monid];
	close_windows(mon, false);
	if (reset) {
		struct amigadisplay* ad = &adisplays[monid];
		mon->screen_is_picasso = false;
		ad->picasso_on = false;
		ad->picasso_requested_on = false;
		ad->picasso_requested_forced_on = false;
	}
}

void toggle_fullscreen(const int monid, const int mode)
{
	const amigadisplay* ad = &adisplays[monid];
	auto* p = ad->picasso_on ? &changed_prefs.gfx_apmode[APMODE_RTG].gfx_fullscreen : &changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_fullscreen;
	auto v = amiberry_normalize_gfx_fullscreen_mode(*p);

	// All legacy fullscreen toggle actions now select desktop Full-window.
	// Keep their input-event IDs working so existing mappings remain valid.
	if (mode == 10)
		v = GFX_WINDOW;
	else
		v = v == GFX_FULLWINDOW ? GFX_WINDOW : GFX_FULLWINDOW;
	*p = v;
	devices_unsafeperiod();
	updatewinfsmode(monid, &changed_prefs);
}


#ifdef AMIBERRY
void auto_crop_image()
{
	const AmigaMonitor* mon = &AMonitors[0];
	static bool last_autocrop;
	static unsigned scan_count;
	const bool auto_crop = amiberry_gfx_auto_crop_active();

	if (auto_crop)
	{
		static int last_cw = 0, last_ch = 0, last_cx = 0, last_cy = 0;
		static int last_hres = 0, last_vres = 0;
		static int last_content_hres = 0, last_content_vres = 0;
		static bool last_is_ntsc = false;
		static SDL_Surface* last_surface = nullptr;
		static int last_surface_w = 0, last_surface_h = 0;
#ifdef LIBRETRO
		static AutoCropState crop_state;
#else
		static AutoCropVisibleState visible_state;
		static AmiberryAutoCropScanState scan_state;
		static SDL_Rect last_valid_crop;
		static int last_valid_crop_hres = 0, last_valid_crop_vres = 0;
		static bool last_valid_crop_available = false;
#endif
		int cw, ch, cx, cy, crealh = 0;
		int hres = currprefs.gfx_resolution;
		int vres = currprefs.gfx_vresolution;
		get_custom_limits(&cw, &ch, &cx, &cy, &crealh, &hres, &vres);
		const bool raw_crop_valid = cw > 0 && ch > 0;
		const bool raw_crop_provisional = custom_limits_are_provisional();
		const int content_hres = std::clamp(detected_screen_resolution,
			RES_LORES, std::min(hres, RES_SUPERHIRES));
		const int content_vres = interlace_seen > 0
			? std::min(vres, VRES_DOUBLE) : VRES_NONDOUBLE;
		const int raw_cw = cw;
		const int raw_ch = ch;
		const int raw_cx = cx;
		const int raw_cy = cy;
		// Cache the raw source origin at render cadence. Input must not call
		// get_custom_limits(), which advances its interlace sampling state.
		auto_crop_source_origin_x = cx;
		auto_crop_source_origin_y = amiberry_input_native_interlace_origin(cy,
			interlace_seen > 0, lof_display,
			1 << std::clamp(vres, 0, VRES_MAX));
		auto_crop_source_origin_valid = cw > 0 && ch > 0;

		// A display window wider than the bitplane fetch shows COLOR00 in the
		// extra columns; with a matching border that is a border strip on one
		// side, and the picture sits off-centre. Use the columns that showed
		// picture data (bitplanes, sprites 1-7) as the base instead.
		static AmiberryAutoCropPictureSpan picture_span;
		if (!last_autocrop || force_auto_crop) {
			picture_span = {};
		}
		if (raw_crop_valid && !raw_crop_provisional) {
			int picture_left = 0;
			int picture_right = 0;
			const bool picture_valid = get_autoscale_picture_horizontal_limits(
				&picture_left, &picture_right);
			int left = cx;
			int right = cx + cw;
			amiberry_auto_crop_limit_to_picture_span(picture_span, left, right,
				picture_valid, picture_left, picture_right);
			cx = left;
			cw = right - left;
		}

		// Detect NTSC from actual display timing — more reliable than
		// currprefs.ntscmode which may not reflect the chipset state
		// (e.g. WHDLoad games that switch PAL/NTSC at runtime).
		bool is_ntsc = (vblank_hz > 55.0f);
		SDL_Surface* surface = get_amiga_surface(0);
		const int surface_w = surface ? surface->w : 0;
		const int surface_h = surface ? surface->h : 0;
		// Everything below starts from the held base, so a register window that
		// alternates changes neither the scan nor the presented crop.
		static AmiberryAutoCropBaseHold base_hold;
		if (!last_autocrop || force_auto_crop || last_hres != hres || last_vres != vres
			|| last_surface != surface
			|| last_surface_w != surface_w || last_surface_h != surface_h) {
			base_hold = {};
		}
		if (raw_crop_valid && !raw_crop_provisional) {
			const AmiberryAutoCropRect held = amiberry_auto_crop_hold_base(
				base_hold, { cx, cy, cw, ch }, auto_crop_base_hold_frames);
			cx = held.x;
			cy = held.y;
			cw = held.w;
			ch = held.h;
		} else {
			amiberry_auto_crop_base_hold_steady(base_hold);
		}
		SDL_Rect crop_rect = { cx, cy, cw, ch };
#ifndef LIBRETRO
		if (!last_autocrop) {
			last_valid_crop_available = false;
		}
		// Graphics resets briefly make get_custom_limits() expose its generic
		// no-bitplane fallback. Keep the last real crop instead of presenting it.
		if (amiberry_gfx_should_use_cached_crop(raw_crop_valid,
			raw_crop_provisional, last_valid_crop_available)) {
			const AmiberryGfxRect mapped = amiberry_gfx_scale_crop_rect(
				{ last_valid_crop.x, last_valid_crop.y,
					last_valid_crop.w, last_valid_crop.h },
				last_valid_crop_hres, last_valid_crop_vres, hres, vres);
			crop_rect = { mapped.x, mapped.y, mapped.w, mapped.h };
			clamp_auto_crop_rect(surface, crop_rect);
		} else {
			// The DIW/DDF register window from get_custom_limits() is the
			// deterministic crop base; the register union already tracks sprite
			// extents. The content scan's only remaining job is to expand beyond
			// that base for visible pixels OUTSIDE the display window (raster or
			// copper border effects the register union cannot see), so it runs on
			// a duty cycle: immediately when the base or source buffer changes,
			// when the outside regions change, and every
			// auto_crop_scan_interval-th frame otherwise. Between scans the last
			// scan's rect is reused, eliminating the per-frame pixel walk. The
			// outside regions are sampled on a coarse two-pass grid (see
			// amiberry_auto_crop_outside_regions_changed) and compared against a
			// color-agnostic signature from the last observation; any sampled
			// change triggers an immediate scan. Because the comparison carries
			// no color semantics, stable sub-threshold specks the last scan
			// rejected keep matching the signature and stay silent, and newly
			// appearing content of any color triggers within one frame. A
			// trigger-initiated scan that leaves the rect unchanged parks the
			// trigger for auto_crop_trigger_backoff frames, so animated outside
			// content cannot force a full scan every frame.
			static SDL_Rect last_scan_rect = { 0, 0, 0, 0 };
			static SDL_Rect last_scan_base = { 0, 0, 0, 0 };
			static int last_scan_hres = -1, last_scan_vres = -1;
			static SDL_Surface* last_scan_surface = nullptr;
			static int last_scan_surface_w = 0, last_scan_surface_h = 0;
			static unsigned scan_frame = 0;
			static int trigger_backoff = 0;
			static unsigned inside_band_confirmed_mask = 0;
			bool trigger_scan = false;
			scan_frame++;
			const bool scan_context_matches = last_scan_surface == surface
				&& last_scan_surface_w == surface_w && last_scan_surface_h == surface_h
				&& last_scan_hres == hres && last_scan_vres == vres
				&& last_scan_base.x == cx && last_scan_base.y == cy
				&& last_scan_base.w == cw && last_scan_base.h == ch;
			if (!scan_context_matches && trigger_backoff > 0) {
				// A context change forces a scan for the new context; an armed
				// back-off describes animation in the previous one and must
				// not suppress change checks here.
				trigger_backoff = 0;
			}
			bool scan_due = !scan_context_matches
				|| force_auto_crop
				|| last_autocrop != auto_crop
				|| (scan_frame % auto_crop_scan_interval) == 0;
			if (!scan_due && last_scan_rect.w > 0 && last_scan_rect.h > 0) {
				// The back-off only pauses the change check; the last scan's
				// rect is still the presented crop on these frames.
				crop_rect = last_scan_rect;
				clamp_auto_crop_rect(surface, crop_rect);
				if (trigger_backoff > 0) {
					trigger_backoff--;
				} else if ((scan_frame % auto_crop_outside_check_interval) == 0) {
					AmiberryAutoCropPixelBuffer outside_buffer;
					const bool buffer_valid = get_auto_crop_pixel_buffer(
						surface, outside_buffer);
					const bool outside_changed = buffer_valid
						&& amiberry_auto_crop_outside_regions_changed(outside_buffer,
							{ last_scan_rect.x, last_scan_rect.y,
								last_scan_rect.w, last_scan_rect.h },
							scan_state.outside_signature);
					AmiberryAutoCropRect confirmed{};
					if (outside_changed) {
						scan_due = true;
						trigger_scan = true;
					} else if (buffer_valid
						&& amiberry_auto_crop_retention_confirm_unchanged(
							visible_state.retention, scan_frame,
							auto_crop_outside_timing, confirmed)) {
						// The content a scan saw outside the crop is still
						// there: grow without another scan, and compare the
						// next frames against the grown rect.
						crop_rect = { confirmed.x, confirmed.y, confirmed.w, confirmed.h };
						clamp_auto_crop_rect(surface, crop_rect);
						visible_state.visible_rect = crop_rect;
						last_scan_rect = crop_rect;
						amiberry_auto_crop_outside_regions_changed(outside_buffer,
							{ last_scan_rect.x, last_scan_rect.y,
								last_scan_rect.w, last_scan_rect.h },
							scan_state.outside_signature);
					} else {
						// Stale-rect detector: when the held crop is too
						// large, the perimeter band just inside it turns
						// border-colored while the real content moved
						// inward — a change the outside signature cannot
						// see because it happens inside the rect (e.g. a
						// settled intro picture after full-surface strobe
						// shots).
						// Per-side confirm-then-stay-quiet: a side turning
						// empty triggers one scan; the scan either shrinks
						// the rect or confirms that side legitimately shows
						// border inside the register window, and each side's
						// confirmation only re-arms when that side gains
						// content again — an always-border side cannot mask
						// a transition on another side.
						bool band_sides_empty[4];
						if (buffer_valid) {
							amiberry_auto_crop_inside_band_empty_sides(
								outside_buffer,
								{ last_scan_rect.x, last_scan_rect.y,
									last_scan_rect.w, last_scan_rect.h },
								scan_state.border, band_sides_empty);
						} else {
							band_sides_empty[0] = band_sides_empty[1]
								= band_sides_empty[2] = band_sides_empty[3] = false;
						}
						unsigned empty_mask = 0;
						for (int i = 0; i < 4; i++) {
							empty_mask |= static_cast<unsigned>(band_sides_empty[i]) << i;
						}
						const unsigned fire_mask = empty_mask & ~inside_band_confirmed_mask;
						if (fire_mask != 0) {
							scan_due = true;
							trigger_scan = true;
						}
						inside_band_confirmed_mask = (inside_band_confirmed_mask | fire_mask)
							& empty_mask;
					}
				}
			}
			if (scan_due) {
				const int sprite_horizontal_edges = get_autoscale_sprite_horizontal_edges();
				int sprite_zero_left = 0;
				int sprite_zero_right = 0;
				const int sprite_zero_edges = get_autoscale_sprite_zero_horizontal_edges(
					&sprite_zero_left, &sprite_zero_right);
				const AmiberryAutoCropHorizontalEvidence sprite_zero = {
					sprite_zero_left,
					sprite_zero_right,
					(sprite_zero_edges & AUTOSCALE_SPRITE_EDGE_LEFT) != 0,
					(sprite_zero_edges & AUTOSCALE_SPRITE_EDGE_RIGHT) != 0
				};
				// Every scan starts from the register base, including a trigger
				// scan on a frame that already took over the last scan's rect.
				// The visible-content state keys its retained outside content on
				// this source; scanning from the last result would change the key
				// on every trigger scan and drop content seen on earlier frames
				// (a scroller in the side borders flapped the crop, #2758).
				crop_rect = { cx, cy, cw, ch };
				clamp_auto_crop_rect(surface, crop_rect);
				const SDL_Rect source_crop_rect = crop_rect;
				// DIW/bitplane limits can exclude visible sprites or raster content.
				// Preserve real pixels outside those limits without restoring the
				// conservative minimum frame that keeps intentional black borders.
				// Only a line-doubled interlaced buffer weaves two fields together.
				const bool interlaced = interlace_seen > 0 && vres > VRES_NONDOUBLE;
				expand_auto_crop_rect_to_visible_content(surface, crop_rect, hres, vres,
					interlaced, scan_state);
				{
					int left = crop_rect.x;
					int right = crop_rect.x + crop_rect.w;
					amiberry_auto_crop_ignore_growth_inside_window(left, right,
						source_crop_rect.x, source_crop_rect.x + source_crop_rect.w,
						raw_cx, raw_cx + raw_cw);
					crop_rect.x = left;
					crop_rect.w = right - left;
				}
				preserve_auto_crop_visible_content(surface, source_crop_rect, crop_rect,
					hres, vres, scan_state.border,
					(sprite_horizontal_edges & AUTOSCALE_SPRITE_EDGE_LEFT) != 0,
					(sprite_horizontal_edges & AUTOSCALE_SPRITE_EDGE_RIGHT) != 0, sprite_zero,
					visible_state,
					force_auto_crop || last_autocrop != auto_crop, scan_frame);
				// A trigger-initiated scan that left the rect unchanged means the
				// outside content is animated but does not affect the crop: back
				// off the trigger for a few frames so animated borders cannot
				// force a full scan every frame. The signature still refreshes
				// on every checked frame, so genuinely new outside content ends
				// the backoff at its first check after appearing.
				if (trigger_scan && auto_crop_rect_equals(last_scan_rect, crop_rect)) {
					trigger_backoff = auto_crop_trigger_backoff;
				}
				last_scan_rect = crop_rect;
				last_scan_base = { cx, cy, cw, ch };
				last_scan_hres = hres;
				last_scan_vres = vres;
				last_scan_surface = surface;
				last_scan_surface_w = surface_w;
				last_scan_surface_h = surface_h;
				scan_count++;

				// Re-baseline the outside signature against the scan's own
				// frame and rect. Without this, the first check after a scan
				// would adopt whatever that frame shows as the baseline
				// (empty signature on first activation, stale geometry
				// otherwise), so new outside content appearing between the
				// scan and the first check would go unnoticed until the
				// periodic scan.
				AmiberryAutoCropPixelBuffer scan_buffer;
				if (get_auto_crop_pixel_buffer(surface, scan_buffer)) {
					amiberry_auto_crop_outside_regions_changed(scan_buffer,
						{ last_scan_rect.x, last_scan_rect.y,
							last_scan_rect.w, last_scan_rect.h },
						scan_state.outside_signature);
				}
			}

			// Shrink hysteresis: software that alternates between a large
			// effect frame and a smaller picture (Pinball Illusions' intro
			// strobes full-surface raster shots between intro pictures) makes
			// consecutive scans produce alternating rects, which presents as
			// aspect flicker. When a scan result is smaller than the presented
			// rect while the register base and surface are unchanged, keep
			// presenting the larger rect until the smaller one has persisted
			// for auto_crop_shrink_hold_frames consecutive frames. Growth and
			// any register-base/surface change still apply immediately; only a
			// fresh scan that reproduces or moves the presented rect clears
			// the pending shrink — frames that merely reuse the last scan's
			// small result keep counting toward it.
			static SDL_Rect presented_rect = { 0, 0, 0, 0 };
			static SDL_Rect presented_base = { 0, 0, 0, 0 };
			static SDL_Surface* presented_surface = nullptr;
			static int presented_surface_w = 0, presented_surface_h = 0;
			static int presented_hres = -1, presented_vres = -1;
			static SDL_Rect pending_shrink_rect = { 0, 0, 0, 0 };
			static int pending_shrink_frames = 0;
			static bool pending_shrink_valid = false;
			const bool presented_context_matches = presented_surface == surface
				&& presented_surface_w == surface_w
				&& presented_surface_h == surface_h
				&& presented_hres == hres && presented_vres == vres
				&& presented_base.x == cx && presented_base.y == cy
				&& presented_base.w == cw && presented_base.h == ch
				&& presented_rect.w > 0 && presented_rect.h > 0;
			if (presented_context_matches
				&& auto_crop_rect_contains(presented_rect, crop_rect)
				&& !auto_crop_rect_equals(presented_rect, crop_rect)) {
				if (pending_shrink_valid
					&& auto_crop_rect_equals(pending_shrink_rect, crop_rect)) {
					pending_shrink_frames++;
				} else {
					pending_shrink_rect = crop_rect;
					pending_shrink_frames = 0;
					pending_shrink_valid = true;
				}
				if (pending_shrink_valid) {
					if (pending_shrink_frames >= auto_crop_shrink_hold_frames) {
						presented_rect = crop_rect;
						pending_shrink_valid = false;
					} else {
						crop_rect = presented_rect;
						clamp_auto_crop_rect(surface, crop_rect);
					}
				}
			} else if (scan_due
				|| !auto_crop_rect_equals(presented_rect, crop_rect)) {
				presented_rect = crop_rect;
				presented_base = { cx, cy, cw, ch };
				presented_surface = surface;
				presented_surface_w = surface_w;
				presented_surface_h = surface_h;
				presented_hres = hres;
				presented_vres = vres;
				pending_shrink_valid = false;
			}
		}
		cx = crop_rect.x;
		cy = crop_rect.y;
		cw = crop_rect.w;
		ch = crop_rect.h;
		if (raw_crop_valid && !raw_crop_provisional && cw > 0 && ch > 0) {
			last_valid_crop = crop_rect;
			last_valid_crop_hres = hres;
			last_valid_crop_vres = vres;
			last_valid_crop_available = true;
		}
#endif
		bool crop_is_stable = true;
#ifdef LIBRETRO
		crop_is_stable = crop_state.shrink_frames == 0;
#endif

		if (!force_auto_crop && last_autocrop == auto_crop
			&& last_cw == cw && last_ch == ch && last_cx == cx && last_cy == cy
			&& last_hres == hres && last_vres == vres
			&& last_content_hres == content_hres && last_content_vres == content_vres
			&& last_is_ntsc == is_ntsc
			&& last_surface == surface
			&& last_surface_w == surface_w
			&& last_surface_h == surface_h
			&& crop_is_stable)
		{
			return;
		}

#ifdef LIBRETRO
		const bool reset_policy = force_auto_crop || last_autocrop != auto_crop
			|| last_hres != hres || last_vres != vres
			|| last_is_ntsc != is_ntsc
			|| last_surface != surface
			|| last_surface_w != surface_w
			|| last_surface_h != surface_h;
#endif

		last_cw = cw;
		last_ch = ch;
		last_cx = cx;
		last_cy = cy;
		last_hres = hres;
		last_vres = vres;
		last_content_hres = content_hres;
		last_content_vres = content_vres;
		last_is_ntsc = is_ntsc;
		last_surface = surface;
		last_surface_w = surface_w;
		last_surface_h = surface_h;
		force_auto_crop = false;

#ifdef LIBRETRO
		apply_auto_crop_policy(surface, crop_rect, hres, vres, is_ntsc, crop_state, reset_policy);
#else
		const auto limited = amiberry_gfx_limit_auto_crop_zoom(
			{ crop_rect.x, crop_rect.y, crop_rect.w, crop_rect.h }, surface_w, surface_h);
		crop_rect = { limited.x, limited.y, limited.w, limited.h };
#endif
		cx = crop_rect.x;
		cy = crop_rect.y;
		cw = crop_rect.w;
		ch = crop_rect.h;

		// Integer scaling follows the native Amiga content grid, not any pixel
		// repetition introduced by the configured render resolution.
		int content_width, content_height;
		amiberry_gfx_native_content_dimensions(
			cw, ch, hres, vres, content_hres, content_vres,
			content_width, content_height);
		// A 31 kHz screen drawn without the doublescan setup has every line of its
		// own: superhires pixels on it are shaped like hires ones on a laced screen.
		const bool double_scan_lines = vres == VRES_NONDOUBLE && programmedmode
			&& doublescan <= 0 && interlace_seen <= 0
			&& amiberry_gfx_double_scan_timing(hblank_hz);
		const int shape_hres = double_scan_lines ? std::max(content_hres - 1, RES_LORES) : content_hres;
		const int shape_vres = double_scan_lines ? VRES_DOUBLE : content_vres;
		int source_width, source_height;
		auto_crop_display_dimensions(content_width, content_height,
			shape_hres, shape_vres, false, source_width, source_height);
		int width, height;
		amiberry_gfx_auto_crop_presentation_dimensions(
			source_width, source_height, is_ntsc, currprefs.gfx_correct_aspect != 0,
			width, height);
		// The presentation size no longer depends on the scaling method, so the
		// integer-scaling candidate is the same rectangle.
		const int integer_width = width;
		const int integer_height = height;
		int presentation_width = width;
		int presentation_height = height;
		int integer_presentation_width = integer_width;
		int integer_presentation_height = integer_height;
		int output_width = sdl_mode.w;
		int output_height = sdl_mode.h;
		// SDL software path needs logical size update
		if (mon->amiga_renderer) {
			SDL_GetCurrentRenderOutputSize(mon->amiga_renderer, &output_width, &output_height);
			if (output_width <= 0 || output_height <= 0) {
				output_width = sdl_mode.w;
				output_height = sdl_mode.h;
			}
#if defined(__linux__) && !defined(__ANDROID__)
			if (currprefs.gfx_correct_aspect && isfullscreen() > 0) {
				const float desired_aspect = amiberry_gfx_fullscreen_framebuffer_aspect(
					height > 0 ? static_cast<float>(width) / height : 0.0f,
					output_width, output_height, mon->desktop_width, mon->desktop_height);
				if (desired_aspect > 0.0f && presentation_height > 0) {
					presentation_width = std::max(1,
						static_cast<int>(presentation_height * desired_aspect + 0.5f));
				}
				const float integer_aspect = amiberry_gfx_fullscreen_framebuffer_aspect(
					integer_height > 0 ? static_cast<float>(integer_width) / integer_height : 0.0f,
					output_width, output_height, mon->desktop_width, mon->desktop_height);
				if (integer_aspect > 0.0f && integer_presentation_height > 0) {
					integer_presentation_width = std::max(1,
						static_cast<int>(integer_presentation_height * integer_aspect + 0.5f));
				}
			}
#endif
		}

		IRenderer* renderer = get_renderer(0);
		bool auto_integer_scaling = false;
		if (currprefs.scaling_method == -1 && integer_presentation_width > 0
			&& integer_presentation_height > 0) {
			const float presentation_aspect = presentation_height > 0
				? static_cast<float>(presentation_width) / presentation_height : 0.0f;
			int auto_width = 0;
			int auto_height = 0;
			auto_integer_scaling = amiberry_gfx_auto_integer_dimensions(
				output_width, output_height, integer_presentation_width,
				integer_presentation_width, integer_presentation_height, false,
				presentation_aspect, presentation_aspect, auto_width, auto_height);
			if (auto_integer_scaling) {
				presentation_width = integer_presentation_width;
				presentation_height = integer_presentation_height;
			}
		}
		if (mon->amiga_renderer) {
			renderer->set_auto_crop_presentation(0, currprefs.scaling_method,
				auto_integer_scaling, presentation_width, presentation_height);
		}
		auto& rq = renderer->render_quad;
		auto& cr = renderer->crop_rect;
		renderer->crop_aspect = (height > 0) ? static_cast<float>(width) / static_cast<float>(height) : 0.0f;
		renderer->crop_display_w = integer_width;
		renderer->crop_display_h = integer_height;
		write_log(_T("auto_crop: scans=%u raw=%dx%d+%d+%d valid=%d provisional=%d final=%dx%d+%d+%d render_res=%d/%d content_res=%d/%d content=%dx%d ntsc=%d (vblank=%.1fHz) => display %dx%d aspect=%.4f\n"),
			scan_count,
			raw_cw, raw_ch, raw_cx, raw_cy, raw_crop_valid, raw_crop_provisional,
			cw, ch, cx, cy, hres, vres,
			content_hres, content_vres, content_width, content_height,
			is_ntsc, vblank_hz, width, height, renderer->crop_aspect);
		rq = { dx, dy, presentation_width, presentation_height };
		cr = crop_rect;

		// ImGui OSK does not need position updates from texture
	}

	last_autocrop = auto_crop;
}
#endif

unsigned long target_lastsynctime()
{
	return last_synctime;
}

static int save_png(const SDL_Surface* surface, const std::string& path)
{
	return gfx_platform_save_png(surface, path);
}

void amiberry_gui_geometry_publish(const int monid,
	const AmiberryGfxRect& source, const AmiberryGfxRect& viewport,
	const AmiberryGuiViewportSpace viewport_space,
	const int drawable_width, const int drawable_height,
	const char* renderer_name)
{
	if (monid < 0 || monid >= MAX_AMIGAMONITORS || !renderer_name)
		return;
	if (amiberry_resolve_active_input_monitor() != monid)
		return;
	const auto* mon = &AMonitors[monid];
	const SDL_Surface* surface = get_amiga_surface(monid);
	if (!surface || !mon->amiga_window)
		return;

	int window_width = mon->logical_window_width;
	int window_height = mon->logical_window_height;
	if (window_width <= 0 || window_height <= 0) {
		SDL_GetWindowSize(mon->amiga_window, &window_width, &window_height);
	}
	if (window_width <= 0 || window_height <= 0)
		return;

	const int source_left = std::clamp(source.x, 0, surface->w);
	const int source_top = std::clamp(source.y, 0, surface->h);
	const int source_right = std::clamp(source.x + source.w, source_left, surface->w);
	const int source_bottom = std::clamp(source.y + source.h, source_top, surface->h);
	const AmiberryGfxRect clipped_source{
		source_left, source_top, source_right - source_left, source_bottom - source_top
	};
	if (clipped_source.w <= 0 || clipped_source.h <= 0
		|| viewport.w <= 0 || viewport.h <= 0)
		return;

	AmiberryGfxRect logical_viewport{};
	if (viewport_space == AmiberryGuiViewportSpace::SdlRendererLogical) {
		if (!mon->amiga_renderer)
			return;
		float left = 0.0f;
		float top = 0.0f;
		float right = 0.0f;
		float bottom = 0.0f;
		if (!SDL_RenderCoordinatesToWindow(mon->amiga_renderer,
			static_cast<float>(viewport.x), static_cast<float>(viewport.y),
			&left, &top)
			|| !SDL_RenderCoordinatesToWindow(mon->amiga_renderer,
				static_cast<float>(viewport.x + viewport.w),
				static_cast<float>(viewport.y + viewport.h), &right, &bottom)) {
			return;
		}
		const int logical_left = static_cast<int>(std::lround(left));
		const int logical_top = static_cast<int>(std::lround(top));
		const int logical_right = static_cast<int>(std::lround(right));
		const int logical_bottom = static_cast<int>(std::lround(bottom));
		logical_viewport = {
			logical_left, logical_top,
			logical_right - logical_left, logical_bottom - logical_top
		};
	} else {
		logical_viewport = amiberry_gui_drawable_to_logical_rect(
			viewport, drawable_width, drawable_height,
			window_width, window_height);
	}
	if (logical_viewport.w <= 0 || logical_viewport.h <= 0)
		return;

	AmiberryGuiGeometrySnapshot snapshot;
	snapshot.monitor_id = monid;
	snapshot.display_id = amiberry_get_active_display_id(monid);
	snapshot.display_mode = mon->screen_is_picasso ? "rtg" : "native";
	snapshot.renderer = renderer_name;
	snapshot.image_width = surface->w;
	snapshot.image_height = surface->h;
	snapshot.source = clipped_source;
	snapshot.viewport = logical_viewport;
	snapshot.window_width = window_width;
	snapshot.window_height = window_height;
	snapshot.valid = true;
	gui_geometry_state.publish(std::move(snapshot));
}

void amiberry_gui_geometry_invalidate(const int monid)
{
	gui_geometry_state.invalidate(monid);
}

void amiberry_gui_geometry_set_active_monitor(const int monid)
{
	gui_geometry_state.set_active_monitor(monid);
}

AmiberryGuiGeometrySnapshot amiberry_gui_geometry_snapshot()
{
	return gui_geometry_state.snapshot();
}

AmiberryGuiGuardedInputResult amiberry_gui_guarded_input_apply(
	const AmiberryGuiGuardedInputRequest& request,
	const AmiberryGuiGuardedInputEnvironment& environment,
	const AmiberryGuiInputMutation& mutation)
{
	return amiberry_gui_guarded_input(
		gui_geometry_state, request, environment, mutation);
}

static bool saved_png_dimensions(const std::string& path, int& width, int& height)
{
	unsigned char header[24]{};
	FILE* file = fopen(path.c_str(), "rb");
	if (!file)
		return false;
	const size_t bytes_read = fread(header, 1, sizeof header, file);
	fclose(file);
	return bytes_read == sizeof header
		&& amiberry_gui_png_dimensions(header, sizeof header, width, height);
}

bool amiberry_actionable_screenshot_supported(const int monid)
{
	IRenderer* renderer = get_renderer(monid);
	return renderer && renderer->supports_actionable_screenshot();
}

bool amiberry_capture_actionable_screenshot(const int monid,
	const std::string& path, AmiberryGuiGeometrySnapshot& snapshot)
{
	if (!amiberry_actionable_screenshot_supported(monid))
		return false;

	if (current_screenshot != nullptr) {
		SDL_DestroySurface(current_screenshot);
		current_screenshot = nullptr;
	}

	for (int attempt = 0; attempt < 3; ++attempt) {
		// Zero-copy image mode does not update the Picasso96 span; refresh
		// it from the live export so the capture shows current pixels.
		minigl_display_materialize();
		const auto before = amiberry_gui_geometry_snapshot();
		SDL_Surface* surface = get_amiga_surface(monid);
		if (!before.valid || before.monitor_id != monid || !surface
			|| before.image_width != surface->w
			|| before.image_height != surface->h) {
			return false;
		}

		SDL_Surface* duplicate = SDL_DuplicateSurface(surface);
		if (!duplicate)
			return false;
		const auto after = amiberry_gui_geometry_snapshot();
		if (after.valid && after.runtime_id == before.runtime_id
			&& after.geometry_revision == before.geometry_revision
			&& after.monitor_id == before.monitor_id
			&& duplicate->w == before.image_width
			&& duplicate->h == before.image_height) {
			current_screenshot = duplicate;
			snapshot = before;
			break;
		}
		SDL_DestroySurface(duplicate);
	}
	if (!current_screenshot)
		return false;

	const int saved = save_png(current_screenshot, path);
	SDL_DestroySurface(current_screenshot);
	current_screenshot = nullptr;
	if (!saved)
		return false;

	int saved_width = 0;
	int saved_height = 0;
	if (!saved_png_dimensions(path, saved_width, saved_height)
		|| saved_width != snapshot.image_width
		|| saved_height != snapshot.image_height) {
		std::remove(path.c_str());
		return false;
	}

	snapshot.capture_nonce = snapshot.runtime_id + "-"
		+ std::to_string(++gui_capture_sequence);
	return true;
}

bool create_screenshot()
{
    if (current_screenshot != nullptr)
    {
        SDL_DestroySurface(current_screenshot);
        current_screenshot = nullptr;
    }

    // Zero-copy image mode does not update the Picasso96 span; refresh it
    // from the live export so every screenshot path captures current
    // pixels rather than the last span-backed frame.
    minigl_display_materialize();
    SDL_Surface* surface = get_amiga_surface(0);
    return gfx_platform_create_screenshot(surface, &current_screenshot);
}

int save_thumb(const std::string& path)
{
	auto ret = 0;
	if (current_screenshot != nullptr)
	{
		ret = save_png(current_screenshot, path);
		SDL_DestroySurface(current_screenshot);
		current_screenshot = nullptr;
	}
	return ret;
}

bool screenshot_save(int monid, const TCHAR* path)
{
	(void)monid;
	if (!path || !*path || !create_screenshot())
		return false;
	return save_thumb(path) != 0;
}

void screenshot(int monid, int mode, int doprepare)
{
	if (!create_screenshot())
	{
		write_log(_T("Failed to create screenshot\n"));
		return;
	}

	std::string name = current_content_name();
	if (name.empty())
		name = "default";

	const std::string base_path = get_screenshot_path() + name;

	screenshot_filename = base_path + ".png";

	// Avoid overwriting existing screenshots by appending a number
	for (int counter = 1; counter <= 9999 && access(screenshot_filename.c_str(), F_OK) == 0; counter++) {
		screenshot_filename = base_path + "_" + std::to_string(counter) + ".png";
	}

	if (save_thumb(screenshot_filename))
		statusline_add_message(STATUSTYPE_OTHER, _T("Screenshot: %s"), extract_filename(screenshot_filename).c_str());
	else
		statusline_add_message(STATUSTYPE_OTHER, _T("Screenshot failed"));
}
