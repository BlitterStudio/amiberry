/*
 * sdl_renderer.cpp - SDL3 software renderer backend implementation of IRenderer
 *
 * Owns SDL3 texture state and implements frame rendering/presentation
 * using SDL3_Renderer (SDL_RenderTexture, SDL_RenderPresent).
 *
 * Copyright 2026 Dimitris Panokostas
 */

#include "sysdeps.h"

// SDL software renderer backend. Compiled in every configuration (it only
// depends on SDL3 + irenderer.h): primary renderer in no-GL builds and the
// runtime GL-to-SDL demotion target in USE_OPENGL builds (gfx_window.cpp).
#include "options.h"
#include "xwin.h"
#include "picasso96.h"
#include "statusline.h"

#include "sdl_renderer.h"
#include "amiberry_gfx.h"
#include "amiberry_gfx_geometry.h"
#include "display_modes.h"
#include "gfx_platform_internal.h"
#include "imgui_overlay.h"
#include "imgui_osk.h"
#include "on_screen_joystick.h"

#ifdef AMIBERRY

// External globals (defined in amiberry_gfx.cpp)
extern SDL_Surface* amiga_surface;

SDLRenderer* get_sdl_renderer()
{
	return dynamic_cast<SDLRenderer*>(g_renderer.get());
}

// Each renderer records whether gfx_api_options asked for the software
// driver when it was created: a window shared with the GUI hands the
// emulation a renderer that may date from another setting.
static constexpr const char* software_requested_property = "amiberry.software_requested";

SDL_Renderer* create_sdl_renderer_for_prefs(SDL_Window* window)
{
	const bool software = currprefs.gfx_api_options == 1;
	SDL_Renderer* renderer = SDL_CreateRenderer(window, software ? "software" : nullptr);
	if (renderer)
		SDL_SetBooleanProperty(SDL_GetRendererProperties(renderer), software_requested_property, software);
	return renderer;
}

bool sdl_renderer_matches_prefs(SDL_Renderer* renderer)
{
	return SDL_GetBooleanProperty(SDL_GetRendererProperties(renderer), software_requested_property, false)
		== (currprefs.gfx_api_options == 1);
}

// --- Context lifecycle ---

bool SDLRenderer::init_context(SDL_Window* /*window*/)
{
	// SDL software path: no separate context needed
	return true;
}

void SDLRenderer::destroy_context()
{
	// SDL software path: nothing to do
}

bool SDLRenderer::has_context() const
{
	// SDL software path: always considered "valid" when a renderer exists
	return true;
}

// --- Window creation support ---

SDL_WindowFlags SDLRenderer::get_window_flags() const
{
#if !defined(__ANDROID__)
	return kmsdrm_detected ? 0 : SDL_WINDOW_HIGH_PIXEL_DENSITY;
#else
	return 0;
#endif
}

bool SDLRenderer::set_context_attributes(int /*mode*/)
{
	// SDL software path: no GL attributes to set
	return true;
}

bool SDLRenderer::create_platform_renderer(AmigaMonitor* mon)
{
#if !defined(__ANDROID__)
	// A renderer adopted from the GUI on a shared window may have been
	// created for another gfx_api_options setting: replace it.
	if (mon->amiga_renderer && !sdl_renderer_matches_prefs(mon->amiga_renderer))
	{
		close_hwnds_cleanup(mon);
		if (mon->statusline_texture) {
			SDL_DestroyTexture(mon->statusline_texture);
			mon->statusline_texture = nullptr;
		}
		if (mon->gui_renderer == mon->amiga_renderer)
			mon->gui_renderer = nullptr;
		on_screen_joystick_quit();
		SDL_DestroyRenderer(mon->amiga_renderer);
		mon->amiga_renderer = nullptr;
	}
#endif
	if (mon->amiga_renderer == nullptr)
	{
		mon->amiga_renderer = create_sdl_renderer_for_prefs(mon->amiga_window);
		if (mon->amiga_renderer == nullptr) {
			write_log("Unable to create a renderer: %s\n", SDL_GetError());
			return false;
		}
	}
	return true;
}

