#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include "rtg_present_state.h"
#include "rtgmodes.h"
#include "uae/types.h"
#include <vector>

#include "amiberry_gui_automation.h"

class IRenderer;

#define MAX_DISPLAYS 10

#define RTG_MODE_SCALE 1
#define RTG_MODE_CENTER 2
#define RTG_MODE_INTEGER_SCALE 3

#ifdef AMIBERRY
extern SDL_PixelFormat pixel_format;
extern uae_u8* p96_get_render_buffer_pointer(int monid);
extern bool p96_is_zero_copy_enabled(int monid);
extern bool p96_is_zero_copy_surface(int monid, const void* pixels);
extern bool p96_is_vram_pointer(const void* ptr);
extern bool p96_screen_fits_board_memory(int monid);
extern bool p96_overlay_active();
#endif

#define GUI_WIDTH  860
#define GUI_HEIGHT 720

#define DISPLAY_SIGNAL_SETUP 				1
#define DISPLAY_SIGNAL_SUBSHUTDOWN 			2
#define DISPLAY_SIGNAL_OPEN 				3
#define DISPLAY_SIGNAL_SHOW 				4
#define DISPLAY_SIGNAL_QUIT 				5

struct ScreenResolution
{
	uae_u32 width;  /* in pixels */
	uae_u32 height; /* in pixels */
};

#define MAX_PICASSO_MODES 300
#define MAX_REFRESH_RATES 100

#define REFRESH_RATE_RAW 1
#define REFRESH_RATE_LACE 2

struct PicassoResolution
{
	bool inuse;
	struct ScreenResolution res;
	int depth;   /* depth in bytes-per-pixel */
	int residx;
	int refresh[MAX_REFRESH_RATES]; /* refresh-rates in Hz */
	int refreshtype[MAX_REFRESH_RATES]; /* 0=normal,1=raw,2=lace */
	TCHAR name[25];
	int rawmode;
	bool lace; // all modes lace
};

struct MultiDisplay {
	int primary;
	int monitor;
	SDL_DisplayID display_id;
	TCHAR* adaptername, *adapterid, *adapterkey;
	TCHAR* monitorname, *monitorid;
	TCHAR* fullname;
	struct PicassoResolution* DisplayModes;
	SDL_Rect rect;
	SDL_Rect workrect;
	bool HasAdapterData;
};
extern struct MultiDisplay Displays[MAX_DISPLAYS + 1]; // +1 sentinel (matches WinUAE)

struct winuae_currentmode {
	unsigned int flags;
	int native_width, native_height;
	int current_width, current_height;
	int amiga_width, amiga_height;
	int initdone;
	int fullfill;
	int freq;
};

struct AutoCropState {
	const SDL_Surface* surface = nullptr;
	int surface_w = 0;
	int surface_h = 0;
	SDL_Rect rect{};
	SDL_Rect guard_rect{};
	SDL_Rect pending_rect{};
	int shrink_frames = 0;
	bool valid = false;
	bool guard_valid = false;
	bool pending_valid = false;
};

#define MAX_AMIGAMONITORS 4
struct AmigaMonitor {
	int monitor_id;
	bool active;
	SDL_DisplayID assigned_display;
	SDL_Window* amiga_window;
	SDL_Renderer* amiga_renderer;
	SDL_Window* gui_window;
	SDL_Renderer* gui_renderer;
	struct MultiDisplay* md;

	SDL_Surface* amiga_surface;
	std::unique_ptr<IRenderer> renderer;

	SDL_Rect amigawin_rect, mainwin_rect;
	SDL_Rect amigawinclip_rect;
	int window_extra_width, window_extra_height;
	int window_extra_height_bar;
	int win_x_diff, win_y_diff;
	int setcursoroffset_x, setcursoroffset_y;
	int mouseposx, mouseposy;
	int windowmouse_max_w;
	int windowmouse_max_h;
	int ratio_width, ratio_height;
	int ratio_adjust_x, ratio_adjust_y;
	bool ratio_sizing;
	bool render_ok, wait_render;
	int dpi;
	int desktop_width = 0;
	int desktop_height = 0;

