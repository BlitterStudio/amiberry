/*
 * opengl_renderer.cpp - OpenGL backend implementation of IRenderer
 *
 * Owns the GL context, shader state, overlay resources, and all
 * GL-specific rendering logic (shader dispatch, overlays, frame
 * presentation).
 *
 * Copyright 2026 Dimitris Panokostas
 */

#include "sysdeps.h"

#ifdef USE_OPENGL

#include "options.h"
#include "custom.h"
#include "xwin.h"
#include "picasso96.h"

#include "opengl_renderer.h"
#include "amiberry_gfx.h"
#include "amiberry_gfx_geometry.h"
#include "gfx_window.h"
#include "drawing.h"
#include "fsdb_host.h"
#include "gfx_platform_internal.h"
#include "gl_platform.h"
#include "crtemu.h"
#include "crt_frame.h"
#include "external_shader.h"
#include "shader_preset.h"
#include "target.h"
#include "statusline.h"
#include "imgui_overlay.h"
#include "minigl_display.h"
#include "dmabuf_surface.h"
#if defined(__linux__)
#include <dlfcn.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <limits>
#endif
#include "imgui_osk.h"
#include "on_screen_joystick.h"
#include "on_screen_joystick_layout.h"
#include "gui/gui_handling.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <SDL3_image/SDL_image.h>

#ifndef GL_BGRA
#ifdef GL_BGRA_EXT
#define GL_BGRA GL_BGRA_EXT
#else
#define GL_BGRA 0x80E1
#endif
#endif

#ifdef AMIBERRY

// Declared in amiberry_gfx.cpp (no header)
extern float amiberry_getrefreshrate(int monid);

// --- get_opengl_renderer() helper ---

OpenGLRenderer* get_opengl_renderer()
{
	return dynamic_cast<OpenGLRenderer*>(g_renderer.get());
}

static const uae_prefs& get_active_filter_prefs()
{
	return gui_running ? changed_prefs : currprefs;
}

static const char* get_selected_shader_name(const AmigaMonitor* mon)
{
	const auto& prefs = get_active_filter_prefs();
	return mon->screen_is_picasso ? prefs.shader_rtg : prefs.shader;
}

static void resolve_gl_pixel_format(uint32_t sdl_pixel_format, GLenum& fmt, GLenum& type, int& bpp)
{
	if (sdl_pixel_format == SDL_PIXELFORMAT_ARGB8888) {
		fmt = GL_BGRA;
		type = GL_UNSIGNED_BYTE;
		bpp = 4;
		return;
	}
	// Currently unreachable — update_pixel_format() always selects 32-bit host format
	if (sdl_pixel_format == SDL_PIXELFORMAT_RGB565) {
		fmt = GL_RGB;
		type = GL_UNSIGNED_SHORT_5_6_5;
		bpp = 2;
		return;
	}
	if (sdl_pixel_format == SDL_PIXELFORMAT_XRGB1555) {
		fmt = GL_RGBA;
		type = GL_UNSIGNED_SHORT_5_5_5_1;
		bpp = 2;
		return;
	}
	fmt = GL_RGBA;
	type = GL_UNSIGNED_BYTE;
	bpp = 4;
}

// --- Context lifecycle ---

bool OpenGLRenderer::init_context(SDL_Window* window)
{
	m_osd_upload = {};
	write_log("DEBUG: Initializing OpenGL Context...\n");
	amiberry_hw_vsync_pacing_set_blocking(false);

	m_gl_context = SDL_GL_CreateContext(window);
	if (!m_gl_context) {
		write_log(_T("!!! SDL_GL_CreateContext failed: %hs\n"), SDL_GetError());
		return false;
	}

	if (!SDL_GL_MakeCurrent(window, m_gl_context)) {
		write_log(_T("!!! SDL_GL_MakeCurrent failed: %hs\n"), SDL_GetError());
		SDL_GL_DestroyContext(m_gl_context);
		m_gl_context = nullptr;
		return false;
	}

	// Load OpenGL extension functions (does nothing on Android/GLES3)
	if (!gl_platform_init()) {
		const GLubyte* ver = glGetString(GL_VERSION);
		const GLubyte* ren = glGetString(GL_RENDERER);
		write_log(_T("!!! OpenGL extension loading failed (version=%hs renderer=%hs); "
			"the host GL driver is too old (shaders/VBO/VAO required).\n"),
			ver ? reinterpret_cast<const char*>(ver) : "<null>",
			ren ? reinterpret_cast<const char*>(ren) : "<null>");
#if defined(_WIN32)
		write_log(_T("!!! On Windows this usually means the default \"GDI Generic\" "
			"software OpenGL 1.1 implementation is being used (common in VMs without "
			"GPU passthrough).  Install Mesa3D or use a hardware-accelerated GPU.\n"));
#endif
		/* gl_platform_init() failing leaves shader/VBO/VAO function pointers
		 * NULL.  Continuing would crash later on the first draw call, so abort
		 * GL context creation here and let the caller decide (either fall back
		 * to the SDL renderer or exit cleanly). */
		SDL_GL_DestroyContext(m_gl_context);
		m_gl_context = nullptr;
		return false;
	}

	const char* gl_vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
	const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
	const char* version  = reinterpret_cast<const char*>(glGetString(GL_VERSION));
	const char* sl_ver   = reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION));
	m_gl_info.vendor = gl_vendor ? gl_vendor : "";
	m_gl_info.renderer = renderer ? renderer : "";
	m_gl_info.version = version ? version : "";
	m_gl_info.glsl_version = sl_ver ? sl_ver : "";
	m_gl_info.valid = (renderer != nullptr && version != nullptr);
	write_log(_T("OpenGL Renderer: %hs\n"), renderer ? renderer : "unknown");
	write_log(_T("OpenGL Version:  %hs\n"), version ? version : "unknown");
	write_log(_T("GLSL Version:    %hs\n"), sl_ver ? sl_ver : "unknown");
#ifdef AMIBERRY_IOS
	// ARGB8888 frames (Picasso96 B8G8R8A8 modes and hardware boards) upload
	// as GL_BGRA, which OpenGL ES accepts on iOS through
	// APPLE_texture_format_BGRA8888 (every iOS device and the simulator).
	{
		const char* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
		const bool bgra = extensions && strstr(extensions, "GL_APPLE_texture_format_BGRA8888");
		write_log(_T("OpenGL ES BGRA uploads: %hs\n"), bgra ? "supported" : "NOT supported");
	}
#endif

	// Initialize GL upload format from current SDL pixel format.
	resolve_gl_pixel_format(pixel_format, m_gl_format.fmt, m_gl_format.type, m_gl_format.bpp);

	return true;
}

void OpenGLRenderer::destroy_context()
{
	m_osd_upload = {};
	destroy_minigl_import();
	destroy_frame_import();
	m_frame_failed_generation = 0;  // a recreated context gets one import attempt
	if (m_minigl_importer_ref) {
		minigl_display_release_importer();
		m_minigl_importer_ref = false;
	}
	m_minigl_probed = false;  // a recreated context must re-publish capability

	amiberry_hw_vsync_pacing_set_blocking(false);
	if (m_gl_context != nullptr)
	{
		on_screen_joystick_gl_context_destroyed(m_gl_context);
		m_external_upload = {};
		SDL_GL_DestroyContext(m_gl_context);
		m_gl_context = nullptr;
		m_vsync.current_interval = INVALID_SWAP_INTERVAL;
		m_vsync.cached_refresh_rate = 0.0f;
		m_vsync.gl_initialized = false;
	}
}

bool OpenGLRenderer::has_context() const
{
	return m_gl_context != nullptr;
}

// --- Window creation support ---

SDL_WindowFlags OpenGLRenderer::get_window_flags() const
{
	SDL_WindowFlags flags = SDL_WINDOW_OPENGL;
#if !defined(__ANDROID__)
	if (!kmsdrm_detected) {
		flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	}
#endif
	return flags;
}

bool OpenGLRenderer::set_context_attributes(int mode)
{
	return set_opengl_attributes(mode);
}

bool OpenGLRenderer::create_platform_renderer(AmigaMonitor* /*mon*/)
{
	// OpenGL path: no SDL_Renderer needed
	return true;
}

void OpenGLRenderer::destroy_platform_renderer(AmigaMonitor* /*mon*/)
{
	// OpenGL path: no SDL_Renderer to destroy
}

// --- Texture / shader allocation ---

// Check if shader name refers to an external .glsl file
static bool is_external_shader(const char* shader)
{
	if (!shader) return false;
	const char* ext = strrchr(shader, '.');
	return ext && !strcasecmp(ext, ".glsl");
}

// Check if shader name refers to a .glslp shader preset
static bool is_shader_preset(const char* shader)
{
	if (!shader) return false;
	const char* ext = strrchr(shader, '.');
	return ext && !strcasecmp(ext, ".glslp");
}

static int get_crtemu_type(const char* shader, ShaderState& state)
{
	if (!shader) return CRTEMU_TYPE_TV;

	if (is_external_shader(shader) || is_shader_preset(shader)) {
		state.external_name = shader;
		return CRTEMU_TYPE_NONE;
	}

	if (!std::strcmp(shader, "tv") || !std::strcmp(shader, "TV"))       return CRTEMU_TYPE_TV;
	if (!std::strcmp(shader, "pc") || !std::strcmp(shader, "PC"))       return CRTEMU_TYPE_PC;
	if (!std::strcmp(shader, "lite") || !std::strcmp(shader, "LITE"))   return CRTEMU_TYPE_LITE;
	if (!std::strcmp(shader, "1084"))                                   return CRTEMU_TYPE_1084;
	if (!std::strcmp(shader, "none") || !std::strcmp(shader, "NONE"))   return CRTEMU_TYPE_NONE;
	return CRTEMU_TYPE_TV;
}

bool OpenGLRenderer::alloc_texture(int monid, int w, int h)
{
	if (currprefs.headless) return true;
	if (w == 0 || h == 0) return false;
	if (gfx_platform_skip_alloctexture(monid, w, h)) return true;

	// RTG depth can switch between 16/32-bit at runtime; keep upload format in sync.
	resolve_gl_pixel_format(pixel_format, m_gl_format.fmt, m_gl_format.type, m_gl_format.bpp);

	auto mon = &AMonitors[monid];
	const char* shader_name = get_selected_shader_name(mon);
	const bool shader_for_rtg = mon->screen_is_picasso;

	// Parameterized shaders may have different Native and RTG values, so they
	// must be recreated when the display target changes even if the name matches.
	bool shader_exists = (m_shader.crtemu != nullptr || m_shader.external != nullptr || m_shader.preset != nullptr);
	const bool parameterized_shader = m_shader.external != nullptr || m_shader.preset != nullptr;
	if (shader_exists && m_shader.loaded_name == shader_name
		&& (!parameterized_shader || m_shader.loaded_for_rtg == shader_for_rtg)) {
		return true;
	}

	// Clean up existing shaders (name changed or no shader loaded yet)
	destroy_shaders();
	m_shader.loaded_name = shader_name;
	m_shader.loaded_for_rtg = shader_for_rtg;

	// Force full render on next frame after shader switch
	amiberry_mark_rtg_full_render(mon);

	// Ensure GL context is current before creating shaders
	if (m_gl_context && mon->amiga_window) {
		SDL_GL_MakeCurrent(mon->amiga_window, m_gl_context);
	}

	// Check if we should use a shader preset (.glslp)
	if (is_shader_preset(shader_name)) {
		write_log("Loading shader preset: %s\n", shader_name);
		m_shader.preset = create_shader_preset(shader_name);

		if (!m_shader.preset) {
			write_log("Failed to load shader preset, falling back to built-in shaders\n");
			shader_name = "none";
		} else {
			write_log("Shader preset loaded successfully (%d passes)\n", m_shader.preset->get_pass_count());
			cache_shader_parameter_template();
			restore_shader_parameters(shader_name, shader_for_rtg);
			return true;
		}
	}
	// Check if we should use an external shader (.glsl)
	else if (is_external_shader(shader_name)) {
		write_log("Loading external shader: %s\n", shader_name);
		m_shader.external = create_external_shader(shader_name);

		if (!m_shader.external) {
			write_log("Failed to load external shader, falling back to built-in shaders\n");
			shader_name = "none";
		} else {
			write_log("External shader loaded successfully\n");
			cache_shader_parameter_template();
			restore_shader_parameters(shader_name, shader_for_rtg);
			return true;
		}
	}

	// Use built-in crtemu shaders
	if (m_shader.crtemu == nullptr) {
		const int crt_type = get_crtemu_type(shader_name, m_shader);
		m_shader.crtemu = crtemu_create(static_cast<crtemu_type_t>(crt_type), nullptr);

		// Fallback to NONE if shader creation failed
		if (m_shader.crtemu == nullptr && crt_type != CRTEMU_TYPE_NONE) {
			write_log("WARNING: Failed to create CRT shader type %d, falling back to NONE\n", crt_type);
			m_shader.crtemu = crtemu_create(CRTEMU_TYPE_NONE, nullptr);
		}

		update_crtemu_bezel();
	}
	return m_shader.crtemu != nullptr || m_shader.external != nullptr || m_shader.preset != nullptr;
}

