#include <libretro.h>
#include "libretro_shared.h"
#include "libretro_crop_helpers.h"
#include "amiberry_embed.h"
#ifdef LIBRETRO
#include "sdl_compat.h"
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <errno.h>
#ifdef _WIN32
#include <io.h>
#include <direct.h>
#define access _access
#ifndef R_OK
#define R_OK 4
#endif
#else
#include <unistd.h>
#endif
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstddef>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __cplusplus
extern "C" {
#endif
#include "retro_dirent.h"
#include "streams/file_stream.h"
#include "file/file_path.h"
#include "vfs/vfs_implementation.h"
#ifdef __cplusplus
}
#endif

#include "sysdeps.h"
#include "options.h"
#include "inputdevice.h"
#include "keyboard.h"
#include "uae.h"
#include "memory.h"
#include "newcpu.h"
#include "savestate.h"
#include "disk.h"
#include "blkdev.h"
#include "gui.h"
#include "amiberry_gfx.h"
#include "imgui_osk.h"
#include "amiberry_rp9.h"
#include "irenderer.h"
#include "statusline.h"
#include "zfile.h"
#include "target.h"
#include "custom.h"
#include "xwin.h"
#include "drawing.h"
#ifdef WITH_CHD
#include "archivers/chd/chd.h"
#include "archivers/chd/cdrom.h"
#endif

struct AmigaMonitor;
extern struct AmigaMonitor AMonitors[];
extern int gfx_GetWidth(const struct AmigaMonitor* mon);
extern int gfx_GetHeight(const struct AmigaMonitor* mon);
extern int joystick_mousemap_mouse_device(int device_index);

cothread_t main_fiber;
cothread_t core_fiber;

retro_video_refresh_t video_cb;
retro_audio_sample_t audio_cb;
retro_audio_sample_batch_t audio_batch_cb;
retro_environment_t environ_cb;
retro_input_poll_t input_poll_cb;
retro_input_state_t input_state_cb;
retro_log_printf_t log_cb;
unsigned libretro_audio_frames_this_run;

static char game_path[1024];
static bool core_started = false;
static bool core_shutdown_complete = false;
// Statefile accepted by retro_unserialize() but not yet applied by the core.
// The emulator restores it when the core next resumes, through the regular
// restore_state() + hard reset path; until then retro_serialize() reports it.
static std::vector<uint8_t> pending_state;
static bool pending_state_queued = false;
static bool input_log_enabled = true;
static uint8_t key_state[RETROK_LAST + 1];
static constexpr size_t kJoypadMax = RETRO_DEVICE_ID_JOYPAD_R3 + 1;
static int16_t last_joypad[2][kJoypadMax];
static int16_t last_analog[2][4];
static int16_t last_trigger[2][2];
static int16_t last_mouse_buttons[2][3];
enum class LibretroInputOwner : uint8_t {
	neutral,
	gameplay,
	osk
};
static LibretroInputOwner joypad_owner[2][kJoypadMax];
static LibretroInputOwner analog_owner[2][SDL_CONTROLLER_AXIS_MAX];
static int16_t last_mouse_x[2];
static int16_t last_mouse_y[2];
static unsigned frontend_port_device[2] = { RETRO_DEVICE_MOUSE, RETRO_DEVICE_JOYPAD };
static unsigned libretro_port_device[2] = { RETRO_DEVICE_MOUSE, RETRO_DEVICE_JOYPAD };
static int libretro_joyport_order[2] = { 0, 1 };
static bool libretro_options_dirty = true;
static bool libretro_input_ports_applied = false;
static bool config_cd32_port[2];
static bool last_swap_ports = false;
static int last_deadzone = -1;
static int last_sensitivity = -1;
static bool last_input_log_file = false;
static FILE* input_log_file = nullptr;
static bool fastforward_forced = false;
static bool minimum_audio_latency_requested = false;
static bool libretro_analog_enabled = true;
static bool last_analog_enabled = true;
static int last_vsync_setting = -1;
static float last_refresh_rate = -1.0f;
static bool input_bitmask_supported = false;
static bool memory_map_set = false;
static bool ff_override_supported = false;
static bool ff_override_active = false;
static int last_geometry_width = -1;
static int last_geometry_height = -1;
static float last_geometry_aspect = -1.0f;
static uint64_t libretro_crop_frame = 0;
static uint64_t libretro_cached_crop_frame = 0;
static bool libretro_cached_crop_valid = false;
static libretro_crop libretro_cached_crop = {};
static AutoCropState libretro_crop_state;
static int libretro_crop_last_hres = 0;
static int libretro_crop_last_vres = 0;
static bool libretro_crop_last_is_ntsc = false;
static bool libretro_crop_was_enabled = false;
static bool libretro_crop_used_renderer = false;
bool pixel_format_xrgb8888 = false;

static retro_set_led_state_t led_state_cb = nullptr;
static struct retro_perf_callback perf_cb = {};

// CD32 Pad device subclass for retro_set_controller_port_device
#define RETRO_DEVICE_AMIGA_CD32PAD  RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 1)
#define RETRO_DEVICE_AMIGA_JOYSTICK RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 2)

enum RetroLedIndex {
	RETRO_LED_POWER = 0,
	RETRO_LED_DRIVES,
	RETRO_LED_HDCDMD,
	RETRO_LED_DRIVE0,
	RETRO_LED_DRIVE1,
	RETRO_LED_DRIVE2,
	RETRO_LED_DRIVE3,
	RETRO_LED_HD,
	RETRO_LED_CDMD,
	RETRO_LED_NUM
};
static unsigned retro_led_state[RETRO_LED_NUM] = { 0 };

#ifdef WITH_MIDI
struct retro_midi_interface *midi_iface_ptr = nullptr;
#endif

static constexpr int DEFAULT_GFX_WIDTH = 640;
static constexpr int DEFAULT_GFX_HEIGHT = 480;
static constexpr int MAX_GFX_WIDTH = 1920;
static constexpr int MAX_GFX_HEIGHT = 1280;
static constexpr size_t CORE_FIBER_STACK_SIZE = 65536 * sizeof(void*);

static void input_log_file_write(const char* fmt, ...);

static std::string system_dir;
static std::string save_dir;
static std::string content_dir;
static std::string content_temp_path;
static std::string content_temp_directory;
static std::string cached_model;
static std::string cached_kickstart_override;
static std::string cached_cpu_model;
static std::string cached_chipset;
static std::string cached_chipset_aga;
static std::string cached_audio_rate;
static std::string cached_audio_interpol;
static std::string cached_sound_filter;
static std::string cached_stereo_sep;
static std::string cached_floppy_speed;
static std::string cached_video_standard;
static int cached_audio_rate_value = 44100;
static const char* get_option_value(const char* key);

static struct retro_vfs_interface vfs_iface = {};
static bool vfs_available = false;

extern "C" const struct retro_vfs_interface* libretro_get_vfs_interface(void)
{
	return vfs_available ? &vfs_iface : nullptr;
}

extern "C" bool libretro_is_vfs_available(void)
{
	return vfs_available;
}

extern "C" const char* libretro_get_system_dir(void)
{
	return system_dir.c_str();
}

static FILE* libretro_debug_file = nullptr;
static std::string libretro_debug_path;

static std::string get_log_directory()
{
	if (!save_dir.empty()) return save_dir;
	if (!system_dir.empty()) return system_dir;
	const char* tmp = getenv("TMPDIR");
	if (!tmp) tmp = getenv("TMP");
	if (!tmp) tmp = getenv("TEMP");
	if (tmp) return tmp;
	return ".";
}

static void libretro_debug_open()
{
	// Opt-in only — libretro cores must not write files by default.
	const char* env = getenv("AMIBERRY_LIBRETRO_DEBUG");
	if (!env || strcmp(env, "1") != 0)
		return;
	const std::string dir = get_log_directory();
	const std::string path = dir.empty() ? std::string("amiberry_libretro_debug.log")
		: dir + "/amiberry_libretro_debug.log";
	if (libretro_debug_file) {
		if (path == libretro_debug_path || save_dir.empty())
			return;
		fclose(libretro_debug_file);
		libretro_debug_file = nullptr;
		libretro_debug_path.clear();
	}
	libretro_debug_file = fopen(path.c_str(), "a");
	if (libretro_debug_file) {
		libretro_debug_path = path;
		setvbuf(libretro_debug_file, nullptr, _IOLBF, 0);
	}
}

static void libretro_debug_close()
{
	if (!libretro_debug_file)
		return;
	fclose(libretro_debug_file);
	libretro_debug_file = nullptr;
	libretro_debug_path.clear();
}

static void libretro_debug_log(const char* fmt, ...)
{
	if (!libretro_debug_file)
		return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(libretro_debug_file, fmt, ap);
	va_end(ap);
}

static void set_env_path(const char* name, const std::string& value)
{
	if (!name || !*name || value.empty())
		return;
#ifdef _WIN32
	_putenv_s(name, value.c_str());
#else
	setenv(name, value.c_str(), 1);
#endif
}

// Re-query system_dir / save_dir from the frontend and (re)export AMIBERRY_HOME_DIR
// so amiberry's get_home_directory() resolves paths inside the frontend-provided
// directory instead of falling back to $HOME/Amiberry. Some frontends only populate
// these directories AFTER retro_set_environment(), so we call this from multiple
// lifecycle points (retro_set_environment, retro_init, retro_load_game, core_entry)
// to guarantee AMIBERRY_HOME_DIR is set before amiberry_main() runs.
//
// Thread safety: this function calls setenv()/_putenv_s(), neither of which is
// thread-safe on glibc when other threads call getenv/setenv concurrently. All
// current call sites run on the libretro frontend thread before amiberry_main()
// spins up its worker threads (audio, JIT, akiko, etc.), so there is no race in
// the current codebase. If a future change moves any call site to a context where
// emulation threads are already running, that change must add synchronization.
//
// Returns true if AMIBERRY_HOME_DIR is set after this call.
static bool sync_amiberry_home_dir_from_frontend()
{
	// Refresh system_dir / save_dir from the frontend on every call, regardless
	// of whether AMIBERRY_HOME_DIR is already set. These are consumed by other
	// libretro paths (BIOS discovery, kickstart lookup, save data layout) and
	// must reflect the frontend's current values — they must not be skipped just
	// because the env var was inherited from a prior session or a parent shell.
	if (environ_cb) {
		const char* dir = nullptr;
		if (environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &dir) && dir && dir[0] != '\0')
			system_dir = dir;
		if (environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir && dir[0] != '\0')
			save_dir = dir;
		if (save_dir.empty())
			save_dir = system_dir;
	}

	set_env_path("AMIBERRY_LIBRETRO_SYSTEM_DIR", system_dir);
	set_env_path("AMIBERRY_LIBRETRO_SAVE_DIR", save_dir);
	set_env_path("AMIBERRY_LIBRETRO_CONTENT_DIR", content_dir);

	// Don't overwrite a value the user (or a parent process) has already exported.
	// amiberry consumes the env var once at startup, so re-exporting after that
	// has no effect anyway, and respecting the inherited value lets advanced
	// users/CIs pin a custom layout without code changes.
	const char* existing = getenv("AMIBERRY_HOME_DIR");
	if (existing && existing[0] != '\0')
		return true;

	// Prefer save_dir (always writable per libretro spec); fall back to system_dir.
	const std::string& target = !save_dir.empty() ? save_dir : system_dir;
	if (target.empty())
		return false;

#ifdef _WIN32
	_putenv_s("AMIBERRY_HOME_DIR", target.c_str());
#else
	setenv("AMIBERRY_HOME_DIR", target.c_str(), 1);
#endif
	return true;
}

struct DiskImage {
	std::string path;
	std::string label;
};

static std::vector<DiskImage> disk_images;
static std::mutex disk_mutex;
static unsigned disk_index = 0;
static bool disk_ejected = false;
static int initial_disk_index = -1;
static std::string initial_disk_path;
static unsigned last_disk_index = 0;
static bool last_disk_ejected = false;
static std::string disk_command;
static bool content_is_cd = false;

struct CheatOp {
	uaecptr addr;
	uae_u32 value;
	uae_u8 size;
};

struct CheatEntry {
	bool enabled = false;
	std::vector<CheatOp> ops;
};

static std::vector<CheatEntry> cheat_entries;

static const char *skip_cheat_separators(const char *p)
{
	while (*p && (isspace((unsigned char)*p) || *p == ':' || *p == '=' || *p == ',' || *p == '|' || *p == '\t'))
		p++;
	return p;
}

static bool parse_hex_token(const char *&p, uae_u32 &out)
{
	p = skip_cheat_separators(p);
	if (*p == '$')
		p++;
	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
		p += 2;

	uae_u32 value = 0;
	int digits = 0;
	while (*p && isxdigit((unsigned char)*p)) {
		char c = *p;
		uae_u32 v = 0;
		if (c >= '0' && c <= '9')
			v = static_cast<uae_u32>(c - '0');
		else if (c >= 'a' && c <= 'f')
			v = static_cast<uae_u32>(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v = static_cast<uae_u32>(c - 'A' + 10);
		value = (value << 4) | v;
		p++;
		digits++;
	}
	if (digits == 0)
		return false;

	out = value;
	return true;
}

static bool parse_size_token(const char *&p, uae_u8 &out_size)
{
	const char *orig = p;
	p = skip_cheat_separators(p);
	if (!*p || *p == '+' || *p == ';')
		return false;

	char *end = nullptr;
	unsigned long sz = strtoul(p, &end, 0);
	if (end == p) {
		p = orig;
		return false;
	}
	p = end;
	if (sz == 8 || sz == 16 || sz == 32)
		sz /= 8;
	if (sz != 1 && sz != 2 && sz != 4)
		return false;
	out_size = static_cast<uae_u8>(sz);
	return true;
}

static bool parse_cheat_code(const char *code, std::vector<CheatOp> &ops)
{
	if (!code)
		return false;

	const char *p = code;
	while (*p) {
		p = skip_cheat_separators(p);
		if (!*p)
			break;
		if (*p == '+' || *p == ';') {
			p++;
			continue;
		}

		uae_u32 addr = 0;
		uae_u32 value = 0;
		if (!parse_hex_token(p, addr))
			return false;
		if (!parse_hex_token(p, value))
			return false;

		uae_u8 size = 0;
		const char *size_start = p;
		if (!parse_size_token(p, size))
			p = size_start;

		if (size == 0) {
			if (value <= 0xFF)
				size = 1;
			else if (value <= 0xFFFF)
				size = 2;
			else
				size = 4;
		}

		ops.push_back({ static_cast<uaecptr>(addr), value, size });

		p = skip_cheat_separators(p);
		if (*p == '+' || *p == ';')
			p++;
	}
	return !ops.empty();
}

static void apply_cheats()
{
	if (cheat_entries.empty())
		return;

	for (const auto &cheat : cheat_entries) {
		if (!cheat.enabled)
			continue;
		for (const auto &op : cheat.ops) {
			if (!valid_address(op.addr, op.size))
				continue;
			switch (op.size) {
				case 1:
					put_byte_compatible(op.addr, op.value);
					break;
				case 2:
					put_word_compatible(op.addr, op.value);
					break;
				case 4:
					put_long_compatible(op.addr, op.value);
					break;
				default:
					break;
			}
		}
	}
}

static void update_memory_map()
{
	if (!environ_cb || memory_map_set)
		return;

	struct retro_memory_descriptor memdesc[20];
	unsigned count = 0;

	auto add_mem = [&](uint64_t flags, uae_u8* base, uae_u32 start, uae_u32 size, const char* name) {
		if (!base || !size || count >= sizeof(memdesc) / sizeof(memdesc[0]))
			return;
		memdesc[count++] = { flags, base, 0, start, 0, 0, size, name };
	};

	add_mem(RETRO_MEMDESC_SYSTEM_RAM, chipmem_bank.baseaddr, chipmem_bank.start, chipmem_bank.allocated_size, "CHIP");
	add_mem(RETRO_MEMDESC_SYSTEM_RAM, bogomem_bank.baseaddr, bogomem_bank.start, bogomem_bank.allocated_size, "SLOW");
	for (int i = 0; i < MAX_RAM_BOARDS; ++i) {
		add_mem(RETRO_MEMDESC_SYSTEM_RAM, fastmem_bank[i].baseaddr, fastmem_bank[i].start,
			fastmem_bank[i].allocated_size, "FAST");
	}
	for (int i = 0; i < MAX_RAM_BOARDS; ++i) {
		add_mem(RETRO_MEMDESC_SYSTEM_RAM, z3fastmem_bank[i].baseaddr, z3fastmem_bank[i].start,
			z3fastmem_bank[i].allocated_size, "Z3FAST");
	}
	add_mem(RETRO_MEMDESC_SYSTEM_RAM, z3chipmem_bank.baseaddr, z3chipmem_bank.start,
		z3chipmem_bank.allocated_size, "Z3CHIP");
	add_mem(RETRO_MEMDESC_CONST, kickmem_bank.baseaddr, kickmem_bank.start, kickmem_bank.allocated_size, "KICK");
	add_mem(RETRO_MEMDESC_CONST, extendedkickmem_bank.baseaddr, extendedkickmem_bank.start,
		extendedkickmem_bank.allocated_size, "EXTROM");
	add_mem(RETRO_MEMDESC_CONST, extendedkickmem2a_bank.baseaddr, extendedkickmem2a_bank.start,
		extendedkickmem2a_bank.allocated_size, "EXTROM2A");
	add_mem(RETRO_MEMDESC_CONST, extendedkickmem2b_bank.baseaddr, extendedkickmem2b_bank.start,
		extendedkickmem2b_bank.allocated_size, "EXTROM2B");

	if (count == 0)
		return;

	const struct retro_memory_map mmap = { memdesc, count };
	environ_cb(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, (void*)&mmap);
	memory_map_set = true;
}

static bool core_is_running()
{
	return core_started && !core_shutdown_complete;
}

static void update_led_interface()
{
	if (!led_state_cb)
		return;

	unsigned led_state[RETRO_LED_NUM] = { 0 };
	led_state[RETRO_LED_POWER] = gui_data.powerled ? 1 : 0;

	for (int i = 0; i < 4; i++) {
		if (gui_data.drives[i].df[0]) {
			if (!led_state[RETRO_LED_DRIVES])
				led_state[RETRO_LED_DRIVES] = gui_data.drives[i].drive_motor ? 1 : 0;
			switch (i) {
				case 0: led_state[RETRO_LED_DRIVE0] = gui_data.drives[i].drive_motor ? 1 : 0; break;
				case 1: led_state[RETRO_LED_DRIVE1] = gui_data.drives[i].drive_motor ? 1 : 0; break;
				case 2: led_state[RETRO_LED_DRIVE2] = gui_data.drives[i].drive_motor ? 1 : 0; break;
				case 3: led_state[RETRO_LED_DRIVE3] = gui_data.drives[i].drive_motor ? 1 : 0; break;
				default: break;
			}
		}
	}

	if (gui_data.hd >= 0) {
		led_state[RETRO_LED_HD] = gui_data.hd ? 1 : 0;
		if (!led_state[RETRO_LED_HDCDMD])
			led_state[RETRO_LED_HDCDMD] = led_state[RETRO_LED_HD];
	}
	if (gui_data.cd >= 0) {
		led_state[RETRO_LED_CDMD] = (gui_data.cd & (LED_CD_ACTIVE | LED_CD_AUDIO)) ? 1 : 0;
		if (!led_state[RETRO_LED_HDCDMD])
			led_state[RETRO_LED_HDCDMD] = led_state[RETRO_LED_CDMD];
	}
	if (gui_data.md >= 0) {
		led_state[RETRO_LED_CDMD] = gui_data.md ? 1 : 0;
		if (!led_state[RETRO_LED_HDCDMD])
			led_state[RETRO_LED_HDCDMD] = led_state[RETRO_LED_CDMD];
	}

	for (unsigned i = 0; i < RETRO_LED_NUM; i++) {
		if (retro_led_state[i] != led_state[i]) {
			retro_led_state[i] = led_state[i];
			led_state_cb(i, led_state[i]);
		}
	}
}

static void set_fastforward_override(bool enabled)
{
	if (!ff_override_supported || !environ_cb)
		return;
	if (ff_override_active == enabled)
		return;

	struct retro_fastforwarding_override ff = {};
	ff.ratio = 0.0f;
	ff.fastforward = enabled;
	ff.notification = enabled;
	ff.inhibit_toggle = false;
	environ_cb(RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE, &ff);
	ff_override_active = enabled;
}

static void update_geometry()
{
	if (!environ_cb)
		return;

	int width = gfx_GetWidth(&AMonitors[0]);
	int height = gfx_GetHeight(&AMonitors[0]);
	float aspect = 4.0f / 3.0f;

	libretro_crop crop = libretro_compute_crop();
	if (crop.active) {
		width = crop.w;
		height = crop.h;
		if (crop.aspect > 0.0f)
			aspect = crop.aspect;
	}

	if (width <= 0 || height <= 0)
		return;

	// RTG screens have square pixels and are never cropped.
	if (!crop.active && adisplays[0].picasso_on)
		aspect = static_cast<float>(width) / static_cast<float>(height);

	if (width == last_geometry_width && height == last_geometry_height
		&& aspect == last_geometry_aspect)
		return;

	struct retro_game_geometry geom;
	geom.base_width = width;
	geom.base_height = height;
	geom.max_width = std::max(width, MAX_GFX_WIDTH);
	geom.max_height = std::max(height, MAX_GFX_HEIGHT);
	geom.aspect_ratio = aspect;
	environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geom);
	last_geometry_width = width;
	last_geometry_height = height;
	last_geometry_aspect = aspect;
}

static void log_input_button(unsigned port, const char* name, int state)
{
	if (log_cb && input_log_enabled)
		log_cb(RETRO_LOG_INFO, "input p%u %s %s\n", port + 1, name, state ? "down" : "up");
	input_log_file_write("input p%u %s %s\n", port + 1, name, state ? "down" : "up");
}

static void log_input_axis(unsigned port, const char* name, int16_t value, int16_t* last)
{
	if (!log_cb || !input_log_enabled) {
		*last = value;
		if (value != 0)
			input_log_file_write("input p%u %s %d\n", port + 1, name, value);
		return;
	}
	if ((value == 0 && *last != 0) || (value != 0 && *last == 0)) {
		log_cb(RETRO_LOG_INFO, "input p%u %s %d\n", port + 1, name, value);
		input_log_file_write("input p%u %s %d\n", port + 1, name, value);
	}
	*last = value;
}

static void log_mouse_button(unsigned button, int state)
{
	if (log_cb && input_log_enabled)
		log_cb(RETRO_LOG_INFO, "input mouse button%u %s\n", button, state ? "down" : "up");
	input_log_file_write("input mouse button%u %s\n", button, state ? "down" : "up");
}

static void log_mouse_motion(int16_t dx, int16_t dy)
{
	if (!log_cb || !input_log_enabled)
	{
		if (dx != 0 || dy != 0)
			input_log_file_write("input mouse motion dx=%d dy=%d\n", dx, dy);
		return;
	}
	if ((dx != 0 || dy != 0) && (last_mouse_x[0] == 0 && last_mouse_y[0] == 0)) {
		log_cb(RETRO_LOG_INFO, "input mouse motion dx=%d dy=%d\n", dx, dy);
		input_log_file_write("input mouse motion dx=%d dy=%d\n", dx, dy);
	}
}

// NOTE: This v1 options array is a fallback for old frontends that don't support v2.
// When modifying options, keep this in sync with option_defs[] below.
static const struct retro_variable variables[] = {
	{ "amiberry_model", "Amiga Model; A500|A500OG|A500+|A600|A1200OG|A1200|A4030|A4040|CD32|CD32FR|CDTV" },
	{ "amiberry_kickstart", "Kickstart ROM; auto|kick.rom|kick13.rom|kick20.rom|kick31.rom|kick205.rom|kick40068.A1200|kick40068.A4000|cd32.rom|cdtv.rom" },
	{ "amiberry_cpu_model", "CPU Model; auto|68000|68010|68020|68030" },
	{ "amiberry_chipset", "Chipset; auto|ocs|ecs" },
	{ "amiberry_chipset_aga", "Chipset (AGA Models); auto|ocs|ecs|aga" },
	{ "amiberry_audio_rate", "Audio Rate (Hz); auto|44100|48000" },
	{ "amiberry_audio_interpolation", "Audio Interpolation; auto|none|anti|sinc" },
	{ "amiberry_sound_filter", "Sound Filter; off|emulated|on" },
	{ "amiberry_stereo_separation", "Stereo Separation; 0|1|2|3|4|5|6|7|8|9|10" },
	{ "amiberry_floppy_speed", "Floppy Speed; 0|100|200|400|800" },
	{ "amiberry_video_standard", "Video Standard; auto|pal|ntsc" },
	{ "amiberry_statusline", "On-Screen Status Line; disabled|enabled" },
	{ "amiberry_statusline_size", "On-Screen Status Line Size; 1x|2x|3x|4x" },
	{ "amiberry_on_screen_keyboard", "On-Screen Keyboard; disabled|enabled" },
	{ "amiberry_port0_device", "Port 1 Device; mouse|joystick" },
	{ "amiberry_port1_device", "Port 2 Device; joystick|mouse" },
	{ "amiberry_swap_ports", "Swap Ports; disabled|enabled" },
	{ "amiberry_joyport_order", "Joyport Order; auto|21|12" },
	{ "amiberry_joy_deadzone", "Joystick Deadzone (%); 33|25|20|15|10|5|0|40|50" },
	{ "amiberry_analog_sensitivity", "Analog Sensitivity; 18|15|20|25|30|10" },
	{ "amiberry_analog", "Analog Input; enabled|disabled" },
	{ "amiberry_internal_vsync", "Internal VSync; disabled|standard|standard_50" },
	{ "amiberry_crop_overscan", "Crop Overscan; disabled|enabled|small|medium|large|extra" },
	{ "amiberry_joy_as_mouse", "Joystick As Mouse; disabled|port1|port2|both" },
	{ "amiberry_input_log", "Input Log File; disabled|enabled" },
#ifdef WITH_MIDI
	{ "amiberry_midi_output", "MIDI Output; disabled|libretro"
#ifdef WITH_MIDIEMU
		"|munt_mt32|munt_cm32l"
#endif
		},
#endif
	{ NULL, NULL }
};