	int in_sizemove;
	bool focus_transitioning;
	bool moved_during_focus_transition;
	int pre_focus_x, pre_focus_y;
	int manual_painting_needed;
	int minimized;
	int screen_is_picasso;
	int screen_is_initialized;
	int scalepicasso;
	bool rtg_locked;
	uae_u8* rtg_locked_ptr;
	std::atomic<SDL_ThreadID> rtg_lock_owner{0};
	int p96_double_buffer_firstx, p96_double_buffer_lastx;
	int p96_double_buffer_first, p96_double_buffer_last;
	int p96_double_buffer_needs_flushing;

	std::mutex dirty_rects_mutex;
	std::vector<SDL_Rect> dirty_rects;
	bool full_render_needed = false;
	std::atomic<std::uint32_t> rtg_render_generation{0};
	RtgPresentTracker rtg_present_tracker{};
	SDL_Surface* statusline_surface;
	SDL_Texture* statusline_texture;
	struct winuae_currentmode currentmode;
	struct uae_filter* usedfilter;

	// Cached HiDPI scale factors (updated on window resize)
	float hidpi_scale_x = 1.0f;
	float hidpi_scale_y = 1.0f;
	bool hidpi_needs_scaling = false;
	int logical_window_width = 0;
	int logical_window_height = 0;
};
extern struct AmigaMonitor* amon;
extern struct AmigaMonitor AMonitors[MAX_AMIGAMONITORS];

inline void amiberry_mark_rtg_full_render(AmigaMonitor* mon)
{
	if (!mon)
		return;
	std::lock_guard<std::mutex> lock(mon->dirty_rects_mutex);
	mon->full_render_needed = true;
	mon->dirty_rects.clear();
	mon->rtg_render_generation.fetch_add(1, std::memory_order_release);
}

// SDL3: surface->format is an enum, not a pointer. Cache pixel format details in globals.
extern int system_red_shift, system_green_shift, system_blue_shift;
extern uint32_t system_red_mask, system_green_mask, system_blue_mask;
void update_system_pixel_format();

#define  SYSTEM_RED_SHIFT      system_red_shift
#define  SYSTEM_GREEN_SHIFT    system_green_shift
#define  SYSTEM_BLUE_SHIFT     system_blue_shift
#define  SYSTEM_RED_MASK       system_red_mask
#define  SYSTEM_GREEN_MASK     system_green_mask
#define  SYSTEM_BLUE_MASK      system_blue_mask

extern std::unique_ptr<IRenderer> g_renderer;
extern SDL_Surface* amiga_surface;

inline IRenderer* get_renderer(int monid = 0)
{
	if (monid >= 0 && monid < MAX_AMIGAMONITORS && AMonitors[monid].renderer)
		return AMonitors[monid].renderer.get();
	return g_renderer.get();
}

inline SDL_Surface* get_amiga_surface(int monid = 0)
{
	if (monid >= 0 && monid < MAX_AMIGAMONITORS && AMonitors[monid].amiga_surface)
		return AMonitors[monid].amiga_surface;
	return amiga_surface;
}

// Native-chipset frame surface in pixel_format. Dma-buf backed when the
// OpenGL renderer can sample it directly (dmabuf_surface.h).
SDL_Surface* create_native_surface(int width, int height);

enum class AmiberryGuiViewportSpace
{
	SdlRendererLogical,
	DrawablePixels
};

// Publish the exact source rectangle and presented viewport used by a renderer.
// Drawable-pixel viewports are converted to SDL logical window coordinates once.
void amiberry_gui_geometry_publish(int monid, const AmiberryGfxRect& source,
	const AmiberryGfxRect& viewport, AmiberryGuiViewportSpace viewport_space,
	int drawable_width, int drawable_height, const char* renderer_name);
