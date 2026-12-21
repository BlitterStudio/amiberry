#pragma once

/*
 * opengl_renderer.h - OpenGL backend implementation of IRenderer
 *
 * Owns the GL context, shader state, and overlay resources as private
 * members. External code accesses GL-specific state via the typed
 * get_opengl_renderer() helper.
 *
 * Copyright 2026 Dimitris Panokostas
 */

#ifdef USE_OPENGL

#include "irenderer.h"
#include "gl_platform.h"
#include "external_shader.h"
#include <SDL3/SDL.h>
#include <string>
#include <vector>

// Forward declarations
struct crtemu_t;
class ShaderPreset;

// GL runtime identity captured at context creation. Cached as strings so
// diagnostics (About panel, support reports) can show them without a
// current GL context.
struct GLRuntimeInfo {
	std::string vendor;      // GL_VENDOR
	std::string renderer;    // GL_RENDERER
	std::string version;     // GL_VERSION
	std::string glsl_version; // GL_SHADING_LANGUAGE_VERSION
	bool valid = false;
};

struct ShaderParameterCache {
	std::string shader_name;
	std::vector<ShaderParameter> parameters;
};


// Shader lifecycle and caching state (owned by OpenGLRenderer)
struct ShaderState {
	crtemu_t* crtemu = nullptr;
	ExternalShader* external = nullptr;
	ShaderPreset* preset = nullptr;
	std::string external_name;
	std::string loaded_name;      // cache key to avoid recreation
	bool loaded_for_rtg = false;
	ShaderParameterCache parameter_template;
	ShaderParameterCache native_parameter_cache;
	ShaderParameterCache rtg_parameter_cache;
	GLenum texture_filter_mode = GL_LINEAR;
	bool bezel_enabled = false;
	GLuint resolve_framebuffer = 0;
	GLuint resolve_texture = 0;
	int resolve_width = 0;
	int resolve_height = 0;
};

// What the external shader path last uploaded into, so a frame of the same
// size only updates the texture; reset with the shaders and the context.
struct ExternalUploadCache {
	GLuint program = 0;
	int width = 0;
	int height = 0;
	GLuint texture = 0;
};

// Bounds of all nonzero pixels in the owned OSD texture. Empty content uses
// left == width, right == 0; a fresh full upload conservatively covers all x.
struct OsdUploadCache {
	int width = 0;
	int height = 0;
	int left = 0;
	int right = 0;
};

// OpenGL overlay resources: OSD, bezel, software cursor (owned by OpenGLRenderer)
struct GLOverlayState {
	GLuint osd_texture = 0;
	GLuint osd_program = 0;
	GLint osd_tex_loc = -1;
	GLuint osd_vbo = 0;
	GLuint osd_vao = 0;
	bool osd_dirty = true;  // status line surface redrawn since the last upload
	GLuint vbo_uploaded = 0;

	GLuint bezel_texture = 0;
	GLuint bezel_vao = 0;
	GLuint bezel_vbo = 0;
	std::string loaded_bezel_name;
	bool bezel_dirty = true;  // Set true to trigger reload check; false = skip string comparisons
	int bezel_tex_w = 0;
	int bezel_tex_h = 0;
	float bezel_hole_x = 0.0f;
	float bezel_hole_y = 0.0f;
	float bezel_hole_w = 1.0f;
	float bezel_hole_h = 1.0f;

	GLuint cursor_texture = 0;
	GLuint cursor_vao = 0;
	GLuint cursor_vbo = 0;
};

class OpenGLRenderer : public IRenderer {
public:
	OpenGLRenderer() = default;
	~OpenGLRenderer() override = default;

	// Context lifecycle
	bool init_context(SDL_Window* window) override;
	void destroy_context() override;
	bool has_context() const override;

	// Window creation support
	SDL_WindowFlags get_window_flags() const override;
	bool set_context_attributes(int mode) override;
	bool create_platform_renderer(AmigaMonitor* mon) override;
	void destroy_platform_renderer(AmigaMonitor* mon) override;

	// Texture / shader allocation
	bool alloc_texture(int monid, int w, int h) override;
	void set_scaling(int monid, const uae_prefs* p, int w, int h) override;

	// VSync
	void update_vsync(int monid) override;

	// Frame rendering
	bool render_frame(int monid, int mode, int immediate) override;
	bool present_frame(int monid, int mode) override;

	// Shader management
	void destroy_shaders() override;
	void clear_shader_cache() override;
	void reset_state() override;
	bool has_valid_shader() const override;
	bool has_active_shader(int monid) const override;
	bool has_shader_parameters() const override;

	// Bezel overlay
	void update_custom_bezel() override;
	void update_crtemu_bezel() override;
	BezelHoleInfo get_bezel_hole_info() const override;

	// Overlay rendering
	void sync_osd_texture(int monid, int led_width, int led_height) override;
	void render_osd(int monid, int x, int y, int w, int h) override;
	void render_bezel(int x, int y, int w, int h) override;
	void render_software_cursor(int monid, int x, int y, int w, int h) override;
	void destroy_bezel() override;
	void render_vkbd(int monid) override;
	void render_onscreen_joystick(int monid) override;

	// Input coordinate translation
	void get_gfx_offset(int monid, float src_w, float src_h, float src_x, float src_y,
		float* dx, float* dy, float* mx, float* my) override;

	// Drawable size query
	void get_drawable_size(SDL_Window* w, int* width, int* height) override;

	// Cleanup of window-associated resources
	void close_hwnds_cleanup(AmigaMonitor* mon) override;

	// GUI context transitions
	void prepare_gui_sharing(AmigaMonitor* mon) override;
	void restore_emulation_context(SDL_Window* window) override;