void OpenGLRenderer::set_scaling(const int monid, const uae_prefs* p, int /*w*/, int /*h*/)
{
	if (currprefs.headless) return;
	amiberry_gui_geometry_invalidate(monid);

	GLenum texture_filter = GL_NEAREST;
	m_integer_scaling = false;
	m_stretch_to_fill = false;

	switch (p->scaling_method) {
	case -1: // Auto
		texture_filter = GL_LINEAR;
		break;
	case 0: texture_filter = GL_NEAREST; break;
	case 1: texture_filter = GL_LINEAR; break;
	case 2: texture_filter = GL_NEAREST; m_integer_scaling = true; break;
	case 3: texture_filter = GL_LINEAR; m_stretch_to_fill = true; break;
	default: texture_filter = GL_LINEAR; break;
	}
	update_texture_filter(texture_filter);
}

void OpenGLRenderer::update_texture_filter(const GLenum texture_filter)
{
	const bool no_shader_active = m_shader.crtemu != nullptr
		&& m_shader.crtemu->type == CRTEMU_TYPE_NONE
		&& m_shader.external == nullptr
		&& m_shader.preset == nullptr;
	if (m_shader.texture_filter_mode == texture_filter
		&& (!no_shader_active
			|| m_shader.crtemu->texture_filter == static_cast<CRTEMU_GLint>(texture_filter)))
		return;
	m_shader.texture_filter_mode = texture_filter;

	// Only apply filter mode when no shader is active (NONE mode without external shader).
	// When a shader is active, it controls its own texture sampling.
	if (no_shader_active) {
		if (m_shader.crtemu->backbuffer != 0 && glIsTexture(m_shader.crtemu->backbuffer)) {
			m_shader.crtemu->texture_filter = texture_filter;
			glBindTexture(GL_TEXTURE_2D, m_shader.crtemu->backbuffer);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, texture_filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, texture_filter);
			glBindTexture(GL_TEXTURE_2D, 0);
		} else {
			m_shader.crtemu->texture_filter = texture_filter;
		}
	}
}

// --- VSync ---

void OpenGLRenderer::update_vsync(int monid)
{
	if (!AMonitors[monid].amiga_window) {
		amiberry_hw_vsync_pacing_set_blocking(false);
		return;
	}

	const AmigaMonitor* mon = &AMonitors[monid];
	const auto idx = mon->screen_is_picasso ? APMODE_RTG : APMODE_NATIVE;
	// Warp mode must never be limited by the display refresh rate.
	const int vsync_mode = currprefs.turbo_emulation ? 0 : currprefs.gfx_apmode[idx].gfx_vsync;
	int interval = 0;

	if (currprefs.gfx_variable_sync && vsync_mode > 0) {
		interval = ADAPTIVE_SWAP_INTERVAL;
	} else if (vsync_mode > 0) {
		if (vsync_mode > 1) {
			if (m_vsync.cached_refresh_rate <= 0.0f) {
				m_vsync.cached_refresh_rate = amiberry_getrefreshrate(monid);
				write_log("VSync: Detected refresh rate: %.2f Hz\n", m_vsync.cached_refresh_rate);
			}

			float target_fps = (float)vblank_hz;
			if (target_fps < 45 || target_fps > 125) target_fps = 50.0f;

			if (m_vsync.cached_refresh_rate > 0) {
				interval = (int)std::round(m_vsync.cached_refresh_rate / target_fps);
				if (interval < 1) interval = 1;
			}
			else {
				interval = 1;
			}
		}
		else {
			interval = 1;
		}
	}

	// KMSDRM has no Adaptive/VRR presentation mode. SDL 3.2.x maps interval 0
	// to an asynchronous DRM page flip and retains its default triple-buffered
	// path, with software timing pacing the emulator. SDL 3.4+ retains the
	// double-buffered blocking atomic path: use interval 1 there only when the
	// display refresh matches the chipset, and let hardware pacing account
	// for it. On a mismatched display (a 60 Hz console and a 50 Hz PAL game)
	// the emulator paces itself in software, and a flip blocking at the
	// display's rate added up to a display frame of waiting to every emulated
	// frame: a busy PAL screen fell to 40 FPS on a 60 Hz Raspberry Pi console.
	if (kmsdrm_detected) {
		interval = SDL_GetVersion() < SDL_VERSIONNUM(3, 4, 0) || !amiberry_hw_vsync_refresh_matches() ? 0 : 1;
	}

	if (m_vsync.current_interval != interval) {
		const int requested_interval = interval;
		// Do not retain a stale blocking capability while changing the active
		// presentation policy. Publish true only after a positive interval is
		// applied successfully.
		amiberry_hw_vsync_pacing_set_blocking(false);
		if (interval == ADAPTIVE_SWAP_INTERVAL) {
			if (!SDL_GL_SetSwapInterval(ADAPTIVE_SWAP_INTERVAL)) {
				const std::string adaptive_error = SDL_GetError();
				if (!SDL_GL_SetSwapInterval(1)) {
					write_log("OpenGL VSync: Adaptive not supported (%s), fallback interval 1 failed: %s (will not retry)\n",
						adaptive_error.c_str(), SDL_GetError());
				} else {
					write_log("OpenGL VSync: Adaptive not supported (%s), falling back to interval 1\n",
						adaptive_error.c_str());
				}
			} else {
				write_log("OpenGL VSync: Adaptive VSync enabled\n");
			}
		} else if (SDL_GL_SetSwapInterval(interval)) {
			amiberry_hw_vsync_pacing_set_blocking(interval > 0);
			write_log("OpenGL VSync: Mode %d, Interval set to %d\n", vsync_mode, interval);
		} else {
			write_log("OpenGL VSync: Failed to set interval %d: %s (will not retry)\n", interval, SDL_GetError());
		}
		m_vsync.current_interval = requested_interval;
	}
}

// --- Frame rendering ---

#if defined(__linux__)
// --- MiniGL zero-copy display ---------------------------------------------
// Imports the plugin's exported dma-buf on this renderer's EGLDisplay and
// composites it. EGL entry points are resolved from libEGL at runtime so no
// build-time EGL dependency appears on platforms that never take this path.
namespace {
struct EglDmabufApi {
	void* library = nullptr;
	EGLDisplay (*current_display)() = nullptr;
	const char* (*query_string)(EGLDisplay, EGLint) = nullptr;
	EGLImageKHR (*create_image)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint*) = nullptr;
	EGLBoolean (*destroy_image)(EGLDisplay, EGLImageKHR) = nullptr;
	void (*image_target_texture)(GLenum, EGLImageKHR) = nullptr;
	bool ok = false, tried = false;
	bool available() {
		if (tried) return ok;
		tried = true;
		library = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_NOLOAD);
		if (!library) library = dlopen("libEGL.so.1", RTLD_LAZY);
		if (!library) return false;
		current_display = reinterpret_cast<EGLDisplay (*)()>(dlsym(library, "eglGetCurrentDisplay"));
		query_string = reinterpret_cast<const char* (*)(EGLDisplay, EGLint)>(dlsym(library, "eglQueryString"));
		if (!current_display) return false;
		using GetProc = void* (*)(const char*);
		const auto get_proc = reinterpret_cast<GetProc>(dlsym(library, "eglGetProcAddress"));
		if (!get_proc) return false;
		create_image = reinterpret_cast<EGLImageKHR (*)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint*)>(get_proc("eglCreateImageKHR"));
		destroy_image = reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLImageKHR)>(get_proc("eglDestroyImageKHR"));
		image_target_texture = reinterpret_cast<void (*)(GLenum, EGLImageKHR)>(get_proc("glEGLImageTargetTexture2DOES"));
		ok = create_image && destroy_image && image_target_texture && query_string;
		return ok;
	}
};
EglDmabufApi& egl_dmabuf_api() { static EglDmabufApi api; return api; }
}
#endif

// Defined on every platform: destroy_context() calls it unconditionally.
void OpenGLRenderer::destroy_minigl_import()
{
#if defined(__linux__)
	if (m_minigl_texture != 0) {
		glDeleteTextures(1, &m_minigl_texture);
		m_minigl_texture = 0;
	}
	if (m_minigl_egl_image != nullptr && m_minigl_egl_display != nullptr) {
		if (auto& egl = egl_dmabuf_api(); egl.destroy_image)
			egl.destroy_image(static_cast<EGLDisplay>(m_minigl_egl_display),
				static_cast<EGLImageKHR>(m_minigl_egl_image));
		m_minigl_egl_image = nullptr;
	}
	m_minigl_egl_display = nullptr;
	m_minigl_seq = 0;
#endif
}



#if defined(__linux__)
bool OpenGLRenderer::render_minigl_dmabuf(const int viewport_x, const int viewport_y,
	const int viewport_width, const int viewport_height, const GLuint target_framebuffer)
{
	const MiniglDisplayImage image = minigl_display_current();
	// The snapshot owns its descriptor; every exit must give it back.
	const int owned_fd = image.fd;
	const auto bail = [owned_fd] {
		if (owned_fd >= 0) close(owned_fd);
		return false;
	};
	if (image.fd < 0 || image.width == 0 || image.height == 0)
		return bail();
	auto& egl = egl_dmabuf_api();
	if (!egl.available())
		return bail();

	if (image.seq != 0 && image.seq == m_minigl_failed_seq)
		return bail();  // this export was already rejected; the span path stays
	if (image.seq != m_minigl_seq) {
		// Drop the previous import before re-importing the new frame.
		if (m_minigl_texture != 0) {
			glDeleteTextures(1, &m_minigl_texture);
			m_minigl_texture = 0;
		}
		if (m_minigl_egl_image != nullptr && egl.destroy_image) {
			egl.destroy_image(egl.current_display(), static_cast<EGLImageKHR>(m_minigl_egl_image));
			m_minigl_egl_image = nullptr;
		}
		const EGLint attribs[] = {
			EGL_WIDTH, EGLint(image.width),
			EGL_HEIGHT, EGLint(image.height),
			EGL_LINUX_DRM_FOURCC_EXT, EGLint(image.fourcc),
			EGL_DMA_BUF_PLANE0_FD_EXT, image.fd,
			EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGLint(image.offset),
			EGL_DMA_BUF_PLANE0_PITCH_EXT, EGLint(image.stride),
			EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGLint(image.modifier & 0xffffffffu),
			EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, EGLint(image.modifier >> 32),
			EGL_NONE
		};
		const EGLImageKHR handle = egl.create_image(egl.current_display(), EGL_NO_CONTEXT,
			EGL_LINUX_DMA_BUF_EXT, nullptr, attribs);
		if (handle == EGL_NO_IMAGE_KHR) {
			write_log("MiniGL dmabuf import failed (fourcc 0x%x, %ux%u stride %u); staying on the span path for this export\n",
				image.fourcc, image.width, image.height, image.stride);
			m_minigl_failed_seq = image.seq;  // do not retry or re-log this export
			m_minigl_seq = 0;
			return bail();
		}
		write_log("MiniGL dmabuf imported %ux%u fourcc 0x%x stride %u modifier 0x%llx\n",
			image.width, image.height, image.fourcc, image.stride,
			static_cast<unsigned long long>(image.modifier));
		m_minigl_egl_image = handle;
		m_minigl_egl_display = egl.current_display();
		glGenTextures(1, &m_minigl_texture);
		glBindTexture(GL_TEXTURE_2D, m_minigl_texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		egl.image_target_texture(GL_TEXTURE_2D, handle);
		glBindTexture(GL_TEXTURE_2D, 0);
		m_minigl_seq = image.seq;
	}
#if defined(__linux__)
	close(owned_fd);  // the snapshot's duplicate: EGL holds its own reference
#endif

	// The attachment is a GL-side (bottom-up) image, so like the shader
	// resolve pass this quad samples without the Y-flip used for surfaces.
	static const GLfloat vertices[] = {
		-1.0f, -1.0f, 0.0f, 0.0f,
		 1.0f, -1.0f, 1.0f, 0.0f,
		 1.0f,  1.0f, 1.0f, 1.0f,
		-1.0f,  1.0f, 0.0f, 1.0f,
	};

	glBindFramebuffer(GL_FRAMEBUFFER, target_framebuffer);
	if (!init_osd_shader())
		return false;
	glViewport(viewport_x, viewport_y, viewport_width, viewport_height);
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glUseProgram(m_overlay.osd_program);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_minigl_texture);
	if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);

	glBindVertexArray(m_overlay.osd_vao);
	glBindBuffer(GL_ARRAY_BUFFER, m_overlay.osd_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	glEnableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

	glDisableVertexAttribArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glUseProgram(0);
	return true;
}
#else
bool OpenGLRenderer::render_minigl_dmabuf(const int, const int, const int, const int, const GLuint)
{
	return false;
}
#endif