static struct retro_core_option_v2_category option_cats[] = {
	{ "system", "System", "System and ROM settings." },
	{ "input", "Input", "Controller and mouse settings." },
	{ "video", "Video", "Video and sync settings." },
	{ "audio", "Audio", "Audio settings." },
	{ NULL, NULL, NULL }
};

static struct retro_core_option_v2_definition option_defs[] = {
	{
		"amiberry_model",
		"System Model",
		"Model",
		"Select the Amiga model and configuration preset. Models with expanded RAM allow more demanding software to run. Core restart required.",
		NULL,
		"system",
		{
			{ "A500", "A500 (512K Chip + 512K Slow, OCS, KS 1.3)" },
			{ "A500OG", "A500 Original (512K Chip, OCS, KS 1.2)" },
			{ "A500+", "A500+ (1MB Chip, ECS)" },
			{ "A600", "A600 (2MB Chip + 8MB Fast, ECS)" },
			{ "A1200OG", "A1200 Original (2MB Chip, AGA)" },
			{ "A1200", "A1200 (2MB Chip + 8MB Fast, AGA)" },
			{ "A4030", "A4000/030 (2MB Chip + 8MB, AGA)" },
			{ "A4040", "A4000/040 (2MB Chip + 8MB, AGA)" },
			{ "CD32", "CD32 (2MB Chip, AGA)" },
			{ "CD32FR", "CD32 (2MB Chip + 8MB Fast, AGA)" },
			{ "CDTV", "CDTV (1MB Chip, ECS)" },
			{ NULL, NULL }
		},
		"A500"
	},
	{
		"amiberry_kickstart",
		"Kickstart ROM",
		"Kickstart ROM",
		"Override the Kickstart ROM file. Uses system directory unless an absolute path is provided. Core restart required.",
		NULL,
		"system",
		{
			{ "auto", "Automatic" },
			{ "kick.rom", "kick.rom" },
			{ "kick13.rom", "kick13.rom" },
			{ "kick20.rom", "kick20.rom" },
			{ "kick31.rom", "kick31.rom" },
			{ "kick205.rom", "kick205.rom" },
			{ "kick40068.A1200", "kick40068.A1200" },
			{ "kick40068.A4000", "kick40068.A4000" },
			{ "cd32.rom", "cd32.rom" },
			{ "cdtv.rom", "cdtv.rom" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_cpu_model",
		"CPU Model",
		"CPU Model",
		"Override the CPU model. Uses model defaults when set to Auto. Core restart required.",
		NULL,
		"system",
		{
			{ "auto", "Auto" },
			{ "68000", "68000" },
			{ "68010", "68010" },
			{ "68020", "68020" },
			{ "68030", "68030" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_chipset",
		"Chipset",
		"Chipset",
		"Override the chipset. Uses model defaults when set to Auto. Core restart required.",
		NULL,
		"system",
		{
			{ "auto", "Auto" },
			{ "ocs", "OCS" },
			{ "ecs", "ECS" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_chipset_aga",
		"Chipset (AGA Models)",
		"Chipset (AGA)",
		"Override the chipset on AGA-capable models. Uses model defaults when set to Auto. Core restart required.",
		NULL,
		"system",
		{
			{ "auto", "Auto" },
			{ "ocs", "OCS" },
			{ "ecs", "ECS" },
			{ "aga", "AGA" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_port0_device",
		"Port 1 Device",
		"Port 1 Device",
		"Select the input device for Amiga port 1.",
		NULL,
		"input",
		{
			{ "mouse", "Mouse" },
			{ "joystick", "Joystick" },
			{ NULL, NULL }
		},
		"mouse"
	},
	{
		"amiberry_port1_device",
		"Port 2 Device",
		"Port 2 Device",
		"Select the input device for Amiga port 2.",
		NULL,
		"input",
		{
			{ "joystick", "Joystick" },
			{ "mouse", "Mouse" },
			{ NULL, NULL }
		},
		"joystick"
	},
	{
		"amiberry_swap_ports",
		"Swap Ports",
		"Swap Ports",
		"Swap input devices between port 1 and port 2.",
		NULL,
		"input",
		{
			{ "disabled", NULL },
			{ "enabled", NULL },
			{ NULL, NULL }
		},
		"disabled"
	},
	{
		"amiberry_joyport_order",
		"Joyport Order",
		"Joyport Order",
		"Order for mapping controller ports to Amiga ports.",
		NULL,
		"input",
		{
			{ "auto", "Automatic" },
			{ "21", "2-1" },
			{ "12", "1-2" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_joy_deadzone",
		"Joystick Deadzone",
		"Deadzone",
		"Analog deadzone percentage.",
		NULL,
		"input",
		{
			{ "33", "33%" },
			{ "25", "25%" },
			{ "20", "20%" },
			{ "15", "15%" },
			{ "10", "10%" },
			{ "5", "5%" },
			{ "0", "0%" },
			{ "40", "40%" },
			{ "50", "50%" },
			{ NULL, NULL }
		},
		"33"
	},
	{
		"amiberry_analog_sensitivity",
		"Analog Sensitivity",
		"Sensitivity",
		"Adjust analog sensitivity.",
		NULL,
		"input",
		{
			{ "18", "18" },
			{ "15", "15" },
			{ "20", "20" },
			{ "25", "25" },
			{ "30", "30" },
			{ "10", "10" },
			{ NULL, NULL }
		},
		"18"
	},
	{
		"amiberry_analog",
		"Analog Input",
		"Analog Input",
		"Enable analog input mapping.",
		NULL,
		"input",
		{
			{ "enabled", NULL },
			{ "disabled", NULL },
			{ NULL, NULL }
		},
		"enabled"
	},
	{
		"amiberry_internal_vsync",
		"Internal VSync",
		"Internal VSync",
		"Let the frontend pace frames instead of the core's own timer. Use it when the frontend syncs to a display running at the Amiga's refresh rate (50 Hz PAL, 60 Hz NTSC).",
		NULL,
		"video",
		{
			{ "disabled", NULL },
			{ "standard", "Standard" },
			{ "standard_50", "Standard (50Hz)" },
			{ NULL, NULL }
		},
		"disabled"
	},
	{
		"amiberry_audio_rate",
		"Audio Rate (Hz)",
		"Audio Rate",
		"Override audio sample rate. Uses defaults when set to Auto. Core restart required.",
		NULL,
		"audio",
		{
			{ "auto", "Auto" },
			{ "44100", "44100" },
			{ "48000", "48000" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_audio_interpolation",
		"Audio Interpolation",
		"Interpolation",
		"Override audio interpolation. Uses defaults when set to Auto. Core restart required.",
		NULL,
		"audio",
		{
			{ "auto", "Auto" },
			{ "none", "Off" },
			{ "anti", "Anti-alias" },
			{ "sinc", "Sinc" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_sound_filter",
		"Sound Filter",
		"Sound Filter",
		"Amiga audio low-pass filter. 'Emulated' mimics the original A500 hardware filter.",
		NULL,
		"audio",
		{
			{ "off", "Off" },
			{ "emulated", "Emulated (A500)" },
			{ "on", "Always On" },
			{ NULL, NULL }
		},
		"off"
	},
	{
		"amiberry_stereo_separation",
		"Stereo Separation",
		"Stereo Separation",
		"Set stereo separation from mono to full stereo. 7 matches default Amiga hard-panned output.",
		NULL,
		"audio",
		{
			{ "0", "0 (Mono)" },
			{ "1", "1" },
			{ "2", "2" },
			{ "3", "3" },
			{ "4", "4" },
			{ "5", "5" },
			{ "6", "6" },
			{ "7", "7 (Amiga Default)" },
			{ "8", "8" },
			{ "9", "9" },
			{ "10", "10 (Full Stereo)" },
			{ NULL, NULL }
		},
		"7"
	},
	{
		"amiberry_floppy_speed",
		"Floppy Speed",
		"Floppy Speed",
		"Set floppy drive speed multiplier. 0 enables turbo loading.",
		NULL,
		"system",
		{
			{ "0", "Turbo" },
			{ "100", "1x (Normal)" },
			{ "200", "2x" },
			{ "400", "4x" },
			{ "800", "8x" },
			{ NULL, NULL }
		},
		"100"
	},
	{
		"amiberry_video_standard",
		"Video Standard",
		"Video Standard",
		"Select PAL or NTSC timing mode. Auto uses the model default. Core restart required.",
		NULL,
		"video",
		{
			{ "auto", "Auto" },
			{ "pal", "PAL (50Hz)" },
			{ "ntsc", "NTSC (60Hz)" },
			{ NULL, NULL }
		},
		"auto"
	},
	{
		"amiberry_crop_overscan",
		"Crop Overscan",
		"Crop Overscan",
		"Trim the Amiga overscan borders. Automatic uses content-aware detection of the drawn region; fixed presets use increasingly tighter centered crops for games with unstable display changes. No effect in RTG/Workbench (Picasso96) modes.",
		NULL,
		"video",
		{
			{ "disabled", "Disabled" },
			{ "enabled", "Automatic" },
			{ "small", "Fixed 320x256" },
			{ "medium", "Fixed 320x240" },
			{ "large", "Fixed 320x200" },
			{ "extra", "Fixed 320x180" },
			{ NULL, NULL }
		},
		"disabled"
	},
	{
		"amiberry_statusline",
		"On-Screen Status Line",
		"Status Line",
		"Show an on-screen status line at the bottom with power/floppy/HD/CD activity LEDs and disk insert/eject messages, like the standalone Amiberry.",
		NULL,
		"video",
		{
			{ "disabled", "Disabled" },
			{ "enabled", "Enabled" },
			{ NULL, NULL }
		},
		"disabled"
	},
	{
		"amiberry_statusline_size",
		"On-Screen Status Line Size",
		"Status Line Size",
		"Scale factor for the on-screen status line. Use a larger value for high-resolution output.",
		NULL,
		"video",
		{
			{ "1x", "1x" },
			{ "2x", "2x" },
			{ "3x", "3x" },
			{ "4x", "4x" },
			{ NULL, NULL }
		},
		"1x"
	},
	{
		"amiberry_on_screen_keyboard",
		"On-Screen Keyboard",
		"On-Screen Keyboard",
		"Show an on-screen Amiga keyboard (bottom of the screen) for typing. Toggle it with a bound gamepad button; D-pad or stick moves the focus and another button presses the key.",
		NULL,
		"video",
		{
			{ "disabled", "Disabled" },
			{ "enabled", "Enabled" },
			{ NULL, NULL }
		},
		"disabled"
	},
#ifdef WITH_MIDI
	{
		"amiberry_midi_output",
		"MIDI Output",
		"MIDI Output",
		"Select MIDI output device. 'Frontend MIDI' routes through RetroArch's MIDI driver (configure in Settings > Audio > MIDI)."
#ifdef WITH_MIDIEMU
		" Munt options provide built-in MT-32/CM-32L synthesis (requires ROM files in system/mt32-roms/)."
#endif
		,
		NULL,
		"audio",
		{
			{ "disabled", "Disabled" },
			{ "libretro", "Frontend MIDI" },
#ifdef WITH_MIDIEMU
			{ "munt_mt32", "Munt MT-32" },
			{ "munt_cm32l", "Munt CM-32L" },
#endif
			{ NULL, NULL }
		},
		"disabled"
	},
#endif
	{
		"amiberry_joy_as_mouse",
		"Joystick As Mouse",
		"Joystick As Mouse",
		"Left analog stick of the selected Amiga port's controller moves the Amiga mouse in port 1; L/R shoulder buttons act as the left/right mouse buttons. Requires Analog Input and a mouse in port 1.",
		NULL,
		"input",
		{
			{ "disabled", NULL },
			{ "port1", "Port 1" },
			{ "port2", "Port 2" },
			{ "both", "Both" },
			{ NULL, NULL }
		},
		"disabled"
	},
	{
		"amiberry_input_log",
		"Input Log File",
		"Input Log File",
		"Write input events to a log file in the save directory.",
		NULL,
		"input",
		{
			{ "disabled", NULL },
			{ "enabled", NULL },
			{ NULL, NULL }
		},
		"disabled"
	},
	{ NULL, NULL, NULL, NULL, NULL, NULL, { { NULL, NULL } }, NULL }
};

static void set_core_options()
{
	unsigned version = 0;
	if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version) && version >= 2) {
		static struct retro_core_options_v2 options_v2 = {
			option_cats,
			option_defs
		};
		if (environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options_v2))
			return;
	}

	if (environ_cb)
		environ_cb(RETRO_ENVIRONMENT_SET_VARIABLES, (void*)variables);
}

static bool is_aga_model_name(const char* model)
{
	if (!model) return false;
	return strncmp(model, "A1200", 5) == 0
		|| strncmp(model, "A40", 3) == 0
		|| strncmp(model, "CD32", 4) == 0;
}

static bool update_core_option_visibility(void)
{
	if (!environ_cb)
		return false;
	const char* model = get_option_value("amiberry_model");
	const bool aga_model = is_aga_model_name(model);

	struct retro_core_option_display disp;
	disp.key = "amiberry_chipset";
	disp.visible = !aga_model;
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &disp);

	disp.key = "amiberry_chipset_aga";
	disp.visible = aga_model;
	environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &disp);

	return true;
}

static bool core_options_update_display_callback(void)
{
	return update_core_option_visibility();
}

extern int amiberry_main(int argc, char** argv);

// Arguments a program that links the core in adds to the end of
// amiberry_main()'s command line (amiberry_embed.h).
static std::vector<std::string> embed_extra_args;

void amiberry_libretro_set_extra_args(int argc, const char* const* argv)
{
	embed_extra_args.clear();
	for (int i = 0; i < argc; i++)
		embed_extra_args.emplace_back(argv[i] ? argv[i] : "");
}

static bool path_is_absolute(const std::string& path)
{
	if (path.empty())
		return false;
	if (path[0] == '/' || path[0] == '\\')
		return true;
	if (path.size() > 1 && path[1] == ':')
		return true;
	return false;
}

static std::string path_dirname(const std::string& path)
{
	const auto pos = path.find_last_of("/\\");
	if (pos == std::string::npos)
		return std::string();
	return path.substr(0, pos);
}

static std::string path_basename(const std::string& path)
{
	const auto pos = path.find_last_of("/\\");
	if (pos == std::string::npos)
		return path;
	return path.substr(pos + 1);
}

static std::string path_join(const std::string& dir, const std::string& file)
{
	if (dir.empty())
		return file;
	if (file.empty())
		return dir;
	const char last = dir.back();
	if (last == '/' || last == '\\')
		return dir + file;
	return dir + "/" + file;
}

static bool dir_exists(const std::string& path);

static bool ensure_host_directory(const std::string& path)
{
	if (path.empty())
		return false;
	if (dir_exists(path))
		return true;

#ifdef _WIN32
	const int result = _mkdir(path.c_str());
#else
	const int result = mkdir(path.c_str(), 0755);
#endif
	if (result == 0 || dir_exists(path))
		return true;

	if (log_cb)
		log_cb(RETRO_LOG_WARN, "Failed to create directory %s: %s\n", path.c_str(), strerror(errno));
	return false;
}

static void ensure_whdload_save_dirs(const std::string& save_root)
{
	if (save_root.empty())
		return;

	ensure_host_directory(save_root);
	static const char* subdirectories[] = {
		"Autoboots",
		"Debugs",
		"Kickstarts",
		"Savegames",
	};
	for (const auto* subdirectory : subdirectories)
		ensure_host_directory(path_join(save_root, subdirectory));
}

static std::string to_lower_copy(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
	return value;
}

static std::string path_extension_lower(const std::string& path)
{
	const auto pos = path.find_last_of('.');
	if (pos == std::string::npos)
		return std::string();
	return to_lower_copy(path.substr(pos + 1));
}

static std::string sanitize_filename(const std::string& name)
{
	std::string out = name;
	for (char& ch : out) {
		if (ch == '/' || ch == '\\' || ch == ':')
			ch = '_';
	}
	return out;
}

static bool has_non_ascii(const std::string& value)
{
	for (unsigned char ch : value) {
		if (ch >= 0x80)
			return true;
	}
	return false;
}

static bool vfs_write_file(const char* path, const void* data, size_t size)
{
	if (!path || !*path || !data || size == 0)
		return false;

	if (vfs_available && vfs_iface.open && vfs_iface.write && vfs_iface.close) {
		struct retro_vfs_file_handle* fp = vfs_iface.open(path, RETRO_VFS_FILE_ACCESS_WRITE, RETRO_VFS_FILE_ACCESS_HINT_NONE);
		if (!fp)
			return false;
		const int64_t written = vfs_iface.write(fp, data, size);
		vfs_iface.close(fp);
		return written == static_cast<int64_t>(size);
	}

	FILE* f = fopen(path, "wb");
	if (!f)
		return false;
	const size_t written = fwrite(data, 1, size, f);
	fclose(f);
	return written == size;
}

// sysdeps remaps mkdir/rmdir for Amiga host calls, but it also rewrites VFS member names.
// Host content staging below needs the real directory operations.
#ifdef mkdir
#undef mkdir
#endif
#ifdef rmdir
#undef rmdir
#endif
static int vfs_mkdir_exclusive(const char* path)
{
	if (vfs_available && vfs_iface.mkdir)
		return vfs_iface.mkdir(path);
	return retro_vfs_mkdir_impl(path);
}

static int remove_empty_content_directory(const std::string& directory)
{
#ifdef _WIN32
	const int result = _rmdir(directory.c_str());
#else
	const int result = ::rmdir(directory.c_str());
#endif
	// The fallback handles UTF-8 Windows paths and virtual paths such as SAF
	// without delegating directory removal to the frontend's file-only callback.
	return result == 0 ? 0 : retro_vfs_file_remove_impl(directory.c_str());
}

static void remove_content_temp_artifacts(const std::string& file_path, const std::string& directory)
{
	if (!file_path.empty())
		filestream_delete(file_path.c_str());
	if (!directory.empty())
		remove_empty_content_directory(directory);
}

static bool stage_content_file(const std::string& parent_directory, const std::string& filename,
	const void* data, size_t size, std::string& staged_path, std::string& staged_directory)
{
	static std::atomic<uint64_t> sequence{0};
	const auto timestamp = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	const auto serial = sequence.fetch_add(1, std::memory_order_relaxed);

	for (unsigned attempt = 0; attempt < 128; ++attempt) {
		char directory_name[80];
		snprintf(directory_name, sizeof(directory_name), ".amiberry-content-%llx-%llx-%x",
			static_cast<unsigned long long>(timestamp), static_cast<unsigned long long>(serial), attempt);
		const std::string candidate_directory = path_join(parent_directory, directory_name);
		const int mkdir_result = vfs_mkdir_exclusive(candidate_directory.c_str());
		if (mkdir_result == -2)
			continue;
		if (mkdir_result != 0)
			return false;

		const std::string candidate_path = path_join(candidate_directory, sanitize_filename(filename));
		if (vfs_write_file(candidate_path.c_str(), data, size)) {
			staged_path = candidate_path;
			staged_directory = candidate_directory;
			return true;
		}

		remove_content_temp_artifacts(candidate_path, candidate_directory);
		return false;
	}

	return false;
}

static bool vfs_read_all(const char* path, std::vector<uint8_t>& out)
{
	if (!vfs_available || !vfs_iface.open || !vfs_iface.read || !vfs_iface.close)
		return false;

	struct retro_vfs_file_handle* fp = vfs_iface.open(path, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE);
	if (!fp)
		return false;

	int64_t size = -1;
	if (vfs_iface.size)
		size = vfs_iface.size(fp);

	if (size > 0) {
		out.resize(static_cast<size_t>(size));
		const int64_t read = vfs_iface.read(fp, out.data(), static_cast<uint64_t>(size));
		vfs_iface.close(fp);
		if (read != size)
			return false;
		return true;
	}

	const size_t chunk = 1 << 16;
	std::vector<uint8_t> buffer(chunk);
	out.clear();
	while (true) {
		const int64_t read = vfs_iface.read(fp, buffer.data(), buffer.size());
		if (read <= 0)
			break;
		out.insert(out.end(), buffer.begin(), buffer.begin() + static_cast<size_t>(read));
	}
	vfs_iface.close(fp);
	return !out.empty();
}

static void setup_whdload_paths()
{
	const char* whdboot_assets_dir = nullptr;
	if (!system_dir.empty())
		whdboot_assets_dir = system_dir.c_str();
	else if (!save_dir.empty())
		whdboot_assets_dir = save_dir.c_str();
	else if (!content_dir.empty())
		whdboot_assets_dir = content_dir.c_str();
	if (whdboot_assets_dir && *whdboot_assets_dir) {
		set_env_path("AMIBERRY_WHDBOOT_PATH", whdboot_assets_dir);
		set_env_path("AMIBERRY_WHDBOOT_ASSETS_DIR", whdboot_assets_dir);
	}

	if (!save_dir.empty()) {
		ensure_whdload_save_dirs(save_dir);
		set_env_path("WHDBOOT_SAVE_DATA", save_dir);
		set_env_path("AMIBERRY_WHDBOOT_SAVE_DATA", save_dir);
	}
}

static std::string trim_copy(const char* input)
{
	if (!input)
		return std::string();
	const char* start = input;
	while (*start && isspace(static_cast<unsigned char>(*start)))
		start++;
	const char* end = start + strlen(start);
	while (end > start && isspace(static_cast<unsigned char>(*(end - 1))))
		end--;
	return std::string(start, end - start);
}

static bool file_readable(const char* path)
{
	return path && *path && access(path, R_OK) == 0;
}

static std::string canonicalize_existing_host_path(const std::string& path)
{
	if (path.empty())
		return path;

	char resolved[MAX_DPATH] = {};
#ifdef _WIN32
	if (_fullpath(resolved, path.c_str(), sizeof(resolved)) != nullptr)
#else
	if (realpath(path.c_str(), resolved) != nullptr)
#endif
		return resolved;

	return path;
}

// Detected CD content type for auto-model selection
enum cd_content_type {
	CD_CONTENT_NONE = 0,    // Not a CD image, or unrecognized
	CD_CONTENT_CDTV,        // CDTV disc (signature "CDTV" at sector 16 offset 8)
	CD_CONTENT_CD32,        // CD32 disc (signature "CD32" or "COMM" at sector 16 offset 8)
	CD_CONTENT_UNKNOWN_CD,  // CD image but could not read/identify content
};

static bool is_cd_extension(const std::string& ext)
{
	return ext == "iso" || ext == "cue" || ext == "ccd"
		|| ext == "nrg" || ext == "mds" || ext == "chd";
}

// Detect CD32/CDTV content by reading sector 16 of an ISO image.
// Sector 16 (LBA 16) is in the ISO 9660 system area. Amiga CD32/CDTV discs
// place a 4-byte trademark string at offset 8: "CD32", "CDTV", or "COMM".
static cd_content_type detect_cd_content_from_iso(const char* path)
{
	FILE* f = fopen(path, "rb");
	if (!f)
		return CD_CONTENT_UNKNOWN_CD;

	// Sector 16, 2048 bytes per sector
	const long sector16_offset = 16 * 2048;
	if (fseek(f, sector16_offset, SEEK_SET) != 0) {
		fclose(f);
		return CD_CONTENT_UNKNOWN_CD;
	}

	unsigned char buf[2048];
	if (fread(buf, 1, sizeof(buf), f) < 12) {
		fclose(f);
		return CD_CONTENT_UNKNOWN_CD;
	}
	fclose(f);

	// Check the 4-byte signature at offset 8
	if (memcmp(buf + 8, "CD32", 4) == 0 || memcmp(buf + 8, "COMM", 4) == 0)
		return CD_CONTENT_CD32;
	if (memcmp(buf + 8, "CDTV", 4) == 0)
		return CD_CONTENT_CDTV;

	return CD_CONTENT_UNKNOWN_CD;
}

// Detect CD content from a CHD file using MAME CHD/cdrom API.
// First checks metadata tags to determine if the CHD is a CD-ROM or HDD,
// then reads sector 16 to identify CD32/CDTV content.
#ifdef WITH_CHD
static cd_content_type detect_cd_content_from_chd(const char* path)
{
	chd_file chd;
	auto err = chd.open(path, false, nullptr);
	if (err != std::error_condition()) {
		write_log(_T("CHD detect: failed to open '%s'\n"), path);
		return CD_CONTENT_NONE;
	}

	// Check metadata to determine if this is a CD-ROM or HDD image.
	// CD-ROM CHDs have CDROM_TRACK_METADATA2_TAG, CDROM_TRACK_METADATA_TAG,
	// or CDROM_OLD_METADATA_TAG. HDD CHDs have HARD_DISK_METADATA_TAG.
	std::string metadata;
	bool is_cdrom = false;

	if (chd.read_metadata(CDROM_TRACK_METADATA2_TAG, 0, metadata) == std::error_condition())
		is_cdrom = true;
	else if (chd.read_metadata(CDROM_TRACK_METADATA_TAG, 0, metadata) == std::error_condition())
		is_cdrom = true;
	else if (chd.read_metadata(CDROM_OLD_METADATA_TAG, 0, metadata) == std::error_condition())
		is_cdrom = true;

	if (!is_cdrom) {
		// Not a CD-ROM CHD (likely HDD) — don't auto-detect model
		chd.close();
		return CD_CONTENT_NONE;
	}

	// It's a CD-ROM CHD. Open as cdrom and read sector 16 for Amiga signature.
	cdrom_file* cdf = cdrom_open(&chd);
	if (!cdf) {
		write_log(_T("CHD detect: cdrom_open failed for '%s'\n"), path);
		chd.close();
		return CD_CONTENT_UNKNOWN_CD;
	}

	unsigned char buf[2048] = {};
	uint32_t bytes_read = cdrom_read_data(cdf, 16, buf, CD_TRACK_MODE1, false);
	cdrom_close(cdf);
	chd.close();

	if (bytes_read == 0) {
		write_log(_T("CHD detect: failed to read sector 16 from '%s'\n"), path);
		return CD_CONTENT_UNKNOWN_CD;
	}

	// Check the 4-byte signature at offset 8 (same as ISO detection)
	if (memcmp(buf + 8, "CD32", 4) == 0 || memcmp(buf + 8, "COMM", 4) == 0)
		return CD_CONTENT_CD32;
	if (memcmp(buf + 8, "CDTV", 4) == 0)
		return CD_CONTENT_CDTV;

	return CD_CONTENT_UNKNOWN_CD;
}
#endif

static cd_content_type detect_cd_content_from_cue(const char* cue_path)
{
	FILE* f = fopen(cue_path, "r");
	if (!f)
		return CD_CONTENT_UNKNOWN_CD;

	char line[2048];
	std::string bin_file;
	int sector_size = 2048;

	while (fgets(line, sizeof(line), f)) {
		// Case-insensitive keyword matching: work on a lowercase copy
		// but extract quoted filenames from the original line.
		char lower[2048];
		for (int k = 0; k < 2047 && line[k]; k++)
			lower[k] = static_cast<char>(tolower(static_cast<unsigned char>(line[k])));
		lower[strlen(line) < 2048 ? strlen(line) : 2047] = '\0';
		const char* fp = strstr(lower, "file");
		if (fp) {
			// Map position back to original line for quoted filename extraction
			const char* orig_fp = line + (fp - lower);
			const char* q1 = strchr(orig_fp, '"');
			if (q1) {
				const char* q2 = strchr(q1 + 1, '"');
				if (q2)
					bin_file.assign(q1 + 1, q2);
			}
		}
		if (strstr(lower, "mode1/2352") || strstr(lower, "mode2/2352"))
			sector_size = 2352;
	}
	fclose(f);

	if (bin_file.empty())
		return CD_CONTENT_UNKNOWN_CD;

	std::string bin_path;
	if (bin_file[0] == '/' || bin_file[0] == '\\' || (bin_file.size() > 1 && bin_file[1] == ':')) {
		bin_path = bin_file;
	} else {
		std::string cue_dir = path_dirname(cue_path);
		bin_path = cue_dir.empty() ? bin_file : path_join(cue_dir, bin_file);
	}

	FILE* bf = fopen(bin_path.c_str(), "rb");
	if (!bf)
		return CD_CONTENT_UNKNOWN_CD;

	long offset = (sector_size == 2352) ? (16L * 2352 + 16) : (16L * 2048);
	if (fseek(bf, offset, SEEK_SET) != 0) {
		fclose(bf);
		return CD_CONTENT_UNKNOWN_CD;
	}

	unsigned char buf[2048];
	if (fread(buf, 1, 12, bf) < 12) {
		fclose(bf);
		return CD_CONTENT_UNKNOWN_CD;
	}
	fclose(bf);

	if (memcmp(buf + 8, "CD32", 4) == 0 || memcmp(buf + 8, "COMM", 4) == 0)
		return CD_CONTENT_CD32;
	if (memcmp(buf + 8, "CDTV", 4) == 0)
		return CD_CONTENT_CDTV;

	return CD_CONTENT_UNKNOWN_CD;
}

static cd_content_type detect_cd_content_from_ccd(const char* ccd_path)
{
	std::string path(ccd_path);
	auto dot = path.rfind('.');
	if (dot == std::string::npos)
		return CD_CONTENT_UNKNOWN_CD;
	std::string img_path = path.substr(0, dot) + ".img";

	FILE* f = fopen(img_path.c_str(), "rb");
	if (!f) {
		img_path = path.substr(0, dot) + ".IMG";
		f = fopen(img_path.c_str(), "rb");
		if (!f)
			return CD_CONTENT_UNKNOWN_CD;
	}

	long offset = 16L * 2352 + 16;
	if (fseek(f, offset, SEEK_SET) != 0) {
		fclose(f);
		return CD_CONTENT_UNKNOWN_CD;
	}

	unsigned char buf[2048];
	if (fread(buf, 1, 12, f) < 12) {
		fclose(f);
		return CD_CONTENT_UNKNOWN_CD;
	}
	fclose(f);

	if (memcmp(buf + 8, "CD32", 4) == 0 || memcmp(buf + 8, "COMM", 4) == 0)
		return CD_CONTENT_CD32;
	if (memcmp(buf + 8, "CDTV", 4) == 0)
		return CD_CONTENT_CDTV;

	return CD_CONTENT_UNKNOWN_CD;
}

// Detect CD content type from a file path and its extension.
// For raw ISO files, reads sector 16 directly.
// For CHD files, uses MAME CHD API to check metadata and read sector 16.
// For other CD image formats, uses heuristics or defaults.
static cd_content_type detect_cd_content(const char* path, const std::string& ext)
{
	if (!path || !*path)
		return CD_CONTENT_NONE;

	if (!is_cd_extension(ext))
		return CD_CONTENT_NONE;

	// Raw ISO: read sector 16 directly
	if (ext == "iso")
		return detect_cd_content_from_iso(path);

	// CHD: use MAME CHD API to detect CD vs HDD and read sector 16
	if (ext == "chd") {
#ifdef WITH_CHD
		return detect_cd_content_from_chd(path);
#else
		return CD_CONTENT_NONE;
#endif
	}

	if (ext == "cue")
		return detect_cd_content_from_cue(path);

	if (ext == "ccd")
		return detect_cd_content_from_ccd(path);

	if (path) {
		std::string lower_path = to_lower_copy(path);
		if (lower_path.find("cdtv") != std::string::npos)
			return CD_CONTENT_CDTV;
	}

	// Default: any unrecognized CUE/CCD/MDS/NRG is likely CD32
	// (most common Amiga CD format by far)
	return CD_CONTENT_CD32;
}

static bool dir_exists(const std::string& path)
{
	if (path.empty())
		return false;
	STAT st {};
	return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// Map a model preset name to its base model family for kickstart/CD detection.
// e.g. "A1200OG" -> "A1200", "A4030" -> "A4000", "CD32FR" -> "CD32"
static std::string model_base_name(const char* model)
{
	if (!model) return "";
	if (strcmp(model, "A500OG") == 0) return "A500OG";
	if (strncmp(model, "A1200", 5) == 0) return "A1200";
	if (strncmp(model, "A500+", 5) == 0 || strncmp(model, "A500P", 5) == 0) return "A500+";
	if (strncmp(model, "A500", 4) == 0) return "A500";
	if (strncmp(model, "A600", 4) == 0) return "A600";
	if (strncmp(model, "A40", 3) == 0) return "A4000";
	if (strncmp(model, "CD32", 4) == 0) return "CD32";
	if (strncmp(model, "CDTV", 4) == 0) return "CDTV";
	return model;
}

static bool find_kickstart_in_system_dir(const char* model, char* out, size_t out_size)
{
	if (system_dir.empty())
		return false;

	const std::string base = model_base_name(model);

	const char* candidates_generic[] = {
		"kick.rom",
		"kick13.rom",
		"kick20.rom",
		"kick31.rom"
	};
	const char* candidates_a500og[] = { "kick12.rom", "kick13.rom", "kick.rom" };
	const char* candidates_a500[] = { "kick13.rom", "kick.rom", "kick12.rom" };
	const char* candidates_a500p[] = { "kick20.rom", "kick204.rom", "kick.rom" };
	const char* candidates_a600[] = { "kick205.rom", "kick20.rom", "kick31.rom", "kick.rom" };
	const char* candidates_a1200[] = { "kick31.rom", "kick40068.A1200", "kick.rom" };
	const char* candidates_a4000[] = { "kick31.rom", "kick40068.A4000", "kick.rom" };
	const char* candidates_cd32[] = { "cd32.rom", "amiga-os-310-cd32.rom", "kick40060.CD32", "kick31.rom", "kick.rom" };
	const char* candidates_cdtv[] = { "cdtv.rom", "kick34005.CDTV", "kick13.rom", "kick.rom" };

	const char** candidates = candidates_generic;
	size_t count = sizeof(candidates_generic) / sizeof(candidates_generic[0]);

	if (!base.empty()) {
		if (base == "A500OG") {
			candidates = candidates_a500og;
			count = sizeof(candidates_a500og) / sizeof(candidates_a500og[0]);
		} else if (base == "A500") {
			candidates = candidates_a500;
			count = sizeof(candidates_a500) / sizeof(candidates_a500[0]);
		} else if (base == "A500+") {
			candidates = candidates_a500p;
			count = sizeof(candidates_a500p) / sizeof(candidates_a500p[0]);
		} else if (base == "A600") {
			candidates = candidates_a600;
			count = sizeof(candidates_a600) / sizeof(candidates_a600[0]);
		} else if (base == "A1200") {
			candidates = candidates_a1200;
			count = sizeof(candidates_a1200) / sizeof(candidates_a1200[0]);
		} else if (base == "A4000") {
			candidates = candidates_a4000;
			count = sizeof(candidates_a4000) / sizeof(candidates_a4000[0]);
		} else if (base == "CD32") {
			candidates = candidates_cd32;
			count = sizeof(candidates_cd32) / sizeof(candidates_cd32[0]);
		} else if (base == "CDTV") {
			candidates = candidates_cdtv;
			count = sizeof(candidates_cdtv) / sizeof(candidates_cdtv[0]);
		}
	}

	for (size_t i = 0; i < count; i++) {
		const std::string candidate = path_join(system_dir, candidates[i]);
		if (file_readable(candidate.c_str())) {
			strncpy(out, candidate.c_str(), out_size - 1);
			out[out_size - 1] = '\0';
			return true;
		}
	}

	return false;
}

// Find a CD32 or CDTV extended ROM in the system directory.
// CD32 extended ROM is 512KB, separate from the main kickstart.
// If the user has a combined 1MB cd32.rom, this is not needed
// because load_kickstart() auto-detects the extended part.
static bool find_ext_rom_in_system_dir(const char* model, char* out, size_t out_size)
{
	if (system_dir.empty())
		return false;

	const std::string base = model_base_name(model);

	// CD32 extended ROM candidates
	const char* candidates_cd32[] = { "cd32ext.rom", "amiga-ext-310-cd32.rom", "CD32 Extended.ROM" };
	// CDTV extended ROM candidates
	const char* candidates_cdtv[] = { "cdtvext.rom", "CDTV Extended.ROM" };

	const char** candidates = nullptr;
	size_t count = 0;

	if (base == "CD32") {
		candidates = candidates_cd32;
		count = sizeof(candidates_cd32) / sizeof(candidates_cd32[0]);
	} else if (base == "CDTV") {
		candidates = candidates_cdtv;
		count = sizeof(candidates_cdtv) / sizeof(candidates_cdtv[0]);
	}

	if (!candidates)
		return false;

	for (size_t i = 0; i < count; i++) {
		const std::string candidate = path_join(system_dir, candidates[i]);
		if (file_readable(candidate.c_str())) {
			strncpy(out, candidate.c_str(), out_size - 1);
			out[out_size - 1] = '\0';
			return true;
		}
	}

	return false;
}

static bool read_kickstart_path(char* out, size_t out_size)
{
	const char* conf_dir = getenv("AMIBERRY_CONFIG_DIR");
	const char* home_dir = getenv("HOME");
	char conf_path[1024] = {0};

	if (conf_dir && *conf_dir) {
		snprintf(conf_path, sizeof(conf_path), "%s/amiberry.conf", conf_dir);
	} else if (home_dir && *home_dir) {
		snprintf(conf_path, sizeof(conf_path), "%s/.config/amiberry/amiberry.conf", home_dir);
	} else {
		return false;
	}

	FILE* f = fopen(conf_path, "r");
	if (!f) {
		if (log_cb)
			log_cb(RETRO_LOG_WARN, "amiberry.conf not found: %s\n", conf_path);
		return false;
	}

	char line[2048];
	while (fgets(line, sizeof(line), f)) {
		char* p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncmp(p, "kickstart_rom_file=", 19) == 0) {
			char* val = p + 19;
			char* end = val + strlen(val);
			while (end > val && (*(end - 1) == '\n' || *(end - 1) == '\r' || *(end - 1) == ' ' || *(end - 1) == '\t'))
				*--end = '\0';
			strncpy(out, val, out_size - 1);
			out[out_size - 1] = '\0';
			fclose(f);
			return file_readable(out);
		}
	}

	fclose(f);
	if (log_cb)
		log_cb(RETRO_LOG_WARN, "kickstart_rom_file not set in %s\n", conf_path);
	return false;
}

static bool parse_m3u(const char* path, std::vector<DiskImage>& out_images)
{
	if (!path || !*path)
		return false;
	FILE* f = fopen(path, "r");
	if (!f)
		return false;

	std::string base_dir = path_dirname(path);
	std::string pending_label;
	char line[2048];
	while (fgets(line, sizeof(line), f)) {
		char* p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (*p == '#') {
			if (strncmp(p, "#COMMAND:", 9) == 0) {
				disk_command = trim_copy(p + 9);
			} else if (strncmp(p, "#SAVEDISK:", 10) == 0) {
				if (log_cb)
					log_cb(RETRO_LOG_WARN, "M3U savedisk tag not supported in libretro core\n");
			} else if (strncmp(p, "#EXTINF:", 8) == 0) {
				char* comma = strchr(p, ',');
				if (comma)
					pending_label = trim_copy(comma + 1);
			} else if (strncmp(p, "#LABEL:", 7) == 0) {
				pending_label = trim_copy(p + 7);
			} else if (strncmp(p, "#DISK:", 6) == 0) {
				pending_label = trim_copy(p + 6);
			}
			continue;
		}
		if (*p == '\0' || *p == '\n' || *p == '\r')
			continue;
		char* end = p + strlen(p);
		while (end > p && (*(end - 1) == '\n' || *(end - 1) == '\r' || *(end - 1) == ' ' || *(end - 1) == '\t'))
			*--end = '\0';
		if (*p == '\0')
			continue;

		std::string entry;
		std::string label;
		bool label_set = false;

		char* delim = strchr(p, '|');
		if (delim) {
			entry.assign(p, delim - p);
			label = trim_copy(delim + 1);
			label_set = true;
		} else {
			entry = p;
		}
		if (!path_is_absolute(entry))
			entry = path_join(base_dir, entry);
		DiskImage image;
		image.path = entry;
		if (label_set) {
			image.label = label;
		} else if (!pending_label.empty()) {
			image.label = pending_label;
		}
		pending_label.clear();
		out_images.push_back(image);
	}
	fclose(f);
	return !out_images.empty();
}

static bool has_zip_or_7z_extension(std::string_view path)
{
	const auto ends_with = [path](std::string_view suffix) {
		return path.size() >= suffix.size()
			&& SDL_strncasecmp(path.data() + path.size() - suffix.size(), suffix.data(), suffix.size()) == 0;
	};
	return ends_with(".zip") || ends_with(".7z");
}

// A hash after an unrelated extension (e.g. "A1200.rar#favorites.zip")
// is part of the archive filename, not a member delimiter.
static size_t archive_member_delimiter(std::string_view path)
{
	for (auto pos = path.find('#'); pos != std::string_view::npos; pos = path.find('#', pos + 1)) {
		if (has_zip_or_7z_extension(path.substr(0, pos)))
			return pos;
	}
	return std::string_view::npos;
}

// With block_extract set, RetroArch passes browsed members as
// "<archive>#<entry>"; zfile opens them as "<archive>/<entry>".
static std::string frontend_path_to_zfile_path(std::string path)
{
	if (const auto delim = archive_member_delimiter(path); delim != std::string_view::npos)
		path[delim] = '/';
	return path;
}

// zfile names archive members after the archive path with '\' turned into '/'
// and repeated '/' collapsed. Apply the same rules before comparing paths.
static std::string zfile_path_key(std::string path)
{
	std::replace(path.begin(), path.end(), '\\', '/');
	path.erase(std::unique(path.begin(), path.end(), [](const char a, const char b) {
		return a == '/' && b == '/';
	}), path.end());
	return path;
}

static int collect_archive_floppy_image(struct zfile* f, void* user)
{
	auto* paths = static_cast<std::vector<std::string>*>(user);
	const TCHAR* name = zfile_getname(f);
	if (name && zfile_gettype(f) == ZFILE_DISKIMAGE)
		paths->emplace_back(name);
	return 0;
}

// Given a .zip or .7z, UAE inserts only the first disk it finds. Expose every
// floppy image in the archive as its own disk control entry instead, sorted by
// name like the desktop disk swapper. If the content path names a member
// ("<archive>#<entry>"), `selected` receives its zfile path. A member that is
// not a floppy image (an HDF or CD image) becomes the only entry. Returns false
// when the content is not a zip/7z or holds no floppy images, so the caller
// falls back to passing the content path through unchanged.
static bool load_archive_disk_images(const std::string& content_path,
	std::vector<DiskImage>& out_images, std::string& selected)
{
	selected.clear();
	const auto delim = archive_member_delimiter(content_path);
	if (delim == std::string_view::npos && !has_zip_or_7z_extension(content_path))
		return false;

	std::string archive_prefix;
	if (delim != std::string_view::npos) {
		archive_prefix.assign(content_path, 0, delim);
		auto member = content_path;
		member[delim] = '/';
		selected = zfile_path_key(std::move(member));
	}
	const auto& archive = delim == std::string_view::npos ? content_path : archive_prefix;

	std::vector<std::string> paths;
	zfile_zopen(archive, collect_archive_floppy_image, &paths);
	if (!selected.empty() && std::none_of(paths.begin(), paths.end(), [&selected](const std::string& p) {
			return zfile_path_key(p) == selected;
		})) {
		paths.assign(1, selected);
	}
	if (paths.empty())
		return false;

	std::sort(paths.begin(), paths.end());
	for (auto& p : paths)
		out_images.push_back({ std::move(p), {} });
	if (log_cb)
		log_cb(RETRO_LOG_INFO, "Archive %s: exposing %zu disk image(s)\n", archive.c_str(), out_images.size());
	return true;
}

static bool libretro_get_image_label(unsigned index, char* s, size_t len);

static void sync_rp9_disk_control_media()
{
	const auto& floppy_paths = rp9_get_loaded_floppy_paths();
	const auto& cd_paths = rp9_get_loaded_cd_paths();
	const bool use_cd_paths = !cd_paths.empty()
		&& (floppy_paths.empty() || currprefs.cs_cd32cd || currprefs.cs_cdtvcd);
	const auto& media_paths = use_cd_paths ? cd_paths : floppy_paths;
	const TCHAR* inserted_path = use_cd_paths
		? currprefs.cdslots[0].name
		: currprefs.floppyslots[0].df;

	std::lock_guard<std::mutex> lock(disk_mutex);
	disk_images.clear();
	for (const auto& path : media_paths)
		disk_images.push_back({ path, {} });

	content_is_cd = use_cd_paths;
	disk_index = 0;
	disk_ejected = disk_images.empty() || !inserted_path[0];
	if (!disk_ejected) {
		const auto inserted = std::find_if(disk_images.begin(), disk_images.end(), [inserted_path](const auto& image) {
			return image.path == inserted_path;
		});
		if (inserted != disk_images.end())
			disk_index = static_cast<unsigned>(std::distance(disk_images.begin(), inserted));
		else
			disk_ejected = true;
	}
	last_disk_index = disk_index;
	last_disk_ejected = disk_ejected;

	if (log_cb) {
		log_cb(RETRO_LOG_INFO, "RP9 disk control: exposed %zu %s image(s)\n",
			disk_images.size(), use_cd_paths ? "CD" : "floppy");
	}
}

static void show_message(const char* text, unsigned duration_ms = 2000,
	enum retro_log_level level = RETRO_LOG_INFO)
{
	if (!environ_cb || !text || !*text)
		return;
	struct retro_message_ext msg_ext = {};
	msg_ext.msg = text;
	msg_ext.duration = duration_ms;
	msg_ext.priority = (level >= RETRO_LOG_WARN) ? 3 : 1;
	msg_ext.level = level;
	msg_ext.target = RETRO_MESSAGE_TARGET_ALL;
	msg_ext.type = RETRO_MESSAGE_TYPE_NOTIFICATION;
	msg_ext.progress = -1;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg_ext)) {
		struct retro_message msg = {};
		msg.msg = text;
		msg.frames = duration_ms / 16; // ~60fps
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
	}
}

// WHDLoad/JST are not bundled with the core and it cannot download them:
// this tells the user where the missing tool belongs (called from
// amiberry_whdbooter.cpp).
void libretro_show_whdboot_message(const char* text)
{
	show_message(text, 6000, RETRO_LOG_WARN);
}

static void notify_disk_change()
{
	if (disk_ejected) {
		if (!last_disk_ejected)
			show_message("Disk ejected");
		last_disk_ejected = true;
		return;
	}

	if (disk_index >= disk_images.size())
		return;
	if (disk_images[disk_index].path.empty())
		return;

	if (last_disk_ejected || disk_index != last_disk_index) {
		const std::string& image_label = disk_images[disk_index].label;
		std::string label;
		if (!image_label.empty()) {
			label = image_label;
		} else {
			label = path_basename(disk_images[disk_index].path);
			const auto dot = label.find_last_of('.');
			if (dot != std::string::npos)
				label = label.substr(0, dot);
		}
		char msg[320];
		if (!label.empty())
			snprintf(msg, sizeof(msg), "Disk %u: %s inserted", disk_index + 1, label.c_str());
		else
			snprintf(msg, sizeof(msg), "Disk %u inserted", disk_index + 1);
		show_message(msg);
	}
	last_disk_index = disk_index;
	last_disk_ejected = false;
}

static void cd_eject()
{
	changed_prefs.cdslots[0].name[0] = 0;
	changed_prefs.cdslots[0].inuse = true;
	set_config_changed();
}

static void cd_insert(const char* path)
{
	_tcsncpy(changed_prefs.cdslots[0].name, path, MAX_DPATH);
	changed_prefs.cdslots[0].name[MAX_DPATH - 1] = 0;
	changed_prefs.cdslots[0].inuse = true;
	changed_prefs.cdslots[0].type = SCSI_UNIT_IMAGE;
	set_config_changed();
}

static void disk_control_apply_locked()
{
	if (!core_started)
		return;

	if (content_is_cd) {
		if (disk_ejected) {
			cd_eject();
			notify_disk_change();
			return;
		}
		if (disk_index >= disk_images.size())
			return;
		if (disk_images[disk_index].path.empty()) {
			cd_eject();
			notify_disk_change();
			return;
		}
		cd_insert(disk_images[disk_index].path.c_str());
		notify_disk_change();
	} else {
		if (disk_ejected) {
			disk_eject(0);
			notify_disk_change();
			return;
		}
		if (disk_index >= disk_images.size())
			return;
		if (disk_images[disk_index].path.empty()) {
			disk_eject(0);
			notify_disk_change();
			return;
		}
		TCHAR tpath[MAX_DPATH];
		uae_tcslcpy(tpath, disk_images[disk_index].path.c_str(), MAX_DPATH);
		disk_eject(0);
		disk_insert(0, tpath);
		notify_disk_change();
	}
}

static void disk_control_apply()
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	disk_control_apply_locked();
}

static bool libretro_set_eject_state(bool ejected)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	disk_ejected = ejected;
	disk_control_apply_locked();
	return true;
}

static bool libretro_get_eject_state(void)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	return disk_ejected;
}

static unsigned libretro_get_image_index(void)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	return disk_index;
}

static bool libretro_set_image_index(unsigned index)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	if (index >= disk_images.size())
		return false;
	disk_index = index;
	disk_control_apply_locked();
	return true;
}

static unsigned libretro_get_num_images(void)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	return (unsigned)disk_images.size();
}

static bool libretro_replace_image_index(unsigned index, const struct retro_game_info* info)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	if (index >= disk_images.size())
		return false;
	if (info && info->path) {
		const std::string image_path = frontend_path_to_zfile_path(info->path);
		if (image_path == info->path && !file_readable(info->path) && log_cb)
			log_cb(RETRO_LOG_WARN, "Disk image not readable: %s\n", info->path);
		disk_images[index].path = image_path;
		disk_images[index].label.clear();
	} else {
		disk_images[index].path.clear();
		disk_images[index].label.clear();
	}
	if (index == disk_index)
		disk_control_apply_locked();
	return true;
}