void amiberry_gui_geometry_invalidate(int monid = -1);
void amiberry_gui_geometry_set_active_monitor(int monid);
AmiberryGuiGeometrySnapshot amiberry_gui_geometry_snapshot();
bool amiberry_actionable_screenshot_supported(int monid);
bool amiberry_capture_actionable_screenshot(int monid, const std::string& path,
	AmiberryGuiGeometrySnapshot& snapshot);
AmiberryGuiGuardedInputResult amiberry_gui_guarded_input_apply(
	const AmiberryGuiGuardedInputRequest& request,
	const AmiberryGuiGuardedInputEnvironment& environment,
	const AmiberryGuiInputMutation& mutation);

extern SDL_DisplayMode sdl_mode;
extern const char* sdl_video_driver;
// True when GL context creation failed at runtime and the SDL software
// renderer took over (see gfx_window.cpp doInit). Diagnostics surface it.
extern bool gl_renderer_demoted;
extern SDL_Cursor* normalcursor;

extern void sortdisplays();
extern void enumeratedisplays();
extern void reenumeratemonitors();
void install_headless_display_fallback();

extern bool MonitorFromPoint(SDL_Point pt);
void gfx_DisplayChangeRequested(int);
void DX_Invalidate(AmigaMonitor*, int x, int y, int width, int height);
int gfx_adjust_screenmode(const MultiDisplay* md, int* pwidth, int* pheight);

extern int default_freq;

extern void check_error_sdl(bool check, const char* message);
extern void toggle_fullscreen();
extern void close_windows(AmigaMonitor*, bool force_destroy_fullwindow);
extern void reopen_gfx(AmigaMonitor*);
extern int reopen(AmigaMonitor*, int, bool);
extern void updatewinfsmode(int monid, uae_prefs* p);
extern void gfx_lock();
extern void gfx_unlock();


struct MultiDisplay* getdisplay(const uae_prefs* p, int monid);
extern int getrefreshrate(int monid, int width, int height);
extern void auto_crop_image();
// The crop that is presented: the preferences', except in the WHDLoad splash
// phase (amiberry_whd_splash.h), which is auto cropped.
extern bool amiberry_gfx_auto_crop_active();
extern bool amiberry_gfx_manual_crop_active();
// Once per drawn frame: reconfigures the presentation when the phase changes.
extern void amiberry_gfx_update_crop_presentation();
extern void auto_crop_display_dimensions(int w, int h, int hres, int vres, bool is_ntsc,
	int& display_w, int& display_h);
extern void apply_auto_crop_policy(const SDL_Surface* surface, SDL_Rect& rect,
	int hres, int vres, bool is_ntsc, AutoCropState& state, bool reset);
extern bool vkbd_allowed(int monid);
extern float calculate_desired_aspect(const AmigaMonitor* mon);
extern float calculate_rtg_integer_scale(int render_width, int render_height,
	int src_width, int src_height, int scale_limit);
extern void quit_drawing_thread();
extern void start_drawing_thread();
extern bool target_graphics_buffer_update(const int monid, const bool force);

extern bool force_auto_crop;
extern SDL_GamepadButton vkbd_button;
extern void GetWindowRect(SDL_Window* window, SDL_Rect* rect);
extern bool kmsdrm_detected;
extern bool no_wm_detected;
// Detects environments without a window manager: KMSDRM (always) or x11
// without a WM (e.g. Batocera). Self-contained — probes SDL's video
// driver itself, so callers don't need to pre-set kmsdrm_detected.
// Sets BOTH kmsdrm_detected and no_wm_detected when KMSDRM is in use.
// Idempotent: a definitive detection latches; if SDL video isn't
// initialized yet (driver is null), the call is a no-op so a later call
// can retry. Override via AMIBERRY_NO_WM env var ("1"/"0") on non-KMSDRM
// platforms; KMSDRM is never overridable.
void detect_no_wm();
bool get_kmsdrm_drawable_size(SDL_Window* window, int* width, int* height);