// Defined on every platform: destroy_context() calls it unconditionally.
void OpenGLRenderer::destroy_frame_import()
{
#if defined(__linux__)
	if (m_frame_fbo != 0) {
		glDeleteFramebuffers(1, &m_frame_fbo);
		m_frame_fbo = 0;
	}
	if (m_frame_texture != 0) {
		if (m_shader.crtemu)
			crtemu_texture_deleted(m_shader.crtemu, m_frame_texture);
		glDeleteTextures(1, &m_frame_texture);
		m_frame_texture = 0;
	}
	m_frame_texture_w = m_frame_texture_h = 0;
	destroy_frame_image();
#endif
}

void OpenGLRenderer::destroy_frame_image()
{
#if defined(__linux__)
	destroy_frame_crop_view();
	if (m_frame_import_texture != 0) {
		if (m_shader.crtemu)
			crtemu_texture_deleted(m_shader.crtemu, m_frame_import_texture);
		glDeleteTextures(1, &m_frame_import_texture);
		m_frame_import_texture = 0;
	}
	if (m_frame_egl_image != nullptr && m_frame_egl_display != nullptr) {
		if (auto& egl = egl_dmabuf_api(); egl.destroy_image)
			egl.destroy_image(static_cast<EGLDisplay>(m_frame_egl_display),
				static_cast<EGLImageKHR>(m_frame_egl_image));
	}
	m_frame_egl_image = nullptr;
	m_frame_egl_display = nullptr;
	m_frame_generation = 0;
#endif
}

#if defined(__linux__)
void OpenGLRenderer::destroy_frame_crop_view()
{
	if (m_frame_crop_view.texture != 0) {
		if (m_shader.crtemu)
			crtemu_texture_deleted(m_shader.crtemu, m_frame_crop_view.texture);
		glDeleteTextures(1, &m_frame_crop_view.texture);
	}
	if (m_frame_crop_view.image && m_frame_crop_view.display) {
		egl_dmabuf_api().destroy_image(static_cast<EGLDisplay>(m_frame_crop_view.display),
			static_cast<EGLImageKHR>(m_frame_crop_view.image));
	}
	m_frame_crop_view = {};
}

GLuint OpenGLRenderer::import_frame_crop_view(const DmabufSurfaceInfo* info, const SDL_Rect& rect)
{
	if (m_frame_crop_view.generation == info->generation
		&& m_frame_crop_view.rect.x == rect.x && m_frame_crop_view.rect.y == rect.y
		&& m_frame_crop_view.rect.w == rect.w && m_frame_crop_view.rect.h == rect.h)
		return m_frame_crop_view.texture;

	destroy_frame_crop_view();
	m_frame_crop_view.generation = info->generation;
	m_frame_crop_view.rect = rect;
	if (rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0
		|| rect.x > info->width || rect.y > info->height
		|| rect.w > info->width - rect.x || rect.h > info->height - rect.y)
		return 0;

	// Native dma-buf surfaces are 32-bit RGB. Keep the allocation's stride:
	// this is a view, not a tightly packed copy of the crop.
	const uint64_t offset = uint64_t(rect.y) * info->pitch + uint64_t(rect.x) * 4;
	const uint64_t end = offset + uint64_t(rect.h - 1) * info->pitch + uint64_t(rect.w) * 4;
	if (offset > uint64_t(std::numeric_limits<EGLint>::max()) || end > info->size)
		return 0;

	auto& egl = egl_dmabuf_api();
	const EGLint attribs[] = {
		EGL_WIDTH, rect.w,
		EGL_HEIGHT, rect.h,
		EGL_LINUX_DRM_FOURCC_EXT, EGLint(info->drm_fourcc),
		EGL_DMA_BUF_PLANE0_FD_EXT, info->fd,
		EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGLint(offset),
		EGL_DMA_BUF_PLANE0_PITCH_EXT, info->pitch,
		EGL_NONE
	};
	const EGLDisplay display = static_cast<EGLDisplay>(m_frame_egl_display);
	const EGLImageKHR image = egl.create_image(display, EGL_NO_CONTEXT,
		EGL_LINUX_DMA_BUF_EXT, nullptr, attribs);
	if (image == EGL_NO_IMAGE_KHR)
		return 0;

	for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {}
	GLuint texture = 0;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	egl.image_target_texture(GL_TEXTURE_2D, image);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (glGetError() != GL_NO_ERROR) {
		glDeleteTextures(1, &texture);
		egl.destroy_image(display, image);
		return 0;
	}
	m_frame_crop_view.display = display;
	m_frame_crop_view.image = image;
	m_frame_crop_view.texture = texture;
	return texture;
}

bool OpenGLRenderer::import_frame_image(const DmabufSurfaceInfo* info)
{
	destroy_frame_image();
	auto& egl = egl_dmabuf_api();
	const EGLint attribs[] = {
		EGL_WIDTH, info->width,
		EGL_HEIGHT, info->height,
		EGL_LINUX_DRM_FOURCC_EXT, EGLint(info->drm_fourcc),
		EGL_DMA_BUF_PLANE0_FD_EXT, info->fd,
		EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
		EGL_DMA_BUF_PLANE0_PITCH_EXT, info->pitch,
		EGL_NONE
	};
	const EGLDisplay display = egl.current_display();
	const EGLImageKHR image = display != EGL_NO_DISPLAY
		? egl.create_image(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attribs)
		: EGL_NO_IMAGE_KHR;
	if (image == EGL_NO_IMAGE_KHR)
		return false;
	for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {}
	glGenTextures(1, &m_frame_import_texture);
	glBindTexture(GL_TEXTURE_2D, m_frame_import_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	egl.image_target_texture(GL_TEXTURE_2D, image);
	glBindTexture(GL_TEXTURE_2D, 0);
	m_frame_egl_image = image;
	m_frame_egl_display = display;
	if (glGetError() != GL_NO_ERROR) {
		destroy_frame_image();
		return false;
	}
	m_frame_generation = info->generation;
	return true;
}

bool OpenGLRenderer::ensure_frame_copy_target(const int width, const int height)
{
	if (!init_osd_shader())
		return false;
	if (m_frame_texture != 0 && m_frame_texture_w == width && m_frame_texture_h == height)
		return true;
	if (m_frame_texture == 0)
		glGenTextures(1, &m_frame_texture);
	else if (m_shader.crtemu)
		crtemu_texture_deleted(m_shader.crtemu, m_frame_texture);  // filters reset below
	glBindTexture(GL_TEXTURE_2D, m_frame_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (m_frame_fbo == 0)
		glGenFramebuffers(1, &m_frame_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, m_frame_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_frame_texture, 0);
	const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (!complete) {
		write_log("Native frame copy target %dx%d incomplete; using texture uploads\n", width, height);
		return false;
	}
	m_frame_texture_w = width;
	m_frame_texture_h = height;
	return true;
}

void OpenGLRenderer::copy_frame_rect(const SDL_Rect& rect, const int surface_width, const int surface_height)
{
	GLint saved_framebuffer = 0;
	GLint saved_viewport[4] = {};
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &saved_framebuffer);
	glGetIntegerv(GL_VIEWPORT, saved_viewport);
	// Copy the presented rectangle 1:1, keeping its top row at t=0 as a
	// glTexSubImage2D upload would.
	const float u0 = float(rect.x) / float(surface_width);
	const float u1 = float(rect.x + rect.w) / float(surface_width);
	const float v0 = float(rect.y) / float(surface_height);
	const float v1 = float(rect.y + rect.h) / float(surface_height);
	const GLfloat vertices[] = {
		-1.0f, -1.0f, u0, v0,
		 1.0f, -1.0f, u1, v0,
		 1.0f,  1.0f, u1, v1,
		-1.0f,  1.0f, u0, v1,
	};
	glBindFramebuffer(GL_FRAMEBUFFER, m_frame_fbo);
	glViewport(0, 0, rect.w, rect.h);
	glDisable(GL_BLEND);
	glUseProgram(m_overlay.osd_program);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_frame_import_texture);
	// An uncropped NONE presentation may have left this import filtered.
	// This pass copies texels, not a scaled image. Invalidate CRTEMU's cached
	// parameters so the next direct presentation can restore its own filter.
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	if (m_shader.crtemu)
		crtemu_texture_deleted(m_shader.crtemu, m_frame_import_texture);
	if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);
	glBindVertexArray(m_overlay.osd_vao);
	glBindBuffer(GL_ARRAY_BUFFER, m_overlay.osd_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
	glDisableVertexAttribArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glUseProgram(0);
	glBindFramebuffer(GL_FRAMEBUFFER, GLuint(saved_framebuffer));
	glViewport(saved_viewport[0], saved_viewport[1], saved_viewport[2], saved_viewport[3]);
}

GLuint OpenGLRenderer::begin_dmabuf_frame(SDL_Surface* surface, const int x, const int y,
	const int width, const int height)
{
	const DmabufSurfaceInfo* info = dmabuf_surface_info(surface);
	if (!info || width <= 0 || height <= 0 || info->generation == m_frame_failed_generation)
		return 0;
	if (!egl_dmabuf_api().available())
		return 0;

	if (info->generation != m_frame_generation) {
		if (!import_frame_image(info)) {
			write_log("Native frame dma-buf import failed (%dx%d pitch %d); using texture uploads\n",
				info->width, info->height, info->pitch);
			m_frame_failed_generation = info->generation;
			return 0;
		}
		write_log("Native frames sampled from dma-buf %dx%d pitch %d (no per-frame upload)\n",
			info->width, info->height, info->pitch);
	}

	// present runs at the emulated vsync, after the display frame was closed,
	// so Denise may still be drawing queued lines. Drain them first: no CPU
	// write may overlap the cache flush and GPU read below (the main thread
	// queues nothing while it presents, so the buffer stays idle until the
	// next frame writer reclaims it).
	draw_denise_line_queue_flush();

	// NONE can sample a cropped EGLImage with the same dimensions, clamp
	// boundaries and t=0 row as the old crop FBO. Other shaders keep that FBO.
	// A rejected view retains the full import and its existing GPU crop path.
	// All fallible preparation still precedes relinquishing CPU ownership.
	const bool cropped = x != 0 || y != 0 || width != info->width || height != info->height;
	const GLuint crop_view = cropped && m_shader.crtemu
		&& m_shader.crtemu->type == CRTEMU_TYPE_NONE
		? import_frame_crop_view(info, SDL_Rect{ x, y, width, height }) : 0;
	if (cropped && !crop_view && !ensure_frame_copy_target(width, height)) {
		m_frame_failed_generation = info->generation;
		destroy_frame_import();
		return 0;
	}

	// The GPU reads the frame from here on: publish the CPU's writes first.
	if (!dmabuf_surface_end_cpu_access(info)) {
		write_log("Native frame dma-buf sync failed; using texture uploads\n");
		m_frame_failed_generation = info->generation;
		destroy_frame_import();
		return 0;
	}
	if (!cropped)
		return m_frame_import_texture;
	if (crop_view) {
		// copy_frame_rect disabled blending before the final NONE draw.
		glDisable(GL_BLEND);
		return crop_view;
	}
	copy_frame_rect(SDL_Rect{ x, y, width, height }, info->width, info->height);
	return m_frame_texture;
}

void OpenGLRenderer::end_dmabuf_frame(SDL_Surface* surface)
{
	// Submit the GPU's read; frame writers reclaim the pixels (waiting for
	// that read) before drawing the next frame, so it overlaps emulation.
	glFlush();
	dmabuf_surface_release_to_gpu(dmabuf_surface_info(surface));
}
#else
GLuint OpenGLRenderer::begin_dmabuf_frame(SDL_Surface*, const int, const int, const int, const int)
{
	return 0;
}

void OpenGLRenderer::end_dmabuf_frame(SDL_Surface*)
{
}
#endif

bool OpenGLRenderer::render_frame(int monid, int mode, int immediate)
{
	SDL_Surface* surface = get_amiga_surface(monid);
	return surface != nullptr;
}

bool OpenGLRenderer::ensure_shader_resolve_target(const int width, const int height)
{
	if (width <= 0 || height <= 0)
		return false;
	if (m_shader.resolve_framebuffer != 0 && m_shader.resolve_texture != 0
		&& m_shader.resolve_width == width && m_shader.resolve_height == height) {
		return true;
	}

	destroy_shader_resolve_target();

	glGenTextures(1, &m_shader.resolve_texture);
	glBindTexture(GL_TEXTURE_2D, m_shader.resolve_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
		GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

	glGenFramebuffers(1, &m_shader.resolve_framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, m_shader.resolve_framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
		GL_TEXTURE_2D, m_shader.resolve_texture, 0);
	const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (!complete) {
		write_log("Shader resolve framebuffer is incomplete\n");
		destroy_shader_resolve_target();
		return false;
	}

	m_shader.resolve_width = width;
	m_shader.resolve_height = height;
	return true;
}

void OpenGLRenderer::destroy_shader_resolve_target()
{
	if (m_shader.resolve_framebuffer != 0) {
		glDeleteFramebuffers(1, &m_shader.resolve_framebuffer);
		m_shader.resolve_framebuffer = 0;
	}
	if (m_shader.resolve_texture != 0) {
		glDeleteTextures(1, &m_shader.resolve_texture);
		m_shader.resolve_texture = 0;
	}
	m_shader.resolve_width = 0;
	m_shader.resolve_height = 0;
}

void OpenGLRenderer::render_shader_resolve(
	const int x, const int y, const int width, const int height,
	const GLuint target_framebuffer)
{
	if (m_shader.resolve_texture == 0 || width <= 0 || height <= 0)
		return;
	glBindFramebuffer(GL_FRAMEBUFFER, target_framebuffer);
	if (!init_osd_shader())
		return;

	// FBO textures already use GL's bottom-left origin, so this quad does not
	// apply the Y-flip used for top-down SDL surfaces and overlay images.
	static const GLfloat vertices[] = {
		-1.0f, -1.0f, 0.0f, 0.0f,
		 1.0f, -1.0f, 1.0f, 0.0f,
		 1.0f,  1.0f, 1.0f, 1.0f,
		-1.0f,  1.0f, 0.0f, 1.0f,
	};

	glViewport(x, y, width, height);
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glUseProgram(m_overlay.osd_program);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_shader.resolve_texture);
	if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);

	glBindVertexArray(m_overlay.osd_vao);
	glBindBuffer(GL_ARRAY_BUFFER, m_overlay.osd_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	glEnableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

	glDisableVertexAttribArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glUseProgram(0);
}