static bool libretro_add_image_index(void)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	disk_images.emplace_back();
	return true;
}

static bool libretro_set_initial_image(unsigned index, const char* path)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	initial_disk_index = static_cast<int>(index);
	if (path && *path)
		initial_disk_path = path;
	else
		initial_disk_path.clear();

	if (!disk_images.empty()) {
		if (index >= disk_images.size())
			return false;
		if (!initial_disk_path.empty()) {
			for (size_t i = 0; i < disk_images.size(); i++) {
				if (disk_images[i].path == initial_disk_path) {
					initial_disk_index = static_cast<int>(i);
					return true;
				}
			}
			return false;
		}
	}
	return true;
}

static bool libretro_get_image_path(unsigned index, char* s, size_t len)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	if (!s || len == 0 || index >= disk_images.size())
		return false;
	if (disk_images[index].path.empty())
		return false;
	strncpy(s, disk_images[index].path.c_str(), len - 1);
	s[len - 1] = '\0';
	return true;
}

static bool libretro_get_image_label(unsigned index, char* s, size_t len)
{
	std::lock_guard<std::mutex> lock(disk_mutex);
	if (!s || len == 0 || index >= disk_images.size())
		return false;
	std::string label = disk_images[index].label;
	if (label.empty()) {
		if (disk_images[index].path.empty())
			return false;
		label = path_basename(disk_images[index].path);
		const auto dot = label.find_last_of('.');
		if (dot != std::string::npos)
			label = label.substr(0, dot);
	}
	if (label.empty())
		return false;
	strncpy(s, label.c_str(), len - 1);
	s[len - 1] = '\0';
	return true;
}

static void input_log_file_write(const char* fmt, ...)
{
	if (!input_log_file)
		return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(input_log_file, fmt, ap);
	va_end(ap);
	fflush(input_log_file);
}