void SDLRenderer::destroy_platform_renderer(AmigaMonitor* mon)
{
	if (mon->amiga_renderer)
	{
#if defined(__ANDROID__)
		// Don't destroy the renderer on Android, as we reuse it
#elif defined(_WIN32)
		if (mon->gui_renderer == mon->amiga_renderer) {
			// GUI is sharing this renderer - don't destroy
		} else {
			// The on-screen joystick's textures die with the renderer; it
			// is set up again for the next one (gfx_window.cpp).
			on_screen_joystick_quit();
			SDL_DestroyRenderer(mon->amiga_renderer);
			mon->amiga_renderer = nullptr;
		}
#else
		// The on-screen joystick's textures die with the renderer; left
		// pointing at them, its next set-up destroyed them a second time.
		on_screen_joystick_quit();
		SDL_DestroyRenderer(mon->amiga_renderer);
		mon->amiga_renderer = nullptr;
#endif
	}
}

// --- Texture / shader allocation ---

static SDL_PixelFormat opaque_texture_format(const SDL_PixelFormat fmt)
{
	switch (fmt)
	{
	case SDL_PIXELFORMAT_ABGR8888:
		return SDL_PIXELFORMAT_XBGR8888;
	case SDL_PIXELFORMAT_ARGB8888:
		return SDL_PIXELFORMAT_XRGB8888;
	case SDL_PIXELFORMAT_RGBA8888:
		return SDL_PIXELFORMAT_RGBX8888;
	case SDL_PIXELFORMAT_BGRA8888:
		return SDL_PIXELFORMAT_BGRX8888;
	default:
		return fmt;
	}
}

bool SDLRenderer::alloc_texture(int monid, int w, int h)
{
	if (currprefs.headless) return true;
	if (w == 0 || h == 0) return false;
	if (gfx_platform_skip_alloctexture(monid, w, h)) return true;

	const SDL_PixelFormat tex_format = opaque_texture_format(pixel_format);

	if (w < 0 || h < 0)
	{
		if (m_amiga_texture)
		{
			float tex_fw, tex_fh;
			SDL_GetTextureSize(m_amiga_texture, &tex_fw, &tex_fh);
			int width = static_cast<int>(tex_fw);
			int height = static_cast<int>(tex_fh);
			if (width == -w && height == -h && m_texture_format == tex_format)
			{
				set_scaling(monid, &currprefs, width, height);
				return true;
			}
		}
		return false;
	}

	if (m_amiga_texture != nullptr)
		SDL_DestroyTexture(m_amiga_texture);

	AmigaMonitor* mon = &AMonitors[monid];
	m_amiga_texture = SDL_CreateTexture(mon->amiga_renderer, tex_format, SDL_TEXTUREACCESS_STREAMING, w, h);
	if (m_amiga_texture != nullptr)
	{
		SDL_SetTextureBlendMode(m_amiga_texture, SDL_BLENDMODE_NONE);
		m_texture_format = tex_format;
	}
	return m_amiga_texture != nullptr;
}