bool OpenGLRenderer::present_frame(int monid, int mode)
{
	// Headless mode has no window or GL context to present to.
	if (currprefs.headless)
		return false;

	AmigaMonitor* mon = &AMonitors[monid];
	SDL_Surface* surface = get_amiga_surface(monid);

	const auto time = SDL_GetTicks();

	// Ensure GL context is current for this window
	if (m_gl_context && mon->amiga_window) {
		if (!SDL_GL_MakeCurrent(mon->amiga_window, m_gl_context)) {
			write_log("SDL_GL_MakeCurrent failed: %s\n", SDL_GetError());
			return false;
		}
	}
	// The window's own framebuffer. It is 0 everywhere except iOS, where GL
	// contexts have no default framebuffer and SDL's UIKit view renders into
	// a per-window FBO that SDL exposes as a window property. Every final
	// pass below must target it instead of a hardcoded 0, or the whole
	// present draws nowhere (the ImGui GUI is unaffected because its
	// SDL_Renderer captures the same binding internally).
	GLuint window_framebuffer = 0;
#ifdef AMIBERRY_IOS
	if (mon->amiga_window) {
		const SDL_PropertiesID props = SDL_GetWindowProperties(mon->amiga_window);
		window_framebuffer = static_cast<GLuint>(SDL_GetNumberProperty(props,
			SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0));
	}
	if (window_framebuffer == 0) {
		GLint bound = 0;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
		window_framebuffer = static_cast<GLuint>(bound);
	}
#endif

#if defined(__linux__)
	// Probe only now that this renderer's context is current: earlier, the
	// EGL and GL capability queries could describe another context - or none
	// - and the one-shot verdict would stick until context destruction.
	// Only a renderer presenting the Picasso96 screen holds an importer
	// reference, so a capable native-screen monitor cannot keep the sink
	// installed while the RTG display falls back to SDL.
	if (!m_minigl_probed && mon->screen_is_picasso) {
		m_minigl_probed = true;
		bool capable = false;
		auto& egl = egl_dmabuf_api();
		if (egl.available()) {
			const EGLDisplay display = egl.current_display();
			if (display != EGL_NO_DISPLAY) {
				// The import attributes carry a format modifier, and the
				// imported image is bound through glEGLImageTargetTexture2DOES,
				// which needs the GL-side extension as well.
				const char* extensions = egl.query_string(display, EGL_EXTENSIONS);
				capable = extensions && strstr(extensions, "EGL_EXT_image_dma_buf_import")
					&& strstr(extensions, "EGL_EXT_image_dma_buf_import_modifiers");
				if (capable) {
					// glGetStringi is GL 3.0+; resolve it the way the rest of
					// the GL entry points reach this context.
					using GetStringi = const GLubyte* (*)(GLenum, GLuint);
					static const auto get_stringi = reinterpret_cast<GetStringi>(
						SDL_GL_GetProcAddress("glGetStringi"));
					GLint count = 0;
					glGetIntegerv(GL_NUM_EXTENSIONS, &count);
					bool gl_image = false;
					for (GLint i = 0; i < count && !gl_image && get_stringi; ++i) {
						const char* extension = reinterpret_cast<const char*>(
							get_stringi(GL_EXTENSIONS, GLuint(i)));
						gl_image = extension && strcmp(extension, "GL_OES_EGL_image") == 0;
					}
					capable = gl_image;
				}
			}
		}
		minigl_display_note_importer(capable);
		m_minigl_importer_ref = capable;
		write_log("MiniGL dmabuf importer %s\n", capable ? "ready" : "unavailable");
	}
#endif

	// Handle VSync options after making the emulation context current.
	update_vsync(monid);

	int drawableWidth, drawableHeight;
	get_drawable_size(mon->amiga_window, &drawableWidth, &drawableHeight);

	// Reset GL state to a known baseline - only on first frame after context creation
	if (!m_vsync.gl_initialized) {
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_STENCIL_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_BLEND);
		m_vsync.gl_initialized = true;
	}

	// When autocrop is active, auto_crop_image() stores the correct logical aspect
	// in crop_aspect, accounting for resolution mode and NTSC correction.
	// Use it instead of the fixed 4:3 that only applies to the full uncropped frame.
	float desired_aspect;
	if (!mon->screen_is_picasso && crop_aspect > 0.0f) {
		desired_aspect = crop_aspect;
	} else {
		desired_aspect = calculate_desired_aspect(mon);
	}
	if (desired_aspect <= 0.0f) desired_aspect = 4.0f / 3.0f;
	float integer_target_aspect = std::max(desired_aspect, 4.0f / 3.0f);
#if defined(__linux__) && !defined(__ANDROID__)
	if (!mon->screen_is_picasso && currprefs.gfx_correct_aspect && isfullscreen() > 0) {
		// Linux exclusive modes may be stretched to the desktop output aspect.
		// Convert the physical target aspect into framebuffer coordinates.
		desired_aspect = amiberry_gfx_fullscreen_framebuffer_aspect(desired_aspect,
			drawableWidth, drawableHeight, mon->desktop_width, mon->desktop_height);
		integer_target_aspect = amiberry_gfx_fullscreen_framebuffer_aspect(integer_target_aspect,
			drawableWidth, drawableHeight, mon->desktop_width, mon->desktop_height);
	}