static void update_input_log_file(bool enabled)
{
	if (enabled) {
		if (!input_log_file) {
			const std::string dir = get_log_directory();
			const std::string path = dir.empty() ? std::string("amiberry_libretro_input.log")
				: dir + "/amiberry_libretro_input.log";
			input_log_file = fopen(path.c_str(), "a");
			if (input_log_file)
				input_log_file_write("amiberry libretro input log start\n");
		}
	} else if (input_log_file) {
		fclose(input_log_file);
		input_log_file = nullptr;
	}
}

void libretro_yield(void)
{
	if (main_fiber)
		co_switch(main_fiber);
}

static const char* get_option_value(const char* key)
{
	struct retro_variable var = { key, nullptr };
	if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		return var.value;
	return nullptr;
}

static void libretro_reset_crop_policy();

enum class libretro_crop_mode
{
	disabled,
	auto_crop,
	fixed_small,
	fixed_medium,
	fixed_large,
	fixed_extra
};

static libretro_crop libretro_submitted_crop = {};
static libretro_crop libretro_pending_crop = {};
static bool libretro_submitted_crop_valid = false;
static bool libretro_pending_crop_valid = false;
static int libretro_pending_crop_frames = 0;

static libretro_crop_mode get_libretro_crop_mode()
{
	const char* v = get_option_value("amiberry_crop_overscan");
	if (!v || strcmp(v, "disabled") == 0)
		return libretro_crop_mode::disabled;
	if (strcmp(v, "small") == 0)
		return libretro_crop_mode::fixed_small;
	if (strcmp(v, "medium") == 0)
		return libretro_crop_mode::fixed_medium;
	if (strcmp(v, "large") == 0)
		return libretro_crop_mode::fixed_large;
	if (strcmp(v, "extra") == 0)
		return libretro_crop_mode::fixed_extra;
	return libretro_crop_mode::auto_crop;
}

static bool libretro_hdf_has_rdb(const char* path)
{
	if (!path || !*path)
		return false;
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	bool found = false;
	unsigned char block[512];
	for (int i = 0; i < 64 && !found; i++) {
		if (fread(block, 1, sizeof block, f) != sizeof block)
			break;
		if (memcmp(block, "RDSK", 4) == 0)
			found = true;
	}
	fclose(f);
	return found;
}

static bool libretro_preserves_rp9_manifest_crop()
{
	return libretro_should_preserve_rp9_clip(
		get_libretro_crop_mode() == libretro_crop_mode::auto_crop,
		rp9_loaded_has_clip());
}

static bool libretro_crop_equals(const libretro_crop& a, const libretro_crop& b)
{
	return a.active == b.active
		&& a.x == b.x
		&& a.y == b.y
		&& a.w == b.w
		&& a.h == b.h;
}

static bool libretro_crop_fits_surface(const SDL_Surface* surface, const libretro_crop& crop)
{
	return surface
		&& crop.active
		&& crop.x >= 0
		&& crop.y >= 0
		&& crop.w > 0
		&& crop.h > 0
		&& crop.x + crop.w <= surface->w
		&& crop.y + crop.h <= surface->h;
}

static void libretro_reset_submitted_crop()
{
	libretro_submitted_crop = {};
	libretro_pending_crop = {};
	libretro_submitted_crop_valid = false;
	libretro_pending_crop_valid = false;
	libretro_pending_crop_frames = 0;
}

static libretro_crop libretro_stabilize_auto_crop(const SDL_Surface* surface, const libretro_crop& crop)
{
	if (!crop.active) {
		libretro_reset_submitted_crop();
		return crop;
	}
	if (!libretro_submitted_crop_valid || !libretro_crop_fits_surface(surface, libretro_submitted_crop)) {
		libretro_submitted_crop = crop;
		libretro_submitted_crop_valid = true;
		libretro_pending_crop_valid = false;
		libretro_pending_crop_frames = 0;
		return crop;
	}
	if (libretro_crop_equals(crop, libretro_submitted_crop)) {
		libretro_pending_crop_valid = false;
		libretro_pending_crop_frames = 0;
		return libretro_submitted_crop;
	}

	if (!libretro_pending_crop_valid || !libretro_crop_equals(crop, libretro_pending_crop)) {
		libretro_pending_crop = crop;
		libretro_pending_crop_valid = true;
		libretro_pending_crop_frames = 1;
	} else {
		libretro_pending_crop_frames++;
	}

	const LibretroCropRect current_rect = {
		libretro_submitted_crop.x,
		libretro_submitted_crop.y,
		libretro_submitted_crop.w,
		libretro_submitted_crop.h
	};
	const LibretroCropRect next_rect = {
		crop.x,
		crop.y,
		crop.w,
		crop.h
	};
	const int required_frames = libretro_crop_stable_frames_required(current_rect, next_rect);
	if (libretro_pending_crop_frames >= required_frames) {
		libretro_submitted_crop = crop;
		libretro_pending_crop_valid = false;
		libretro_pending_crop_frames = 0;
	}

	return libretro_submitted_crop;
}

static bool libretro_crop_from_renderer(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface)
		return false;

	const IRenderer* renderer = get_renderer(0);
	if (!renderer)
		return false;

	const SDL_Rect& rect = renderer->crop_rect;
	if (rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0
		|| rect.x + rect.w > surface->w || rect.y + rect.h > surface->h) {
		return false;
	}

	crop.x = rect.x;
	crop.y = rect.y;
	crop.w = rect.w;
	crop.h = rect.h;
	crop.aspect = renderer->crop_aspect;
	if (crop.aspect <= 0.0f && renderer->crop_display_h > 0) {
		crop.aspect = static_cast<float>(renderer->crop_display_w)
			/ static_cast<float>(renderer->crop_display_h);
	}
	crop.active = true;
	return true;
}

static uint32_t libretro_crop_read_pixel(const SDL_Surface* surface, const int x, const int y)
{
	const auto* base = static_cast<const uint8_t*>(surface->pixels);
	const auto* pixel = base + y * surface->pitch + x * SDL_BYTESPERPIXEL(surface->format);
	uint32_t value = 0;
	memcpy(&value, pixel, SDL_BYTESPERPIXEL(surface->format));
	return value;
}

static uint32_t libretro_crop_rgb_mask(const SDL_Surface* surface)
{
	const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(surface->format);
	if (!details)
		return 0;
	return details->Rmask | details->Gmask | details->Bmask;
}

static bool libretro_crop_surface_buffer(const SDL_Surface* surface, LibretroCropPixelBuffer& buffer)
{
	if (!surface || !surface->pixels || surface->w <= 0 || surface->h <= 0)
		return false;

	const int bytes_per_pixel = SDL_BYTESPERPIXEL(surface->format);
	if (bytes_per_pixel != 4)
		return false;

	const uint32_t rgb_mask = libretro_crop_rgb_mask(surface);
	if (rgb_mask == 0)
		return false;

	buffer = {
		static_cast<const uint8_t*>(surface->pixels),
		surface->w,
		surface->h,
		surface->pitch,
		bytes_per_pixel,
		rgb_mask
	};
	return true;
}

static int libretro_crop_minimum_trim_height()
{
	return currprefs.gfx_vresolution > VRES_NONDOUBLE ? 360 : 180;
}

static void libretro_update_crop_aspect(libretro_crop& crop)
{
	int width, height;
	auto_crop_display_dimensions(crop.w, crop.h, currprefs.gfx_resolution,
		currprefs.gfx_vresolution, vblank_hz > 55.0f, width, height);
	crop.aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 0.0f;
}

static bool libretro_crop_from_manual_prefs(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface || !currprefs.gfx_manual_crop)
		return false;

	LibretroCropRect rect = {
		currprefs.gfx_horizontal_offset,
		currprefs.gfx_vertical_offset,
		currprefs.gfx_manual_crop_width > 0 ? currprefs.gfx_manual_crop_width : surface->w,
		currprefs.gfx_manual_crop_height > 0 ? currprefs.gfx_manual_crop_height : surface->h
	};
	libretro_crop_clamp_rect(surface->w, surface->h, rect);
	if (!libretro_crop_rect_valid(rect))
		return false;

	crop.x = rect.x;
	crop.y = rect.y;
	crop.w = rect.w;
	crop.h = rect.h;
	crop.active = true;
	libretro_update_crop_aspect(crop);
	return true;
}

static bool libretro_visible_content_bounds(const SDL_Surface* surface, LibretroCropRect& bounds)
{
	LibretroCropPixelBuffer buffer = {};
	if (!libretro_crop_surface_buffer(surface, buffer))
		return false;

	const uint32_t border_color = libretro_crop_read_pixel(surface, 0, 0);
	if ((border_color & buffer.rgb_mask) != 0)
		return false;

	return libretro_crop_find_visible_content_bounds(buffer, border_color, bounds);
}

static void libretro_expand_crop_to_visible_content(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface || !crop.active)
		return;

	LibretroCropPixelBuffer buffer = {};
	if (!libretro_crop_surface_buffer(surface, buffer))
		return;

	const uint32_t border_color = libretro_crop_read_pixel(surface, 0, 0);
	if ((border_color & buffer.rgb_mask) != 0)
		return;

	LibretroCropRect rect = { crop.x, crop.y, crop.w, crop.h };
	if (libretro_crop_expand_to_visible_content(buffer, border_color, 16, rect)) {
		crop.x = rect.x;
		crop.y = rect.y;
		crop.w = rect.w;
		crop.h = rect.h;
		libretro_update_crop_aspect(crop);
	}
}

static void libretro_fit_fixed_crop_to_visible_content(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface || !crop.active)
		return;

	LibretroCropRect content = {};
	if (!libretro_visible_content_bounds(surface, content))
		return;

	LibretroCropRect rect = { crop.x, crop.y, crop.w, crop.h };
	if (libretro_crop_fit_rect_to_visible_content(surface->w, surface->h, content, rect)) {
		crop.x = rect.x;
		crop.y = rect.y;
		crop.w = rect.w;
		crop.h = rect.h;
	}
}

static void libretro_expand_crop_to_minimum_frame(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface || !crop.active || crop.w <= 0 || crop.h <= 0)
		return;
	if (crop.x < 0 || crop.y < 0 || crop.x + crop.w > surface->w || crop.y + crop.h > surface->h)
		return;

	constexpr int min_frame_width = 480;
	constexpr int min_frame_height = 360;
	const int target_w = std::min(min_frame_width, surface->w);
	const int target_h = std::min(min_frame_height, surface->h);
	if (crop.w >= target_w && crop.h >= target_h)
		return;

	SDL_Rect rect = { crop.x, crop.y, crop.w, crop.h };
	if (rect.w < target_w) {
		rect.x -= (target_w - rect.w) / 2;
		rect.w = target_w;
	}
	if (rect.h < target_h) {
		rect.y -= (target_h - rect.h) / 2;
		rect.h = target_h;
	}
	if (rect.x < 0)
		rect.x = 0;
	if (rect.y < 0)
		rect.y = 0;
	if (rect.x + rect.w > surface->w)
		rect.x = surface->w - rect.w;
	if (rect.y + rect.h > surface->h)
		rect.y = surface->h - rect.h;

	crop.x = rect.x;
	crop.y = rect.y;
	crop.w = rect.w;
	crop.h = rect.h;
	libretro_update_crop_aspect(crop);
}

static bool libretro_crop_anchor_from_display_limits(const SDL_Surface* surface, int& anchor_x, int& anchor_y)
{
	if (!surface || surface->w <= 0 || surface->h <= 0)
		return false;

	int cw = 0, ch = 0, cx = 0, cy = 0, crealh = 0;
	int hres = currprefs.gfx_resolution;
	int vres = currprefs.gfx_vresolution;
	get_custom_limits(&cw, &ch, &cx, &cy, &crealh, &hres, &vres);
	if (cw <= 0 || ch <= 0)
		return false;

	SDL_Rect rect = { cx, cy, cw, ch };
	if (rect.x < 0) {
		rect.w += rect.x;
		rect.x = 0;
	}
	if (rect.y < 0) {
		rect.h += rect.y;
		rect.y = 0;
	}
	if (rect.x >= surface->w || rect.y >= surface->h || rect.w <= 0 || rect.h <= 0)
		return false;
	if (rect.x + rect.w > surface->w)
		rect.w = surface->w - rect.x;
	if (rect.y + rect.h > surface->h)
		rect.h = surface->h - rect.y;
	if (rect.w <= 0 || rect.h <= 0)
		return false;

	anchor_x = rect.x + rect.w / 2;
	anchor_y = rect.y + rect.h / 2;
	return true;
}

static bool libretro_fixed_crop_from_surface(const SDL_Surface* surface,
	const libretro_crop_mode mode, libretro_crop& crop)
{
	if (!surface || surface->w <= 0 || surface->h <= 0)
		return false;

	int target_w = 0;
	int target_h = 0;
	switch (mode) {
		case libretro_crop_mode::fixed_small:
			target_w = 640;
			target_h = 512;
			break;
		case libretro_crop_mode::fixed_medium:
			target_w = 640;
			target_h = 480;
			break;
		case libretro_crop_mode::fixed_large:
			target_w = 640;
			target_h = 400;
			break;
		case libretro_crop_mode::fixed_extra:
			target_w = 640;
			target_h = 360;
			break;
		default:
			return false;
	}

	target_w = std::clamp(target_w, std::min(320, surface->w), surface->w);
	target_h = std::clamp(target_h, std::min(240, surface->h), surface->h);
	int anchor_x = surface->w / 2;
	int anchor_y = surface->h / 2;
	libretro_crop_anchor_from_display_limits(surface, anchor_x, anchor_y);
	crop.x = std::clamp(anchor_x - target_w / 2, 0, surface->w - target_w);
	crop.y = std::clamp(anchor_y - target_h / 2, 0, surface->h - target_h);
	crop.w = target_w;
	crop.h = target_h;
	crop.active = crop.w > 0 && crop.h > 0;
	if (crop.active) {
		libretro_fit_fixed_crop_to_visible_content(surface, crop);
		libretro_update_crop_aspect(crop);
	}
	return crop.active;
}

static bool libretro_crop_line_is_color(const SDL_Surface* surface, const SDL_Rect& rect,
	const bool vertical, const int pos, const uint32_t color, const uint32_t rgb_mask)
{
	const uint32_t rgb = color & rgb_mask;
	if (vertical) {
		for (int y = rect.y; y < rect.y + rect.h; y++) {
			if ((libretro_crop_read_pixel(surface, pos, y) & rgb_mask) != rgb)
				return false;
		}
		return true;
	}

	for (int x = rect.x; x < rect.x + rect.w; x++) {
		if ((libretro_crop_read_pixel(surface, x, pos) & rgb_mask) != rgb)
			return false;
	}
	return true;
}

static bool libretro_crop_has_content_color(const SDL_Surface* surface, const SDL_Rect& rect,
	const uint32_t color, const uint32_t rgb_mask)
{
	const uint32_t rgb = color & rgb_mask;
	for (int y = rect.y; y < rect.y + rect.h; y++) {
		for (int x = rect.x; x < rect.x + rect.w; x++) {
			if ((libretro_crop_read_pixel(surface, x, y) & rgb_mask) != rgb)
				return true;
		}
	}
	return false;
}

static void libretro_trim_black_crop_edges(const SDL_Surface* surface, libretro_crop& crop)
{
	if (!surface || !crop.active || crop.w <= 0 || crop.h <= 0)
		return;
	if (crop.x < 0 || crop.y < 0 || crop.x + crop.w > surface->w || crop.y + crop.h > surface->h)
		return;
	if (SDL_BYTESPERPIXEL(surface->format) != 4)
		return;

	SDL_Rect rect = { crop.x, crop.y, crop.w, crop.h };
	const uint32_t rgb_mask = libretro_crop_rgb_mask(surface);
	if (rgb_mask == 0)
		return;
	const uint32_t border_color = libretro_crop_read_pixel(surface, rect.x, rect.y);
	if ((border_color & rgb_mask) != 0)
		return;
	if (!libretro_crop_has_content_color(surface, rect, border_color, rgb_mask))
		return;

	constexpr int min_width = 320;
	const int min_height = libretro_crop_minimum_trim_height();
	const int max_x_trim = std::max(1, rect.w / 8);
	const int max_y_trim = std::max(1, rect.h / 8);
	int left_trim = 0;
	int right_trim = 0;
	int top_trim = 0;
	int bottom_trim = 0;

	while (rect.w > min_width && left_trim < max_x_trim
		&& libretro_crop_line_is_color(surface, rect, true, rect.x, border_color, rgb_mask)) {
		rect.x++;
		rect.w--;
		left_trim++;
	}
	while (rect.w > min_width && right_trim < max_x_trim
		&& libretro_crop_line_is_color(surface, rect, true, rect.x + rect.w - 1, border_color, rgb_mask)) {
		rect.w--;
		right_trim++;
	}
	while (rect.h > min_height && top_trim < max_y_trim
		&& libretro_crop_line_is_color(surface, rect, false, rect.y, border_color, rgb_mask)) {
		rect.y++;
		rect.h--;
		top_trim++;
	}
	while (rect.h > min_height && bottom_trim < max_y_trim
		&& libretro_crop_line_is_color(surface, rect, false, rect.y + rect.h - 1, border_color, rgb_mask)) {
		rect.h--;
		bottom_trim++;
	}

	const bool horizontal_trim = left_trim + right_trim >= 8;
	// Vertical-only black bands are common during intros and loading screens;
	// require a horizontal border before applying vertical edge trims.
	const bool vertical_trim = horizontal_trim && top_trim + bottom_trim >= 8;
	if (!horizontal_trim)
		return;

	if (!vertical_trim) {
		rect.y = crop.y;
		rect.h = crop.h;
	}

	if (rect.x == crop.x && rect.y == crop.y && rect.w == crop.w && rect.h == crop.h)
		return;

	crop.x = rect.x;
	crop.y = rect.y;
	crop.w = rect.w;
	crop.h = rect.h;
	libretro_update_crop_aspect(crop);
}

static void libretro_enable_core_auto_crop()
{
	if (get_libretro_crop_mode() != libretro_crop_mode::auto_crop)
		return;
	if (libretro_preserves_rp9_manifest_crop())
		return;

	const bool changed = !currprefs.gfx_auto_crop
		|| !changed_prefs.gfx_auto_crop
		|| currprefs.gfx_manual_crop
		|| changed_prefs.gfx_manual_crop
		|| currprefs.gfx_horizontal_offset != 0
		|| changed_prefs.gfx_horizontal_offset != 0
		|| currprefs.gfx_vertical_offset != 0
		|| changed_prefs.gfx_vertical_offset != 0
		|| currprefs.gfx_xcenter != 0
		|| changed_prefs.gfx_xcenter != 0
		|| currprefs.gfx_ycenter != 0
		|| changed_prefs.gfx_ycenter != 0;

	currprefs.gfx_auto_crop = true;
	changed_prefs.gfx_auto_crop = true;
	currprefs.gfx_manual_crop = false;
	changed_prefs.gfx_manual_crop = false;
	currprefs.gfx_horizontal_offset = 0;
	changed_prefs.gfx_horizontal_offset = 0;
	currprefs.gfx_vertical_offset = 0;
	changed_prefs.gfx_vertical_offset = 0;
	currprefs.gfx_xcenter = 0;
	changed_prefs.gfx_xcenter = 0;
	currprefs.gfx_ycenter = 0;
	changed_prefs.gfx_ycenter = 0;

	if (changed) {
		force_auto_crop = true;
		libretro_reset_crop_policy();
		last_geometry_width = -1;
		last_geometry_height = -1;
		last_geometry_aspect = -1.0f;
		set_config_changed();
	}
}

static void libretro_disable_core_auto_crop()
{
	const bool preserve_rp9_clip = rp9_loaded_has_clip();
	const bool changed = currprefs.gfx_auto_crop
		|| changed_prefs.gfx_auto_crop
		|| (!preserve_rp9_clip && (currprefs.gfx_manual_crop
			|| changed_prefs.gfx_manual_crop));

	currprefs.gfx_auto_crop = false;
	changed_prefs.gfx_auto_crop = false;
	// Disabled and fixed libretro modes ignore the native crop rectangle, but
	// retain an RP9 manifest clip so switching back to Automatic can restore it.
	if (!preserve_rp9_clip) {
		currprefs.gfx_manual_crop = false;
		changed_prefs.gfx_manual_crop = false;
	}
	force_auto_crop = false;

	if (changed) {
		libretro_reset_crop_policy();
		last_geometry_width = -1;
		last_geometry_height = -1;
		last_geometry_aspect = -1.0f;
		set_config_changed();
	}
}

static void libretro_invalidate_crop_cache()
{
	libretro_cached_crop_valid = false;
}

static void libretro_reset_crop_policy()
{
	libretro_crop_state = {};
	libretro_crop_last_hres = 0;
	libretro_crop_last_vres = 0;
	libretro_crop_last_is_ntsc = false;
	libretro_crop_was_enabled = false;
	libretro_crop_used_renderer = false;
	libretro_reset_submitted_crop();
	libretro_invalidate_crop_cache();
}

static libretro_crop libretro_cache_crop(const libretro_crop& crop)
{
	libretro_cached_crop = crop;
	libretro_cached_crop_frame = libretro_crop_frame;
	libretro_cached_crop_valid = true;
	return crop;
}

libretro_crop libretro_compute_crop(void)
{
	libretro_crop crop = { 0, 0, 0, 0, 0.0f, false };
	const libretro_crop_mode crop_mode = get_libretro_crop_mode();

	// While the on-screen keyboard is visible, present the full frame: the
	// keyboard occupies the bottom 42% of the emulated area, so content
	// cropping must not run (it would scan keyboard pixels as content and
	// its cached region would feed a wrong aspect into the geometry).
	if (imgui_osk_should_render()) {
		libretro_reset_crop_policy();
		return libretro_cache_crop(crop);
	}

	if (crop_mode == libretro_crop_mode::disabled) {
		libretro_reset_crop_policy();
		return libretro_cache_crop(crop);
	}

	if (libretro_cached_crop_valid && libretro_cached_crop_frame == libretro_crop_frame)
		return libretro_cached_crop;

	if (!libretro_crop_was_enabled) {
		libretro_reset_crop_policy();
		libretro_crop_was_enabled = true;
	}

	// RTG/Workbench (Picasso96) has no overscan borders — nothing to crop.
	if (adisplays[0].picasso_on) {
		libretro_reset_crop_policy();
		return libretro_cache_crop(crop);
	}

	SDL_Surface* surface = get_amiga_surface(0);
	if (!surface || surface->w <= 0 || surface->h <= 0) {
		libretro_reset_crop_policy();
		return libretro_cache_crop(crop);
	}

	if (crop_mode != libretro_crop_mode::auto_crop) {
		libretro_reset_submitted_crop();
		libretro_disable_core_auto_crop();
		if (libretro_fixed_crop_from_surface(surface, crop_mode, crop))
			return libretro_cache_crop(crop);
		return libretro_cache_crop(crop);
	}
	if (libretro_preserves_rp9_manifest_crop()) {
		libretro_reset_submitted_crop();
		libretro_crop_from_manual_prefs(surface, crop);
		return libretro_cache_crop(crop);
	}

	// WHDLoad/autoload paths can apply title-specific graphics settings after
	// the core option dirty pass has already run. Keep the libretro crop option
	// authoritative so it continues to use the native autocrop path.
	libretro_enable_core_auto_crop();

	if (currprefs.gfx_auto_crop) {
		auto_crop_image();
		if (libretro_crop_from_renderer(surface, crop)) {
			libretro_trim_black_crop_edges(surface, crop);
			libretro_expand_crop_to_visible_content(surface, crop);
			libretro_expand_crop_to_minimum_frame(surface, crop);
			crop = libretro_stabilize_auto_crop(surface, crop);
			if (!libretro_crop_used_renderer) {
				libretro_crop_state = {};
				libretro_crop_last_hres = 0;
				libretro_crop_last_vres = 0;
				libretro_crop_last_is_ntsc = false;
				libretro_crop_used_renderer = true;
			}
			return libretro_cache_crop(crop);
		}
	}
	if (libretro_crop_used_renderer) {
		libretro_crop_state = {};
		libretro_crop_last_hres = 0;
		libretro_crop_last_vres = 0;
		libretro_crop_last_is_ntsc = false;
		libretro_crop_used_renderer = false;
	}

	int cw = 0, ch = 0, cx = 0, cy = 0, crealh = 0;
	int hres = currprefs.gfx_resolution;
	int vres = currprefs.gfx_vresolution;
	get_custom_limits(&cw, &ch, &cx, &cy, &crealh, &hres, &vres);

	const bool is_ntsc = (vblank_hz > 55.0f);
	const bool reset_policy = libretro_crop_last_hres != hres
		|| libretro_crop_last_vres != vres
		|| libretro_crop_last_is_ntsc != is_ntsc;
	SDL_Rect crop_rect = { cx, cy, cw, ch };
	apply_auto_crop_policy(surface, crop_rect, hres, vres, is_ntsc, libretro_crop_state, reset_policy);
	libretro_crop_last_hres = hres;
	libretro_crop_last_vres = vres;
	libretro_crop_last_is_ntsc = is_ntsc;

	cx = crop_rect.x;
	cy = crop_rect.y;
	cw = crop_rect.w;
	ch = crop_rect.h;
	if (cw <= 0 || ch <= 0)
		return libretro_cache_crop(crop);

	int width, height;
	auto_crop_display_dimensions(cw, ch, hres, vres, is_ntsc, width, height);

	crop.x = cx;
	crop.y = cy;
	crop.w = cw;
	crop.h = ch;
	crop.aspect = (height > 0) ? static_cast<float>(width) / static_cast<float>(height) : 0.0f;
	crop.active = true;
	libretro_trim_black_crop_edges(surface, crop);
	libretro_expand_crop_to_visible_content(surface, crop);
	libretro_expand_crop_to_minimum_frame(surface, crop);
	crop = libretro_stabilize_auto_crop(surface, crop);
	return libretro_cache_crop(crop);
}

static int parse_audio_rate_value(const char* value)
{
	if (!value || strcmp(value, "auto") == 0)
		return 44100;
	const int rate = atoi(value);
	return rate > 0 ? rate : 44100;
}