void SDLRenderer::set_scaling(int monid, const uae_prefs* p, int w, int h)
{
	AmigaMonitor* mon = &AMonitors[monid];
	if (currprefs.headless) return;
	amiberry_gui_geometry_invalidate(monid);
	m_scaling_width = w;
	m_scaling_height = h;

	SDL_ScaleMode scale_mode = SDL_SCALEMODE_NEAREST;
	bool integer_scale = false;
	bool auto_scale = false;
	bool stretch_to_fill = false;

	switch (p->scaling_method) {
	case -1: // Auto
		scale_mode = SDL_SCALEMODE_LINEAR;
		auto_scale = !mon->screen_is_picasso;
		break;
	case 0: scale_mode = SDL_SCALEMODE_NEAREST; break;
	case 1: scale_mode = SDL_SCALEMODE_LINEAR; break;
	case 2: scale_mode = SDL_SCALEMODE_NEAREST; integer_scale = true; break;
	// Stretch applies to native modes only; RTG has its own scaling modes.
	case 3:
		scale_mode = SDL_SCALEMODE_LINEAR;
		stretch_to_fill = !mon->screen_is_picasso;
		break;
	default: scale_mode = SDL_SCALEMODE_LINEAR; break;
	}

	int logical_width = w;
	int logical_height = h;
#if defined(__linux__) && !defined(__ANDROID__)
	if (mon->amiga_renderer && !mon->screen_is_picasso && currprefs.gfx_correct_aspect
		&& isfullscreen() > 0) {
		int output_width = 0;
		int output_height = 0;
		SDL_GetCurrentRenderOutputSize(mon->amiga_renderer, &output_width, &output_height);
		float desired_aspect = (crop_aspect > 0.0f)
			? crop_aspect : calculate_desired_aspect(mon);
		desired_aspect = amiberry_gfx_fullscreen_framebuffer_aspect(desired_aspect,
			output_width, output_height, mon->desktop_width, mon->desktop_height);
		if (desired_aspect > 0.0f && logical_height > 0) {
			logical_width = std::max(1, static_cast<int>(logical_height * desired_aspect + 0.5f));
			render_quad = { 0, 0, logical_width, logical_height };
		}
	}
#endif

	if (auto_scale && logical_width > 0 && logical_height > 0) {
		int output_width = 0;
		int output_height = 0;
		SDL_GetCurrentRenderOutputSize(mon->amiga_renderer, &output_width, &output_height);
		if (output_width <= 0 || output_height <= 0) {
			output_width = sdl_mode.w;
			output_height = sdl_mode.h;
		}
		const float desired_aspect = static_cast<float>(logical_width) / logical_height;
		int auto_width = 0;
		int auto_height = 0;
		integer_scale = amiberry_gfx_auto_integer_dimensions(
			output_width, output_height, logical_width, logical_width, logical_height,
			false, desired_aspect, desired_aspect, auto_width, auto_height);
		if (integer_scale)
			scale_mode = SDL_SCALEMODE_NEAREST;
	}

	// SDL3: scale mode is per-texture, set on the amiga texture
	if (m_amiga_texture)
		SDL_SetTextureScaleMode(m_amiga_texture, scale_mode);

	// SDL3: integer scaling via logical presentation mode
	if (integer_scale)
		SDL_SetRenderLogicalPresentation(mon->amiga_renderer, logical_width, logical_height, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
	else if (stretch_to_fill)
		SDL_SetRenderLogicalPresentation(mon->amiga_renderer, logical_width, logical_height, SDL_LOGICAL_PRESENTATION_STRETCH);
	else
		SDL_SetRenderLogicalPresentation(mon->amiga_renderer, logical_width, logical_height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
}

void SDLRenderer::set_auto_crop_presentation(const int monid, const int scaling_method,
	const bool auto_integer_scaling, const int width, const int height)
{
	AmigaMonitor* mon = &AMonitors[monid];
	amiberry_gui_geometry_invalidate(monid);
	const bool integer_scaling = scaling_method == 2
		|| (scaling_method == -1 && auto_integer_scaling);
	const bool stretch_to_fill = scaling_method == 3;
	const SDL_ScaleMode scale_mode = scaling_method == 0 || integer_scaling
		? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR;

	if (m_amiga_texture)
		SDL_SetTextureScaleMode(m_amiga_texture, scale_mode);
	SDL_SetRenderLogicalPresentation(mon->amiga_renderer, width, height,
		integer_scaling ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE
			: stretch_to_fill ? SDL_LOGICAL_PRESENTATION_STRETCH
				: SDL_LOGICAL_PRESENTATION_LETTERBOX);
}

void SDLRenderer::refresh_scaling_after_resize(const int monid)
{
	AmigaMonitor* mon = &AMonitors[monid];
	if (currprefs.scaling_method != -1 || mon->screen_is_picasso)
		return;

	if (amiberry_gfx_auto_crop_active()) {
		force_auto_crop = true;
		return;
	}

	if (m_scaling_width > 0 && m_scaling_height > 0)
		set_scaling(monid, &currprefs, m_scaling_width, m_scaling_height);
}

// --- OSD texture synchronization ---

void SDLRenderer::sync_osd_texture(int monid, int led_width, int led_height)
{
	AmigaMonitor* mon = &AMonitors[monid];
	if (!mon->amiga_renderer)
		return;

	// Destroy and recreate texture if dimensions changed
	if (mon->statusline_texture) {
		float tw_f, th_f;
		SDL_GetTextureSize(mon->statusline_texture, &tw_f, &th_f);
		int tw = static_cast<int>(tw_f);
		int th = static_cast<int>(th_f);
		if (tw != led_width || th != led_height) {
			SDL_DestroyTexture(mon->statusline_texture);
			mon->statusline_texture = nullptr;
		}
	}

	// Create texture if needed
	if (!mon->statusline_texture) {
		mon->statusline_texture = SDL_CreateTexture(mon->amiga_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, led_width, led_height);
		if (mon->statusline_texture) {
			SDL_SetTextureBlendMode(mon->statusline_texture, SDL_BLENDMODE_BLEND);
			SDL_SetTextureScaleMode(mon->statusline_texture, SDL_SCALEMODE_NEAREST);
		}
	}

	// Upload surface pixels to texture
	if (mon->statusline_texture && mon->statusline_surface)
		SDL_UpdateTexture(mon->statusline_texture, nullptr, mon->statusline_surface->pixels, mon->statusline_surface->pitch);
}

// --- VSync ---

void SDLRenderer::update_vsync(int /*monid*/)
{
	// SDL software path: VSync handled by renderer flags at creation time
}

// --- Frame rendering ---

bool SDLRenderer::render_frame(int monid, int mode, int immediate)
 {
	SDL_Surface* surface = get_amiga_surface(monid);
	if (m_amiga_texture && surface) {
	 const amigadisplay* ad = &adisplays[monid];
        AmigaMonitor* mon = &AMonitors[monid];

        // Ensure the draw color is black for clearing
        SDL_SetRenderDrawColor(mon->amiga_renderer, 0, 0, 0, 255);
        SDL_RenderClear(mon->amiga_renderer);

        // Move pending dirty rects to local state under the mutex so texture
        // uploads run without holding dirty_rects_mutex.
        std::vector<SDL_Rect> dirty_rects;
        bool full_render = false;
        {
            std::lock_guard<std::mutex> lock(mon->dirty_rects_mutex);
            full_render = mon->full_render_needed || mon->dirty_rects.empty();
            if (!full_render) {
                dirty_rects.swap(mon->dirty_rects);
            } else {
                mon->dirty_rects.clear();
            }
            mon->full_render_needed = false;
        }

        // If a full render is needed or there are no specific dirty rects, update the whole texture.
        if (full_render) {
            if (surface) {
                SDL_UpdateTexture(m_amiga_texture, NULL, surface->pixels, surface->pitch);
            }
        } else {
            // Otherwise, update only the collected dirty rectangles.
            const auto* fmt = SDL_GetPixelFormatDetails(surface->format);
            const int bpp = fmt ? fmt->bytes_per_pixel : 4;
            const auto* base = static_cast<const uae_u8*>(surface->pixels);
            const int pitch = surface->pitch;
            for (const auto& rect : dirty_rects) {
                SDL_UpdateTexture(m_amiga_texture, &rect, base + rect.y * pitch + rect.x * bpp, pitch);
            }
        }

        AmiberryGfxRect source{0, 0, surface->w, surface->h};
        AmiberryGfxRect viewport{render_quad.x, render_quad.y, render_quad.w, render_quad.h};
        if (ad->picasso_on) {
            viewport = source;

            int lw, lh;
            SDL_GetRenderLogicalPresentation(mon->amiga_renderer, &lw, &lh, nullptr);
            if (lw != surface->w || lh != surface->h) {
			SDL_SetRenderLogicalPresentation(mon->amiga_renderer, surface->w, surface->h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
            }
        } else {
            // render_quad is the area the whole crop window fills. Manual crop
            // offsets can move the window past the surface edges; draw only
            // its part over the surface, and leave the rest black.
            const AmiberryGfxRect window = amiberry_gfx_presented_source_rect(
                {crop_rect.x, crop_rect.y, crop_rect.w, crop_rect.h}, surface->w, surface->h);
            source = amiberry_gfx_visible_source_rect(window, surface->w, surface->h);
            viewport = amiberry_gfx_visible_dest_rect(viewport, window, source);
        }
        const SDL_FRect f_crop = { static_cast<float>(source.x), static_cast<float>(source.y),
            static_cast<float>(source.w), static_cast<float>(source.h) };
        const SDL_FRect f_quad = { static_cast<float>(viewport.x), static_cast<float>(viewport.y),
            static_cast<float>(viewport.w), static_cast<float>(viewport.h) };
		amiberry_gui_geometry_publish(monid, source, viewport,
			AmiberryGuiViewportSpace::SdlRendererLogical, 0, 0, "sdl");

        SDL_RenderTextureRotated(mon->amiga_renderer, m_amiga_texture, &f_crop, &f_quad, 0, nullptr, SDL_FLIP_NONE);


		// Render Software Cursor Overlay for RTG (when using relative mouse mode)
		if (ad->picasso_on && p96_uses_software_cursor()) {
			if (p96_cursor_needs_update() || !m_cursor_overlay_texture) {
				SDL_Surface* s = p96_get_cursor_overlay_surface();
				if (s) {
					if (m_cursor_overlay_texture)
						SDL_DestroyTexture(m_cursor_overlay_texture);
					m_cursor_overlay_texture = SDL_CreateTextureFromSurface(mon->amiga_renderer, s);
					if (m_cursor_overlay_texture)
						SDL_SetTextureBlendMode(m_cursor_overlay_texture, SDL_BLENDMODE_BLEND);
				}
			}

			if (m_cursor_overlay_texture) {
				int cx, cy, cw, ch;
				p96_get_cursor_position(&cx, &cy);
				p96_get_cursor_dimensions(&cw, &ch);

				// Renderer logical size matches RTG resolution, so 1:1 mapping
				SDL_FRect dst_cursor = { static_cast<float>(cx), static_cast<float>(cy),
					static_cast<float>(cw), static_cast<float>(ch) };
				SDL_RenderTexture(mon->amiga_renderer, m_cursor_overlay_texture, nullptr, &dst_cursor);
			}
		}

		// GPU-composited Status Line (OSD) for both native and RTG
		if ((((currprefs.leds_on_screen & STATUSLINE_CHIPSET) && !ad->picasso_on) ||
			 ((currprefs.leds_on_screen & STATUSLINE_RTG) && ad->picasso_on)) && mon->statusline_texture)
		{
		// WinUAE parity: the status line is an unscaled overlay positioned in
		// output pixels. Temporarily bypass the logical presentation transform
		// used for the scaled Amiga image.
		int slx, sly, out_w, out_h;
		SDL_GetCurrentRenderOutputSize(mon->amiga_renderer, &out_w, &out_h);
		statusline_getpos(monid, &slx, &sly, out_w, out_h);
		// statusline_getpos positions the LED bar (TD_TOTAL_HEIGHT * mult),
		// but the surface also carries a message area above it. Anchor the
		// LED bar at the returned position and let the message extend up.
		const int led_h = TD_TOTAL_HEIGHT * (statusline_get_multiplier(monid) / 100);
		SDL_FRect dst_osd = { static_cast<float>(slx),
			static_cast<float>(sly - (mon->statusline_surface->h - led_h)),
			static_cast<float>(mon->statusline_surface->w), static_cast<float>(mon->statusline_surface->h) };
		int lw = 0, lh = 0;
		auto lmode = SDL_LOGICAL_PRESENTATION_DISABLED;
		SDL_GetRenderLogicalPresentation(mon->amiga_renderer, &lw, &lh, &lmode);
		SDL_SetRenderLogicalPresentation(mon->amiga_renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
		SDL_RenderTexture(mon->amiga_renderer, mon->statusline_texture, nullptr, &dst_osd);
		SDL_SetRenderLogicalPresentation(mon->amiga_renderer, lw, lh, lmode);
		}

		render_vkbd(monid);
		render_onscreen_joystick(monid);

		return true;
	}

	return false;
}

// --- Virtual keyboard / on-screen joystick wrappers ---

void SDLRenderer::render_vkbd(int monid)
{
	if (vkbd_allowed(monid) && imgui_osk_should_render())
	{
		AmigaMonitor* mon = &AMonitors[monid];
		if (!mon->amiga_renderer) return;
		imgui_overlay_begin_frame();
		imgui_osk_render();
		imgui_overlay_end_frame();
	}
}

void SDLRenderer::render_onscreen_joystick(int monid)
{
	if (on_screen_joystick_is_enabled() && !imgui_osk_should_render())
	{
		AmigaMonitor* mon = &AMonitors[monid];
		on_screen_joystick_redraw(mon->amiga_renderer);
	}
}

bool SDLRenderer::present_frame(int monid, int mode)
{
	if (gfx_platform_present_frame(get_amiga_surface(monid))) {
		return true;
	}

	// Skip presentation if headless mode
	if (currprefs.headless) {
		return false;
	}

	const AmigaMonitor* mon = &AMonitors[monid];
	if (!mon->amiga_renderer) {
		return false;
	}
	const bool presented = SDL_RenderPresent(mon->amiga_renderer);
	if (m_vsync.waitvblankthread_mode <= 0)
		m_vsync.wait_vblank_timestamp = read_processor_time();
	return presented;
}

// Shader management and bezel overlay: uses IRenderer defaults (no-op)

// --- Drawable size query ---

void SDLRenderer::get_gfx_offset(int monid, float src_w, float src_h, float src_x, float src_y,
	float* dx, float* dy, float* mx, float* my)
{
	const AmigaMonitor* mon = &AMonitors[monid];

	*dx = 0; *dy = 0; *mx = 1.0f; *my = 1.0f;

	if (!adisplays[monid].picasso_on) {
		// Native frames draw the presented source rect into render_quad, and
		// pointer events arrive in the same logical presentation space
		// (SDL_RenderCoordinatesFromWindow already strips letterboxing).
		const AmiberryGfxInputOffset offset = amiberry_gfx_input_offset(
			{ render_quad.x, render_quad.y, render_quad.w, render_quad.h },
			src_x, src_y, src_w, src_h, false);
		*dx = offset.dx;
		*dy = offset.dy;
		*mx = offset.mx;
		*my = offset.my;
		return;
	}

	if (isfullscreen() < 0) {
		if (!(mon->scalepicasso && mon->screen_is_picasso) &&
			!(mon->currentmode.fullfill && (mon->currentmode.current_width > mon->currentmode.native_width ||
			                                 mon->currentmode.current_height > mon->currentmode.native_height))) {
			*dx += (mon->currentmode.native_width - mon->currentmode.current_width) / 2;
			*dy += (mon->currentmode.native_height - mon->currentmode.current_height) / 2;
		}
	}
}

void SDLRenderer::get_drawable_size(SDL_Window* w, int* width, int* height)
{
	if (get_kmsdrm_drawable_size(w, width, height))
		return;

	// SDL3 software path: try to find the monitor owning this window
	for (int i = 0; i < MAX_AMIGAMONITORS; i++) {
		if (AMonitors[i].amiga_window == w && AMonitors[i].amiga_renderer) {
			SDL_GetCurrentRenderOutputSize(AMonitors[i].amiga_renderer, width, height);
			return;
		}
	}
	// Fallback: use monitor 0
	if (AMonitors[0].amiga_renderer) {
		SDL_GetCurrentRenderOutputSize(AMonitors[0].amiga_renderer, width, height);
	}
}

// get_vblank_timestamp() uses base class default (returns m_vsync.wait_vblank_timestamp)

// --- GUI context transitions ---

void SDLRenderer::prepare_gui_sharing(AmigaMonitor* mon)
{
	if (mon->amiga_renderer && !mon->gui_renderer)
		mon->gui_renderer = mon->amiga_renderer;
}

// --- Cleanup ---

void SDLRenderer::close_hwnds_cleanup(AmigaMonitor* mon)
{
	if (m_amiga_texture)
	{
		SDL_DestroyTexture(m_amiga_texture);
		m_amiga_texture = nullptr;
	}
	if (m_cursor_overlay_texture)
	{
		SDL_DestroyTexture(m_cursor_overlay_texture);
		m_cursor_overlay_texture = nullptr;
	}
}

#endif // AMIBERRY