#endif

	const auto& filter_prefs = get_active_filter_prefs();

	// Hot-reload shader if user changed it in the GUI while emulation is running
	const char* wanted_shader = mon->screen_is_picasso ? filter_prefs.shader_rtg : filter_prefs.shader;
	if (m_shader.loaded_name != wanted_shader && surface) {
		alloc_texture(monid, surface->w, surface->h);
	}
	if (m_shader.crtemu != nullptr && m_shader.bezel_enabled != filter_prefs.use_bezel) {
		update_crtemu_bezel();
	}

	// Compute bezel display area: letterbox/pillarbox the bezel image within the
	// window to preserve its original aspect ratio. Without this, resizing the
	// window in windowed mode would stretch the bezel and distort the hole.
	int bezelDisplayX = 0, bezelDisplayY = 0;
	int bezelDisplayW = drawableWidth, bezelDisplayH = drawableHeight;

	if (filter_prefs.use_custom_bezel && m_overlay.bezel_texture != 0 &&
		m_overlay.bezel_tex_w > 0 && m_overlay.bezel_tex_h > 0) {
		float bezelAspect = static_cast<float>(m_overlay.bezel_tex_w) / m_overlay.bezel_tex_h;
		float windowAspect = static_cast<float>(drawableWidth) / drawableHeight;

		if (windowAspect > bezelAspect) {
			// Window is wider than bezel — pillarbox (black bars on sides)
			bezelDisplayH = drawableHeight;
			bezelDisplayW = static_cast<int>(drawableHeight * bezelAspect);
		} else {
			// Window is taller than bezel — letterbox (black bars top/bottom)
			bezelDisplayW = drawableWidth;
			bezelDisplayH = static_cast<int>(drawableWidth / bezelAspect);
		}
		bezelDisplayX = (drawableWidth - bezelDisplayW) / 2;
		bezelDisplayY = (drawableHeight - bezelDisplayH) / 2;
	}

	// When a custom bezel is active, constrain the emulator output to the
	// bezel's transparent screen hole. We define an "effective" render area
	// that all shader paths use instead of the full drawable.
	int renderAreaX = 0, renderAreaY = 0;
	int renderAreaW = drawableWidth, renderAreaH = drawableHeight;
	bool has_bounded_bezel_area = false;

	if (filter_prefs.use_custom_bezel && m_overlay.bezel_texture != 0 && m_overlay.bezel_hole_w > 0.0f && m_overlay.bezel_hole_h > 0.0f) {
		renderAreaX = bezelDisplayX + static_cast<int>(m_overlay.bezel_hole_x * bezelDisplayW);
		renderAreaY = bezelDisplayY + static_cast<int>(m_overlay.bezel_hole_y * bezelDisplayH);
		renderAreaW = static_cast<int>(m_overlay.bezel_hole_w * bezelDisplayW);
		renderAreaH = static_cast<int>(m_overlay.bezel_hole_h * bezelDisplayH);
		has_bounded_bezel_area = true;
	}

	// Compute source dimensions early (needed for integer scaling). The crop
	// window sets the presentation size; manual crop offsets can move it past
	// the surface edges, and only its part inside the surface is drawn.
	const AmiberryGfxRect crop_window = surface
		? amiberry_gfx_presented_source_rect(
			{crop_rect.x, crop_rect.y, crop_rect.w, crop_rect.h}, surface->w, surface->h)
		: AmiberryGfxRect{0, 0, 0, 0};
	const AmiberryGfxRect crop_visible = surface
		? amiberry_gfx_visible_source_rect(crop_window, surface->w, surface->h)
		: crop_window;
	const bool is_cropped = surface && (crop_window.x != 0 || crop_window.y != 0
		|| crop_window.w != surface->w || crop_window.h != surface->h);
	const int crop_x = crop_visible.x;
	const int crop_y = crop_visible.y;
	const int crop_w = crop_visible.w;
	const int crop_h = crop_visible.h;

	const int src_w = crop_window.w;
	const int src_h = crop_window.h;
	const bool native_auto_crop = !mon->screen_is_picasso && amiberry_gfx_auto_crop_active();
	int display_w = src_w;
	int display_h = src_w > 0
		? std::max(1, static_cast<int>(static_cast<float>(src_w) / desired_aspect + 0.5f)) : 0;
	if (native_auto_crop && crop_display_w > 0 && crop_display_h > 0) {
		display_w = crop_display_w;
		display_h = crop_display_h;
	}
	const int integer_source_w = native_auto_crop ? display_w : src_w;

	bool use_integer_scaling = mon->screen_is_picasso
		? (mon->scalepicasso == RTG_MODE_INTEGER_SCALE)
		: m_integer_scaling;
	const bool auto_native_scaling = !mon->screen_is_picasso
		&& currprefs.scaling_method == -1;

	bool use_center = mon->screen_is_picasso
		&& mon->scalepicasso == RTG_MODE_CENTER;

	// Stretch applies to native modes only; RTG has its own scaling modes.
	const bool stretch_to_fill = !mon->screen_is_picasso && m_stretch_to_fill;

	int destW, destH;

	if (use_center && src_w > 0 && src_h > 0) {
		destW = src_w;
		destH = src_h;
	} else if (stretch_to_fill) {
		destW = renderAreaW;
		destH = renderAreaH;
	} else {
		amiberry_gfx_aspect_fit_dimensions(
			renderAreaW, renderAreaH, desired_aspect, destW, destH);

		if (auto_native_scaling && src_w > 0 && src_h > 0) {
			use_integer_scaling = amiberry_gfx_auto_integer_dimensions(
				renderAreaW, renderAreaH, integer_source_w, display_w, display_h,
				currprefs.gfx_correct_aspect != 0, desired_aspect,
				integer_target_aspect, destW, destH);
		} else if (use_integer_scaling && src_w > 0 && src_h > 0) {
			if (mon->screen_is_picasso) {
				const float scale = calculate_rtg_integer_scale(renderAreaW, renderAreaH,
					display_w, display_h, filter_prefs.gf[GF_RTG].gfx_filter_integerscalelimit);
				destW = std::max(1, static_cast<int>(static_cast<float>(display_w) * scale + 0.5f));
				destH = std::max(1, static_cast<int>(static_cast<float>(display_h) * scale + 0.5f));
			} else {
				amiberry_gfx_native_integer_dimensions(
					renderAreaW, renderAreaH, integer_source_w, display_w, display_h,
					currprefs.gfx_correct_aspect != 0, integer_target_aspect,
					destW, destH);
			}
		}

	}
	if (auto_native_scaling) {
		update_texture_filter(use_integer_scaling ? GL_NEAREST : GL_LINEAR);
	}

	const AmiberryGfxRect available_area{
		renderAreaX, renderAreaY, renderAreaW, renderAreaH
	};
	const float bounded_fallback_aspect = use_integer_scaling
		&& !mon->screen_is_picasso && currprefs.gfx_correct_aspect
		? integer_target_aspect : desired_aspect;
	const AmiberryGfxRect drawable_area{0, 0, drawableWidth, drawableHeight};
	AmiberryGfxRect final_rect = amiberry_gfx_final_presentation_rect(
		available_area, destW, destH, bounded_fallback_aspect,
		has_bounded_bezel_area && use_integer_scaling && !use_center);
	// Android portrait: the on-screen keyboard docks over the bottom of the
	// window, so move the picture up into the free space above it. Not with a
	// custom bezel, whose screen hole is fixed. render_quad and the published
	// GUI geometry below take this rect, so pointer mapping follows the move.
	if (vkbd_allowed(monid)
		&& !(filter_prefs.use_custom_bezel && m_overlay.bezel_texture != 0)) {
		const float osk_inset = imgui_osk_bottom_inset_fraction(drawableWidth, drawableHeight);
		if (osk_inset > 0.0f) {
			final_rect = amiberry_gfx_lift_above_bottom_inset(final_rect, drawable_area,
				static_cast<int>(static_cast<float>(drawableHeight) * osk_inset + 0.5f));
		}
	}

	// render_quad is the area the whole crop window fills, which pointer
	// mapping pairs with that window. The picture is drawn only where the
	// window overlaps the surface; the rest of it stays black.
	render_quad.x = final_rect.x;
	render_quad.y = final_rect.y;
	render_quad.w = final_rect.w;
	render_quad.h = final_rect.h;
	final_rect = amiberry_gfx_visible_dest_rect(final_rect, crop_window, crop_visible);

	// Flip Y for GL viewport: OpenGL has y=0 at bottom, bezel hole Y is y=0 at top
	const int glDestY = drawableHeight - final_rect.y - final_rect.h;

	// Clear whenever the presentation leaves any part of the drawable uncovered.
	glBindFramebuffer(GL_FRAMEBUFFER, window_framebuffer);

	if (!amiberry_gfx_rect_covers_area(final_rect, drawable_area)) {
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	glViewport(final_rect.x, glDestY, final_rect.w, final_rect.h);

	amiberry_gui_geometry_publish(monid, crop_visible, final_rect,
		AmiberryGuiViewportSpace::DrawablePixels,
		drawableWidth, drawableHeight, "opengl");

	// Some CRT shaders require an output at least as large as their input. Render
	// them at that safe size, then resolve back to the aspect-correct destination
	// instead of letting the oversized viewport be clipped by the framebuffer.
	int shader_viewport_w = final_rect.w;
	int shader_viewport_h = final_rect.h;
	amiberry_gfx_shader_render_dimensions(
		final_rect.w, final_rect.h, crop_w, crop_h, shader_viewport_w, shader_viewport_h);
	const bool custom_shader_active = (m_shader.preset && m_shader.preset->is_valid())
		|| (m_shader.external && m_shader.external->is_valid());
	bool use_shader_resolve = custom_shader_active
		&& (shader_viewport_w != final_rect.w || shader_viewport_h != final_rect.h);
	if (use_shader_resolve
		&& !ensure_shader_resolve_target(shader_viewport_w, shader_viewport_h)) {
		// Preserve final presentation geometry if the intermediate target cannot
		// be allocated, even though shaders that require >= 1x may degrade.
		shader_viewport_w = final_rect.w;
		shader_viewport_h = final_rect.h;
		use_shader_resolve = false;
	}
	const int shader_viewport_x = use_shader_resolve
		? 0 : final_rect.x;
	const int shader_viewport_y = use_shader_resolve
		? 0 : glDestY;
	const GLuint shader_framebuffer = use_shader_resolve
		? m_shader.resolve_framebuffer : window_framebuffer;
	if (use_shader_resolve) {
		glBindFramebuffer(GL_FRAMEBUFFER, shader_framebuffer);
		glViewport(0, 0, shader_viewport_w, shader_viewport_h);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	// Zero-copy MiniGL frames replace the surface upload entirely; the
	// shader stacks below still run for non-RTG screens and for RTG screens
	// without a live export.
	// One composite owner: on hosts with several Picasso96 monitors only
	// the claiming renderer shows the plugin's image; the others keep their
	// own span content instead of getting the plugin's frame.
	static bool s_composite_owner = false;
	static bool s_composite_decided = false;
	if (!s_composite_decided) {
		s_composite_decided = true;
		s_composite_owner = minigl_display_claim_composite();
		if (!s_composite_owner)
			write_log("MiniGL dmabuf composite claimed by another monitor\n");
	}
	const bool minigl_frame = mon->screen_is_picasso && !is_cropped && s_composite_owner
		&& render_minigl_dmabuf(shader_viewport_x, shader_viewport_y,
			shader_viewport_w, shader_viewport_h, shader_framebuffer);

	// Handle shader preset rendering (multi-pass .glslp)
	if (!minigl_frame && m_shader.preset && m_shader.preset->is_valid()) {
		glDisableVertexAttribArray(0);
		glDisableVertexAttribArray(1);
		glDisableVertexAttribArray(2);

		static int preset_frame_count = 0;

		if (is_cropped && surface) {
			uae_u8* crop_ptr = static_cast<uae_u8*>(surface->pixels) + (crop_y * surface->pitch) + (crop_x * m_gl_format.bpp);

			m_shader.preset->render(crop_ptr, crop_w, crop_h, surface->pitch,
				shader_viewport_x, shader_viewport_y, shader_viewport_w, shader_viewport_h,
				preset_frame_count++, shader_framebuffer);
		} else if (surface) {
			m_shader.preset->render(static_cast<const unsigned char*>(surface->pixels),
				surface->w, surface->h, surface->pitch,
				shader_viewport_x, shader_viewport_y, shader_viewport_w, shader_viewport_h,
				preset_frame_count++, shader_framebuffer);
		}

	}
	// Handle external shader rendering (simplified single-pass)
	else if (!minigl_frame && m_shader.external && m_shader.external->is_valid()) {
		// Explicitly disable attributes to avoid leakage from previous passes
		glDisableVertexAttribArray(0);
		glDisableVertexAttribArray(1);
		glDisableVertexAttribArray(2);

		// Set viewport for shader rendering
		glViewport(shader_viewport_x, shader_viewport_y,
			shader_viewport_w, shader_viewport_h);

		if (is_cropped && surface) {
			uae_u8* crop_ptr = static_cast<uae_u8*>(surface->pixels) + (crop_y * surface->pitch) + (crop_x * m_gl_format.bpp);

			render_external_shader(m_shader.external, monid, crop_ptr,
				crop_w, crop_h, surface->pitch,
				shader_viewport_x, shader_viewport_y, shader_viewport_w, shader_viewport_h,
				shader_framebuffer);
		} else if (surface) {
			render_external_shader(m_shader.external, monid,
				static_cast<const uae_u8*>(surface->pixels),
				surface->w, surface->h, surface->pitch,
				shader_viewport_x, shader_viewport_y, shader_viewport_w, shader_viewport_h,
				shader_framebuffer);
		}

	} else if (!minigl_frame && m_shader.crtemu) {
		// Native frames in a dma-buf backed surface reach the GPU without an upload.
		const GLuint frame_texture = surface && !mon->screen_is_picasso
			? begin_dmabuf_frame(surface, crop_x, crop_y, crop_w, crop_h)
			: 0;

		// The final CRT pass must land in the window's framebuffer (0 on
		// desktop GL, SDL's UIKit view FBO on iOS).
		m_shader.crtemu->default_framebuffer = window_framebuffer;

		// crtemu_present expects attribute 0 to be enabled.
		glEnableVertexAttribArray(0);
		// Disable other attributes that might have been enabled by OSD or other passes
		glDisableVertexAttribArray(1);
		glDisableVertexAttribArray(2);

		// Presentation geometry is already final. CRTEMU may change pixels, but it
		// must fill this viewport without applying another aspect correction.
		m_shader.crtemu->skip_aspect_correction = true;
		m_shader.crtemu->desired_aspect = desired_aspect;

		if (frame_texture) {
			crtemu_present_texture(m_shader.crtemu, time * 1000, frame_texture, crop_w, crop_h, 0xffffffff, 0x000000);
			end_dmabuf_frame(surface);
		} else if (is_cropped && surface) {
			uae_u8* crop_ptr = static_cast<uae_u8*>(surface->pixels) + (crop_y * surface->pitch) + (crop_x * m_gl_format.bpp);

			crtemu_present(m_shader.crtemu, time * 1000, reinterpret_cast<const CRTEMU_U32*>(crop_ptr),
				crop_w, crop_h, surface->pitch, 0xffffffff, 0x000000, m_gl_format.fmt, m_gl_format.type, m_gl_format.bpp);
		} else if (surface) {
			crtemu_present(m_shader.crtemu, time * 1000, (CRTEMU_U32 const*)surface->pixels,
			surface->w, surface->h, surface->pitch, 0xffffffff, 0x000000, m_gl_format.fmt, m_gl_format.type, m_gl_format.bpp);
		}
	}

	if (use_shader_resolve) {
		render_shader_resolve(final_rect.x, glDestY, final_rect.w, final_rect.h,
			window_framebuffer);
	}

	render_software_cursor(monid, final_rect.x, glDestY, final_rect.w, final_rect.h);
	int glBezelY = drawableHeight - bezelDisplayY - bezelDisplayH;
	render_bezel(bezelDisplayX, glBezelY, bezelDisplayW, bezelDisplayH);
	{
		// WinUAE parity: the status line is an unscaled overlay positioned in
		// output pixels, not part of the scaled Amiga image.
		int osd_x = final_rect.x;
		int osd_y = glDestY;
		int osd_w = final_rect.w;
		int osd_h = final_rect.h;
		if (mon->statusline_surface) {
			int slx = 0, sly = 0;
			statusline_getpos(monid, &slx, &sly, drawableWidth, drawableHeight);
			osd_w = mon->statusline_surface->w;
			osd_h = mon->statusline_surface->h;
			osd_x = slx;
			// statusline_getpos positions the LED bar (TD_TOTAL_HEIGHT * mult),
			// but the surface also carries a message area above it. Anchor the
			// LED bar at the returned position and let the message extend up.
			const int led_h = TD_TOTAL_HEIGHT * (statusline_get_multiplier(monid) / 100);
			osd_y = drawableHeight - sly - led_h;
		}
		render_osd(monid, osd_x, osd_y, osd_w, osd_h);
	}

	render_vkbd(monid);
	render_onscreen_joystick(monid);

	return SDL_GL_SwapWindow(mon->amiga_window);
}

// --- External shader rendering ---

// Fullscreen quad used by render_external_shader. Uploaded once per VBO
// creation with GL_STATIC_DRAW; attribute layout captured in the VAO so the
// per-frame path only needs to bind the VAO and draw.
//   Layout: VertexCoord (vec4: x,y,z,w), TexCoord (s,t, _,_)  — stride 8 floats
//   Constant vertex color is supplied via glVertexAttrib4f at VAO setup time
//   (captured in the VAO's generic attribute state for the default value).
static const float k_external_shader_quad[] = {
	// VertexCoord                TexCoord
	-1.0f, -1.0f, 0.0f, 1.0f,    0.0f, 1.0f, 0.0f, 0.0f,  // Bottom-left
	 1.0f, -1.0f, 0.0f, 1.0f,    1.0f, 1.0f, 0.0f, 0.0f,  // Bottom-right
	 1.0f,  1.0f, 0.0f, 1.0f,    1.0f, 0.0f, 0.0f, 0.0f,  // Top-right
	-1.0f,  1.0f, 0.0f, 1.0f,    0.0f, 0.0f, 0.0f, 0.0f   // Top-left
};

void OpenGLRenderer::render_external_shader(ExternalShader* shader, const int monid,
	const uae_u8* pixels, int width, int height, int pitch,
	int viewport_x, int viewport_y, int viewport_width, int viewport_height,
	const GLuint target_framebuffer)
{
	if (!shader || !shader->is_valid() || !pixels) {
		return;
	}

	GLuint texture = shader->get_input_texture();
	GLuint vbo = shader->get_input_vbo();
	GLuint vao = shader->get_input_vao();

	// Per-shader frame counter — only ticks while this shader actually renders.
	static int frame_count = 0;

	// Per-shader texture upload cache: whether the texture needs a full
	// glTexImage2D allocation or just a glTexSubImage2D upload. Reset when the
	// shader program changes (another shader), and with the shaders and the
	// context: a new context can hand out the same program and texture names,
	// which would skip the allocation its texture needs.
	GLuint& last_shader_program = m_external_upload.program;
	int& last_w = m_external_upload.width;
	int& last_h = m_external_upload.height;
	GLuint& last_texture = m_external_upload.texture;
	const GLuint current_program = shader->get_program();
	if (current_program != last_shader_program) {
		last_shader_program = current_program;
		last_w = 0;
		last_h = 0;
		last_texture = 0;
	}

	// --- One-time resource setup -------------------------------------------
	// Resources are created the first time this shader renders and then reused.
	// We don't validate them with glIs* every frame — those calls cost a
	// driver round-trip and are unnecessary when destruction goes through
	// ExternalShader::cleanup().
	if (texture == 0) {
		glGenTextures(1, &texture);
		if (texture == 0) {
			write_log("render_external_shader: glGenTextures failed\n");
			return;
		}
		shader->set_input_texture(texture);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}

	if (vao == 0 || vbo == 0) {
		if (vao == 0) {
			glGenVertexArrays(1, &vao);
			if (vao == 0) {
				write_log("render_external_shader: glGenVertexArrays failed\n");
				return;
			}
			shader->set_input_vao(vao);
		}
		if (vbo == 0) {
			glGenBuffers(1, &vbo);
			if (vbo == 0) {
				write_log("render_external_shader: glGenBuffers failed\n");
				return;
			}
			shader->set_input_vbo(vbo);
		}

		// Configure the VAO once: bind buffer, upload static quad, wire up
		// attributes. GL captures the attribute→buffer binding inside the VAO
		// so per-frame dispatch only needs glBindVertexArray + glDrawArrays.
		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(k_external_shader_quad),
			k_external_shader_quad, GL_STATIC_DRAW);

		const GLsizei stride = 8 * sizeof(float);
		// Attribute 0: VertexCoord (vec4)
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, nullptr);
		// Attribute 1: Color (vec4) — constant white. Set the generic
		// attribute once; it persists with the VAO's state.
		glDisableVertexAttribArray(1);
		glVertexAttrib4f(1, 1.0f, 1.0f, 1.0f, 1.0f);
		// Attribute 2: TexCoord (vec2 of 4 floats per vertex)
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
			reinterpret_cast<void*>(4 * sizeof(float)));

		glBindVertexArray(0);
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	// --- Per-frame fast path -----------------------------------------------
	glBindFramebuffer(GL_FRAMEBUFFER, target_framebuffer);
	glViewport(viewport_x, viewport_y, viewport_width, viewport_height);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch / m_gl_format.bpp);

	if (width != last_w || height != last_h || texture != last_texture) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
			m_gl_format.fmt, m_gl_format.type, pixels);
		last_w = width;
		last_h = height;
		last_texture = texture;
	} else {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height,
			m_gl_format.fmt, m_gl_format.type, pixels);
	}
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

	shader->use();

	// Standard shader uniforms. Drivers cache uniform state per-program so
	// setting these every frame is cheap; frame_count must update per call.
	shader->set_texture_size(static_cast<float>(width), static_cast<float>(height));
	shader->set_input_size(static_cast<float>(width), static_cast<float>(height));

	const int safe_output_w = (viewport_width >= width) ? viewport_width : width;
	const int safe_output_h = (viewport_height >= height) ? viewport_height : height;
	shader->set_output_size(static_cast<float>(safe_output_w),
		static_cast<float>(safe_output_h));
	shader->set_frame_count(frame_count++);

	// Identity MVP — no projection is needed for the fullscreen clip-space quad.
	static const float mvp_identity[16] = {
		1.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 1.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.0f, 0.0f, 0.0f, 1.0f
	};
	shader->set_mvp_matrix(mvp_identity);

	shader->apply_parameter_uniforms();
	shader->bind_texture(texture, 0);

	glBindVertexArray(vao);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
	glBindVertexArray(0);
	glBindTexture(GL_TEXTURE_2D, 0);
}