static int audio_rate_for_av_info()
{
	if (!cached_audio_rate.empty())
		return cached_audio_rate_value;
	return parse_audio_rate_value(get_option_value("amiberry_audio_rate"));
}

static void snapshot_core_options()
{
	const char* model = get_option_value("amiberry_model");
	cached_model = model ? model : "";
	const char* kick = get_option_value("amiberry_kickstart");
	cached_kickstart_override = kick ? kick : "";
	const char* cpu_model = get_option_value("amiberry_cpu_model");
	cached_cpu_model = cpu_model ? cpu_model : "";
	const char* chipset = get_option_value("amiberry_chipset");
	cached_chipset = chipset ? chipset : "";
	const char* chipset_aga = get_option_value("amiberry_chipset_aga");
	cached_chipset_aga = chipset_aga ? chipset_aga : "";
	const char* audio_rate = get_option_value("amiberry_audio_rate");
	cached_audio_rate = audio_rate ? audio_rate : "";
	cached_audio_rate_value = parse_audio_rate_value(audio_rate);
	const char* audio_interpol = get_option_value("amiberry_audio_interpolation");
	cached_audio_interpol = audio_interpol ? audio_interpol : "";
	const char* snd_filter = get_option_value("amiberry_sound_filter");
	cached_sound_filter = snd_filter ? snd_filter : "";
	const char* stereo_sep = get_option_value("amiberry_stereo_separation");
	cached_stereo_sep = stereo_sep ? stereo_sep : "";
	const char* floppy_spd = get_option_value("amiberry_floppy_speed");
	cached_floppy_speed = floppy_spd ? floppy_spd : "";
	const char* vid_std = get_option_value("amiberry_video_standard");
	cached_video_standard = vid_std ? vid_std : "";
}

static const char* cached_chipset_value()
{
	const bool aga_model = is_aga_model_name(cached_model.empty() ? nullptr : cached_model.c_str());
	const std::string& value = aga_model ? cached_chipset_aga : cached_chipset;
	if (value.empty())
		return nullptr;
	return value.c_str();
}

static bool resolve_kickstart_override_value(const char* opt, char* out, size_t out_size)
{
	if (!opt || !*opt || strcmp(opt, "auto") == 0)
		return false;

	std::string path = opt;
	if (!path_is_absolute(path)) {
		if (system_dir.empty())
			return false;
		path = path_join(system_dir, path);
	}
	if (!file_readable(path.c_str())) {
		if (log_cb)
			log_cb(RETRO_LOG_WARN, "Kickstart override not found: %s\n", path.c_str());
		return false;
	}
	strncpy(out, path.c_str(), out_size - 1);
	out[out_size - 1] = '\0';
	return true;
}

static bool resolve_kickstart_override(char* out, size_t out_size)
{
	return resolve_kickstart_override_value(get_option_value("amiberry_kickstart"), out, out_size);
}

static unsigned device_from_option(const char* value, unsigned fallback)
{
	if (!value)
		return fallback;
	if (strcmp(value, "mouse") == 0)
		return RETRO_DEVICE_MOUSE;
	if (strcmp(value, "joystick") == 0 || strcmp(value, "joypad") == 0)
		return RETRO_DEVICE_JOYPAD;
	if (strcmp(value, "none") == 0)
		return RETRO_DEVICE_NONE;
	return fallback;
}

static bool option_enabled(const char* value)
{
	return value && (strcmp(value, "enabled") == 0 || strcmp(value, "on") == 0 || strcmp(value, "1") == 0);
}

static int option_to_int(const char* value, int fallback)
{
	if (!value || !*value)
		return fallback;
	return atoi(value);
}

static int vsync_setting_from_option(const char* value)
{
	if (!value || strcmp(value, "disabled") == 0)
		return 0;
	if (strcmp(value, "standard") == 0)
		return 1;
	if (strcmp(value, "standard_50") == 0)
		return 2;
	return 0;
}

static float get_core_refresh_rate()
{
	// Libretro frontend timing must stay stable across native Amiga mode
	// changes. The emulator's vblank_hz can legitimately vary between short,
	// long, and interlaced fields; publishing those small changes via
	// SET_SYSTEM_AV_INFO makes RetroArch reinitialize audio/video.
	return currprefs.ntscmode ? 60.0f : 50.0f;
}

static double libretro_audio_deficit_frames = 0.0;
static std::atomic<bool> libretro_frontend_audio_active{false};
static std::atomic<unsigned> libretro_frontend_audio_occupancy{100};
static std::atomic<bool> libretro_frontend_audio_underrun_likely{false};
static unsigned libretro_frontend_audio_underrun_log_skip = 0;

// Smoothing FIFO between the Amiga audio engine and the libretro frontend.
// The engine flushes audio in fixed 768-frame chunks that do not align with
// the video-frame boundary, producing a 768/1536 sawtooth in the per-frame
// sample count. The standalone build absorbs this in the SDL host audio queue;
// libretro has no such queue, so we buffer here and emit a steady ~samples-per
// -frame each video frame. This mirrors what SDL does for the standalone path.
static std::vector<int16_t> libretro_audio_fifo;   // interleaved stereo S16
static double libretro_audio_emit_frac = 0.0;
static int16_t libretro_audio_last_left = 0;
static int16_t libretro_audio_last_right = 0;
static bool libretro_audio_have_last_sample = false;
static uint64_t libretro_audio_trace_frame = 0;
static unsigned libretro_audio_trace_min_fifo = UINT_MAX;
static unsigned libretro_audio_trace_max_fifo = 0;
static unsigned libretro_audio_trace_min_emit = UINT_MAX;
static unsigned libretro_audio_trace_max_emit = 0;
static unsigned libretro_audio_trace_padding = 0;
static unsigned libretro_audio_trace_backpressure = 0;
static unsigned libretro_audio_trace_underruns = 0;
static int libretro_audio_trace_max_step = 0;

static bool libretro_audio_trace_enabled()
{
	const char* env = getenv("AMIBERRY_LIBRETRO_AUDIO_TRACE");
	return env && strcmp(env, "1") == 0;
}

static void libretro_audio_trace_samples(const int16_t* stereo_frames, size_t frames)
{
	if (!libretro_audio_trace_enabled() || !stereo_frames || frames == 0)
		return;

	int prev_left = libretro_audio_have_last_sample ? libretro_audio_last_left : stereo_frames[0];
	int prev_right = libretro_audio_have_last_sample ? libretro_audio_last_right : stereo_frames[1];
	for (size_t i = 0; i < frames; i++) {
		const int left = stereo_frames[i * 2];
		const int right = stereo_frames[i * 2 + 1];
		libretro_audio_trace_max_step = std::max(libretro_audio_trace_max_step, std::abs(left - prev_left));
		libretro_audio_trace_max_step = std::max(libretro_audio_trace_max_step, std::abs(right - prev_right));
		prev_left = left;
		prev_right = right;
	}
}

static void libretro_audio_trace_frame_done(unsigned fifo_frames, unsigned emitted_frames)
{
	if (!libretro_audio_trace_enabled())
		return;

	libretro_audio_trace_frame++;
	libretro_audio_trace_min_fifo = std::min(libretro_audio_trace_min_fifo, fifo_frames);
	libretro_audio_trace_max_fifo = std::max(libretro_audio_trace_max_fifo, fifo_frames);
	libretro_audio_trace_min_emit = std::min(libretro_audio_trace_min_emit, emitted_frames);
	libretro_audio_trace_max_emit = std::max(libretro_audio_trace_max_emit, emitted_frames);
	if ((libretro_audio_trace_frame % 300) != 0)
		return;

	const unsigned min_fifo = libretro_audio_trace_min_fifo == UINT_MAX ? 0 : libretro_audio_trace_min_fifo;
	const unsigned min_emit = libretro_audio_trace_min_emit == UINT_MAX ? 0 : libretro_audio_trace_min_emit;
	libretro_debug_log("audio trace: frame=%llu fifo=%u..%u emit=%u..%u maxstep=%d padding=%u backpressure=%u underrun=%u occ=%u deficit=%.2f\n",
		static_cast<unsigned long long>(libretro_audio_trace_frame),
		min_fifo, libretro_audio_trace_max_fifo,
		min_emit, libretro_audio_trace_max_emit,
		libretro_audio_trace_max_step,
		libretro_audio_trace_padding,
		libretro_audio_trace_backpressure,
		libretro_audio_trace_underruns,
		libretro_frontend_audio_occupancy.load(std::memory_order_relaxed),
		libretro_audio_deficit_frames);
	libretro_audio_trace_min_fifo = UINT_MAX;
	libretro_audio_trace_max_fifo = 0;
	libretro_audio_trace_min_emit = UINT_MAX;
	libretro_audio_trace_max_emit = 0;
	libretro_audio_trace_padding = 0;
	libretro_audio_trace_backpressure = 0;
	libretro_audio_trace_underruns = 0;
	libretro_audio_trace_max_step = 0;
}

static void libretro_audio_note_emitted(const int16_t* stereo_frames, size_t frames)
{
	if (!stereo_frames || frames == 0)
		return;

	libretro_audio_trace_samples(stereo_frames, frames);
	const size_t last = (frames - 1) * 2;
	libretro_audio_last_left = stereo_frames[last];
	libretro_audio_last_right = stereo_frames[last + 1];
	libretro_audio_have_last_sample = true;
}

static void libretro_fill_audio_padding(int16_t* stereo_frames, unsigned frames)
{
	if (!frames || !stereo_frames)
		return;

	if (!libretro_audio_have_last_sample) {
		std::fill(stereo_frames, stereo_frames + static_cast<size_t>(frames) * 2, 0);
		return;
	}

	const int start_left = libretro_audio_last_left;
	const int start_right = libretro_audio_last_right;
	for (unsigned i = 0; i < frames; i++) {
		const int remaining = static_cast<int>(frames - i);
		const int denom = static_cast<int>(frames) + 1;
		stereo_frames[i * 2] = static_cast<int16_t>(start_left * remaining / denom);
		stereo_frames[i * 2 + 1] = static_cast<int16_t>(start_right * remaining / denom);
	}
}

void libretro_audio_enqueue(const int16_t* stereo_frames, unsigned frames)
{
	if (!frames || !stereo_frames)
		return;
	libretro_audio_fifo.insert(libretro_audio_fifo.end(),
		stereo_frames, stereo_frames + static_cast<size_t>(frames) * 2);
}

void libretro_audio_reset(void)
{
	libretro_audio_fifo.clear();
	libretro_audio_emit_frac = 0.0;
	libretro_audio_deficit_frames = 0.0;
	libretro_audio_last_left = 0;
	libretro_audio_last_right = 0;
	libretro_audio_have_last_sample = false;
	libretro_frontend_audio_underrun_likely.store(false, std::memory_order_relaxed);
	libretro_audio_trace_frame = 0;
	libretro_audio_trace_min_fifo = UINT_MAX;
	libretro_audio_trace_max_fifo = 0;
	libretro_audio_trace_min_emit = UINT_MAX;
	libretro_audio_trace_max_emit = 0;
	libretro_audio_trace_padding = 0;
	libretro_audio_trace_backpressure = 0;
	libretro_audio_trace_underruns = 0;
	libretro_audio_trace_max_step = 0;
}

// Emit one video frame worth of audio from the FIFO, steering the queue toward
// a small target depth so the output stays close to a constant samples-per-frame
// instead of the raw sawtooth. Called once per retro_run after the core fiber
// has produced the frame's audio.
static void libretro_drain_audio_frame()
{
	if (!audio_batch_cb && !audio_cb) {
		libretro_audio_fifo.clear();
		return;
	}

	const float refresh_rate = get_core_refresh_rate();
	const int audio_rate = audio_rate_for_av_info();
	if (refresh_rate <= 1.0f || audio_rate <= 0)
		return;

	const double per_frame = static_cast<double>(audio_rate) / refresh_rate;
	const size_t avail = libretro_audio_fifo.size() / 2;

	// Keep ~1.5 video frames buffered as a shock absorber and steer gently
	// toward it. The correction is small (tens of samples), so per-frame output
	// stays smooth while average throughput still tracks the core's true rate.
	const double target_depth = per_frame * 1.5;
	double emit = per_frame + (static_cast<double>(avail) - target_depth) * 0.05;
	if (libretro_frontend_audio_active.load(std::memory_order_relaxed)
		&& libretro_frontend_audio_underrun_likely.load(std::memory_order_relaxed)
		&& avail > static_cast<size_t>(per_frame)) {
		const unsigned occupancy = libretro_frontend_audio_occupancy.load(std::memory_order_relaxed);
		const double low = static_cast<double>(50U - std::min(occupancy, 50U)) / 50.0;
		const double boost = per_frame * (0.15 + low * 0.35);
		emit += std::min(boost, static_cast<double>(avail) - per_frame);
	}
	libretro_audio_emit_frac += emit;

	long want = static_cast<long>(libretro_audio_emit_frac);
	if (want < 0)
		want = 0;
	libretro_audio_emit_frac -= want;
	if (static_cast<size_t>(want) > avail) {
		want = static_cast<long>(avail);
		libretro_audio_emit_frac = 0.0;
	}
	if (want <= 0)
		return;

	unsigned emitted = 0;
	if (audio_batch_cb) {
		size_t done = 0;
		while (done < static_cast<size_t>(want)) {
			const size_t chunk = std::min(static_cast<size_t>(want) - done, static_cast<size_t>(2048));
			const size_t accepted = audio_batch_cb(libretro_audio_fifo.data() + done * 2, chunk);
			libretro_audio_note_emitted(libretro_audio_fifo.data() + done * 2, accepted);
			libretro_audio_frames_this_run += static_cast<unsigned>(accepted);
			emitted += static_cast<unsigned>(accepted);
			done += accepted;
			if (accepted < chunk) {
				libretro_audio_trace_backpressure++;
				break;   // frontend back-pressure; keep the rest for next frame
			}
		}
		libretro_audio_fifo.erase(libretro_audio_fifo.begin(),
			libretro_audio_fifo.begin() + done * 2);
	} else {
		for (long i = 0; i < want; i++)
			audio_cb(libretro_audio_fifo[i * 2], libretro_audio_fifo[i * 2 + 1]);
		libretro_audio_note_emitted(libretro_audio_fifo.data(), static_cast<size_t>(want));
		libretro_audio_frames_this_run += static_cast<unsigned>(want);
		emitted = static_cast<unsigned>(want);
		libretro_audio_fifo.erase(libretro_audio_fifo.begin(),
			libretro_audio_fifo.begin() + static_cast<size_t>(want) * 2);
	}
	libretro_audio_trace_frame_done(static_cast<unsigned>(avail), emitted);
}

static void libretro_emit_audio_starvation_guard()
{
	if (!audio_batch_cb && !audio_cb)
		return;

	const float refresh_rate = get_core_refresh_rate();
	const int audio_rate = audio_rate_for_av_info();
	if (refresh_rate <= 1.0f || audio_rate <= 0)
		return;

	const double expected_frames = static_cast<double>(audio_rate) / refresh_rate;
	libretro_audio_deficit_frames += expected_frames;
	libretro_audio_deficit_frames -= libretro_audio_frames_this_run;
	const double max_deferred_frames = expected_frames * 2.0;

	if (libretro_audio_deficit_frames < -max_deferred_frames)
		libretro_audio_deficit_frames = -max_deferred_frames;
	if (libretro_audio_deficit_frames > max_deferred_frames * 4.0)
		libretro_audio_deficit_frames = max_deferred_frames * 4.0;

	if (libretro_audio_deficit_frames <= max_deferred_frames)
		return;

	// The FIFO drain handles normal pacing and small long-term drift while real
	// audio is flowing. Do not repay that debt with synthetic padding, because
	// repeated ramp-to-zero inserts are audible on sustained music.
	if (libretro_audio_frames_this_run > 0) {
		libretro_audio_deficit_frames = max_deferred_frames;
		return;
	}

	unsigned missing_frames = static_cast<unsigned>(libretro_audio_deficit_frames - max_deferred_frames);
	while (missing_frames > 0) {
		const unsigned chunk = std::min(missing_frames, 1024U);
		int16_t padding[1024 * 2];
		libretro_fill_audio_padding(padding, chunk);
		if (audio_batch_cb) {
			const size_t accepted = audio_batch_cb(padding, chunk);
			if (accepted == 0)
				break;
			libretro_audio_note_emitted(padding, accepted);
			libretro_audio_frames_this_run += static_cast<unsigned>(accepted);
			libretro_audio_trace_padding += static_cast<unsigned>(accepted);
			libretro_audio_deficit_frames -= accepted;
			if (accepted < chunk)
				break;
			missing_frames -= chunk;
		} else {
			for (unsigned i = 0; i < chunk; i++)
				audio_cb(padding[i * 2], padding[i * 2 + 1]);
			libretro_audio_note_emitted(padding, chunk);
			libretro_audio_frames_this_run += chunk;
			libretro_audio_trace_padding += chunk;
			libretro_audio_deficit_frames -= chunk;
			missing_frames -= chunk;
		}
	}
}

static int mousemap_from_option(const char* value)
{
	if (!value)
		return 0;
	if (strcmp(value, "port1") == 0)
		return 1;
	if (strcmp(value, "port2") == 0)
		return 2;
	if (strcmp(value, "both") == 0)
		return 3;
	return 0;
}

#ifdef WITH_MIDI
static std::string last_midi_output;

static void apply_libretro_midi_options(void)
{
	const char* midi_opt = get_option_value("amiberry_midi_output");
	const std::string midi_val = midi_opt ? midi_opt : "disabled";

	if (midi_val == last_midi_output)
		return;
	last_midi_output = midi_val;

	if (midi_val == "libretro") {
		_tcscpy(changed_prefs.midioutdev, _T("Libretro MIDI"));
	}
#ifdef WITH_MIDIEMU
	else if (midi_val == "munt_mt32") {
		_tcscpy(changed_prefs.midioutdev, _T("Munt MT-32"));
	} else if (midi_val == "munt_cm32l") {
		_tcscpy(changed_prefs.midioutdev, _T("Munt CM-32L"));
	}
#endif
	else {
		changed_prefs.midioutdev[0] = 0;
	}
}
#endif

static void apply_port_device(struct uae_prefs* prefs, unsigned port, unsigned device, int joy_index)
{
	const TCHAR* name = _T("none");
	int mode = -1;
	TCHAR joy_name[8];
	const unsigned base_device = device & RETRO_DEVICE_MASK;
	if (base_device == RETRO_DEVICE_MOUSE) {
		name = _T("mouse");
		mode = JSEM_MODE_MOUSE;
	} else if (base_device == RETRO_DEVICE_JOYPAD || base_device == RETRO_DEVICE_ANALOG) {
		if (joy_index < 0 || joy_index > 3)
			joy_index = static_cast<int>(port);
		_sntprintf(joy_name, sizeof joy_name, _T("joy%d"), joy_index);
		name = joy_name;
		mode = device == RETRO_DEVICE_AMIGA_CD32PAD ? JSEM_MODE_JOYSTICK_CD32 : JSEM_MODE_JOYSTICK;
	}
	inputdevice_joyport_config(prefs, name, nullptr, static_cast<int>(port), mode, -1, 0, true);
}

static bool parse_joyport_order(const char* value, int out[2])
{
	out[0] = 0;
	out[1] = 1;
	if (!value || strcmp(value, "auto") == 0)
		return false;
	if (!value[0] || !value[1])
		return false;
	if (value[0] < '1' || value[0] > '4' || value[1] < '1' || value[1] > '4')
		return false;
	if (value[0] == value[1])
		return false;
	out[0] = value[0] - '1';
	out[1] = value[1] - '1';
	return true;
}

static void apply_libretro_statusline_options(void)
{
	const bool enabled = option_enabled(get_option_value("amiberry_statusline"));
	const int size = option_to_int(get_option_value("amiberry_statusline_size"), 1);
	const int mult = std::min(std::max(size, 1), 4) * 100;

	const int leds = enabled ? (STATUSLINE_CHIPSET | STATUSLINE_RTG) : 0;
	currprefs.leds_on_screen = leds;
	changed_prefs.leds_on_screen = leds;
	for (int i = 0; i < 2; i++) {
		currprefs.leds_on_screen_multiplier[i] = mult;
		changed_prefs.leds_on_screen_multiplier[i] = mult;
	}
}
// Frontend joypad action space, shared by poll_input()'s gameplay routing
// and apply_libretro_osk_options(): a toggle button only works if the
// frontend can actually press it.
struct JoypadMap {
	unsigned retro_id;
	int sdl_button;
	const char* name;
};
static const JoypadMap joypad_map[] = {
	{ RETRO_DEVICE_ID_JOYPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_UP, "dpad_up" },
	{ RETRO_DEVICE_ID_JOYPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN, "dpad_down" },
	{ RETRO_DEVICE_ID_JOYPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_LEFT, "dpad_left" },
	{ RETRO_DEVICE_ID_JOYPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, "dpad_right" },
	{ RETRO_DEVICE_ID_JOYPAD_B, SDL_CONTROLLER_BUTTON_A, "b" },
	{ RETRO_DEVICE_ID_JOYPAD_A, SDL_CONTROLLER_BUTTON_B, "a" },
	{ RETRO_DEVICE_ID_JOYPAD_Y, SDL_CONTROLLER_BUTTON_X, "y" },
	{ RETRO_DEVICE_ID_JOYPAD_X, SDL_CONTROLLER_BUTTON_Y, "x" },
	{ RETRO_DEVICE_ID_JOYPAD_SELECT, SDL_CONTROLLER_BUTTON_BACK, "select" },
	{ RETRO_DEVICE_ID_JOYPAD_START, SDL_CONTROLLER_BUTTON_START, "start" },
	{ RETRO_DEVICE_ID_JOYPAD_L, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, "l1" },
	{ RETRO_DEVICE_ID_JOYPAD_R, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, "r1" },
	{ RETRO_DEVICE_ID_JOYPAD_L3, SDL_CONTROLLER_BUTTON_LEFTSTICK, "l3" },
	{ RETRO_DEVICE_ID_JOYPAD_R3, SDL_CONTROLLER_BUTTON_RIGHTSTICK, "r3" }
};

static bool libretro_joypad_supports_button(const SDL_GamepadButton button)
{
	for (const auto& mapping : joypad_map)
		if (mapping.sdl_button == button)
			return true;
	return false;
}

// Explicit gamepad toggle for the on-screen keyboard, installed by
// apply_libretro_osk_options(). The libretro poll path has no SDL event
// loop, so the native vkbd_button checks (amiberry.cpp) never run here;
// poll_input() consumes the matching button and enqueues AKS_OSK instead.
static SDL_GamepadButton libretro_vkbd_button = SDL_CONTROLLER_BUTTON_INVALID;