	// --- OpenGL-specific accessors (not part of IRenderer) ---

	// Access the GL context for ImGui GUI integration
	SDL_GLContext get_gl_context() const;

	// GL runtime info captured at context creation (GL_RENDERER /
	// GL_VERSION / GL_SHADING_LANGUAGE_VERSION). Cached as strings so the
	// About panel and diagnostics can show them without a current GL
	// context. vendor is GL_VENDOR.
	const GLRuntimeInfo& get_gl_runtime_info() const { return m_gl_info; }

	// Access shader state for filter.cpp parameter editing
	ShaderState& shader_state();
	const ShaderState& shader_state() const;
	std::vector<ShaderParameter>* shader_parameters(const char* shader_name, bool rtg);
	const std::vector<ShaderParameter>* shader_parameters(const char* shader_name, bool rtg) const;
	bool ensure_shader_parameters(const char* shader_name, bool rtg);
	bool has_shader_parameters(const char* shader_name, bool rtg) const;
	bool set_shader_parameter(const char* shader_name, bool rtg, const std::string& name, float value);
	void save_shader_parameters(const char* shader_name, bool rtg);

	// Access overlay state for overlay rendering functions
	GLOverlayState& overlay_state();
	const GLOverlayState& overlay_state() const;

private:
	SDL_GLContext m_gl_context = nullptr;
	ShaderState m_shader;
	ExternalUploadCache m_external_upload;
	GLOverlayState m_overlay;
	OsdUploadCache m_osd_upload;
	bool m_integer_scaling = false; // Integer scaling for native Amiga modes (scaling_method == 2)
	bool m_stretch_to_fill = false; // Fill the render area, ignoring aspect (scaling_method == 3)

	// GL identity captured at context creation (About panel / diagnostics)
	GLRuntimeInfo m_gl_info;

	// Cached GL pixel format info (resolved once from pixel_format, reused per frame)
	struct GLFormatInfo {
		GLenum fmt = GL_RGBA;
		GLenum type = GL_UNSIGNED_BYTE;
		int bpp = 4;
	} m_gl_format;

	// Private helpers for overlay rendering
	bool init_osd_shader();
	bool load_bezel_texture(const char* bezel_name);
	void cache_shader_parameter_template();
	void cache_shader_parameters();
	void restore_shader_parameters(const char* shader_name, bool rtg);
	bool ensure_shader_resolve_target(int width, int height);
	void destroy_shader_resolve_target();
	void render_shader_resolve(int x, int y, int width, int height, GLuint target_framebuffer);
	void update_texture_filter(GLenum texture_filter);

	// Private helper for external shader rendering
	void render_external_shader(ExternalShader* shader, int monid,
		const uae_u8* pixels, int width, int height, int pitch,
		int viewport_x, int viewport_y, int viewport_width, int viewport_height,
		GLuint target_framebuffer);
	// Zero-copy MiniGL display: composite the plugin's exported frame.
	bool render_minigl_dmabuf(const int viewport_x, const int viewport_y,
		const int viewport_width, const int viewport_height, const GLuint target_framebuffer);

	// Imported dma-buf state for the MiniGL zero-copy path.
	void destroy_minigl_import();
	bool m_minigl_probed = false;  // per context: rebuilds must re-publish capability
	bool m_minigl_importer_ref = false;  // this instance holds a registry reference
	GLuint m_minigl_texture = 0;
	void* m_minigl_egl_display = nullptr;
	void* m_minigl_egl_image = nullptr;  // EGLImageKHR
	uint64_t m_minigl_seq = 0;
	uint64_t m_minigl_failed_seq = 0;  // import rejected: never retried, never logged twice

	// Native frames from a dma-buf backed surface (dmabuf_surface.h): the GPU
	// samples the CPU-written pixels directly instead of a per-frame upload.
	// begin returns the texture holding the presented rectangle (0 = use
	// uploads); end submits the GPU read, and the next frame writer reclaims
	// the pixels before writing.
	GLuint begin_dmabuf_frame(SDL_Surface* surface, int x, int y, int width, int height);
	void end_dmabuf_frame(SDL_Surface* surface);
	bool import_frame_image(const struct DmabufSurfaceInfo* info);
	bool ensure_frame_copy_target(int width, int height);
	void copy_frame_rect(const SDL_Rect& rect, int surface_width, int surface_height);
	void destroy_frame_image();
	void destroy_frame_import();
	GLuint import_frame_crop_view(const struct DmabufSurfaceInfo* info, const SDL_Rect& rect);
	void destroy_frame_crop_view();
	struct {
		void* display = nullptr;
		void* image = nullptr;
		GLuint texture = 0;
		uint64_t generation = 0;
		SDL_Rect rect{};
		// A matching key with texture == 0 caches a rejected import/bind.
	} m_frame_crop_view;
	void* m_frame_egl_display = nullptr;
	void* m_frame_egl_image = nullptr;  // EGLImageKHR over the surface's dma-buf
	GLuint m_frame_import_texture = 0;
	GLuint m_frame_texture = 0;  // GPU copy of a cropped presentation area
	GLuint m_frame_fbo = 0;
	int m_frame_texture_w = 0;
	int m_frame_texture_h = 0;
	uint64_t m_frame_generation = 0;  // DmabufSurfaceInfo::generation of the live import
	uint64_t m_frame_failed_generation = 0;  // import rejected: never retried, never logged twice
};

// Helper to get the OpenGL renderer from the global g_renderer.
// Returns nullptr if g_renderer is null or not an OpenGLRenderer.
OpenGLRenderer* get_opengl_renderer();

#endif // USE_OPENGL