// --- Shader management ---

void OpenGLRenderer::destroy_shaders()
{
	m_osd_upload = {};
	// Shared-window GUI entry must release the GL shader objects, but the
	// parameter editor still needs their CPU-side metadata and current values.
	cache_shader_parameters();

	// Clear tracked name so next alloc_texture call will recreate
	m_shader.loaded_name.clear();
	m_external_upload = {};

	// Early exit if no GL context exists (e.g., quitting before emulation started)
	if (!has_context())
	{
		// Reset non-GL state
		m_shader.crtemu = nullptr;
		m_shader.external = nullptr;
		m_shader.preset = nullptr;
		m_shader.bezel_enabled = false;
		m_shader.resolve_framebuffer = 0;
		m_shader.resolve_texture = 0;
		m_shader.resolve_width = 0;
		m_shader.resolve_height = 0;
		m_vsync.gl_initialized = false;
		return;
	}

	if (m_shader.crtemu != nullptr)
	{
		crtemu_destroy(m_shader.crtemu);
		m_shader.crtemu = nullptr;
	}
	if (m_shader.external != nullptr)
	{
		destroy_external_shader(m_shader.external);
		m_shader.external = nullptr;
	}
	if (m_shader.preset != nullptr)
	{
		destroy_shader_preset(m_shader.preset);
		m_shader.preset = nullptr;
	}
	destroy_shader_resolve_target();
	m_shader.bezel_enabled = false;
	if (m_overlay.osd_program != 0 && glIsProgram(m_overlay.osd_program))
	{
		glDeleteProgram(m_overlay.osd_program);
		m_overlay.osd_program = 0;
	}
	if (m_overlay.osd_vbo != 0 && glIsBuffer(m_overlay.osd_vbo))
	{
		glDeleteBuffers(1, &m_overlay.osd_vbo);
		m_overlay.osd_vbo = 0;
	}
	if (m_overlay.osd_vao != 0 && glIsVertexArray(m_overlay.osd_vao))
	{
		glDeleteVertexArrays(1, &m_overlay.osd_vao);
		m_overlay.osd_vao = 0;
	}
	if (m_overlay.osd_texture != 0 && glIsTexture(m_overlay.osd_texture))
	{
		glDeleteTextures(1, &m_overlay.osd_texture);
		m_overlay.osd_texture = 0;
	}

	// Clean up custom bezel overlay
	destroy_bezel();

	// Reset GL state flag to ensure clean slate for next shader
	m_vsync.gl_initialized = false;

	// Reset GL state to ensure clean slate for next shader
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);

	// Reset pixel store settings
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

	// Disable all vertex attributes that might have been enabled
	glDisableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);
}

void OpenGLRenderer::clear_shader_cache()
{
	m_shader.loaded_name.clear();
}

void OpenGLRenderer::reset_state()
{
	m_vsync.gl_initialized = false;
}

bool OpenGLRenderer::has_valid_shader() const
{
	return m_shader.crtemu != nullptr ||
		   m_shader.external != nullptr ||
		   m_shader.preset != nullptr;
}

bool OpenGLRenderer::has_active_shader(int monid) const
{
	if (monid >= 0 && monid < MAX_AMIGAMONITORS) {
		const char* wanted = get_selected_shader_name(&AMonitors[monid]);
		if (wanted && wanted[0] != '\0' && SDL_strcasecmp(wanted, "none") != 0)
			return true;
	}
	return (m_shader.crtemu != nullptr && m_shader.crtemu->type != CRTEMU_TYPE_NONE)
		|| m_shader.external != nullptr
		|| m_shader.preset != nullptr;
}

bool OpenGLRenderer::has_shader_parameters() const
{
	const bool rtg = AMonitors[0].screen_is_picasso;
	return has_shader_parameters(get_selected_shader_name(&AMonitors[0]), rtg);
}

void OpenGLRenderer::cache_shader_parameter_template()
{
	const std::vector<ShaderParameter>* params = nullptr;
	if (m_shader.preset && m_shader.preset->is_valid()) {
		params = &m_shader.preset->get_all_parameters();
	} else if (m_shader.external && m_shader.external->is_valid()) {
		params = &m_shader.external->get_parameters();
	}

	if (params) {
		m_shader.parameter_template.shader_name = m_shader.loaded_name;
		m_shader.parameter_template.parameters = *params;
	}
}

void OpenGLRenderer::cache_shader_parameters()
{
	const std::vector<ShaderParameter>* params = nullptr;
	if (m_shader.preset && m_shader.preset->is_valid()) {
		params = &m_shader.preset->get_all_parameters();
	} else if (m_shader.external && m_shader.external->is_valid()) {
		params = &m_shader.external->get_parameters();
	}

	if (params) {
		auto& cache = m_shader.loaded_for_rtg
			? m_shader.rtg_parameter_cache
			: m_shader.native_parameter_cache;
		cache.shader_name = m_shader.loaded_name;
		cache.parameters = *params;
	}
}

void OpenGLRenderer::restore_shader_parameters(const char* shader_name, const bool rtg)
{
	if (!shader_name)
		return;

	auto apply_parameter = [&](const std::string& name, const float value) {
		if (m_shader.preset) {
			m_shader.preset->set_parameter(name, value);
		} else if (m_shader.external) {
			m_shader.external->set_parameter(name, value);
		}
	};

	for (const auto& parameter : amiberry_options.shader_parameters) {
		if (parameter.rtg == rtg && parameter.shader == shader_name)
			apply_parameter(parameter.name, parameter.value);
	}

	const auto& cache = rtg ? m_shader.rtg_parameter_cache : m_shader.native_parameter_cache;
	if (cache.shader_name == shader_name) {
		for (const auto& parameter : cache.parameters)
			apply_parameter(parameter.name, parameter.current_value);
	}
}

// --- Bezel overlay ---

void OpenGLRenderer::update_custom_bezel()
{
	// Don't do GL calls here - this may be called from the GUI
	// where the GL context isn't current. Just invalidate the loaded name
	// and reset hole coordinates so render_bezel_overlay() will reload
	// on the next frame (where the GL context IS current).
	m_overlay.bezel_dirty = true;
	m_overlay.loaded_bezel_name.clear();
	m_overlay.bezel_hole_x = 0.0f;
	m_overlay.bezel_hole_y = 0.0f;
	m_overlay.bezel_hole_w = 1.0f;
	m_overlay.bezel_hole_h = 1.0f;
}

void OpenGLRenderer::update_crtemu_bezel()
{
	if (m_shader.crtemu == nullptr)
		return;
	const bool use_bezel = get_active_filter_prefs().use_bezel;
	if (use_bezel) {
		static CRTEMU_U32 frame_pixels[CRT_FRAME_WIDTH * CRT_FRAME_HEIGHT];
		crt_frame(frame_pixels);
		crtemu_frame(m_shader.crtemu, frame_pixels, CRT_FRAME_WIDTH, CRT_FRAME_HEIGHT);
	} else {
		crtemu_frame(m_shader.crtemu, nullptr, 0, 0);
	}
	m_shader.bezel_enabled = use_bezel;
}

BezelHoleInfo OpenGLRenderer::get_bezel_hole_info() const
{
	BezelHoleInfo info;
	info.x = m_overlay.bezel_hole_x;
	info.y = m_overlay.bezel_hole_y;
	info.w = m_overlay.bezel_hole_w;
	info.h = m_overlay.bezel_hole_h;
	info.active = (m_overlay.bezel_texture != 0 &&
				   m_overlay.bezel_hole_w > 0.0f &&
				   m_overlay.bezel_hole_h > 0.0f);
	return info;
}

// --- Drawable size query ---

void OpenGLRenderer::get_gfx_offset(int monid, float src_w, float src_h, float src_x, float src_y,
	float* dx, float* dy, float* mx, float* my)
{
	*dx = 0; *dy = 0; *mx = 1.0f; *my = 1.0f;
	if (!get_amiga_surface(monid))
		return;

	const AmiberryGfxInputOffset offset = amiberry_gfx_input_offset(
		{ render_quad.x, render_quad.y, render_quad.w, render_quad.h },
		src_x, src_y, src_w, src_h, adisplays[monid].picasso_on);
	*dx = offset.dx;
	*dy = offset.dy;
	*mx = offset.mx;
	*my = offset.my;
}

void OpenGLRenderer::get_drawable_size(SDL_Window* w, int* width, int* height)
{
	if (get_kmsdrm_drawable_size(w, width, height))
		return;
	SDL_GetWindowSizeInPixels(w, width, height);
}

// get_vblank_timestamp() uses base class default (returns m_vsync.wait_vblank_timestamp)

// --- Cleanup ---

// --- GUI context transitions ---

void OpenGLRenderer::prepare_gui_sharing(AmigaMonitor* /*mon*/)
{
	// OpenGL path: keep GL context alive, destroy only emulation shaders.
	// ImGui will use the OpenGL3 backend directly instead of SDLRenderer2.
	if (has_context()) {
		destroy_shaders();
		reset_state();
	}
}

void OpenGLRenderer::restore_emulation_context(SDL_Window* window)
{
	// GL context was kept alive — force full GL state reset for emulation
	if (window && has_context()) {
		SDL_GL_MakeCurrent(window, m_gl_context);
		reset_state();
		m_vsync.current_interval = INVALID_SWAP_INTERVAL;
		amiberry_hw_vsync_pacing_set_blocking(false);
	}
}

void OpenGLRenderer::close_hwnds_cleanup(AmigaMonitor* /*mon*/)
{
	destroy_shaders();
	if (m_gl_context != nullptr)
	{
		if (m_overlay.cursor_texture) {
			glDeleteTextures(1, &m_overlay.cursor_texture);
			m_overlay.cursor_texture = 0;
		}
		if (m_overlay.cursor_vao) {
			glDeleteVertexArrays(1, &m_overlay.cursor_vao);
			m_overlay.cursor_vao = 0;
		}
		if (m_overlay.cursor_vbo) {
			glDeleteBuffers(1, &m_overlay.cursor_vbo);
			m_overlay.cursor_vbo = 0;
		}
	}
}