static void apply_libretro_osk_options(void)
{
	const bool enabled = option_enabled(get_option_value("amiberry_on_screen_keyboard"));
	currprefs.vkbd_enabled = enabled;
	changed_prefs.vkbd_enabled = enabled;
	if (!enabled) {
		// Shutdown releases pressed keys and sticky modifiers immediately. A
		// visibility-only hide intentionally preserves sticky modifiers.
		libretro_vkbd_button = SDL_CONTROLLER_BUTTON_INVALID;
		imgui_osk_shutdown();
		return;
	}

	// Install the configured gamepad toggle (default "leftstick" in the
	// libretro build; a loaded .uae config may override it). The libretro
	// poll path has no SDL event loop, so only a gamepad binding can drive
	// the toggle here; anything that doesn't resolve to a pressable joypad
	// button falls back to the default toggle so the OSK stays reachable:
	// - a keyboard hotkey like "F12" or "A" doesn't resolve at all (the
	//   lookup only knows joypad button names, and the letter key "A" is
	//   not read as the South button SDL names "a"), and
	// - the standalone default "guide" is not in the frontend joypad action
	//   space.
	SDL_GamepadButton toggle = currprefs.vkbd_toggle[0]
		? gamepad_button_from_config(currprefs.vkbd_toggle)
		: SDL_CONTROLLER_BUTTON_INVALID;
	if (currprefs.vkbd_toggle[0] &&
		(toggle == SDL_CONTROLLER_BUTTON_INVALID || !libretro_joypad_supports_button(toggle))) {
		if (log_cb)
			log_cb(RETRO_LOG_WARN, "OSK toggle '%s' is not a pressable joypad button; using left stick\n",
				currprefs.vkbd_toggle);
		toggle = SDL_CONTROLLER_BUTTON_LEFTSTICK;
	}
	libretro_vkbd_button = toggle;
	// Mirror native graphics initialization so .uae OSK presentation prefs
	// still apply in a frontend without an ImGui context.
	imgui_osk_init();
	imgui_osk_set_transparency(
		(currprefs.vkbd_transparency > 0)
			? static_cast<float>(currprefs.vkbd_transparency) / 100.0f
			: 0.85f);
	imgui_osk_set_language(currprefs.vkbd_language);
	imgui_osk_set_numpad(currprefs.vkbd_numpad);
}
static void apply_libretro_input_options(void)
{
	if (!libretro_input_ports_applied) {
		const bool config_content = path_extension_lower(game_path) == "uae";
		for (unsigned port = 0; port < 2; port++)
			config_cd32_port[port] = config_content && currprefs.jports[port].mode == JSEM_MODE_JOYSTICK_CD32;
	}

	unsigned desired_port_device[2] = {
		device_from_option(get_option_value("amiberry_port0_device"), frontend_port_device[0] & RETRO_DEVICE_MASK),
		device_from_option(get_option_value("amiberry_port1_device"), frontend_port_device[1] & RETRO_DEVICE_MASK)
	};

	int desired_joyport_order[2] = { libretro_joyport_order[0], libretro_joyport_order[1] };
	const bool joyport_order_explicit = parse_joyport_order(get_option_value("amiberry_joyport_order"), desired_joyport_order);
	if (!joyport_order_explicit) {
		const unsigned base0 = desired_port_device[0] & RETRO_DEVICE_MASK;
		const unsigned base1 = desired_port_device[1] & RETRO_DEVICE_MASK;
		if (base0 == RETRO_DEVICE_JOYPAD && base1 != RETRO_DEVICE_JOYPAD) {
			desired_joyport_order[0] = 0;
			desired_joyport_order[1] = 1;
		} else if (base1 == RETRO_DEVICE_JOYPAD && base0 != RETRO_DEVICE_JOYPAD) {
			desired_joyport_order[0] = 1;
			desired_joyport_order[1] = 0;
		} else {
			desired_joyport_order[0] = 0;
			desired_joyport_order[1] = 1;
		}
	}

	const bool swap_ports = option_enabled(get_option_value("amiberry_swap_ports"));
	const bool input_log_file_enabled = option_enabled(get_option_value("amiberry_input_log"));
	const int deadzone = option_to_int(get_option_value("amiberry_joy_deadzone"), 33);
	const int sensitivity = option_to_int(get_option_value("amiberry_analog_sensitivity"), 18);
	const char* analog_value = get_option_value("amiberry_analog");
	const bool analog_enabled = !analog_value || option_enabled(analog_value);
	const int vsync_setting = vsync_setting_from_option(get_option_value("amiberry_internal_vsync"));
	const int mousemap_mask = mousemap_from_option(get_option_value("amiberry_joy_as_mouse"));
	const int mousemap0 = (mousemap_mask & 1) ? 1 : 0;
	const int mousemap1 = (mousemap_mask & 2) ? 1 : 0;

	if (swap_ports) {
		const unsigned tmp = desired_port_device[0];
		desired_port_device[0] = desired_port_device[1];
		desired_port_device[1] = tmp;
		const int tmp_order = desired_joyport_order[0];
		desired_joyport_order[0] = desired_joyport_order[1];
		desired_joyport_order[1] = tmp_order;
	}

	// Core options describe Amiga ports; the frontend subtype belongs to the
	// controller routed to that port, not to the Amiga port with the same index.
	for (unsigned port = 0; port < 2; port++) {
		const unsigned base = desired_port_device[port];
		if (base != RETRO_DEVICE_JOYPAD && base != RETRO_DEVICE_ANALOG)
			continue;
		const int joy = desired_joyport_order[port];
		const unsigned frontend_device = joy < 2 ? frontend_port_device[joy] : RETRO_DEVICE_JOYPAD;
		if (frontend_device == RETRO_DEVICE_AMIGA_CD32PAD ||
			(config_cd32_port[port] && frontend_device != RETRO_DEVICE_AMIGA_JOYSTICK))
			desired_port_device[port] = RETRO_DEVICE_AMIGA_CD32PAD;
	}

	const bool ports_changed = !libretro_input_ports_applied ||
		desired_port_device[0] != libretro_port_device[0] ||
		desired_port_device[1] != libretro_port_device[1] ||
		swap_ports != last_swap_ports;
	const bool order_changed = (desired_joyport_order[0] != libretro_joyport_order[0]) ||
		(desired_joyport_order[1] != libretro_joyport_order[1]);
	const bool deadzone_changed = deadzone != last_deadzone;
	const bool sensitivity_changed = sensitivity != last_sensitivity;
	const bool mousemap_changed = mousemap0 != currprefs.jports[0].mousemap ||
		mousemap1 != currprefs.jports[1].mousemap;
	const bool analog_changed = analog_enabled != libretro_analog_enabled;
	const bool vsync_changed = vsync_setting != last_vsync_setting;

	if (input_log_file_enabled != last_input_log_file) {
		update_input_log_file(input_log_file_enabled);
		last_input_log_file = input_log_file_enabled;
	}

	if (ports_changed || order_changed || deadzone_changed || sensitivity_changed || mousemap_changed || analog_changed || vsync_changed) {
		libretro_input_ports_applied = true;
		libretro_port_device[0] = desired_port_device[0];
		libretro_port_device[1] = desired_port_device[1];
		libretro_joyport_order[0] = desired_joyport_order[0];
		libretro_joyport_order[1] = desired_joyport_order[1];
		last_swap_ports = swap_ports;
		last_deadzone = deadzone;
		last_sensitivity = sensitivity;
		libretro_analog_enabled = analog_enabled;
		last_vsync_setting = vsync_setting;

		changed_prefs.input_joymouse_deadzone = deadzone;
		changed_prefs.input_joystick_deadzone = deadzone;
		changed_prefs.input_analog_joystick_mult = sensitivity;
		currprefs.input_joymouse_deadzone = deadzone;
		currprefs.input_joystick_deadzone = deadzone;
		currprefs.input_analog_joystick_mult = sensitivity;

		if (vsync_changed) {
			int gfx_vsync = 0;
			int gfx_vsyncmode = 0;
			switch (vsync_setting) {
			case 1:
				gfx_vsync = 1;
				gfx_vsyncmode = 0;
				break;
			case 2:
				gfx_vsync = 2;
				gfx_vsyncmode = 0;
				break;
			default:
				gfx_vsync = 0;
				gfx_vsyncmode = 0;
				break;
			}
			changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_vsync = gfx_vsync;
			changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_vsyncmode = gfx_vsyncmode;
			changed_prefs.gfx_apmode[APMODE_RTG].gfx_vsync = gfx_vsync;
			changed_prefs.gfx_apmode[APMODE_RTG].gfx_vsyncmode = gfx_vsyncmode;
			currprefs.gfx_apmode[APMODE_NATIVE].gfx_vsync = gfx_vsync;
			currprefs.gfx_apmode[APMODE_NATIVE].gfx_vsyncmode = gfx_vsyncmode;
			currprefs.gfx_apmode[APMODE_RTG].gfx_vsync = gfx_vsync;
			currprefs.gfx_apmode[APMODE_RTG].gfx_vsyncmode = gfx_vsyncmode;
			set_config_changed();
		}

		changed_prefs.jports[0].mousemap = mousemap0;
		changed_prefs.jports[1].mousemap = mousemap1;
		currprefs.jports[0].mousemap = mousemap0;
		currprefs.jports[1].mousemap = mousemap1;

		apply_port_device(&changed_prefs, 0, desired_port_device[0], desired_joyport_order[0]);
		apply_port_device(&changed_prefs, 1, desired_port_device[1], desired_joyport_order[1]);
		apply_port_device(&currprefs, 0, desired_port_device[0], desired_joyport_order[0]);
		apply_port_device(&currprefs, 1, desired_port_device[1], desired_joyport_order[1]);

		inputdevice_updateconfig(&changed_prefs, &currprefs);
	}
}

static void keyboard_cb(bool down, unsigned keycode, uint32_t character, uint16_t mod)
{
	if (keycode < RETROK_LAST) {
		if (key_state[keycode] == down)
			return;
		key_state[keycode] = down;
	}
	if (log_cb && input_log_enabled)
		log_cb(RETRO_LOG_INFO, "input kbd %s key=%u mod=0x%x char=0x%x\n",
			down ? "down" : "up", keycode, mod, character);
	input_log_file_write("input kbd %s key=%u mod=0x%x char=0x%x\n",
		down ? "down" : "up", keycode, mod, character);

	int scancode = 0;
	switch (keycode)
	{
	case RETROK_BACKSPACE: scancode = SDL_SCANCODE_BACKSPACE; break;
	case RETROK_TAB: scancode = SDL_SCANCODE_TAB; break;
	case RETROK_RETURN: scancode = SDL_SCANCODE_RETURN; break;
	case RETROK_PAUSE: scancode = SDL_SCANCODE_PAUSE; break;
	case RETROK_ESCAPE: scancode = SDL_SCANCODE_ESCAPE; break;
	case RETROK_SPACE: scancode = SDL_SCANCODE_SPACE; break;
	case RETROK_COMMA: scancode = SDL_SCANCODE_COMMA; break;
	case RETROK_MINUS: scancode = SDL_SCANCODE_MINUS; break;
	case RETROK_PERIOD: scancode = SDL_SCANCODE_PERIOD; break;
	case RETROK_SLASH: scancode = SDL_SCANCODE_SLASH; break;
	case RETROK_0: scancode = SDL_SCANCODE_0; break;
	case RETROK_1: scancode = SDL_SCANCODE_1; break;
	case RETROK_2: scancode = SDL_SCANCODE_2; break;
	case RETROK_3: scancode = SDL_SCANCODE_3; break;
	case RETROK_4: scancode = SDL_SCANCODE_4; break;
	case RETROK_5: scancode = SDL_SCANCODE_5; break;
	case RETROK_6: scancode = SDL_SCANCODE_6; break;
	case RETROK_7: scancode = SDL_SCANCODE_7; break;
	case RETROK_8: scancode = SDL_SCANCODE_8; break;
	case RETROK_9: scancode = SDL_SCANCODE_9; break;
	case RETROK_SEMICOLON: scancode = SDL_SCANCODE_SEMICOLON; break;
	case RETROK_EQUALS: scancode = SDL_SCANCODE_EQUALS; break;
	case RETROK_LEFTBRACKET: scancode = SDL_SCANCODE_LEFTBRACKET; break;
	case RETROK_BACKSLASH: scancode = SDL_SCANCODE_BACKSLASH; break;
	case RETROK_RIGHTBRACKET: scancode = SDL_SCANCODE_RIGHTBRACKET; break;
	case RETROK_QUOTE: scancode = SDL_SCANCODE_APOSTROPHE; break;
	// The ISO key next to left Shift: RetroArch sends OEM_102, other
	// front ends send LESS.
	case RETROK_LESS:
	case RETROK_OEM_102: scancode = SDL_SCANCODE_NONUSBACKSLASH; break;
	case RETROK_BACKQUOTE: scancode = SDL_SCANCODE_GRAVE; break;
	case RETROK_a: scancode = SDL_SCANCODE_A; break;
	case RETROK_b: scancode = SDL_SCANCODE_B; break;
	case RETROK_c: scancode = SDL_SCANCODE_C; break;
	case RETROK_d: scancode = SDL_SCANCODE_D; break;
	case RETROK_e: scancode = SDL_SCANCODE_E; break;
	case RETROK_f: scancode = SDL_SCANCODE_F; break;
	case RETROK_g: scancode = SDL_SCANCODE_G; break;
	case RETROK_h: scancode = SDL_SCANCODE_H; break;
	case RETROK_i: scancode = SDL_SCANCODE_I; break;
	case RETROK_j: scancode = SDL_SCANCODE_J; break;
	case RETROK_k: scancode = SDL_SCANCODE_K; break;
	case RETROK_l: scancode = SDL_SCANCODE_L; break;
	case RETROK_m: scancode = SDL_SCANCODE_M; break;
	case RETROK_n: scancode = SDL_SCANCODE_N; break;
	case RETROK_o: scancode = SDL_SCANCODE_O; break;
	case RETROK_p: scancode = SDL_SCANCODE_P; break;
	case RETROK_q: scancode = SDL_SCANCODE_Q; break;
	case RETROK_r: scancode = SDL_SCANCODE_R; break;
	case RETROK_s: scancode = SDL_SCANCODE_S; break;
	case RETROK_t: scancode = SDL_SCANCODE_T; break;
	case RETROK_u: scancode = SDL_SCANCODE_U; break;
	case RETROK_v: scancode = SDL_SCANCODE_V; break;
	case RETROK_w: scancode = SDL_SCANCODE_W; break;
	case RETROK_x: scancode = SDL_SCANCODE_X; break;
	case RETROK_y: scancode = SDL_SCANCODE_Y; break;
	case RETROK_z: scancode = SDL_SCANCODE_Z; break;
	case RETROK_DELETE: scancode = SDL_SCANCODE_DELETE; break;
	case RETROK_KP0: scancode = SDL_SCANCODE_KP_0; break;
	case RETROK_KP1: scancode = SDL_SCANCODE_KP_1; break;
	case RETROK_KP2: scancode = SDL_SCANCODE_KP_2; break;
	case RETROK_KP3: scancode = SDL_SCANCODE_KP_3; break;
	case RETROK_KP4: scancode = SDL_SCANCODE_KP_4; break;
	case RETROK_KP5: scancode = SDL_SCANCODE_KP_5; break;
	case RETROK_KP6: scancode = SDL_SCANCODE_KP_6; break;
	case RETROK_KP7: scancode = SDL_SCANCODE_KP_7; break;
	case RETROK_KP8: scancode = SDL_SCANCODE_KP_8; break;
	case RETROK_KP9: scancode = SDL_SCANCODE_KP_9; break;
	case RETROK_KP_PERIOD: scancode = SDL_SCANCODE_KP_PERIOD; break;
	case RETROK_KP_DIVIDE: scancode = SDL_SCANCODE_KP_DIVIDE; break;
	case RETROK_KP_MULTIPLY: scancode = SDL_SCANCODE_KP_MULTIPLY; break;
	case RETROK_KP_MINUS: scancode = SDL_SCANCODE_KP_MINUS; break;
	case RETROK_KP_PLUS: scancode = SDL_SCANCODE_KP_PLUS; break;
	case RETROK_KP_ENTER: scancode = SDL_SCANCODE_KP_ENTER; break;
	case RETROK_UP: scancode = SDL_SCANCODE_UP; break;
	case RETROK_DOWN: scancode = SDL_SCANCODE_DOWN; break;
	case RETROK_RIGHT: scancode = SDL_SCANCODE_RIGHT; break;
	case RETROK_LEFT: scancode = SDL_SCANCODE_LEFT; break;
	case RETROK_INSERT: scancode = SDL_SCANCODE_INSERT; break;
	case RETROK_HOME: scancode = SDL_SCANCODE_HOME; break;
	case RETROK_END: scancode = SDL_SCANCODE_END; break;
	case RETROK_PAGEUP: scancode = SDL_SCANCODE_PAGEUP; break;
	case RETROK_PAGEDOWN: scancode = SDL_SCANCODE_PAGEDOWN; break;
	case RETROK_F1: scancode = SDL_SCANCODE_F1; break;
	case RETROK_F2: scancode = SDL_SCANCODE_F2; break;
	case RETROK_F3: scancode = SDL_SCANCODE_F3; break;
	case RETROK_F4: scancode = SDL_SCANCODE_F4; break;
	case RETROK_F5: scancode = SDL_SCANCODE_F5; break;
	case RETROK_F6: scancode = SDL_SCANCODE_F6; break;
	case RETROK_F7: scancode = SDL_SCANCODE_F7; break;
	case RETROK_F8: scancode = SDL_SCANCODE_F8; break;
	case RETROK_F9: scancode = SDL_SCANCODE_F9; break;
	case RETROK_F10: scancode = SDL_SCANCODE_F10; break;
	case RETROK_F11: scancode = SDL_SCANCODE_F11; break;
	case RETROK_F12: scancode = SDL_SCANCODE_F12; break;
	case RETROK_NUMLOCK: scancode = SDL_SCANCODE_NUMLOCKCLEAR; break;
	case RETROK_CAPSLOCK: scancode = SDL_SCANCODE_CAPSLOCK; break;
	case RETROK_SCROLLOCK: scancode = SDL_SCANCODE_SCROLLLOCK; break;
	case RETROK_RSHIFT: scancode = SDL_SCANCODE_RSHIFT; break;
	case RETROK_LSHIFT: scancode = SDL_SCANCODE_LSHIFT; break;
	case RETROK_RCTRL: scancode = SDL_SCANCODE_RCTRL; break;
	case RETROK_LCTRL: scancode = SDL_SCANCODE_LCTRL; break;
	case RETROK_RALT: scancode = SDL_SCANCODE_RALT; break;
	case RETROK_LALT: scancode = SDL_SCANCODE_LALT; break;
	case RETROK_LSUPER: scancode = SDL_SCANCODE_LGUI; break;
	case RETROK_RSUPER: scancode = SDL_SCANCODE_RGUI; break;
	default: break;
	}

	if (scancode > 0)
		my_kbd_handler(0, scancode, down ? 1 : 0, false);
}

static bool poll_frontend_input(void)
{
	if (!input_poll_cb)
		return false;

	input_poll_cb();
	return true;
}

static void route_libretro_joy_button(const int joy, const int button,
	const int state, LibretroInputOwner& owner)
{
	const bool osk_active = imgui_osk_is_active();
	const bool osk_rendering = imgui_osk_should_render();
	if (owner == LibretroInputOwner::neutral && state)
		// A fresh press during the closing animation stays OSK-owned (and is
		// discarded on release), so it cannot reach the guest while the
		// keyboard still covers the screen. Mirrors the standalone
		// controller path.
		owner = osk_rendering ? LibretroInputOwner::osk : LibretroInputOwner::gameplay;

	if (owner == LibretroInputOwner::gameplay) {
		const inputdevice_osk_passthrough passthrough;
		setjoybuttonstate(joy, button, state);
		if (!state)
			owner = LibretroInputOwner::neutral;
		return;
	}
	if (owner == LibretroInputOwner::osk && !osk_active) {
		// Closing the OSK clears its own accumulated state. Do not dispatch
		// this later release into gameplay, where it could clear a different
		// still-held control that maps to the same emulated direction/button.
		if (!state) {
			inputdevice_discard_osk_button_state(joy, button);
			owner = LibretroInputOwner::neutral;
		}
		return;
	}
	if (owner == LibretroInputOwner::osk)
		setjoybuttonstate_osk(joy, button, state);
	else
		setjoybuttonstate(joy, button, state);
	if (!state)
		owner = LibretroInputOwner::neutral;
}

static void route_libretro_joy_axis(const int joy, const int axis,
	const int state, LibretroInputOwner& owner)
{
	const bool osk_active = imgui_osk_is_active();
	const bool osk_rendering = imgui_osk_should_render();
	const bool axis_active =
		inputdevice_is_joystick_axis_active(joy, axis, state, 32767);
	if (owner == LibretroInputOwner::neutral && axis_active)
		// A fresh movement during the closing animation stays OSK-owned (and
		// is discarded on release), so it cannot reach the guest while the
		// keyboard still covers the screen. Mirrors the standalone
		// controller path.
		owner = osk_rendering ? LibretroInputOwner::osk : LibretroInputOwner::gameplay;

	if (owner == LibretroInputOwner::gameplay) {
		const inputdevice_osk_passthrough passthrough;
		// The closing animation still owns the screen: only neutralization
		// may reach the guest until the keyboard has left it. Mirrors the
		// standalone controller path.
		setjoystickstate(joy, axis,
			(!osk_active && osk_rendering) ? 0 : state, 32767);
		if (!axis_active)
			owner = LibretroInputOwner::neutral;
		return;
	}
	if (owner == LibretroInputOwner::osk && !osk_active) {
		if (!axis_active) {
			inputdevice_discard_osk_axis_state(joy, axis);
			owner = LibretroInputOwner::neutral;
		}
		return;
	}

	if (owner == LibretroInputOwner::osk)
		setjoystickstate_osk(joy, axis, state, 32767);
	else
		setjoystickstate(joy, axis, state, 32767);
	if (!axis_active)
		owner = LibretroInputOwner::neutral;
}

// Joystick As Mouse: full left-stick deflection moves the Amiga mouse this many
// counts per frame (before the mouse speed pref), matching PUAE's default
// analog mouse speed. Polled every frame, so a held stick keeps moving.
static constexpr float libretro_stick_mouse_counts_per_frame = 10.0f;
static float stick_mouse_remainder[2][2];
// The stick was moving the mouse when the on-screen keyboard opened. Like a
// gameplay-held stick it stays with the mouse until released, so it cannot
// steer the keyboard by accident (mirrors controller_axis_has_gameplay_input).
static bool stick_mouse_held[2];

// The left stick drives the Amiga mouse instead of this port's joystick
// directions (mirrors read_controller_axis). While the on-screen keyboard is
// on screen the stick steers it instead, through the usual axis ownership.
static void route_libretro_stick_mouse(const int joy, const int mouse_device,
	const int16_t x, const int16_t y)
{
	const float magnitude = sqrtf(static_cast<float>(x) * x + static_cast<float>(y) * y);
	const float deadzone = currprefs.input_joymouse_deadzone * 32768.0f / 100.0f;
	const bool deflected = magnitude > deadzone && deadzone < 32768.0f;
	const bool osk_rendering = imgui_osk_should_render();
	if (!deflected)
		stick_mouse_held[joy] = false;

	const int16_t values[2] = { x, y };
	const int axes[2] = { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY };
	for (int n = 0; n < 2; n++) {
		LibretroInputOwner& owner = analog_owner[joy][axes[n]];
		// Zero neutralizes the guest joystick axis and releases any keyboard
		// or gameplay ownership left from before the map applied.
		const bool to_osk = osk_rendering && !stick_mouse_held[joy]
			&& owner != LibretroInputOwner::gameplay;
		route_libretro_joy_axis(joy, axes[n], to_osk ? values[n] : 0, owner);
	}

	float* remainder = stick_mouse_remainder[joy];
	if (!deflected || osk_rendering) {
		remainder[0] = remainder[1] = 0.0f;
		return;
	}
	stick_mouse_held[joy] = true;
	const float travel = std::min((magnitude - deadzone) / (32768.0f - deadzone), 1.0f);
	const float scale = travel * libretro_stick_mouse_counts_per_frame / magnitude;
	const float motion[2] = { x * scale + remainder[0], y * scale + remainder[1] };
	for (int axis = 0; axis < 2; axis++) {
		const int counts = static_cast<int>(motion[axis]);
		remainder[axis] = motion[axis] - counts;
		if (counts)
			setmousestate(mouse_device, axis, counts, 0);
	}
}

// The on-screen keyboard's direct driver. While the keyboard is on screen the
// RetroPads are the keyboard's navigation surface: the D-pad / A move and
// select, and the left stick steers. This mirrors the standalone controller
// path (amiberry.cpp handle_osk_button / osk_publish_controller_state) by
// driving osk_control() directly, so navigation works even when no core port
// is mapped to an emulated joystick - the guest's port mapping is irrelevant
// to the OSK.
static int libretro_osk_button_bit(const int sdl_button)
{
	switch (sdl_button) {
	case SDL_CONTROLLER_BUTTON_DPAD_UP:    return OSK_UP;
	case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  return OSK_DOWN;
	case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  return OSK_LEFT;
	case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return OSK_RIGHT;
	case SDL_CONTROLLER_BUTTON_A:          return OSK_BUTTON; // south: select
	default:                               return 0;
	}
}

static void libretro_osk_publish_state(void)
{
	if (!imgui_osk_should_render())
		return;

	// Publish only the controls the keyboard acquired after it opened. A
	// direction, select or stick deflected for gameplay before the keyboard
	// opened is gameplay-owned (see route_libretro_joy_button / axis); feeding
	// its raw level here would be misread as a fresh OSK press and move focus
	// or type a key while the same control is still active in the guest. A
	// control held on either pad keeps navigating, so OR the OSK-relevant,
	// OSK-owned controls of both ports into one state.
	int dir = 0;
	int btn = 0;
	for (int i = 0; i < 2; i++) {
		const unsigned dev = libretro_port_device[i] & RETRO_DEVICE_MASK;
		if (dev == RETRO_DEVICE_NONE)
			continue;
		for (const auto& mapping : joypad_map) {
			const int bit = libretro_osk_button_bit(mapping.sdl_button);
			if (!bit)
				continue;
			if (joypad_owner[i][mapping.retro_id] != LibretroInputOwner::osk)
				continue;
			if (!last_joypad[i][mapping.retro_id])
				continue;
			if (bit == OSK_BUTTON)
				btn = 1;
			else
				dir |= bit;
		}
		// The left stick steers the keyboard, mirroring handle_osk_axis().
		// Only steer when the keyboard owns that axis; a stick deflected for
		// gameplay before the keyboard opened is gameplay-owned and must not
		// move focus.
		if (analog_owner[i][SDL_CONTROLLER_AXIS_LEFTX] == LibretroInputOwner::osk) {
			const int16_t lx = last_analog[i][0];
			if (lx < -SDL_JOYSTICK_AXIS_MAX * 2 / 5)
				dir |= OSK_LEFT;
			else if (lx > SDL_JOYSTICK_AXIS_MAX * 2 / 5)
				dir |= OSK_RIGHT;
		}
		if (analog_owner[i][SDL_CONTROLLER_AXIS_LEFTY] == LibretroInputOwner::osk) {
			const int16_t ly = last_analog[i][1];
			if (ly < -SDL_JOYSTICK_AXIS_MAX * 2 / 5)
				dir |= OSK_UP;
			else if (ly > SDL_JOYSTICK_AXIS_MAX * 2 / 5)
				dir |= OSK_DOWN;
		}
	}
	const int dx = (dir & OSK_LEFT) ? -1 : (dir & OSK_RIGHT) ? 1 : 0;
	const int dy = (dir & OSK_UP) ? -1 : (dir & OSK_DOWN) ? 1 : 0;
	osk_control(dx, dy, 0, 0, OskInputSource::Gamepad);
	osk_control(0, 0, 1, btn, OskInputSource::Gamepad);
}

static void poll_input(void)
{
	if (!poll_frontend_input())
		return;
	if (!input_state_cb)
		return;

	const bool analog_enabled = libretro_analog_enabled;
	const bool clear_analog = !analog_enabled && last_analog_enabled;

	// Joystick input

	for (int i = 0; i < 2; i++)
	{
		const unsigned dev = libretro_port_device[i] & RETRO_DEVICE_MASK;
		if (dev == RETRO_DEVICE_NONE)
			continue;

		const int joy = i;
		unsigned joypad_mask = 0;
		if (input_bitmask_supported)
			joypad_mask = (unsigned)input_state_cb(i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
		for (const auto& mapping : joypad_map)
		{
			const int state = input_bitmask_supported
				? ((joypad_mask >> mapping.retro_id) & 1)
				: (input_state_cb(i, RETRO_DEVICE_JOYPAD, 0, mapping.retro_id) & 1);
			const int was = last_joypad[i][mapping.retro_id];
			if (state != was) {
				last_joypad[i][mapping.retro_id] = state;
				log_input_button(i, mapping.name, state);
			}
			// Explicit OSK binding wins over the gameplay mapping: toggle on
			// press, consume both edges. Mirrors the native controller path
			// (amiberry.cpp handle_gamepad_button / raw mapping path).
			if (currprefs.vkbd_enabled
				&& libretro_vkbd_button != SDL_CONTROLLER_BUTTON_INVALID
				&& mapping.sdl_button == libretro_vkbd_button) {
				// Rising edge only. The input-code queue is drained every
				// frame by inputdevice_vsync, so a level-triggered enqueue
				// (state alone) would fire the toggle once per frame for
				// the whole hold: 40 held frames = 40 toggles, an even
				// count that cancels out and leaves the OSK closed.
				// The native path enqueues on the press edge only.
				if (state && !was)
					inputdevice_add_inputcode(AKS_OSK, 1, nullptr);
				continue;
			}
			// East (B) hides the keyboard while it is open, mirroring the
			// standalone controller path. The keyboard only acquires B on a
			// press made while it is open; a B already held for gameplay before
			// the keyboard opened stays gameplay-owned, so its release must
			// still reach the guest. Skipped when B is the OSK toggle.
			if (currprefs.vkbd_enabled
				&& mapping.sdl_button == SDL_CONTROLLER_BUTTON_B
				&& libretro_vkbd_button != SDL_CONTROLLER_BUTTON_B
				&& imgui_osk_is_active()) {
				LibretroInputOwner& bowner = joypad_owner[i][mapping.retro_id];
				if (bowner == LibretroInputOwner::neutral && state)
					bowner = LibretroInputOwner::osk;
				if (bowner == LibretroInputOwner::osk) {
					if (state && !was)
						imgui_osk_hide();
					if (!state)
						bowner = LibretroInputOwner::neutral;
					continue;
				}
			}
			route_libretro_joy_button(
				joy, mapping.sdl_button, state, joypad_owner[i][mapping.retro_id]);
		}

		const int l2 = input_bitmask_supported
			? ((joypad_mask >> RETRO_DEVICE_ID_JOYPAD_L2) & 1)
			: (input_state_cb(i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2) & 1);
		const int r2 = input_bitmask_supported
			? ((joypad_mask >> RETRO_DEVICE_ID_JOYPAD_R2) & 1)
			: (input_state_cb(i, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2) & 1);
		if (l2 != last_joypad[i][RETRO_DEVICE_ID_JOYPAD_L2]) {
			last_joypad[i][RETRO_DEVICE_ID_JOYPAD_L2] = l2;
			log_input_button(i, "l2", l2);
		}
		if (r2 != last_joypad[i][RETRO_DEVICE_ID_JOYPAD_R2]) {
			last_joypad[i][RETRO_DEVICE_ID_JOYPAD_R2] = r2;
			log_input_button(i, "r2", r2);
		}

		if (analog_enabled) {
			const int16_t lx = (int16_t)input_state_cb(i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
			const int16_t ly = (int16_t)input_state_cb(i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
			const int16_t rx = (int16_t)input_state_cb(i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X);
			const int16_t ry = (int16_t)input_state_cb(i, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y);
			const int16_t lt = l2 ? 32767 : 0;
			const int16_t rt = r2 ? 32767 : 0;

			log_input_axis(i, "lx", lx, &last_analog[i][0]);
			log_input_axis(i, "ly", ly, &last_analog[i][1]);
			log_input_axis(i, "rx", rx, &last_analog[i][2]);
			log_input_axis(i, "ry", ry, &last_analog[i][3]);
			log_input_axis(i, "lt", lt, &last_trigger[i][0]);
			log_input_axis(i, "rt", rt, &last_trigger[i][1]);

			const int stick_mouse = joystick_mousemap_mouse_device(joy);
			if (stick_mouse >= 0) {
				route_libretro_stick_mouse(joy, stick_mouse, lx, ly);
			} else {
				route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_LEFTX, lx,
					analog_owner[i][SDL_CONTROLLER_AXIS_LEFTX]);
				route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_LEFTY, ly,
					analog_owner[i][SDL_CONTROLLER_AXIS_LEFTY]);
			}
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_RIGHTX, rx,
				analog_owner[i][SDL_CONTROLLER_AXIS_RIGHTX]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_RIGHTY, ry,
				analog_owner[i][SDL_CONTROLLER_AXIS_RIGHTY]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_TRIGGERLEFT, lt,
				analog_owner[i][SDL_CONTROLLER_AXIS_TRIGGERLEFT]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, rt,
				analog_owner[i][SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
		} else if (clear_analog) {
			memset(last_analog[i], 0, sizeof(last_analog[i]));
			memset(last_trigger[i], 0, sizeof(last_trigger[i]));
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_LEFTX, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_LEFTX]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_LEFTY, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_LEFTY]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_RIGHTX, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_RIGHTX]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_RIGHTY, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_RIGHTY]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_TRIGGERLEFT]);
			route_libretro_joy_axis(joy, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0,
				analog_owner[i][SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
		}
	}

	{
		const inputdevice_osk_passthrough passthrough;

		// Mouse input — poll both ports (Amiga supports 2 mice)
		for (int i = 0; i < 2; i++)
		{
			const unsigned dev = libretro_port_device[i] & RETRO_DEVICE_MASK;
			if (dev != RETRO_DEVICE_MOUSE && dev != RETRO_DEVICE_JOYPAD)
				continue;

			int16_t mouse_x = input_state_cb(i, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
			int16_t mouse_y = input_state_cb(i, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);
			if (i == 0)
				log_mouse_motion(mouse_x, mouse_y);
			if (mouse_x != 0 || mouse_y != 0)
			{
				setmousestate(i, 0, mouse_x, 0);
				setmousestate(i, 1, mouse_y, 0);
			}

			static const int mouse_buttons[] = {
				RETRO_DEVICE_ID_MOUSE_LEFT,
				RETRO_DEVICE_ID_MOUSE_RIGHT,
				RETRO_DEVICE_ID_MOUSE_MIDDLE
			};
			for (int b = 0; b < 3; b++)
			{
				const int16_t state = input_state_cb(i, RETRO_DEVICE_MOUSE, 0, mouse_buttons[b]) & 1;
				if (state != last_mouse_buttons[i][b]) {
					last_mouse_buttons[i][b] = state;
					if (i == 0)
						log_mouse_button(b, state);
				}
				setmousebuttonstate(i, b, state);
			}
			last_mouse_x[i] = mouse_x;
			last_mouse_y[i] = mouse_y;
		}
	}
	// Drive the on-screen keyboard directly from the polled RetroPad state;
	// independent of any guest port mapping.
	libretro_osk_publish_state();
	last_analog_enabled = analog_enabled;
}

static void core_entry(void)
{
	libretro_debug_open();
	// Final defensive setup before amiberry_main() runs. By this point all
	// earlier callbacks (retro_set_environment, retro_init, retro_load_game)
	// have already had a chance to set AMIBERRY_HOME_DIR — but if every one
	// of them was called before the frontend populated system_dir/save_dir,
	// this is the last opportunity to capture the path before init_amiberry_dirs
	// runs and would otherwise create $HOME/Amiberry. If we still have nothing,
	// log a warning so the user knows to configure their frontend.
	if (!sync_amiberry_home_dir_from_frontend()) {
		if (log_cb)
			log_cb(RETRO_LOG_WARN,
				"AMIBERRY_HOME_DIR not set: frontend did not provide a system or save directory. "
				"Configure your frontend's system/save directories to avoid creating files in unexpected locations.\n");
		libretro_debug_log("core_entry: AMIBERRY_HOME_DIR unset — frontend did not provide system/save dir\n");
	}
	const char* home_dir_env = getenv("AMIBERRY_HOME_DIR");
	libretro_debug_log("core_entry start: game_path='%s' AMIBERRY_HOME_DIR='%s'\n",
		game_path, home_dir_env ? home_dir_env : "");
	std::vector<char*> argv;
	argv.reserve(32);
	bool argv_alloc_failed = false;
	auto safe_strdup = [&argv, &argv_alloc_failed](const char* s) {
		char* p = strdup(s);
		if (!p) argv_alloc_failed = true;
		argv.push_back(p);
	};
	safe_strdup("amiberry");
	std::string game_ext;
	if (game_path[0])
		game_ext = path_extension_lower(game_path);
	const bool is_whdload = (game_ext == "lha" || game_ext == "lzh");
	const bool is_rp9 = game_ext == "rp9";
	const bool is_config = game_ext == "uae";
	const bool is_cd = !is_config && (content_is_cd || is_cd_extension(game_ext));
	const bool user_kick_override = !cached_kickstart_override.empty() && cached_kickstart_override != "auto";
	std::string deferred_rp9_kickstart;

	std::vector<std::string> deferred_rp9_options;
	std::vector<std::string> deferred_whdload_rom_paths;
	auto push_s_option = [&safe_strdup, &deferred_rp9_options, is_rp9](const std::string& value) {
		if (is_rp9) {
			deferred_rp9_options.emplace_back(value);
			return;
		}
		safe_strdup("-s");
		safe_strdup(value.c_str());
	};

	const char* model = cached_model.empty() ? nullptr : cached_model.c_str();
	if (model && !is_rp9)
	{
		// Map libretro preset names to --model args that main.cpp recognizes.
		// main.cpp only handles: A500, A500P, A600, A1000, A2000, A3000, A1200, A4000, CD32, CDTV
		const char* engine_model = model;
		if (strcmp(model, "A500OG") == 0)
			engine_model = "A500";
		else if (strcmp(model, "A500+") == 0)
			engine_model = "A500P";
		else if (strcmp(model, "A1200OG") == 0)
			engine_model = "A1200";
		else if (strcmp(model, "A4030") == 0 || strcmp(model, "A4040") == 0)
			engine_model = "A4000";
		else if (strcmp(model, "CD32FR") == 0)
			engine_model = "CD32";

		safe_strdup("--model");
		safe_strdup(engine_model);

		// Expanded preset overrides: -s options after --model so bip_*() sets
		// the base config first, then we override individual fields.
		if (strcmp(model, "A500OG") == 0)
			push_s_option("bogomem_size=0");
		if (strcmp(model, "A600") == 0 || strcmp(model, "A1200") == 0
			|| strcmp(model, "CD32FR") == 0)
			push_s_option("fastmem_size=8");
		if (strcmp(model, "A4040") == 0) {
			push_s_option("cpu_model=68040");
			push_s_option("fpu_model=68040");
		}

		// Ensure CD hardware flags are set explicitly.
		// bip_cd32() sets these before configure_rom(), which fails in libretro
		// (scan_roms is stubbed), but built_in_chipset_prefs() in fixup_prefs()
		// restores them via cs_compatible=CP_CD32.  Add them as -s safety net.
		const std::string base = model_base_name(model);
		if (base == "CD32") {
			push_s_option("cd32cd=true");
			push_s_option("cd32c2p=true");
			push_s_option("cd32nvram=true");
		} else if (base == "CDTV") {
			push_s_option("cdtvcd=true");
			push_s_option("cdtvram=true");
		}
	}

	const char* cpu_model = cached_cpu_model.empty() ? nullptr : cached_cpu_model.c_str();
	if (!is_rp9 && cpu_model && strcmp(cpu_model, "auto") != 0) {
		push_s_option(std::string("cpu_model=") + cpu_model);
	}

	const char* chipset = cached_chipset_value();
	if (!is_rp9 && chipset && strcmp(chipset, "auto") != 0) {
		push_s_option(std::string("chipset=") + chipset);
	}

	const char* audio_rate = cached_audio_rate.empty() ? nullptr : cached_audio_rate.c_str();
	if (audio_rate && strcmp(audio_rate, "auto") != 0) {
		push_s_option(std::string("sound_frequency=") + audio_rate);
	}

	const char* audio_interpol = cached_audio_interpol.empty() ? nullptr : cached_audio_interpol.c_str();
	if (audio_interpol && strcmp(audio_interpol, "auto") != 0) {
		push_s_option(std::string("sound_interpol=") + audio_interpol);
	}

	if (!cached_sound_filter.empty() && cached_sound_filter != "auto")
		push_s_option("sound_filter=" + cached_sound_filter);

	if (!cached_stereo_sep.empty()) {
		push_s_option("sound_stereo_separation=" + cached_stereo_sep);
	}

	if (!is_rp9 && !cached_floppy_speed.empty() && cached_floppy_speed != "100") {
		push_s_option("floppy_speed=" + cached_floppy_speed);
	}

	if (!is_rp9 && !cached_video_standard.empty() && cached_video_standard != "auto") {
		if (cached_video_standard == "ntsc")
			push_s_option("ntsc=true");
		else if (cached_video_standard == "pal")
			push_s_option("ntsc=false");
	}

	const bool automatic_crop = get_libretro_crop_mode() == libretro_crop_mode::auto_crop;
	if (libretro_should_queue_auto_crop_options(automatic_crop, is_rp9)) {
		// Amiberry target options: the config parser only accepts the prefixed form.
		push_s_option("amiberry.gfx_auto_crop=true");
		push_s_option("amiberry.gfx_manual_crop=false");
		push_s_option("amiberry.gfx_horizontal_offset=0");
		push_s_option("amiberry.gfx_vertical_offset=0");
		push_s_option("gfx_center_horizontal=none");
		push_s_option("gfx_center_vertical=none");
	}

#ifdef WITH_MIDI
	{
		const char* midi_opt = get_option_value("amiberry_midi_output");
		if (midi_opt && strcmp(midi_opt, "disabled") != 0) {
			const char* devname = nullptr;
			if (strcmp(midi_opt, "libretro") == 0)
				devname = "Libretro MIDI";
#ifdef WITH_MIDIEMU
			else if (strcmp(midi_opt, "munt_mt32") == 0)
				devname = "Munt MT-32";
			else if (strcmp(midi_opt, "munt_cm32l") == 0)
				devname = "Munt CM-32L";
#endif
			if (devname) {
				push_s_option(std::string("midiout_device_name=") + devname);
				last_midi_output = midi_opt;
			}
		}
	}
#endif

	if (!is_rp9 && !is_config)
		safe_strdup("-G");

	std::string rom_path_value;
	if (!system_dir.empty() || !save_dir.empty()) {
		const auto use_kick_dir_if_present = [&](const std::string& kick_dir) {
			if (rom_path_value.empty() && dir_exists(kick_dir))
				rom_path_value = kick_dir;
		};
		if (!save_dir.empty()) {
			use_kick_dir_if_present(path_join(save_dir, "Kickstarts"));
			use_kick_dir_if_present(path_join(path_join(save_dir, "whdboot"), "save-data/Kickstarts"));
		}
		if (!system_dir.empty()) {
			use_kick_dir_if_present(path_join(system_dir, "Kickstarts"));
			use_kick_dir_if_present(path_join(path_join(system_dir, "whdboot"), "save-data/Kickstarts"));
			use_kick_dir_if_present(path_join(path_join(path_join(system_dir, "amiberry"), "whdboot"), "save-data/Kickstarts"));
			use_kick_dir_if_present(path_join(system_dir, "save-data/Kickstarts"));
		}
		if (rom_path_value.empty())
			rom_path_value = !system_dir.empty() ? system_dir : save_dir;

		const auto push_rom_path = [&](const std::string& path) {
			if (path.empty())
				return;
			const std::string rom_path = "amiberry.rom_path=" + path;
			// RP9 defers this preference until after autoload, but main's RP9 source
			// pre-scan registers ROMs from the directory before manifest validation.
			push_s_option(rom_path);
			// WHDLoad can rebuild preferences from a per-game config or hardware
			// preset, so reapply ROM directories after autoload as well.
			if (is_whdload)
				deferred_whdload_rom_paths.emplace_back(rom_path);
		};

		// Libretro reserves system_dir for BIOS/firmware. Keep it in the ROM
		// multipath even when a legacy Kickstarts directory was detected elsewhere,
		// so replacement ROMs stored at the standard frontend location remain visible.
		const std::string primary_rom_path = !system_dir.empty() ? system_dir : save_dir;
		push_rom_path(primary_rom_path);
		if (rom_path_value != primary_rom_path)
			push_rom_path(rom_path_value);
	}

	{
		char kick_path[1024] = {0};
		bool have_kick = false;

		if (user_kick_override) {
			have_kick = resolve_kickstart_override_value(cached_kickstart_override.c_str(), kick_path, sizeof(kick_path)) ||
				find_kickstart_in_system_dir(model, kick_path, sizeof(kick_path));
		} else if (!is_whdload && !is_rp9) {
			have_kick = find_kickstart_in_system_dir(model, kick_path, sizeof(kick_path));
		}

		if (have_kick) {
			if (is_rp9) {
				// The first occurrence registers the ROM before RP9 manifest
				// validation. Reapply it after autoload because RP9 rebuilds prefs.
				safe_strdup("-r");
				safe_strdup(kick_path);
				deferred_rp9_kickstart = kick_path;
			} else {
				safe_strdup("-r");
				safe_strdup(kick_path);
			}
			if (log_cb)
				log_cb(RETRO_LOG_INFO, "Using Kickstart ROM: %s\n", kick_path);
			libretro_debug_log("kickstart override: %s\n", kick_path);
		}

		// For CD32/CDTV: look for a separate extended ROM file and pass via -K.
		// Not needed if the user has a combined 1MB ROM (load_kickstart auto-detects it).
		if (is_cd && model) {
			char ext_path[1024] = {0};
			if (find_ext_rom_in_system_dir(model, ext_path, sizeof(ext_path))) {
				safe_strdup("-K");
				safe_strdup(ext_path);
				if (log_cb)
					log_cb(RETRO_LOG_INFO, "Using Extended ROM: %s\n", ext_path);
			}
		}
	}
	// Host directories (config, savestate, screenshot, ...) come from
	// AMIBERRY_HOME_DIR; only the statefile path is a per-config option.
	if (!save_dir.empty())
		push_s_option("statefile_path=" + save_dir);

	if (game_path[0])
	{
		if (is_config) {
			safe_strdup("--config");
			safe_strdup(game_path);
			safe_strdup("-G");
		} else if (is_whdload || is_rp9) {
			if (log_cb)
				log_cb(RETRO_LOG_INFO, "%s autoload: %s\n", is_rp9 ? "RP9" : "WHDLoad", game_path);
			safe_strdup("--autoload");
			safe_strdup(game_path);
		} else if (is_cd) {
			// Pass CD image via -s cdimage0= instead of positional arg.
			// A positional .iso/.cue/.chd triggers cd_auto_prefs() which calls
			// built_in_prefs() → buildin_default_prefs() that RESETS ALL prefs,
			// wiping romfile set by -r and all -s overrides.
			// Using -s sets cdimage0 directly without resetting prefs.
			if (log_cb)
				log_cb(RETRO_LOG_INFO, "CD image: %s\n", game_path);
			std::string cd_opt = std::string("cdimage0=") + game_path + ",image";
			push_s_option(cd_opt);
		} else if (game_ext == "hdf" || game_ext == "hdz") {
			if (log_cb)
				log_cb(RETRO_LOG_INFO, "HDF image: %s\n", game_path);
			// Format: hardfile2=rw,DEVNAME:PATH,sectors,surfaces,reserved,blocksize,bootpri
			const char* hdf_geometry = libretro_hdf_has_rdb(game_path)
				? ",0,0,0,512,0"
				: ",32,1,2,512,0";
			push_s_option(std::string("hardfile2=rw,DH0:") + std::string(game_path) + hdf_geometry);
			if (!save_dir.empty()) {
				const std::string saves_path = save_dir + "/WHDSaves";
				ensure_host_directory(saves_path);
				push_s_option("filesystem2=rw,DH1:WHDSaves:" + saves_path + ",0");
				if (log_cb)
					log_cb(RETRO_LOG_INFO, "HDF saves dir: %s\n", saves_path.c_str());
			}
		} else {
			safe_strdup(game_path);
		}
	}
	if (is_whdload) {
		for (const auto& option : deferred_whdload_rom_paths) {
			safe_strdup("-s");
			safe_strdup(option.c_str());
		}
	}
	if (is_rp9) {
		if (!deferred_rp9_kickstart.empty()) {
			safe_strdup("-r");
			safe_strdup(deferred_rp9_kickstart.c_str());
		}
		for (const auto& option : deferred_rp9_options) {
			safe_strdup("-s");
			safe_strdup(option.c_str());
		}
		safe_strdup("-G");
	}
	for (const auto& arg : embed_extra_args)
		safe_strdup(arg.c_str());
	argv.push_back(nullptr);

	if (libretro_debug_file) {
		libretro_debug_log("core_entry argv:");
		for (size_t i = 0; i + 1 < argv.size(); i++)
			libretro_debug_log(" [%s]", argv[i] ? argv[i] : "");
		libretro_debug_log("\n");
	}
	if (argv_alloc_failed) {
		if (log_cb)
			log_cb(RETRO_LOG_ERROR, "core_entry: memory allocation failed building argv\n");
	}
	reset_parse_cmdline();
	if (!argv_alloc_failed)
		amiberry_main((int)argv.size() - 1, argv.data());

	// Free strdup'd argv strings
	for (auto p : argv)
		free(p);
	argv.clear();

	// amiberry_main has returned — device cleanup (akiko_free, etc.) is done.
	core_shutdown_complete = true;
	libretro_yield();
}

static bool ensure_core_fiber()
{
	if (!main_fiber)
		main_fiber = co_active();

	if (!core_fiber) {
		core_fiber = co_create(CORE_FIBER_STACK_SIZE, core_entry);
		core_shutdown_complete = false;
	}

	return core_fiber != nullptr;
}

static void shutdown_core_fiber()
{
	if (!core_fiber)
		return;

	// Pump the core fiber so it can process uae_quit() and run the
	// device cleanup chain (joins threads like akiko_thread).
	// Each co_switch runs roughly one emulated frame.
	if (core_started && !core_shutdown_complete) {
		uae_quit();
		for (int i = 0; i < 200 && !core_shutdown_complete; i++)
			co_switch(core_fiber);

		if (!core_shutdown_complete && log_cb)
			log_cb(RETRO_LOG_WARN, "Core did not complete shutdown after 200 frames.\n");
	}
}

static void delete_core_fiber()
{
	if (!core_fiber)
		return;

	co_delete(core_fiber);
	core_fiber = NULL;
}

static void clear_pending_state()
{
	pending_state.clear();
	pending_state.shrink_to_fit();
	pending_state_queued = false;
	savestate_restore_memory(nullptr, 0);
}

// Hand the pending statefile to the emulator. Only valid while the core is
// parked inside the CPU loop. Startup resets savestate_state with the default
// prefs, and m68k_go()'s reset handling presents frames, so the core can
// yield mid-reset: a request queued there loses its SPCFLAG_BRK to
// m68k_reset2() and is never acted on (#2429). The state stays pending and is
// retried on every retro_run() until the core is back in the CPU loop.
static void queue_pending_state()
{
	if (pending_state.empty() || pending_state_queued || !core_is_running()
		|| !m68k_cpu_loop_active)
		return;
	savestate_restore_memory(pending_state.data(), pending_state.size());
	// Samples still buffered belong to the timeline being discarded.
	libretro_audio_reset();
	pending_state_queued = true;
}

// Drop the pending copy once the emulator has finished restoring it.
static void retire_pending_state()
{
	if (pending_state_queued
		&& savestate_state != STATE_DORESTORE
		&& savestate_state != STATE_RESTORE)
		clear_pending_state();
}

static void reset_core_runtime_state()
{
	if (fastforward_forced) {
		warpmode(0);
		fastforward_forced = false;
	}
	set_fastforward_override(false);
	core_started = false;
	core_shutdown_complete = false;
	memory_map_set = false;
	ff_override_active = false;
	last_refresh_rate = -1.0f;
	last_geometry_width = -1;
	last_geometry_height = -1;
	last_geometry_aspect = -1.0f;
	libretro_reset_crop_policy();
	libretro_audio_reset();
	libretro_options_dirty = true;
	libretro_input_ports_applied = false;
	memset(joypad_owner, 0, sizeof joypad_owner);
	memset(analog_owner, 0, sizeof analog_owner);
	clear_pending_state();
}

static void apply_minimum_audio_latency()
{
	if (minimum_audio_latency_requested || !environ_cb)
		return;

	unsigned audio_latency = 64;
	environ_cb(RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY, &audio_latency);
	minimum_audio_latency_requested = true;
}

void retro_init(void)
{
	ensure_core_fiber();

	// Defensive: some frontends populate system_dir/save_dir between
	// retro_set_environment and retro_init, so re-query and re-export
	// AMIBERRY_HOME_DIR here. Idempotent — see sync_amiberry_home_dir_from_frontend.
	sync_amiberry_home_dir_from_frontend();

	if (log_cb)
		log_cb(RETRO_LOG_INFO, "retro_init: main_fiber=%p core_fiber=%p\n", (void*)main_fiber, (void*)core_fiber);
	libretro_debug_log("retro_init: main_fiber=%p core_fiber=%p\n", (void*)main_fiber, (void*)core_fiber);

	reset_core_runtime_state();
	minimum_audio_latency_requested = false;
}

void retro_deinit(void)
{
	shutdown_core_fiber();
	delete_core_fiber();
	libretro_debug_close();
	update_input_log_file(false);
	last_input_log_file = false;
	frontend_port_device[0] = RETRO_DEVICE_MOUSE;
	frontend_port_device[1] = RETRO_DEVICE_JOYPAD;
	reset_core_runtime_state();
	minimum_audio_latency_requested = false;
	content_is_cd = false;
	cheat_entries.clear();
}

unsigned retro_api_version(void)
{
	return RETRO_API_VERSION;
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
	if (port < 2) {
		frontend_port_device[port] = device;
		libretro_options_dirty = true;
	}
}

void retro_get_system_info(struct retro_system_info *info)
{
	memset(info, 0, sizeof(*info));
	info->library_name     = "Amiberry";
	info->library_version  = "v" AMIBERRY_VERSION;
	/* info->valid_extensions = "adf|uae|ipf|zip|lha|hdf|rp9"; */
	info->valid_extensions = "adf|adz|dms|fdi|raw|ipf|hdf|hdz|lha|lzh|zip|7z|uae|rp9|m3u|m3u8|iso|cue|ccd|nrg|mds|chd";
	info->need_fullpath    = true;
	info->block_extract    = true;
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
	memset(info, 0, sizeof(*info));
	info->geometry.base_width   = DEFAULT_GFX_WIDTH;
	info->geometry.base_height  = DEFAULT_GFX_HEIGHT;
	info->geometry.max_width    = MAX_GFX_WIDTH;
	info->geometry.max_height   = MAX_GFX_HEIGHT;
	info->geometry.aspect_ratio = 4.0f / 3.0f;
	info->timing.fps            = get_core_refresh_rate();
	info->timing.sample_rate    = static_cast<double>(audio_rate_for_av_info());
	last_refresh_rate           = info->timing.fps;
}