// --- OSD shader source ---

static const char* osd_vs_source =
	""
	"attribute vec4 pos;\n"
	"varying vec2 uv;\n"
	"void main() {\n"
	"  gl_Position = vec4(pos.xy, 0.0, 1.0);\n"
	"  uv = pos.zw;\n"
	"}\n";

static const char* osd_fs_source =
	""
	"varying vec2 uv;\n"
	"uniform sampler2D tex0;\n"
	"void main() {\n"
	"  gl_FragColor = texture2D(tex0, uv);\n"
	"}\n";

bool OpenGLRenderer::init_osd_shader()
{
	if (m_overlay.osd_program != 0 && glIsProgram(m_overlay.osd_program)) return true;

	m_overlay.osd_program = 0;
	m_overlay.osd_vbo = 0;
	m_osd_upload = {};

	const auto& preambles = get_gl_shader_preambles();
	const char* vs_preamble = preambles.vs;
	const char* fs_preamble = preambles.fs;

	GLuint vsh = glCreateShader(GL_VERTEX_SHADER);
	const char* vs_sources[] = { vs_preamble, osd_vs_source };
	glShaderSource(vsh, 2, vs_sources, nullptr);
	glCompileShader(vsh);

	GLint compiled;
	glGetShaderiv(vsh, GL_COMPILE_STATUS, &compiled);
	if (!compiled) {
		char infoLog[512];
		glGetShaderInfoLog(vsh, 512, nullptr, infoLog);
		write_log("OSD Vertex Shader compile error: %s\n", infoLog);
		return false;
	}

	GLuint fsh = glCreateShader(GL_FRAGMENT_SHADER);
	const char* fs_sources[] = { fs_preamble, osd_fs_source };
	glShaderSource(fsh, 2, fs_sources, nullptr);
	glCompileShader(fsh);
	glGetShaderiv(fsh, GL_COMPILE_STATUS, &compiled);
	if (!compiled) {
		char infoLog[512];
		glGetShaderInfoLog(fsh, 512, nullptr, infoLog);
		write_log("OSD Fragment Shader compile error: %s\n", infoLog);
		glDeleteShader(vsh);
		return false;
	}

	m_overlay.osd_program = glCreateProgram();
	glAttachShader(m_overlay.osd_program, vsh);
	glAttachShader(m_overlay.osd_program, fsh);

	// Bind attribute locations explicitly for modern GL
	glBindAttribLocation(m_overlay.osd_program, 0, "pos");

	glLinkProgram(m_overlay.osd_program);

	GLint linked;
	glGetProgramiv(m_overlay.osd_program, GL_LINK_STATUS, &linked);
	if (!linked) {
		char infoLog[512];
		glGetProgramInfoLog(m_overlay.osd_program, 512, nullptr, infoLog);
		write_log("OSD Shader link error: %s\n", infoLog);
		glDeleteShader(vsh);
		glDeleteShader(fsh);
		glDeleteProgram(m_overlay.osd_program);
		m_overlay.osd_program = 0;
		return false;
	}

	// Flag for deletion (they stay attached until program is deleted)
	glDeleteShader(vsh);
	glDeleteShader(fsh);

	m_overlay.osd_tex_loc = glGetUniformLocation(m_overlay.osd_program, "tex0");

	glGenVertexArrays(1, &m_overlay.osd_vao);
	glBindVertexArray(m_overlay.osd_vao);

	glGenBuffers(1, &m_overlay.osd_vbo);
	glBindVertexArray(0);

	return true;
}

// --- Overlay rendering ---

void OpenGLRenderer::sync_osd_texture(int /*monid*/, int /*led_width*/, int /*led_height*/)
{
	// update_leds() calls this only after it redrew the status line surface.
	// render_osd() uploads it on the next frame, with the context current.
	m_overlay.osd_dirty = true;
}

void OpenGLRenderer::render_osd(const int monid, int x, int y, int w, int h)
{
	const AmigaMonitor* mon = &AMonitors[monid];
	const amigadisplay* ad = &adisplays[monid];
	if (((currprefs.leds_on_screen & STATUSLINE_CHIPSET) && !ad->picasso_on) ||
		((currprefs.leds_on_screen & STATUSLINE_RTG) && ad->picasso_on))
	{
		if (mon->statusline_surface) {
			if (m_overlay.osd_texture != 0 && !glIsTexture(m_overlay.osd_texture)) {
				m_overlay.osd_texture = 0;
			}
			if (m_overlay.osd_texture == 0) {
				glGenTextures(1, &m_overlay.osd_texture);
				glActiveTexture(GL_TEXTURE0);
				glBindTexture(GL_TEXTURE_2D, m_overlay.osd_texture);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				m_osd_upload = {};
			}

			if (!init_osd_shader()) return;

			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, m_overlay.osd_texture);
			if (mon->statusline_surface->w != m_osd_upload.width || mon->statusline_surface->h != m_osd_upload.height) {
				glPixelStorei(GL_UNPACK_ROW_LENGTH, mon->statusline_surface->pitch / 4);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, mon->statusline_surface->w, mon->statusline_surface->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, mon->statusline_surface->pixels);
				glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
				m_osd_upload.width = mon->statusline_surface->w;
				m_osd_upload.height = mon->statusline_surface->h;
				m_osd_upload.left = 0;
				m_osd_upload.right = mon->statusline_surface->w;
				m_overlay.osd_dirty = false;
			}
			else if (m_overlay.osd_dirty) {
				const SDL_Surface* surface = mon->statusline_surface;
				int left = surface->w;
				int right = 0;
				for (int y = 0; y < surface->h && (left != 0 || right != surface->w); ++y) {
					const auto* row = static_cast<const uae_u8*>(surface->pixels) + size_t(y) * surface->pitch;
					for (int x = 0; x < left; ++x) {
						uae_u32 pixel;
						std::memcpy(&pixel, row + size_t(x) * 4, sizeof(pixel));
						if (pixel) {
							left = x;
							break;
						}
					}
					for (int x = surface->w; x > right; --x) {
						uae_u32 pixel;
						std::memcpy(&pixel, row + size_t(x - 1) * 4, sizeof(pixel));
						if (pixel) {
							right = x;
							break;
						}
					}
				}
				// Include the previous content so shrinking/moving/clearing also
				// overwrites its old pixels. Outside this union both images are zero.
				const int upload_left = std::min(left, m_osd_upload.left);
				const int upload_right = std::max(right, m_osd_upload.right);
				glPixelStorei(GL_UNPACK_ROW_LENGTH, surface->pitch / 4);
				if (upload_left < upload_right) {
					const auto* pixels = static_cast<const uae_u8*>(surface->pixels) + size_t(upload_left) * 4;
					glTexSubImage2D(GL_TEXTURE_2D, 0, upload_left, 0, upload_right - upload_left,
						surface->h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
				}
				glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
				m_osd_upload.left = left;
				m_osd_upload.right = right;
				m_overlay.osd_dirty = false;
			}

			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glDisable(GL_SCISSOR_TEST);
			glViewport(x, y, w, h);

			glUseProgram(m_overlay.osd_program);
			if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);

			// Bind VAO
			glBindVertexArray(m_overlay.osd_vao);

			// Ensure only attribute 0 is enabled for OSD
			glEnableVertexAttribArray(0);
			glDisableVertexAttribArray(1);
			glDisableVertexAttribArray(2);

			float osd_w = (float)mon->statusline_surface->w;
			float osd_h = (float)mon->statusline_surface->h;
			float win_w = (float)w;
			float win_h = (float)h;

			// Force full width (stretch to fit window)
			float scale_x = win_w / osd_w;

			// Scale height to match width scaling (preserve aspect of LEDs)
			float scaled_h = osd_h * scale_x;

			// Convert to NDC dimensions
			float ndc_h = (scaled_h / win_h) * 2.0f;

			float x0 = -1.0f;
			float x1 = 1.0f;
			float y0 = -1.0f;
			float y1 = y0 + ndc_h;

			GLfloat vertices[] = {
				x0, y0, 0.0f, 1.0f,
				x1, y0, 1.0f, 1.0f,
				x1, y1, 1.0f, 0.0f,
				x0, y1, 0.0f, 0.0f,
			};

			glBindBuffer(GL_ARRAY_BUFFER, m_overlay.osd_vbo);
			glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
			glEnableVertexAttribArray(0);
			glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), 0);
			glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

			glDisableVertexAttribArray(0);
			glDisableVertexAttribArray(1);
			glDisableVertexAttribArray(2);
			glDisableVertexAttribArray(2);
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindVertexArray(0);
			glDisable(GL_BLEND);
			glUseProgram(0);
		}
	}
}

bool OpenGLRenderer::load_bezel_texture(const char* bezel_name)
{
	if (!bezel_name || !strcmp(bezel_name, "none") || !strlen(bezel_name))
		return false;

	// Already loaded with same name
	if (m_overlay.bezel_texture != 0 && m_overlay.loaded_bezel_name == bezel_name)
		return true;

	// Unload existing
	if (m_overlay.bezel_texture != 0 && glIsTexture(m_overlay.bezel_texture)) {
		glDeleteTextures(1, &m_overlay.bezel_texture);
		m_overlay.bezel_texture = 0;
	}
	m_overlay.loaded_bezel_name.clear();
	m_overlay.bezel_tex_w = 0;
	m_overlay.bezel_tex_h = 0;

	std::string full_path = get_bezels_path() + bezel_name;
	SDL_Surface* surface = IMG_Load(full_path.c_str());
	if (!surface) {
		write_log("Custom bezel: failed to load %s: %s\n", full_path.c_str(), SDL_GetError());
		return false;
	}

	SDL_Surface* rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ABGR8888);
	SDL_DestroySurface(surface);
	if (!rgba) {
		write_log("Custom bezel: failed to convert %s to RGBA\n", full_path.c_str());
		return false;
	}

	// Scan alpha channel to find the transparent "screen hole" bounding box
	{
		int min_x = rgba->w, min_y = rgba->h, max_x = 0, max_y = 0;
		const int pitch = rgba->pitch;
		const uint8_t* pixels = static_cast<const uint8_t*>(rgba->pixels);

		for (int y = 0; y < rgba->h; y++) {
			const uint8_t* row = pixels + y * pitch;
			for (int x = 0; x < rgba->w; x++) {
				// ABGR8888 layout: R, G, B, A (alpha is byte 3)
				uint8_t alpha = row[x * 4 + 3];
				if (alpha < 128) {  // Transparent or semi-transparent
					if (x < min_x) min_x = x;
					if (x > max_x) max_x = x;
					if (y < min_y) min_y = y;
					if (y > max_y) max_y = y;
				}
			}
		}

		if (max_x >= min_x && max_y >= min_y) {
			m_overlay.bezel_hole_x = static_cast<float>(min_x) / rgba->w;
			m_overlay.bezel_hole_y = static_cast<float>(min_y) / rgba->h;
			m_overlay.bezel_hole_w = static_cast<float>(max_x - min_x + 1) / rgba->w;
			m_overlay.bezel_hole_h = static_cast<float>(max_y - min_y + 1) / rgba->h;
			write_log("Custom bezel: screen hole at %.1f%%,%.1f%% size %.1f%%x%.1f%%\n",
				m_overlay.bezel_hole_x * 100.0f, m_overlay.bezel_hole_y * 100.0f,
				m_overlay.bezel_hole_w * 100.0f, m_overlay.bezel_hole_h * 100.0f);
		} else {
			// No transparent region found - default to full image
			m_overlay.bezel_hole_x = 0.0f;
			m_overlay.bezel_hole_y = 0.0f;
			m_overlay.bezel_hole_w = 1.0f;
			m_overlay.bezel_hole_h = 1.0f;
			write_log("Custom bezel: no transparent region found, using full area\n");
		}
	}

	glGenTextures(1, &m_overlay.bezel_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_overlay.bezel_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba->w, rgba->h, 0,
		GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
	glBindTexture(GL_TEXTURE_2D, 0);

	m_overlay.bezel_tex_w = rgba->w;
	m_overlay.bezel_tex_h = rgba->h;
	m_overlay.loaded_bezel_name = bezel_name;

	SDL_DestroySurface(rgba);
	write_log("Custom bezel: loaded %s (%dx%d)\n", bezel_name, m_overlay.bezel_tex_w, m_overlay.bezel_tex_h);
	return true;
}

void OpenGLRenderer::destroy_bezel()
{
	if (m_overlay.bezel_texture != 0 && glIsTexture(m_overlay.bezel_texture)) {
		glDeleteTextures(1, &m_overlay.bezel_texture);
		m_overlay.bezel_texture = 0;
	}
	if (m_overlay.bezel_vbo != 0) {
		glDeleteBuffers(1, &m_overlay.bezel_vbo);
		m_overlay.bezel_vbo = 0;
	}
	if (m_overlay.bezel_vao != 0) {
		glDeleteVertexArrays(1, &m_overlay.bezel_vao);
		m_overlay.bezel_vao = 0;
	}
	m_overlay.loaded_bezel_name.clear();
	m_overlay.bezel_dirty = true;
	m_overlay.bezel_tex_w = 0;
	m_overlay.bezel_tex_h = 0;
	m_overlay.bezel_hole_x = 0.0f;
	m_overlay.bezel_hole_y = 0.0f;
	m_overlay.bezel_hole_w = 1.0f;
	m_overlay.bezel_hole_h = 1.0f;
}