static void RETRO_CALLCONV audio_buffer_status_cb(bool active, unsigned occupancy, bool underrun_likely)
{
	libretro_frontend_audio_active.store(active, std::memory_order_relaxed);
	libretro_frontend_audio_occupancy.store(occupancy, std::memory_order_relaxed);
	libretro_frontend_audio_underrun_likely.store(underrun_likely, std::memory_order_relaxed);
	if (underrun_likely)
		libretro_audio_trace_underruns++;
	if (!underrun_likely) {
		libretro_frontend_audio_underrun_log_skip = 0;
		return;
	}
	if (log_cb && libretro_frontend_audio_underrun_log_skip++ == 0)
		log_cb(RETRO_LOG_DEBUG, "Audio buffer underrun likely (occupancy=%u%%)\n", occupancy);
	if (libretro_frontend_audio_underrun_log_skip >= 120)
		libretro_frontend_audio_underrun_log_skip = 0;
}

void retro_set_environment(retro_environment_t cb)
{
	environ_cb = cb;
	struct retro_log_callback logging;
	if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging))
		log_cb = logging.log;
	else
		log_cb = NULL;
	{
		enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
		pixel_format_xrgb8888 = environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
		if (!pixel_format_xrgb8888 && log_cb)
			log_cb(RETRO_LOG_WARN, "Failed to set pixel format XRGB8888; using default.\n");
	}
	static struct retro_keyboard_callback kb_cb = { keyboard_cb };
	environ_cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &kb_cb);
	set_core_options();
	{
		struct retro_core_options_update_display_callback cb_info = { core_options_update_display_callback };
		environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &cb_info);
		update_core_option_visibility();
	}
	{
		bool achievements = true;
		environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS, &achievements);
	}
	{
		bool no_game = true;
		environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_game);
	}
	{
		uint64_t quirks = RETRO_SERIALIZATION_QUIRK_CORE_VARIABLE_SIZE
			| RETRO_SERIALIZATION_QUIRK_MUST_INITIALIZE;
		environ_cb(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &quirks);
	}
	{
		const char* dir = nullptr;
		if (environ_cb(RETRO_ENVIRONMENT_GET_CONTENT_DIRECTORY, &dir) && dir)
			content_dir = dir;
		// Capture system_dir/save_dir and (re-)export AMIBERRY_HOME_DIR so amiberry's
		// get_home_directory() does not fall back to $HOME/Amiberry. This is the
		// earliest of several defensive call sites — see also retro_init,
		// retro_load_game, and core_entry.
		sync_amiberry_home_dir_from_frontend();

		libretro_debug_open();
		libretro_debug_log("env system_dir='%s' save_dir='%s' content_dir='%s'\n",
			system_dir.c_str(), save_dir.c_str(), content_dir.c_str());
	}

	{
		struct retro_vfs_interface_info vfs_info = {};
		vfs_info.required_interface_version = 3;
		if (environ_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs_info) && vfs_info.iface) {
			// A v3 frontend may provide only the fields before the first v4 callback.
			memcpy(&vfs_iface, vfs_info.iface, offsetof(retro_vfs_interface, stat_64));
			vfs_available = true;
			libretro_debug_log("env vfs_available=1\n");
			dirent_vfs_init(&vfs_info);
			filestream_vfs_init(&vfs_info);
			path_vfs_init(&vfs_info);
		} else {
			memset(&vfs_iface, 0, sizeof(vfs_iface));
			vfs_available = false;
			libretro_debug_log("env vfs_available=0\n");
		}
	}

	{
		static const struct retro_system_content_info_override overrides[] = {
			{ "lha|lzh", true, false },
			{ nullptr, false, false }
		};
		environ_cb(RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE, (void*)overrides);
	}

	ff_override_supported = environ_cb(RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE, NULL);

	{
		struct retro_led_interface led_interface = {};
		if (environ_cb(RETRO_ENVIRONMENT_GET_LED_INTERFACE, &led_interface))
			led_state_cb = led_interface.set_led_state;
		else
			led_state_cb = nullptr;
	}

#ifdef WITH_MIDI
	{
		static struct retro_midi_interface midi_iface_storage = {};
		if (environ_cb(RETRO_ENVIRONMENT_GET_MIDI_INTERFACE, &midi_iface_storage))
			midi_iface_ptr = &midi_iface_storage;
		else
			midi_iface_ptr = nullptr;
	}
#endif

	input_bitmask_supported = environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL);

	if (!environ_cb(RETRO_ENVIRONMENT_GET_PERF_INTERFACE, &perf_cb))
		memset(&perf_cb, 0, sizeof(perf_cb));
	{
		struct retro_audio_buffer_status_callback audio_buf_cb = { audio_buffer_status_cb };
		if (!environ_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &audio_buf_cb))
			memset(&audio_buf_cb, 0, sizeof(audio_buf_cb));
	}

	static const struct retro_controller_description port_controllers[] = {
		{ "RetroPad", RETRO_DEVICE_JOYPAD },
		{ "CD32 Pad", RETRO_DEVICE_AMIGA_CD32PAD },
		{ "Joystick", RETRO_DEVICE_AMIGA_JOYSTICK },
		{ "Mouse", RETRO_DEVICE_MOUSE },
		{ "None", RETRO_DEVICE_NONE }
	};
	static const struct retro_controller_info controller_info[] = {
		{ port_controllers, 5 },
		{ port_controllers, 5 },
		{ nullptr, 0 }
	};
	environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)controller_info);
	{
		struct retro_disk_control_ext_callback disk_ext = {};
		disk_ext.set_eject_state = libretro_set_eject_state;
		disk_ext.get_eject_state = libretro_get_eject_state;
		disk_ext.get_image_index = libretro_get_image_index;
		disk_ext.set_image_index = libretro_set_image_index;
		disk_ext.get_num_images = libretro_get_num_images;
		disk_ext.replace_image_index = libretro_replace_image_index;
		disk_ext.add_image_index = libretro_add_image_index;
		disk_ext.set_initial_image = libretro_set_initial_image;
		disk_ext.get_image_path = libretro_get_image_path;
		disk_ext.get_image_label = libretro_get_image_label;
		if (!environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &disk_ext)) {
			struct retro_disk_control_callback disk_cb = {};
			disk_cb.set_eject_state = libretro_set_eject_state;
			disk_cb.get_eject_state = libretro_get_eject_state;
			disk_cb.get_image_index = libretro_get_image_index;
			disk_cb.set_image_index = libretro_set_image_index;
			disk_cb.get_num_images = libretro_get_num_images;
			disk_cb.replace_image_index = libretro_replace_image_index;
			disk_cb.add_image_index = libretro_add_image_index;
			environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &disk_cb);
		}
	}

	struct retro_input_descriptor desc[] = {
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,  "D-Pad Left" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "D-Pad Right" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,    "D-Pad Up" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  "D-Pad Down" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,     "Button 1 (Fire)" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,     "Button 2" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,     "Button 3" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,     "Button 4" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L,     "L1" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,     "R1" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,    "L2" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,    "R2" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3,    "L3" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3,    "R3" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
		{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Start" },
		{ 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X, "Mouse X" },
		{ 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y, "Mouse Y" },
		{ 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT, "Mouse Left" },
		{ 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT, "Mouse Right" },
		{ 0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_MIDDLE, "Mouse Middle" },
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Left Analog X" },
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Left Analog Y" },
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Right Analog X" },
		{ 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Right Analog Y" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,  "D-Pad Left" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "D-Pad Right" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,    "D-Pad Up" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,  "D-Pad Down" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,     "Button 1 (Fire)" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,     "Button 2" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,     "Button 3" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,     "Button 4" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L,     "L1" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,     "R1" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,    "L2" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,    "R2" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3,    "L3" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3,    "R3" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Select" },
		{ 1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Start" },
		{ 1, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X, "Mouse X" },
		{ 1, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y, "Mouse Y" },
		{ 1, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT, "Mouse Left" },
		{ 1, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT, "Mouse Right" },
		{ 1, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_MIDDLE, "Mouse Middle" },
		{ 1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Left Analog X" },
		{ 1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Left Analog Y" },
		{ 1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Right Analog X" },
		{ 1, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Right Analog Y" },
		{ 0, 0, 0, 0, NULL }
	};
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, desc);
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
	audio_cb = cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
	audio_batch_cb = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
	input_poll_cb = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
	input_state_cb = cb;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
	video_cb = cb;
	if (log_cb)
		log_cb(RETRO_LOG_INFO, "retro_set_video_refresh=%p\n", (void*)cb);
}

void retro_reset(void)
{
	if (!core_is_running())
		return;

	libretro_audio_reset();
	uae_reset(0, 0);
}

void retro_run(void)
{
	libretro_crop_frame++;
	apply_minimum_audio_latency();

	if (!ensure_core_fiber()) {
		poll_frontend_input();
		return;
	}

	if (core_shutdown_complete) {
		poll_frontend_input();
		return;
	}

	if (!core_started) {
		if (log_cb)
			log_cb(RETRO_LOG_INFO, "retro_run: starting core, core_fiber=%p\n", (void*)core_fiber);
		poll_frontend_input();
		libretro_audio_frames_this_run = 0;
		co_switch(core_fiber);
		if (!core_shutdown_complete) {
			libretro_drain_audio_frame();
			libretro_emit_audio_starvation_guard();
		}
		if (core_shutdown_complete)
			return;
		if (path_extension_lower(game_path) == "rp9")
			sync_rp9_disk_control_media();
		core_started = true;
		update_memory_map();
		return;
	}
	if (environ_cb) {
		bool updated = false;
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)
			libretro_options_dirty = true;
	}
	if (libretro_options_dirty) {
		apply_libretro_input_options();
		apply_libretro_statusline_options();
		apply_libretro_osk_options();
#ifdef WITH_MIDI
		apply_libretro_midi_options();
#endif
		if (get_libretro_crop_mode() == libretro_crop_mode::auto_crop)
			libretro_enable_core_auto_crop();
		else
			libretro_disable_core_auto_crop();
		update_core_option_visibility();
		libretro_options_dirty = false;
	}
	if (environ_cb) {
		const float refresh_rate = get_core_refresh_rate();
		if (fabsf(refresh_rate - last_refresh_rate) > 0.01f) {
			struct retro_system_av_info info;
			retro_get_system_av_info(&info);
			environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
			last_refresh_rate = refresh_rate;
		}
	}
	if (environ_cb) {
		bool fastforwarding = false;
		if (environ_cb(RETRO_ENVIRONMENT_GET_FASTFORWARDING, &fastforwarding)) {
			if (fastforwarding) {
				if (!currprefs.turbo_emulation) {
					warpmode(1);
					fastforward_forced = true;
				}
			} else if (fastforward_forced) {
				warpmode(0);
				fastforward_forced = false;
			}
			set_fastforward_override(fastforwarding);
		}
	}
	queue_pending_state();
	poll_input();
	libretro_audio_frames_this_run = 0;
	co_switch(core_fiber);
	if (!core_shutdown_complete) {
		libretro_drain_audio_frame();
		libretro_emit_audio_starvation_guard();
	}
	if (core_shutdown_complete)
		return;
	retire_pending_state();
	apply_cheats();
	update_memory_map();
	update_led_interface();
#ifdef WITH_MIDI
	if (midi_iface_ptr)
		midi_iface_ptr->flush();
#endif
	update_geometry();

	// Poll on-screen keyboard key repeat (directions held on a stable D-pad
	// or analog axis generate no further input events; repeat is driven here,
	// once per frame, on the thread that owns imgui_osk_process()).
	imgui_osk_update();
}

bool retro_load_game(const struct retro_game_info *info)
{
	if (core_started || core_shutdown_complete) {
		shutdown_core_fiber();
		delete_core_fiber();
	}
	ensure_core_fiber();
	reset_core_runtime_state();
	libretro_debug_open();
	// Defensive: by retro_load_game time, frontends that delay path setup will
	// have populated system_dir/save_dir, even if they were empty during
	// retro_set_environment / retro_init.
	sync_amiberry_home_dir_from_frontend();
	const struct retro_game_info_ext* info_ext = nullptr;
	if (environ_cb)
		environ_cb(RETRO_ENVIRONMENT_GET_GAME_INFO_EXT, &info_ext);
	snapshot_core_options();

	std::string path;
	if (info_ext && info_ext->full_path && *info_ext->full_path)
		path = info_ext->full_path;
	else if (info && info->path)
		path = info->path;

	const std::string ext = info_ext && info_ext->ext ? info_ext->ext : path_extension_lower(path);
	const bool is_whdload = (ext == "lha" || ext == "lzh");
	const bool is_rp9 = ext == "rp9";
	libretro_debug_log("retro_load_game: path='%s' ext='%s' is_whdload=%d is_rp9=%d\n",
		path.c_str(), ext.c_str(), is_whdload ? 1 : 0, is_rp9 ? 1 : 0);

	disk_images.clear();
	disk_index = 0;
	disk_ejected = false;
	last_disk_index = 0;
	last_disk_ejected = false;
	content_is_cd = false;

	if (is_whdload || is_rp9) {
		const char* content_label = is_rp9 ? "RP9" : "WHDLoad";
		const char* temp_prefix = is_rp9 ? "rp9_" : "whdload_";
		if (log_cb) {
			log_cb(RETRO_LOG_INFO, "%s content detected: path='%s' ext='%s'\n",
				content_label, path.c_str(), ext.c_str());
			if (info_ext)
				log_cb(RETRO_LOG_INFO, "%s info_ext: full_path='%s' archive_path='%s' archive_file='%s' file_in_archive=%d size=%zu\n",
					content_label,
					info_ext->full_path ? info_ext->full_path : "",
					info_ext->archive_path ? info_ext->archive_path : "",
					info_ext->archive_file ? info_ext->archive_file : "",
					info_ext->file_in_archive ? 1 : 0,
					info_ext->size);
		}
		if (is_whdload)
			setup_whdload_paths();

		std::string package_path = path;
		std::string package_temp_directory;
		bool extracted = false;

		if (info_ext && info_ext->data && info_ext->size > 0 &&
			(info_ext->file_in_archive || !info_ext->full_path || !*info_ext->full_path)) {
			const std::string base = info_ext->name ? info_ext->name : (is_rp9 ? "rp9" : "whdload");
			const std::string out_dir = !save_dir.empty() ? save_dir : (!system_dir.empty() ? system_dir : (!content_dir.empty() ? content_dir : "."));
			std::string safe_name = sanitize_filename(base);
			if (safe_name.length() > 200) safe_name.resize(200);
			const std::string out_file = std::string(temp_prefix) + safe_name + "." +
				(info_ext->ext ? info_ext->ext : (is_rp9 ? "rp9" : "lha"));
			std::string out_path;
			if (stage_content_file(out_dir, out_file, info_ext->data, info_ext->size,
				out_path, package_temp_directory)) {
				package_path = std::move(out_path);
				extracted = true;
			} else if (log_cb) {
				log_cb(RETRO_LOG_WARN, "Failed to stage %s data in %s\n", content_label, out_dir.c_str());
			}
		} else if (info_ext && info_ext->file_in_archive && info_ext->archive_path && info_ext->archive_file) {
			std::string vfs_path = std::string(info_ext->archive_path) + "#" + info_ext->archive_file;
			std::vector<uint8_t> data;
			if (vfs_read_all(vfs_path.c_str(), data)) {
				const std::string base = info_ext->name ? info_ext->name : path_basename(info_ext->archive_file);
				const std::string out_dir = !save_dir.empty() ? save_dir : (!system_dir.empty() ? system_dir : (!content_dir.empty() ? content_dir : "."));
				std::string safe_name = sanitize_filename(base);
				if (safe_name.length() > 200) safe_name.resize(200);
				const std::string out_file = std::string(temp_prefix) + safe_name + "." + ext;
				std::string out_path;
				if (stage_content_file(out_dir, out_file, data.data(), data.size(),
					out_path, package_temp_directory)) {
					package_path = std::move(out_path);
					extracted = true;
				} else if (log_cb) {
					log_cb(RETRO_LOG_WARN, "Failed to stage %s file in %s\n", content_label, out_dir.c_str());
				}
			}
		}

		if (!extracted)
			package_path = canonicalize_existing_host_path(package_path);

		if (!extracted && (has_non_ascii(package_path) || !file_readable(package_path.c_str()))) {
			std::vector<uint8_t> data;
			if (vfs_read_all(package_path.c_str(), data)) {
				const std::string base = path_basename(package_path);
				const std::string out_dir = !save_dir.empty() ? save_dir : (!system_dir.empty() ? system_dir : (!content_dir.empty() ? content_dir : "."));
				std::string safe_name = sanitize_filename(base);
				if (safe_name.length() > 200) safe_name.resize(200);
				const std::string out_file = std::string(temp_prefix) + safe_name;
				std::string out_path;
				if (stage_content_file(out_dir, out_file, data.data(), data.size(),
					out_path, package_temp_directory)) {
					package_path = std::move(out_path);
					extracted = true;
				} else if (log_cb) {
					log_cb(RETRO_LOG_WARN, "Failed to stage %s temp file in %s\n", content_label, out_dir.c_str());
				}
			} else if (log_cb) {
				log_cb(RETRO_LOG_WARN, "Failed to read %s path via VFS: %s\n", content_label, package_path.c_str());
			}
		}

		if (!package_path.empty()) {
			content_temp_path = extracted ? package_path : std::string();
			content_temp_directory = extracted ? package_temp_directory : std::string();
			libretro_debug_log("%s using path: %s (extracted=%d)\n", content_label, package_path.c_str(), extracted ? 1 : 0);
			if (!is_rp9) {
				DiskImage image;
				image.path = package_path;
				disk_images.push_back(image);
			}
			strncpy(game_path, package_path.c_str(), sizeof(game_path) - 1);
			game_path[sizeof(game_path) - 1] = '\0';
			if (log_cb)
				log_cb(RETRO_LOG_INFO, "%s using path: %s\n", content_label, game_path);
			return true;
		}
	}

	game_path[0] = '\0';
	if (ext == "uae") {
		const auto config_path = frontend_path_to_zfile_path(path);
		strncpy(game_path, config_path.c_str(), sizeof(game_path) - 1);
		game_path[sizeof(game_path) - 1] = '\0';
	} else if (!path.empty()) {
		std::string selected_disk;
		const auto ext_pos = path.find_last_of('.');
		const std::string path_ext = (ext_pos == std::string::npos) ? "" : path.substr(ext_pos);
		if (path_ext == ".m3u" || path_ext == ".m3u8") {
			if (!parse_m3u(path.c_str(), disk_images)) {
				if (log_cb)
					log_cb(RETRO_LOG_WARN, "Failed to parse m3u, using content path\n");
				DiskImage image;
				image.path = path;
				disk_images.push_back(image);
			}
		} else if (!load_archive_disk_images(path, disk_images, selected_disk)) {
			DiskImage image;
			image.path = path;
			disk_images.push_back(image);
		}

		if (!disk_images.empty()) {
			// A saved image path that matches nothing is stale: ignore the
			// restore and fall back to the browsed archive member, if any.
			bool restored = false;
			if (!initial_disk_path.empty()) {
				for (size_t i = 0; i < disk_images.size(); i++) {
					if (disk_images[i].path == initial_disk_path) {
						disk_index = static_cast<unsigned>(i);
						restored = true;
						break;
					}
				}
			} else if (initial_disk_index >= 0 && static_cast<unsigned>(initial_disk_index) < disk_images.size()) {
				disk_index = static_cast<unsigned>(initial_disk_index);
				restored = true;
			}
			if (!restored && !selected_disk.empty()) {
				for (size_t i = 0; i < disk_images.size(); i++) {
					if (zfile_path_key(disk_images[i].path) == selected_disk) {
						disk_index = static_cast<unsigned>(i);
						break;
					}
				}
			}
			strncpy(game_path, disk_images[disk_index].path.c_str(), sizeof(game_path) - 1);
			game_path[sizeof(game_path) - 1] = '\0';
		}
	}

	// Determine if content is CD-based (affects disc swap mechanism)
	const std::string gp_ext = path_extension_lower(game_path);
	if (game_path[0] && gp_ext != "uae") {
		if (is_cd_extension(gp_ext)) {
			content_is_cd = true;
		} else {
			// Check if the user explicitly selected a CD model
			const std::string base = model_base_name(cached_model.c_str());
			if (base == "CD32" || base == "CDTV")
				content_is_cd = true;
		}

		// Auto-detect CD32/CDTV content and override model if needed
		const cd_content_type cd_type = detect_cd_content(game_path, gp_ext);
		if (cd_type != CD_CONTENT_NONE) {
			content_is_cd = true;
			// Only auto-switch if the user hasn't already selected a CD model
			const std::string base = model_base_name(cached_model.c_str());
			const bool user_chose_cd = (base == "CD32" || base == "CDTV");
			if (!user_chose_cd) {
				// Use CD32FR (8MB fast RAM) for better game compatibility,
				// matching what cd_auto_prefs() does with config 3.
				const char* detected_model = (cd_type == CD_CONTENT_CDTV) ? "CDTV" : "CD32FR";
				if (log_cb)
					log_cb(RETRO_LOG_INFO, "CD content detected: auto-selecting model '%s' for %s\n",
						detected_model, game_path);
				cached_model = detected_model;
			}
		}
	}

	if (content_is_cd && log_cb)
		log_cb(RETRO_LOG_INFO, "Content is CD-based; disc swap will use cdimage0\n");

	// No content is valid: Amiga can boot to Workbench with just a Kickstart ROM
	if (game_path[0] == '\0' && log_cb)
		log_cb(RETRO_LOG_INFO, "No game content provided; booting to Workbench.\n");

	return true;
}

void retro_unload_game(void)
{
	shutdown_core_fiber();
	delete_core_fiber();
	reset_core_runtime_state();
	cheat_entries.clear();
	remove_content_temp_artifacts(content_temp_path, content_temp_directory);
	content_temp_path.clear();
	content_temp_directory.clear();
}

unsigned retro_get_region(void)
{
	return currprefs.ntscmode ? RETRO_REGION_NTSC : RETRO_REGION_PAL;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t num)
{
	return false;
}

size_t retro_serialize_size(void)
{
	size_t total = currprefs.chipmem.size + currprefs.bogomem.size;
	for (int i = 0; i < MAX_RAM_BOARDS; i++) {
		total += currprefs.fastmem[i].size;
		total += currprefs.z3fastmem[i].size;
	}
	total += currprefs.z3chipmem.size;
	total += currprefs.mbresmem_low.size;
	total += currprefs.mbresmem_high.size;
	total += 8 * 1024 * 1024;
	return std::max(total, pending_state.size());
}

bool retro_serialize(void *data, size_t size)
{
	if (!data || size == 0)
		return false;

	if (savestate_external_hdf_error())
		return false;
	// A loaded state the core has not applied yet is the current state.
	if (!pending_state.empty()) {
		if (pending_state.size() > size)
			return false;
		memcpy(data, pending_state.data(), pending_state.size());
		return true;
	}

	if (!core_is_running())
		return false;

	struct zfile *f = zfile_fopen_empty(NULL, _T("libretro"));
	if (!f) return false;

	if (save_state_internal(f, _T("Libretro Savestate"), 0, false) <= 0) {
		zfile_fclose(f);
		return false;
	}

	size_t actual_size = (size_t)zfile_size(f);
	if (actual_size > size)
	{
		zfile_fclose(f);
		return false;
	}

	size_t len;
	uae_u8 *ptr = zfile_get_data_pointer(f, &len);
	if (ptr)
	{
		memcpy(data, ptr, actual_size);
		zfile_fclose(f);
		return true;
	}

	zfile_fclose(f);
	return false;
}

bool retro_unserialize(const void *data, size_t size)
{
	const auto* bytes = static_cast<const uint8_t*>(data);
	if (core_shutdown_complete || !bytes || savestate_restore_memory_error(bytes, size))
		return false;

	// Restoring needs the CPU loop to unwind to m68k_go(), which runs
	// restore_state() followed by the hard reset that rebuilds memory maps,
	// devices and the filesystem from the restored chunks. Queue the state;
	// the core applies it as soon as it resumes inside the CPU loop. States
	// loaded before the core has booted (RetroArch auto-load) or while it is
	// mid-reset wait until it is.
	pending_state.assign(bytes, bytes + size);
	pending_state_queued = false;
	queue_pending_state();
	return true;
}

extern addrbank chipmem_bank;

void *retro_get_memory_data(unsigned id)
{
	if (!core_is_running() || !chipmem_bank.baseaddr)
		return NULL;

	switch (id)
	{
		case RETRO_MEMORY_SYSTEM_RAM:
			return chipmem_bank.baseaddr;
		default:
			return NULL;
	}
}

size_t retro_get_memory_size(unsigned id)
{
	if (!core_is_running() || !chipmem_bank.baseaddr)
		return 0;

	switch (id)
	{
		case RETRO_MEMORY_SYSTEM_RAM:
			return currprefs.chipmem.size;
		default:
			return 0;
	}
}

void retro_cheat_reset(void)
{
	cheat_entries.clear();
}

void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
	if (index >= cheat_entries.size())
		cheat_entries.resize(index + 1);

	CheatEntry &cheat = cheat_entries[index];
	cheat.enabled = enabled;
	cheat.ops.clear();

	if (!code || !*code)
		return;

	if (!parse_cheat_code(code, cheat.ops)) {
		cheat.enabled = false;
		if (log_cb)
			log_cb(RETRO_LOG_WARN, "Failed to parse cheat code: %s\n", code);
		return;
	}

	if (log_cb)
		log_cb(RETRO_LOG_INFO, "Cheat %u %s: %s\n", index, enabled ? "enabled" : "disabled", code);
}