void OpenGLRenderer::render_bezel(int x, int y, int w, int h)
{
	const auto& filter_prefs = get_active_filter_prefs();
	if (!filter_prefs.use_custom_bezel ||
		strcmp(filter_prefs.custom_bezel, "none") == 0) {
		if (m_overlay.bezel_texture != 0) {
			destroy_bezel();
		}
		m_overlay.bezel_dirty = false;
		return;
	}

	// Re-evaluate when explicitly invalidated or when the active config selects
	// a different bezel than the one currently loaded.
	if (m_overlay.bezel_dirty || m_overlay.loaded_bezel_name != filter_prefs.custom_bezel) {
		if (m_overlay.bezel_texture != 0) {
			destroy_bezel();
		}
		if (!load_bezel_texture(filter_prefs.custom_bezel)) return;
		m_overlay.bezel_dirty = false;
	}
	if (m_overlay.bezel_texture == 0) return;

	// Reuse OSD shader program
	if (!init_osd_shader()) return;

	// Create VAO/VBO and upload vertex data on first use
	if (m_overlay.bezel_vao == 0) {
		// Full-screen quad in NDC (static - never changes)
		static const GLfloat vertices[] = {
			-1.0f, -1.0f, 0.0f, 1.0f,  // bottom-left
			 1.0f, -1.0f, 1.0f, 1.0f,  // bottom-right
			 1.0f,  1.0f, 1.0f, 0.0f,  // top-right
			-1.0f,  1.0f, 0.0f, 0.0f,  // top-left
		};

		glGenVertexArrays(1, &m_overlay.bezel_vao);
		glBindVertexArray(m_overlay.bezel_vao);
		glGenBuffers(1, &m_overlay.bezel_vbo);
		glBindBuffer(GL_ARRAY_BUFFER, m_overlay.bezel_vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
		glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), 0);
		glBindVertexArray(0);
	}

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_SCISSOR_TEST);

	// Bezel display area viewport (aspect-ratio-corrected)
	glViewport(x, y, w, h);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, m_overlay.bezel_texture);

	glUseProgram(m_overlay.osd_program);
	if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);

	glBindVertexArray(m_overlay.bezel_vao);
	glEnableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);

	glBindBuffer(GL_ARRAY_BUFFER, m_overlay.bezel_vbo);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

	glDisableVertexAttribArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
	glDisable(GL_BLEND);
	glUseProgram(0);
	glBindTexture(GL_TEXTURE_2D, 0);
}

void OpenGLRenderer::render_software_cursor(const int monid, int x, int y, int w, int h)
{
	const amigadisplay* ad = &adisplays[monid];
	if (ad->picasso_on && p96_uses_software_cursor()) {
		if (p96_cursor_needs_update() || !m_overlay.cursor_texture) {
			SDL_Surface* s = p96_get_cursor_overlay_surface();
			if (s) {
				if (m_overlay.cursor_texture == 0) {
					glGenTextures(1, &m_overlay.cursor_texture);
				}
				glBindTexture(GL_TEXTURE_2D, m_overlay.cursor_texture);
				// Pixel-art cursor: GL_NEAREST keeps the sprite crisp when the
				// RTG surface is scaled. GL_CLAMP_TO_EDGE prevents the default
				// GL_REPEAT wrap from sampling the opposite edge at sub-pixel
				// boundaries, which produced 1px fringe artifacts that
				// flickered as the cursor moved (issue #2022).
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s->w, s->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, s->pixels);
			}
		}

		if (m_overlay.cursor_texture) {
			if (m_overlay.cursor_vao == 0) glGenVertexArrays(1, &m_overlay.cursor_vao);
			if (m_overlay.cursor_vbo == 0) glGenBuffers(1, &m_overlay.cursor_vbo);

			if (!init_osd_shader()) return; // Re-use OSD shader (simple texture shader)

			int cx, cy, cw, ch;
			p96_get_cursor_position(&cx, &cy);
			p96_get_cursor_dimensions(&cw, &ch);

			SDL_Surface* surface = get_amiga_surface(monid);
			if (surface) {
				float surf_w = (float)surface->w;
				float surf_h = (float)surface->h;

				// Percentage of surface
				float px = (float)cx / surf_w;
				float py = (float)cy / surf_h;
				float pw = (float)cw / surf_w;
				float ph = (float)ch / surf_h;

				float x0 = px * 2.0f - 1.0f;
				float y0 = 1.0f - (py * 2.0f + ph * 2.0f); // Origin top-left, GL bottom-left.

				float y_top = 1.0f - py * 2.0f;
				float y_bottom = 1.0f - (py + ph) * 2.0f;

				float x_left = x0;
				float x_right = px * 2.0f - 1.0f + pw * 2.0f;

				GLfloat vertices[] = {
					x_left,  y_bottom, 0.0f, 1.0f,
					x_right, y_bottom, 1.0f, 1.0f,
					x_right, y_top,    1.0f, 0.0f,
					x_left,  y_top,    0.0f, 0.0f,
				};

				glEnable(GL_BLEND);
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				glDisable(GL_SCISSOR_TEST);
				glViewport(x, y, w, h);

				glUseProgram(m_overlay.osd_program);
				if (m_overlay.osd_tex_loc != -1) glUniform1i(m_overlay.osd_tex_loc, 0);

				glBindVertexArray(m_overlay.cursor_vao);

				glEnableVertexAttribArray(0);
				glDisableVertexAttribArray(1);
				glDisableVertexAttribArray(2);

				glActiveTexture(GL_TEXTURE0);
				glBindTexture(GL_TEXTURE_2D, m_overlay.cursor_texture);

				glBindBuffer(GL_ARRAY_BUFFER, m_overlay.cursor_vbo);
				glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
				glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), 0);

				glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

				glDisableVertexAttribArray(0);
				glBindVertexArray(0);
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDisable(GL_BLEND);
				glUseProgram(0);
			}
		}
	}
}

// --- Virtual keyboard / on-screen joystick wrappers ---

void OpenGLRenderer::render_vkbd(int monid)
{
	if (vkbd_allowed(monid) && imgui_osk_should_render())
	{
		imgui_overlay_begin_frame();
		imgui_osk_render();
		imgui_overlay_end_frame();
	}
}

void OpenGLRenderer::render_onscreen_joystick(int monid)
{
	if (on_screen_joystick_is_enabled() && !imgui_osk_should_render())
	{
		int dw, dh;
		SDL_Window* window = AMonitors[monid].amiga_window;
		get_drawable_size(window, &dw, &dh);
		SDL_Rect drawable_safe{0, 0, dw, dh};
#ifdef __ANDROID__
		int window_w = 0;
		int window_h = 0;
		SDL_Rect window_safe{};
		SDL_GetWindowSize(window, &window_w, &window_h);
		if (window_w > 0 && window_h > 0 && SDL_GetWindowSafeArea(window, &window_safe)) {
			const auto scaled_safe = osj_layout::scale_rect_between_spaces(
				{window_safe.x, window_safe.y, window_safe.w, window_safe.h},
				{0, 0, window_w, window_h}, {0, 0, dw, dh});
			drawable_safe = {scaled_safe.x, scaled_safe.y, scaled_safe.w, scaled_safe.h};
		}
#endif
		on_screen_joystick_redraw_gl(dw, dh, drawable_safe, render_quad);
	}
}

// --- OpenGL-specific accessors ---

SDL_GLContext OpenGLRenderer::get_gl_context() const
{
	return m_gl_context;
}

ShaderState& OpenGLRenderer::shader_state()
{
	return m_shader;
}

const ShaderState& OpenGLRenderer::shader_state() const
{
	return m_shader;
}

std::vector<ShaderParameter>* OpenGLRenderer::shader_parameters(const char* shader_name, const bool rtg)
{
	auto* params = const_cast<std::vector<ShaderParameter>*>(
		static_cast<const OpenGLRenderer*>(this)->shader_parameters(shader_name, rtg));
	if (params || !shader_name)
		return params;

	// The same shader can be configured independently for Native and RTG modes.
	// Start with the values supplied by the shader/preset before target overrides.
	const std::vector<ShaderParameter>* source = nullptr;
	bool use_template_values = false;
	if (m_shader.parameter_template.shader_name == shader_name) {
		source = &m_shader.parameter_template.parameters;
		use_template_values = true;
	} else {
		source = static_cast<const OpenGLRenderer*>(this)->shader_parameters(shader_name, !rtg);
	}
	if (!source)
		return nullptr;

	auto& cache = rtg ? m_shader.rtg_parameter_cache : m_shader.native_parameter_cache;
	cache.shader_name = shader_name;
	cache.parameters = *source;
	for (auto& parameter : cache.parameters) {
		if (!use_template_values)
			parameter.current_value = parameter.default_value;
		for (const auto& saved : amiberry_options.shader_parameters) {
			if (saved.rtg == rtg && saved.shader == shader_name && saved.name == parameter.name) {
				parameter.current_value = std::max(parameter.min_value,
					std::min(parameter.max_value, saved.value));
				break;
			}
		}
	}
	return &cache.parameters;
}

const std::vector<ShaderParameter>* OpenGLRenderer::shader_parameters(const char* shader_name, const bool rtg) const
{
	if (!shader_name)
		return nullptr;

	if (m_shader.loaded_name == shader_name && m_shader.loaded_for_rtg == rtg) {
		if (m_shader.preset && m_shader.preset->is_valid())
			return &m_shader.preset->get_all_parameters();
		if (m_shader.external && m_shader.external->is_valid())
			return &m_shader.external->get_parameters();
	}

	const auto& cache = rtg ? m_shader.rtg_parameter_cache : m_shader.native_parameter_cache;
	if (cache.shader_name == shader_name)
		return &cache.parameters;

	return nullptr;
}

bool OpenGLRenderer::ensure_shader_parameters(const char* shader_name, const bool rtg)
{
	if (!shader_name)
		return false;

	// Reuse active, target-cached, template, or opposite-target metadata first.
	if (shader_parameters(shader_name, rtg))
		return true;

	std::vector<ShaderParameter> parameters;
	if (!load_shader_parameter_metadata(shader_name, parameters))
		return false;

	auto& cache = rtg ? m_shader.rtg_parameter_cache : m_shader.native_parameter_cache;
	cache.shader_name = shader_name;
	cache.parameters = std::move(parameters);
	for (auto& parameter : cache.parameters) {
		for (const auto& saved : amiberry_options.shader_parameters) {
			if (saved.rtg == rtg && saved.shader == shader_name && saved.name == parameter.name) {
				parameter.current_value = std::max(parameter.min_value,
					std::min(parameter.max_value, saved.value));
				break;
			}
		}
	}
	return true;
}

bool OpenGLRenderer::has_shader_parameters(const char* shader_name, const bool rtg) const
{
	const auto* params = shader_parameters(shader_name, rtg);
	return params && !params->empty();
}

bool OpenGLRenderer::set_shader_parameter(const char* shader_name, const bool rtg,
	const std::string& name, const float value)
{
	bool updated = false;
	if (shader_name && m_shader.loaded_name == shader_name && m_shader.loaded_for_rtg == rtg) {
		if (m_shader.preset && m_shader.preset->is_valid())
			updated = m_shader.preset->set_parameter(name, value) || updated;
		else if (m_shader.external && m_shader.external->is_valid())
			updated = m_shader.external->set_parameter(name, value) || updated;
	}

	auto& cache = rtg ? m_shader.rtg_parameter_cache : m_shader.native_parameter_cache;
	if (shader_name && cache.shader_name == shader_name) {
		for (auto& param : cache.parameters) {
			if (param.name == name) {
				param.current_value = std::max(param.min_value, std::min(param.max_value, value));
				updated = true;
				break;
			}
		}
	}

	return updated;
}

void OpenGLRenderer::save_shader_parameters(const char* shader_name, const bool rtg)
{
	const auto* params = shader_parameters(shader_name, rtg);
	if (!params || !shader_name)
		return;

	auto& saved = amiberry_options.shader_parameters;
	saved.erase(std::remove_if(saved.begin(), saved.end(),
		[&](const amiberry_shader_parameter& parameter) {
			return parameter.rtg == rtg && parameter.shader == shader_name;
		}), saved.end());

	for (const auto& parameter : *params) {
		if (parameter.current_value != parameter.default_value)
			saved.push_back({rtg, shader_name, parameter.name, parameter.current_value});
	}
}

GLOverlayState& OpenGLRenderer::overlay_state()
{
	return m_overlay;
}

const GLOverlayState& OpenGLRenderer::overlay_state() const
{
	return m_overlay;
}

#endif // AMIBERRY
#endif // USE_OPENGL
