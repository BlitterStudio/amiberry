/*
 * UAE - The Un*x Amiga Emulator
 *
 * Amiberry interface
 *
 */

#ifndef _WIN32
#include <unistd.h>
#else
#include <io.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#ifdef __ANDROID__
#include <sched.h>
#include <sys/syscall.h>
#include <cerrno>
#include <cstdint>
#endif
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <dirent.h>
#include <cstdlib>
#include <ctime>
#include <csignal>
#include <iostream>
#include <fstream>
#include <filesystem>
#include <vector>
#include <unordered_map>
#include <functional>
#include <nlohmann/json.hpp>

#include "sysdeps.h"
#include "options.h"
#include "sounddep/sound.h"
#include "uae.h"
#include "memory.h"
#include "rommgr.h"
#include "custom.h"
#include "newcpu.h"
#include "xwin.h"
#include "gdb_server.h"
#include "keyboard.h"
#include "inputdevice.h"
#include "drawing.h"
#include "amiberry_gfx.h"
#include "irenderer.h"
#include "autoconf.h"
#include "gui.h"
#include "disk.h"
#include "savestate.h"
#include "zfile.h"
#ifdef VIDEOGRAB
#include "videograb.h"
#endif
#ifdef AMIBERRY_NATIVE_WINDOWS_UI
#include "windows/settings_bridge.h"
#endif
#include "7z/Sha256.h"
#include "zarchive.h"
#include "rtgmodes.h"
#include "gfxboard.h"
#include "devices.h"
#include <map>
#include "ioport.h"
#include <parser.h>
#include <sstream>

#include "amiberry_input.h"
#include "amiberry_adpf.h"
#include "amiberry_rp9.h"
#include "amiberry_whd_splash.h"
#include "amiberry_reset_chipset_prefs.h"
#include "amiberry_update.h"
#include "amiberry_curl.h"
#include "amiberry_update_asset_policy.h"
#include "settings/amiberry_actions.h"
#include "settings/amiberry_media.h"
#include "clipboard.h"
#include "gui_layout_scale.h"
#include "fsdb.h"
#include "host_fs.h"
#include "android_shared_media.h"
#include "scsidev.h"
#ifdef FLOPPYBRIDGE
#include "floppybridge_lib.h"
#endif
#include "registry.h"
#include "threaddep/thread.h"
#include "sana2.h"
#include "gui_handling_platform.h"
#include "gui/gui_handling.h"
#include "on_screen_joystick.h"
#include "amiberry_mouse_capture.h"
#include "amiberry_gfx_geometry.h"
#include "amiberry_mouse_delta.h"
#include "imgui_osk.h"
#include "native_ui_tests.h"
#include "native_ui_host.h"
#include "ios_external_hdf.h"
#ifdef __ANDROID__
#include "android_touch_mouse.h"
#include "android_overlay.h"
#endif
#include "macos_bookmarks.h"
#include "macos_window.h"
#include <mutex>
#if !defined(LIBRETRO) && defined(AMIBERRY_HAS_CURL)
#include <curl/curl.h>
#endif

#ifdef __MACH__
#include <string>
#include <mach-o/dyld.h>
#include <CoreFoundation/CoreFoundation.h>
#ifdef AMIBERRY_MACOS
#include <DiskArbitration/DiskArbitration.h>
#endif
#endif

#ifdef AHI
#include "ahi_v1.h"
#include "sana2.h"
#include "ethernet.h"
#endif

#ifdef USE_GPIOD
#include <gpiod.h>
struct gpiod_chip* chip;
#if defined(GPIOD_VERSION_MAJOR) && GPIOD_VERSION_MAJOR >= 2
struct gpiod_line_request* gpio_request;
#else
const char* chipname = "gpiochip0";
struct gpiod_line* lineRed;    // Red LED
struct gpiod_line* lineGreen;  // Green LED
struct gpiod_line* lineYellow; // Yellow LED
#endif
#endif

#ifdef USE_IPC_SOCKET
#include "amiberry_ipc.h"
#endif

extern int run_jit_selftest_cli(void);
extern int console_logging;

#ifdef __ANDROID__
static android_touch_mouse::PumpCoordinator android_touch_mouse_coordinator;
static std::array<android_touch_mouse::ButtonSourceComposer,
	MAX_INPUT_DEVICES> android_mouse_button_sources;
static int android_touch_mouse_index = -1;
static int android_touch_mouse_window_width = 640;
static int android_touch_mouse_window_height = 480;
static double android_touch_mouse_display_scale = 1.0;
static std::vector<android_touch_mouse::TouchKey> android_touch_mouse_drain;
static bool android_last_osk_rendering = false;
static bool android_last_joystick_enabled = false;
static bool android_pen_blocks_touch = false;
static std::atomic<bool> android_touch_neutralization_pending{false};

// Sub-pixel relative mouse accumulation (amiberry_mouse_delta.h): one
// residual per mouse for the captured absolute-hover path (#2285).
static std::array<amiberry_mouse_delta_accumulator, MAX_INPUT_DEVICES>
	android_mouse_deltas;

struct AndroidGuiSwipeFilterContact {
	std::atomic<android_touch_mouse::TouchId> touch_id{0};
	std::atomic<android_touch_mouse::FingerId> finger_id{0};
};

static std::array<AndroidGuiSwipeFilterContact, 2>
	android_gui_swipe_filter_contacts;
static constexpr std::uint32_t ANDROID_GUI_SWIPE_FILTER_ALL_CONTACTS =
	(1u << android_gui_swipe_filter_contacts.size()) - 1u;
static std::atomic<std::uint32_t> android_gui_swipe_filter_active_mask{0};

static void neutralize_touch_controls(void);
static bool amiberry_android_touch_identity_eligible(SDL_TouchID touch_id);
static bool amiberry_android_direct_touch_eligible(SDL_TouchID touch_id);
static android_touch_mouse::TouchKey amiberry_android_touch_key(const SDL_Event& event);

static void amiberry_android_clear_gui_swipe_filter()
{
	android_gui_swipe_filter_active_mask.store(0, std::memory_order_release);
}

static void amiberry_android_reset_mouse_deltas()
{
	android_mouse_deltas.fill({});
}

static amiberry_mouse_delta_accumulator& amiberry_android_mouse_delta(
	const int mouse_index)
{
	if (mouse_index < 0 || mouse_index >= MAX_INPUT_DEVICES)
		return android_mouse_deltas[0];
	return android_mouse_deltas[mouse_index];
}

static void amiberry_android_publish_gui_swipe_filter(
	const std::vector<android_touch_mouse::TouchKey>& keys)
{
	amiberry_android_clear_gui_swipe_filter();
	if (keys.size() < android_gui_swipe_filter_contacts.size())
		return;
	for (std::size_t i = 0; i < android_gui_swipe_filter_contacts.size(); ++i) {
		auto& contact = android_gui_swipe_filter_contacts[i];
		contact.touch_id.store(keys[i].touch_id, std::memory_order_relaxed);
		contact.finger_id.store(keys[i].finger_id, std::memory_order_relaxed);
	}
	android_gui_swipe_filter_active_mask.store(
		ANDROID_GUI_SWIPE_FILTER_ALL_CONTACTS, std::memory_order_release);
}

static void amiberry_android_retire_gui_swipe_filter_contact(const SDL_Event& event)
{
	if (event.type != SDL_EVENT_FINGER_UP
		&& event.type != SDL_EVENT_FINGER_CANCELED)
		return;
	const auto key = amiberry_android_touch_key(event);
	const auto active_mask = android_gui_swipe_filter_active_mask.load(
		std::memory_order_acquire);
	std::uint32_t retire_mask = 0;
	for (std::size_t i = 0; i < android_gui_swipe_filter_contacts.size(); ++i) {
		const std::uint32_t contact_mask = 1u << i;
		if ((active_mask & contact_mask) == 0)
			continue;
		const auto& contact = android_gui_swipe_filter_contacts[i];
		if (contact.touch_id.load(std::memory_order_relaxed) == key.touch_id
			&& contact.finger_id.load(std::memory_order_relaxed) == key.finger_id)
			retire_mask |= contact_mask;
	}
	if (retire_mask != 0)
		android_gui_swipe_filter_active_mask.fetch_and(
			~retire_mask, std::memory_order_acq_rel);
}

static bool amiberry_android_filter_gui_swipe_event(const SDL_Event* event)
{
	if (android_gui_swipe_filter_active_mask.load(std::memory_order_acquire) == 0)
		return false;
	if ((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN
		|| event->type == SDL_EVENT_MOUSE_BUTTON_UP)
		&& event->button.which == SDL_TOUCH_MOUSEID)
		return true;
	if (event->type == SDL_EVENT_MOUSE_MOTION
		&& event->motion.which == SDL_TOUCH_MOUSEID)
		return true;
	amiberry_android_retire_gui_swipe_filter_contact(*event);
	return false;
}

static void amiberry_android_clear_touch_drain()
{
	android_touch_mouse_drain.clear();
}

static void amiberry_android_seed_touch_drain()
{
	if (android_touch_mouse_coordinator.state()
		== android_touch_mouse::State::gui_consumed)
		return;
	const auto keys = android_touch_mouse_coordinator.tracked_keys();
	if (keys.empty())
		return;
	android_touch_mouse_drain = keys;
}

static bool amiberry_android_handle_drained_touch(const SDL_Event& event)
{
	if (android_touch_mouse_drain.empty()
		|| !amiberry_android_touch_identity_eligible(event.tfinger.touchID))
		return false;
	const auto key = amiberry_android_touch_key(event);
	if (key.touch_id != android_touch_mouse_drain.front().touch_id)
		return false;
	const auto found = std::find(android_touch_mouse_drain.begin(),
		android_touch_mouse_drain.end(), key);
	if (found != android_touch_mouse_drain.end()) {
		if (event.type == SDL_EVENT_FINGER_UP
			|| event.type == SDL_EVENT_FINGER_CANCELED)
			android_touch_mouse_drain.erase(found);
		return true;
	}
	if (event.type == SDL_EVENT_FINGER_DOWN
		&& amiberry_android_direct_touch_eligible(event.tfinger.touchID)) {
		android_touch_mouse_drain.push_back(key);
		return true;
	}
	return false;
}

static bool amiberry_android_touch_mouse_route_eligible()
{
	return !gui_running && isfocus() != 0;
}

static bool amiberry_android_touch_identity_eligible(SDL_TouchID touch_id)
{
	return touch_id != SDL_MOUSE_TOUCHID
		&& touch_id != SDL_PEN_TOUCHID;
}

static bool amiberry_android_direct_touch_eligible(SDL_TouchID touch_id)
{
	return amiberry_android_touch_identity_eligible(touch_id)
		&& SDL_GetTouchDeviceType(touch_id) == SDL_TOUCH_DEVICE_DIRECT;
}

static android_touch_mouse::TouchKey amiberry_android_touch_key(const SDL_Event& event)
{
	return {static_cast<android_touch_mouse::TouchId>(event.tfinger.touchID),
		static_cast<android_touch_mouse::FingerId>(event.tfinger.fingerID)};
}

static int amiberry_android_resolve_touch_mouse_index()
{
	for (int port = 0; port < MAX_JPORTS; ++port) {
		const int mouse_index = jsem_ismouse(port, &currprefs);
		if (mouse_index >= 0)
			return mouse_index;
	}
	return -1;
}

static void amiberry_android_set_composed_mouse_button(int mouse_index,
	android_touch_mouse::ButtonSource source,
	android_touch_mouse::MouseButton button, bool pressed)
{
	if (mouse_index < 0 || mouse_index >= MAX_INPUT_DEVICES)
		return;
	const auto transition = android_mouse_button_sources[mouse_index].set(
		source, button, pressed);
	if (!transition)
		return;
	const int button_index = transition->button == android_touch_mouse::MouseButton::left
		? 0 : 1;
	setmousebuttonstate(mouse_index, button_index, transition->pressed ? 1 : 0);
}

static void amiberry_android_apply_button_transitions(int mouse_index,
	const std::vector<android_touch_mouse::ButtonTransition>& transitions)
{
	for (const auto& transition : transitions) {
		const int button_index = transition.button
			== android_touch_mouse::MouseButton::left ? 0 : 1;
		setmousebuttonstate(mouse_index, button_index,
			transition.pressed ? 1 : 0);
	}
}

static void amiberry_android_clear_mouse_button_sources(int mouse_index)
{
	if (mouse_index < 0 || mouse_index >= MAX_INPUT_DEVICES)
		return;
	amiberry_android_apply_button_transitions(mouse_index,
		android_mouse_button_sources[mouse_index].clear_all());
}

static void amiberry_android_clear_all_mouse_button_sources()
{
	for (int mouse_index = 0; mouse_index < MAX_INPUT_DEVICES; ++mouse_index)
		amiberry_android_clear_mouse_button_sources(mouse_index);
}

static void amiberry_android_apply_touch_mouse_actions(
	const std::vector<android_touch_mouse::Action>& actions, int mouse_index)
{
	using android_touch_mouse::ActionType;
	using android_touch_mouse::ButtonSource;
	for (const auto& action : actions) {
		if (action.type == ActionType::open_gui) {
			amiberry_android_publish_gui_swipe_filter(
				android_touch_mouse_coordinator.tracked_keys());
			inputdevice_add_inputcode(AKS_ENTERGUI, 1, nullptr);
			continue;
		}
		if (mouse_index < 0)
			continue;
		switch (action.type) {
		case ActionType::relative_delta:
			setmousestate(mouse_index, 0, action.delta_x, 0);
			setmousestate(mouse_index, 1, action.delta_y, 0);
			break;
		case ActionType::button_down:
		case ActionType::button_up:
			amiberry_android_set_composed_mouse_button(mouse_index, ButtonSource::gesture,
				action.button, action.type == ActionType::button_down);
			break;
		case ActionType::click_pulse:
		case ActionType::open_gui:
			break;
		}
	}
}

static void amiberry_android_snapshot_touch_geometry(const SDL_Event& event)
{
	SDL_Window* window = SDL_GetWindowFromID(event.tfinger.windowID);
	if (!window)
		return;
	int width = 0;
	int height = 0;
	SDL_GetWindowSize(window, &width, &height);
	if (width > 0)
		android_touch_mouse_window_width = width;
	if (height > 0)
		android_touch_mouse_window_height = height;
	const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
	const float scale = display ? SDL_GetDisplayContentScale(display) : 1.0f;
	android_touch_mouse_display_scale = scale > 0.0f ? scale : 1.0;
}

static android_touch_mouse::TouchFact amiberry_android_touch_fact(const SDL_Event& event)
{
	using android_touch_mouse::ContactPhase;
	ContactPhase phase = ContactPhase::motion;
	if (event.type == SDL_EVENT_FINGER_DOWN)
		phase = ContactPhase::down;
	else if (event.type == SDL_EVENT_FINGER_UP)
		phase = ContactPhase::up;
	else if (event.type == SDL_EVENT_FINGER_CANCELED)
		phase = ContactPhase::cancel;
	const double width = android_touch_mouse_window_width;
	const double height = android_touch_mouse_window_height;
	const double scale = android_touch_mouse_display_scale;
	return {amiberry_android_touch_key(event), phase, event.tfinger.timestamp,
		event.tfinger.x * width / scale, event.tfinger.y * height / scale,
		event.tfinger.dx * width, event.tfinger.dy * height,
		event.tfinger.y};
}

static bool amiberry_android_touch_mouse_mapping_changed()
{
	return android_touch_mouse_coordinator.tracked_contacts() > 0
		&& amiberry_android_resolve_touch_mouse_index() != android_touch_mouse_index;
}

static void amiberry_android_touch_mouse_neutralize()
{
	amiberry_android_seed_touch_drain();
	amiberry_android_apply_touch_mouse_actions(
		android_touch_mouse_coordinator.neutralize(), android_touch_mouse_index);
	android_touch_mouse_index = -1;
}

static void amiberry_android_handle_removed_mouse_index(int mouse_index)
{
	if (mouse_index < 0)
		return;
	if (android_touch_mouse_index == mouse_index)
		amiberry_android_touch_mouse_neutralize();
	amiberry_android_clear_mouse_button_sources(mouse_index);
}

static void amiberry_android_check_touch_overlay_transitions()
{
	const bool osk_rendering = imgui_osk_should_render();
	const bool joystick_enabled = on_screen_joystick_is_enabled();
	if (osk_rendering != android_last_osk_rendering
		|| joystick_enabled != android_last_joystick_enabled)
		neutralize_touch_controls();
	android_last_osk_rendering = osk_rendering;
	android_last_joystick_enabled = joystick_enabled;
}

static bool amiberry_android_touch_mouse_owns(const SDL_Event& event)
{
	return amiberry_android_touch_identity_eligible(event.tfinger.touchID)
		&& android_touch_mouse_coordinator.owns(amiberry_android_touch_key(event));
}

static void amiberry_android_touch_mouse_prepare_added_contact(const SDL_Event& event)
{
	if (event.type != SDL_EVENT_FINGER_DOWN
		|| !amiberry_android_direct_touch_eligible(event.tfinger.touchID))
		return;
	amiberry_android_apply_touch_mouse_actions(
		android_touch_mouse_coordinator.terminate_for_nonowning_contact(
			amiberry_android_touch_key(event)), android_touch_mouse_index);
}

static bool amiberry_android_route_touch_mouse(const SDL_Event& event)
{
	if (!amiberry_android_touch_mouse_route_eligible()
		|| android_pen_blocks_touch
		|| !amiberry_android_touch_identity_eligible(event.tfinger.touchID))
		return false;
	const auto key = amiberry_android_touch_key(event);
	const bool owned = android_touch_mouse_coordinator.owns(key);
	if (!owned && !amiberry_android_direct_touch_eligible(event.tfinger.touchID))
		return false;
	if (amiberry_android_touch_mouse_mapping_changed()) {
		amiberry_android_touch_mouse_neutralize();
		return true;
	}
	if (event.type == SDL_EVENT_FINGER_DOWN
		&& android_touch_mouse_coordinator.tracked_contacts() == 0) {
		amiberry_android_snapshot_touch_geometry(event);
		android_touch_mouse_index = amiberry_android_resolve_touch_mouse_index();
	}
	amiberry_android_apply_touch_mouse_actions(
		android_touch_mouse_coordinator.handle(amiberry_android_touch_fact(event)),
		android_touch_mouse_index);
	if (android_touch_mouse_index < 0)
		android_touch_mouse_coordinator.forget_recent_tap();
	return true;
}

static void amiberry_android_touch_mouse_begin_pump()
{
	amiberry_android_apply_touch_mouse_actions(
		android_touch_mouse_coordinator.begin_pump(SDL_GetTicksNS()),
		android_touch_mouse_index);
}

static void amiberry_android_touch_mouse_tick()
{
	if (android_touch_mouse_coordinator.tracked_contacts() == 0)
		return;
	if (amiberry_android_touch_mouse_mapping_changed()) {
		amiberry_android_touch_mouse_neutralize();
		return;
	}
	if (android_touch_mouse_index < 0)
		return;
	amiberry_android_apply_touch_mouse_actions(
		android_touch_mouse_coordinator.tick(SDL_GetTicksNS()),
		android_touch_mouse_index);
}

static bool SDLCALL android_touch_event_filter(void*, SDL_Event* event)
{
	if (amiberry_android_filter_gui_swipe_event(event))
		return false;
	// Android lifecycle delivery may occur away from the SDL event thread.
	// Publish a request here; emulated input is neutralized by process_event().
	switch (event->type) {
	case SDL_EVENT_TERMINATING:
	case SDL_EVENT_QUIT:
	case SDL_EVENT_WILL_ENTER_BACKGROUND:
	case SDL_EVENT_DID_ENTER_BACKGROUND:
	case SDL_EVENT_WILL_ENTER_FOREGROUND:
	case SDL_EVENT_WINDOW_FOCUS_LOST:
	case SDL_EVENT_WINDOW_MINIMIZED:
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		amiberry_android_clear_gui_swipe_filter();
		android_touch_neutralization_pending.store(true, std::memory_order_release);
		break;
	case SDL_EVENT_DID_ENTER_FOREGROUND:
		amiberry_android_clear_gui_swipe_filter();
		android_touch_neutralization_pending.store(true, std::memory_order_release);
		for (int i = 0; i < MAX_AMIGAMONITORS; ++i)
			amiberry_mark_rtg_full_render(&AMonitors[i]);
		break;
	case SDL_EVENT_FINGER_CANCELED:
		android_touch_neutralization_pending.store(true, std::memory_order_release);
		break;
	default:
		break;
	}
	return true;
}
#endif

#if defined(_WIN32) && !defined(LIBRETRO)
namespace {

bool windows_clock_sync_pending;

class WindowsResumeNotifications
{
	using RegisterNotification = HPOWERNOTIFY (WINAPI*)(HANDLE, DWORD);
	using UnregisterNotification = BOOL (WINAPI*)(HPOWERNOTIFY);

	static constexpr wchar_t class_name[] = L"AmiberryPowerNotifications";
	const HINSTANCE instance = GetModuleHandleW(nullptr);
	ATOM window_class = 0;
	HWND window = nullptr;
	HPOWERNOTIFY notification = nullptr;
	UnregisterNotification unregister_notification = nullptr;

	static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
	{
		if (message == WM_POWERBROADCAST && wparam == PBT_APMRESUMEAUTOMATIC) {
			// setsystime() touches guest state; defer it to the emulation loop.
			windows_clock_sync_pending = true;
			return TRUE;
		}
		return DefWindowProcW(hwnd, message, wparam, lparam);
	}

public:
	WindowsResumeNotifications()
	{
		const auto user32 = GetModuleHandleW(L"user32.dll");
		const auto register_notification = reinterpret_cast<RegisterNotification>(
			GetProcAddress(user32, "RegisterSuspendResumeNotification"));
		unregister_notification = reinterpret_cast<UnregisterNotification>(
			GetProcAddress(user32, "UnregisterSuspendResumeNotification"));
		if (!register_notification || !unregister_notification)
			return;

		// SDL dispatches messages for all windows on this thread. A dedicated
		// recipient stays registered when the emulation window is minimized or recreated,
		// and handles sent messages that bypass SDL's message hook.
		WNDCLASSW cls{};
		cls.hInstance = instance;
		cls.lpszClassName = class_name;
		cls.lpfnWndProc = window_proc;
		window_class = RegisterClassW(&cls);
		if (window_class)
			window = CreateWindowExW(0, class_name, nullptr, 0, 0, 0, 0, 0,
				HWND_MESSAGE, nullptr, instance, nullptr);
		if (window)
			notification = register_notification(window, DEVICE_NOTIFY_WINDOW_HANDLE);
		if (!notification)
			write_log("Could not register Windows resume notifications (error %lu).\n", GetLastError());
	}

	WindowsResumeNotifications(const WindowsResumeNotifications&) = delete;
	WindowsResumeNotifications& operator=(const WindowsResumeNotifications&) = delete;

	~WindowsResumeNotifications()
	{
		if (notification)
			unregister_notification(notification);
		if (window)
			DestroyWindow(window);
		if (window_class)
			UnregisterClassW(class_name, instance);
		windows_clock_sync_pending = false;
	}
};

} // namespace
#endif

static void neutralize_touch_controls()
{
	on_screen_joystick_release_all();
#ifdef __ANDROID__
	amiberry_android_touch_mouse_neutralize();
#endif
}

#if !defined(__ANDROID__) && !defined(LIBRETRO)
// SDL3 hands the app lifecycle events only to event watchers, in the call
// stack that sends them; it never queues them. On iOS that is UIKit's
// notification, on the main thread while the emulator pumps events between
// frames, so the emulation can be paused (and saved) here. Android has its
// own filter (android_touch_event_filter), a libretro core's front end owns
// the lifecycle, and desktops send none of these.
// SDL sends each of these events twice (scene and application).
static struct {
	bool active = false; // paused for the background
	bool owned = false;  // ... by this: the emulation was running
} background_pause;

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
static Uint32 deferred_app_pause_event;
#endif

static void apply_app_lifecycle_event(Uint32 type)
{
	switch (type) {
	case SDL_EVENT_WILL_ENTER_BACKGROUND:
		// The app is no longer active (the Control Center counts): touches
		// end, and the emulation pauses unless the user paused it already.
		neutralize_touch_controls();
#ifdef AMIBERRY_NATIVE_HOST
		native_host_hide_keyboard();
#endif
#ifdef __ANDROID__
		android_osk_hide();
#endif
		if (!background_pause.active) {
			background_pause.active = true;
			background_pause.owned = pause_emulation == 0;
			// setpaused() releases held host keys and pauses the sound and
			// the CPU thread (no focus loss need come first, as with the
			// Control Center).
			if (background_pause.owned)
				setpaused(1);
		}
		break;
	case SDL_EVENT_DID_ENTER_BACKGROUND:
#ifdef AMIBERRY_NATIVE_HOST
		// The system may end the app from here on; the save is written
		// between frames (this can run mid-frame, where the run loop is
		// pumped for input).
		native_host_request_autosave();
#endif
		break;
	case SDL_EVENT_DID_ENTER_FOREGROUND:
		neutralize_touch_controls();
		for (int i = 0; i < MAX_AMIGAMONITORS; ++i)
			amiberry_mark_rtg_full_render(&AMonitors[i]);
		if (background_pause.active) {
			background_pause.active = false;
			// Only the pause this set ends (not the settings UI's, say).
			if (background_pause.owned && pause_emulation == 1)
				resumepaused(1);
		}
		break;
	default:
		break;
	}
}

static bool SDLCALL app_lifecycle_watch(void*, SDL_Event* event)
{
	if (!is_mainthread())
		return true;
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND || event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
		if (amiberry_ios_external_hdf_wait_active()) {
			// setpaused() can service the CPU mailbox. Do not reenter it
			// while a controller access is waiting for Files coordination.
			deferred_app_pause_event = event->type;
			return true;
		}
		deferred_app_pause_event = 0;
	}
#endif
	apply_app_lifecycle_event(event->type);
	return true;
}
#endif

static void drain_pending_touch_neutralization()
{
#ifdef __ANDROID__
	// process_event() is the SDL event/main-thread boundary for input injection.
	if (android_touch_neutralization_pending.exchange(false,
		std::memory_order_acq_rel))
		neutralize_touch_controls();
#endif
}

static SDL_ThreadID mainthreadid;
static int logging_started;

bool amiberry_dump_config_mode = false;
static TCHAR* inipath = nullptr;
extern FILE* debugfile;
static int forceroms;
static bool force_perf_log;
static void* tablet;
SDL_Cursor* normalcursor;

TCHAR VersionStr[256];
TCHAR BetaStr[64];

int paraport_mask;

int pause_emulation;

static int sound_closed;
static int recapture;
static int focus;
static int mouseinside;
static int pending_mousecapture_monid = -1;
static int pending_mousecapture_active;
// Sticky flag: set when the user explicitly releases the mouse (Ctrl-Alt,
// middle-button untrap, magic-mouse edge release). Suppresses automatic
// recapture on focus_gained and the window-position snap-back heuristic
// so that release sticks until the user clicks back inside the window.
static bool user_released_capture;
static bool suppress_capture_click_release;
static SDL_MouseID suppress_capture_click_mouse_id;
int mouseactive;
int mouse_monid;
int minimized;
int monitor_off;

static SDL_Condition* cpu_wakeup_event;
static SDL_Mutex* cpu_wakeup_mutex;
static volatile bool cpu_wakeup_event_triggered;

int quickstart_model = 0;
int quickstart_conf = 0;
int quickstart_compa = 0;
bool host_poweroff = false;
int relativepaths = 0;
int saveimageoriginalpath = 0;
int net_enumerated;
struct netdriverdata* ndd[MAX_TOTAL_NET_DEVICES + 1];

whdload_options whdload_prefs = {};
struct amiberry_options amiberry_options = {};
amiberry_gui_theme gui_theme = {};
amiberry_hotkey enter_gui_key;
SDL_GamepadButton enter_gui_button = SDL_GAMEPAD_BUTTON_INVALID;
amiberry_hotkey quit_key;
amiberry_hotkey action_replay_key;
amiberry_hotkey fullscreen_key;
amiberry_hotkey minimize_key;
amiberry_hotkey left_amiga_key;
amiberry_hotkey right_amiga_key;
amiberry_hotkey vkbd_key;
SDL_GamepadButton vkbd_button = SDL_GAMEPAD_BUTTON_INVALID;
amiberry_hotkey screenshot_key;
amiberry_hotkey debugger_key;

bool lctrl_pressed, rctrl_pressed, lalt_pressed, ralt_pressed, lshift_pressed, rshift_pressed, lgui_pressed, rgui_pressed;
bool mouse_grabbed = false;

std::string get_version_string()
{
	return VersionStr;
}

std::string get_copyright_notice()
{
	return COPYRIGHT;
}

std::string get_sdl_version_string()
{
	const int version = SDL_GetVersion();
	const int major = SDL_VERSIONNUM_MAJOR(version);
	const int minor = SDL_VERSIONNUM_MINOR(version);
	const int micro = SDL_VERSIONNUM_MICRO(version);
	std::ostringstream sdl_version;
	sdl_version << "SDL " << major << "." << minor << "." << micro;
	return sdl_version.str();
}

std::vector<int> parse_color_string(const std::string& input)
{
	std::vector<int> result;
	std::stringstream ss(input);
	std::string token;
	while (std::getline(ss, token, ',')) {
		result.push_back(std::stoi(token));
	}
	return result;
}

// The gamepad button a shortcut value names. SDL reads button names without
// regard to case, so a letter key ("A", "B", "X", "Y" as the key captures
// record them) would also be the South, East, West or North button; a
// one-letter value names a button only spelled as SDL spells it ("a").
SDL_GamepadButton gamepad_button_from_config(const std::string& value)
{
	const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(value.c_str());
	if (button == SDL_GAMEPAD_BUTTON_INVALID || value.size() != 1)
		return button;
	const char* name = SDL_GetGamepadStringForButton(button);
	return name && value == name ? button : SDL_GAMEPAD_BUTTON_INVALID;
}

amiberry_hotkey get_hotkey_from_config(const std::string& config_option)
{
	amiberry_hotkey hotkey = {};

	if (config_option.empty()) return hotkey;

	// Use static lookup tables to avoid repeated string allocations and comparisons
	static const std::unordered_map<std::string, std::function<void(hotkey_modifiers&)>> modifier_map = {
		{"LCtrl", [](hotkey_modifiers& m) { m.lctrl = true; }},
		{"RCtrl", [](hotkey_modifiers& m) { m.rctrl = true; }},
		{"LAlt", [](hotkey_modifiers& m) { m.lalt = true; }},
		{"RAlt", [](hotkey_modifiers& m) { m.ralt = true; }},
		{"LShift", [](hotkey_modifiers& m) { m.lshift = true; }},
		{"RShift", [](hotkey_modifiers& m) { m.rshift = true; }},
		{"LGUI", [](hotkey_modifiers& m) { m.lgui = true; }},
		{"RGUI", [](hotkey_modifiers& m) { m.rgui = true; }}
	};

	static const std::unordered_map<std::string, const char*> sdl_key_name_map = {
		// Modifier keys (ImGui short names → SDL names)
		{"LCtrl", "Left Ctrl"},
		{"RCtrl", "Right Ctrl"},
		{"LAlt", "Left Alt"},
		{"RAlt", "Right Alt"},
		{"LShift", "Left Shift"},
		{"RShift", "Right Shift"},
		{"LGUI", "Left GUI"},
		{"RGUI", "Right GUI"},
		// ImGui full names → SDL names (from ImGui::GetKeyName)
		{"LeftCtrl", "Left Ctrl"},
		{"RightCtrl", "Right Ctrl"},
		{"LeftAlt", "Left Alt"},
		{"RightAlt", "Right Alt"},
		{"LeftShift", "Left Shift"},
		{"RightShift", "Right Shift"},
		{"LeftSuper", "Left GUI"},
		{"RightSuper", "Right GUI"},
		// Arrow keys
		{"LeftArrow", "Left"},
		{"RightArrow", "Right"},
		{"UpArrow", "Up"},
		{"DownArrow", "Down"},
		// Punctuation / symbol keys
		{"Equal", "="},
		{"Minus", "-"},
		{"Comma", ","},
		{"Period", "."},
		{"Slash", "/"},
		{"Backslash", "\\"},
		{"Semicolon", ";"},
		{"Apostrophe", "'"},
		{"GraveAccent", "`"},
		{"LeftBracket", "["},
		{"RightBracket", "]"},
		// Keypad names emitted by the desktop hotkey picker
		{"Keypad0", "Keypad 0"},
		{"Keypad1", "Keypad 1"},
		{"Keypad2", "Keypad 2"},
		{"Keypad3", "Keypad 3"},
		{"Keypad4", "Keypad 4"},
		{"Keypad5", "Keypad 5"},
		{"Keypad6", "Keypad 6"},
		{"Keypad7", "Keypad 7"},
		{"Keypad8", "Keypad 8"},
		{"Keypad9", "Keypad 9"},
		{"KeypadDecimal", "Keypad ."},
		{"KeypadDivide", "Keypad /"},
		{"KeypadMultiply", "Keypad *"},
		{"KeypadSubtract", "Keypad -"},
		{"KeypadAdd", "Keypad +"},
		{"KeypadEnter", "Keypad Enter"},
		{"KeypadEqual", "Keypad ="},
		// Misc keys
		{"Enter", "Return"},
		{"NumLock", "Numlock"},
		{"ScrollLock", "ScrollLock"},
		{"PrintScreen", "PrintScreen"},
	};

	// Parse tokens more efficiently without modifying the original string
	size_t start = 0;
	size_t pos = 0;
	constexpr char delimiter = '+';

	while ((pos = config_option.find(delimiter, start)) != std::string::npos)
	{
		const std::string token = config_option.substr(start, pos - start);

		// Use lookup table for O(1) modifier detection
		const auto it = modifier_map.find(token);
		if (it != modifier_map.end()) {
			it->second(hotkey.modifiers);
		}

		start = pos + 1;
	}

	// The remaining part is the key name
	hotkey.key_name = config_option.substr(start);

	// Use lookup table for SDL name mapping
	const auto sdl_it = sdl_key_name_map.find(hotkey.key_name);
	const char* sdl_key_name = (sdl_it != sdl_key_name_map.end()) ? sdl_it->second : hotkey.key_name.c_str();

	// A value naming a gamepad button ("a", the South button) is that
	// button, not also the key SDL reads the name as regardless of case.
	hotkey.button = gamepad_button_from_config(hotkey.key_name);
	hotkey.scancode = hotkey.button >= 0 ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(sdl_key_name);

	return hotkey;
}

static void set_key_configs(const uae_prefs* p)
{
	// amiberry.conf defaults are already applied via target_default_options()
	// during config loading, so p->* already contains the system defaults if
	// the .uae config didn't override them. Always use p->* directly — the
	// previous fallback to amiberry_options prevented users from clearing
	// hotkeys (empty string was treated as "not set" and the default was
	// re-applied, even though the user explicitly cleared it).

	enter_gui_key = get_hotkey_from_config(p->open_gui);
	if (enter_gui_key.scancode == 0)
		enter_gui_key.scancode = SDL_SCANCODE_F12;

	// Install the OSK toggle button only while the on-screen keyboard is
	// enabled: with it disabled, intercepting the button would swallow input
	// games could use (AKS_OSK does nothing in that state). Enabling the
	// keyboard later reinstalls it (gfx_prefs_check).
	if (p->vkbd_enabled)
	{
		vkbd_key = get_hotkey_from_config(p->vkbd_toggle);
		vkbd_button = gamepad_button_from_config(p->vkbd_toggle);
	}
	else
	{
		vkbd_key = {};
		vkbd_button = SDL_GAMEPAD_BUTTON_INVALID;
	}

	enter_gui_button = gamepad_button_from_config(p->open_gui);
#ifdef __ANDROID__
	// Android: default Start button as pause/GUI toggle for hardware controllers
	// (no F12 key available, and software back button isn't accessible from gamepads).
	// An explicitly selected Start keyboard toggle wins over that fallback; Guide
	// and Back remain available as menu triggers.
	if (enter_gui_button == SDL_GAMEPAD_BUTTON_INVALID && vkbd_button != SDL_GAMEPAD_BUTTON_START)
		enter_gui_button = SDL_GAMEPAD_BUTTON_START;
#endif
	
	quit_key = get_hotkey_from_config(p->quit_amiberry);

	action_replay_key = get_hotkey_from_config(p->action_replay);
	if (action_replay_key.scancode == 0)
		action_replay_key.scancode = SDL_SCANCODE_PAUSE;

	fullscreen_key = get_hotkey_from_config(p->fullscreen_toggle);

	minimize_key = get_hotkey_from_config(p->minimize);
	left_amiga_key = get_hotkey_from_config(p->left_amiga);
	right_amiga_key = get_hotkey_from_config(p->right_amiga);
	screenshot_key = get_hotkey_from_config(p->screenshot);

	debugger_key = get_hotkey_from_config(p->debugger_trigger);

	for (auto& did : di_joystick)
		sync_controller_shortcuts(&did);
}

void target_hotkeys_changed(const uae_prefs* p)
{
	set_key_configs(p);
}

// Fault and SIGTERM handlers: on 64-bit ARM hosts with signals, for the JIT.
#if defined(CPU_AARCH64) && !defined(_WIN32) && !defined(AMIBERRY_NO_HOST_SIGNALS)
#define AMIBERRY_FAULT_SIGNAL_HANDLERS
#endif

#ifdef AMIBERRY_FAULT_SIGNAL_HANDLERS
extern void signal_segv(int signum, siginfo_t* info, void* ptr);
extern void signal_buserror(int signum, siginfo_t* info, void* ptr);
extern void signal_term(int signum, siginfo_t* info, void* ptr);

#if defined(JIT) && defined(JIT_DEBUG_MEM_CORRUPTION)
extern bool jit_dbg_is_sigsegv_handler(void (*handler)(int, siginfo_t*, void*));
#endif

static bool install_fault_signal_handler(const int signum, const char* name,
	void (*handler)(int, siginfo_t*, void*))
{
	struct sigaction current{};
	if (sigaction(signum, nullptr, &current) == 0) {
		if ((current.sa_flags & SA_SIGINFO) && current.sa_sigaction == handler)
			return true;
#if defined(JIT) && defined(JIT_DEBUG_MEM_CORRUPTION)
		// The JIT page guard chains to signal_segv(); keep it in front.
		if (signum == SIGSEGV && (current.sa_flags & SA_SIGINFO)
			&& jit_dbg_is_sigsegv_handler(current.sa_sigaction))
			return true;
#endif
		if (current.sa_handler != SIG_DFL && current.sa_handler != SIG_IGN)
			write_log("Reclaiming %s handler installed by another component.\n", name);
	}

	struct sigaction action{};
	action.sa_sigaction = handler;
	action.sa_flags = SA_SIGINFO;
	if (sigaction(signum, &action, nullptr) < 0) {
		write_log("Failed to set signal handler (%s).\n", name);
		return false;
	}
	return true;
}
#endif

// JIT direct memory access depends on our fault handlers seeing the original
// faulting context (e.g. Kickstart probing past the RAMSEY banks). SDL's evdev
// console keyboard code (KMSDRM) installs its own SIGSEGV/SIGILL/SIGBUS handlers
// whenever it mutes a keyboard: they restore the console, reinstate the previous
// handler and re-raise with raise(), so ours only sees the raise() context and
// JIT recovery fails. Reinstall ours on top after SDL init and keyboard hotplug.
// Unhandled faults still restore the console: signal_segv() calls SDL_Quit().
bool install_fault_signal_handlers()
{
#ifdef AMIBERRY_FAULT_SIGNAL_HANDLERS
	return install_fault_signal_handler(SIGSEGV, "SIGSEGV", signal_segv)
		&& install_fault_signal_handler(SIGILL, "SIGILL", signal_segv)
		&& install_fault_signal_handler(SIGBUS, "SIGBUS", signal_buserror);
#else
	return true;
#endif
}

std::string home_dir;
std::string current_dir;
static bool g_portable_mode = false;

#if defined(__linux__)
#include <linux/kd.h>
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif
#ifndef _WIN32
#include <sys/ioctl.h>
#include <fcntl.h>
#include <errno.h>
#endif
unsigned char kbd_led_status;
char kbd_flags;
int led_console_fd = -1;

#if defined(__linux__) && !defined(__ANDROID__) && !defined(LIBRETRO)
static char led_console_name[128];
static bool led_console_reported_io_error = false;
static bool led_console_updates_disabled = false;

static void remember_led_console_name(const int fd, const char* fallback)
{
	if (ttyname_r(fd, led_console_name, sizeof led_console_name) != 0 || led_console_name[0] == '\0') {
		strncpy(led_console_name, fallback, sizeof led_console_name - 1);
		led_console_name[sizeof led_console_name - 1] = '\0';
	}
}

static void disable_led_console_updates(const char* op)
{
	led_console_updates_disabled = true;
	if (led_console_reported_io_error)
		return;

	led_console_reported_io_error = true;
	write_log(_T("Keyboard LEDs: %s failed on %s (errno=%d: %s), disabling keyboard LED activity updates\n"),
		op, led_console_name[0] != '\0' ? led_console_name : "console TTY", errno, strerror(errno));
}

static bool probe_led_console(const int fd, const char* path, unsigned char* leds)
{
	if (ioctl(fd, KDGETLED, leds) < 0)
		return false;

	// Probe writes too: a readable console fd is not sufficient for activity LEDs.
	if (ioctl(fd, KDSETLED, *leds) < 0)
		return false;

	remember_led_console_name(fd, path);
	return true;
}

bool amiberry_led_console_get_leds(unsigned char* leds)
{
	if (led_console_fd < 0 || led_console_updates_disabled)
		return false;
	if (ioctl(led_console_fd, KDGETLED, leds) == 0)
		return true;

	disable_led_console_updates("KDGETLED");
	return false;
}

bool amiberry_led_console_set_leds(const unsigned char leds)
{
	if (led_console_fd < 0 || led_console_updates_disabled)
		return false;
	if (ioctl(led_console_fd, KDSETLED, leds) == 0)
		return true;

	disable_led_console_updates("KDSETLED");
	return false;
}

bool amiberry_led_console_get_flags(char* flags)
{
	if (led_console_fd < 0 || led_console_updates_disabled)
		return false;
	if (ioctl(led_console_fd, KDGKBLED, flags) == 0)
		return true;

	disable_led_console_updates("KDGKBLED");
	return false;
}

static void open_led_console(void)
{
	if (led_console_fd >= 0)
		return;

	char stdin_tty[128] = {};
	const bool have_stdin_tty = ttyname_r(STDIN_FILENO, stdin_tty, sizeof stdin_tty) == 0 && stdin_tty[0] != '\0';
	const char* const candidates[] = {
		"/dev/tty0",
		have_stdin_tty ? stdin_tty : nullptr,
		"/dev/tty",
		"/dev/console"
	};
	int last_errno = 0;
	for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
		if (candidates[i] == nullptr)
			continue;

		bool seen = false;
		for (size_t j = 0; j < i; ++j) {
			if (candidates[j] != nullptr && strcmp(candidates[i], candidates[j]) == 0) {
				seen = true;
				break;
			}
		}
		if (seen)
			continue;

		const int fd = open(candidates[i], O_RDWR | O_NOCTTY | O_CLOEXEC);
		if (fd < 0) {
			last_errno = errno;
			continue;
		}
		unsigned char probe = 0;
		if (probe_led_console(fd, candidates[i], &probe)) {
			led_console_fd = fd;
			kbd_led_status = probe;
			led_console_reported_io_error = false;
			led_console_updates_disabled = false;
			if (strcmp(candidates[i], led_console_name) == 0)
				write_log(_T("Keyboard LEDs: using %s for KD ioctls\n"), led_console_name);
			else
				write_log(_T("Keyboard LEDs: using %s (%s) for KD ioctls\n"), candidates[i], led_console_name);
			return;
		}
		last_errno = errno;
		close(fd);
	}
	write_log(_T("Keyboard LEDs: no usable console TTY (errno=%d), LED indicators disabled\n"), last_errno);
}

static void close_led_console(void)
{
	if (led_console_fd >= 0) {
		ioctl(led_console_fd, KDSETLED, 0xFF);
		close(led_console_fd);
		led_console_fd = -1;
	}
}
#else
bool amiberry_led_console_get_leds(unsigned char* leds)
{
	(void)leds;
	return false;
}
bool amiberry_led_console_set_leds(const unsigned char leds)
{
	(void)leds;
	return false;
}
bool amiberry_led_console_get_flags(char* flags)
{
	(void)flags;
	return false;
}
static inline void open_led_console(void) {}
static inline void close_led_console(void) {}
#endif

#include "amiberry_platform_internal.h"

std::string config_path;
std::string base_content_path;
std::string rom_path;
std::string rp9_path;
std::string controllers_path;
std::string retroarch_file;
std::string whdboot_path;
std::string whdload_arch_path;
std::string floppy_path;
std::string harddrive_path;
std::string cdrom_path;
std::string logfile_path;
std::string floppy_sounds_dir;
static bool floppy_sounds_dir_is_default = true;
std::string data_dir;
std::string saveimage_dir;
std::string savestate_dir;
std::string ripper_path;
std::string input_dir;
std::string screenshot_dir;
std::string nvram_dir;
std::string plugins_dir;
std::string video_dir;
std::string themes_path;
std::string shaders_path;
std::string bezels_path;
std::string settings_dir;
std::string amiberry_conf_file;
std::string amiberry_ini_file;
static std::string resolved_settings_file;
static bool amiberry_conf_file_overridden_from_cli = false;
static bool suppress_runtime_path_side_effects = false;
struct legacy_migration_state_summary
{
	bool config_migrated{};
	bool config_failed{};
	bool state_migrated{};
	bool state_failed{};
	bool configurations_migrated{};
	bool configurations_failed{};
	bool configurations_conflicts{};
	bool bookmarks_migrated{};
	bool bookmarks_failed{};
	bool directory_case_migrated{};
	bool directory_case_failed{};
	bool directory_case_conflicts{};
	bool visuals_migrated{};
	bool visuals_failed{};
	bool visuals_conflicts{};
	bool settings_rewrite_needed{};

	bool any_migrated() const
	{
		return config_migrated || state_migrated || configurations_migrated
			|| bookmarks_migrated || directory_case_migrated || visuals_migrated;
	}

	bool any_failures() const
	{
		return config_failed || state_failed || configurations_failed || configurations_conflicts || bookmarks_failed
			|| directory_case_failed || directory_case_conflicts || visuals_failed || visuals_conflicts;
	}

	bool any_bootstrap_files_migrated() const
	{
		return config_migrated || state_migrated;
	}

	bool any_bootstrap_failures() const
	{
		return config_failed || state_failed;
	}
};

enum class settings_resolution_source
{
	default_paths_only,
	settings_dir,
	legacy_settings,
	cli_override,
};

static legacy_migration_state_summary legacy_migration_state;
static bool startup_migration_notice_pending = false;
static settings_resolution_source resolved_settings_source = settings_resolution_source::default_paths_only;

struct legacy_cleanup_item
{
	std::string label;
	std::string path;
	bool is_directory{};
};

static std::vector<legacy_cleanup_item> legacy_cleanup_items;
static bool legacy_cleanup_prompt_enabled = false;

char last_loaded_config[MAX_DPATH] = {};
char last_active_config[MAX_DPATH] = {};
static bool last_loaded_config_is_automatic_default = false;
// The configuration file the pending configuration was loaded from or last
// saved to (full path); empty for a default or an RP9 package.
static std::string current_config_path;

int max_uae_width;
int max_uae_height;

int main(int argc, char* argv[]);
static void init_amiberry_dirs(bool portable_mode, bool materialize_host_roots = true);
static bool is_valid_plugins_override(const std::string& path);
void save_amiberry_settings();

static const char* get_settings_resolution_source_name(const settings_resolution_source source)
{
	switch (source)
	{
	case settings_resolution_source::settings_dir:
		return "settings_dir";
	case settings_resolution_source::legacy_settings:
		return "legacy_settings";
	case settings_resolution_source::cli_override:
		return "cli_override";
	case settings_resolution_source::default_paths_only:
	default:
		return "default_paths_only";
	}
}

static std::string describe_bootstrap_migration_subjects(const bool config, const bool state)
{
	if (config && state)
		return "existing settings and state data";
	if (config)
		return "existing settings";
	if (state)
		return "existing state data";
	return {};
}

static std::string describe_layout_migration_subjects(const legacy_migration_state_summary& state)
{
	std::vector<std::string> subjects;
	const auto bootstrap_subjects = describe_bootstrap_migration_subjects(
		state.config_migrated || state.config_failed,
		state.state_migrated || state.state_failed);
	if (!bootstrap_subjects.empty())
		subjects.emplace_back(bootstrap_subjects);
	if (state.configurations_migrated || state.configurations_failed || state.configurations_conflicts)
		subjects.emplace_back("saved configurations");
	if (state.bookmarks_migrated || state.bookmarks_failed)
		subjects.emplace_back("security bookmarks");
	if (state.directory_case_migrated || state.directory_case_failed || state.directory_case_conflicts)
		subjects.emplace_back("content folder names");
	if (state.visuals_migrated || state.visuals_failed || state.visuals_conflicts)
		subjects.emplace_back("compatible visual assets");

	if (subjects.empty())
		return "legacy files";
	if (subjects.size() == 1)
		return subjects.front();
	if (subjects.size() == 2)
		return subjects[0] + " and " + subjects[1];

	std::string description;
	for (std::size_t i = 0; i < subjects.size(); ++i)
	{
		if (i > 0)
			description += i + 1 == subjects.size() ? ", and " : ", ";
		description += subjects[i];
	}
	return description;
}

static std::string get_bootstrap_destination_label(const legacy_migration_state_summary& state)
{
	if (state.config_migrated || state.config_failed)
	{
		if (state.state_migrated || state.state_failed)
			return "Bootstrap settings and state now live in:\n\n  ";
		return "Bootstrap settings now live in:\n\n  ";
	}
	if (state.state_migrated || state.state_failed)
		return "Bootstrap state now lives in:\n\n  ";
	return {};
}

void set_last_loaded_config(const char* filename, const bool automatic_default)
{
	extract_filename(filename, last_loaded_config);
	remove_file_extension(last_loaded_config);
	last_loaded_config_is_automatic_default = automatic_default;
	set_current_config_path(automatic_default ? nullptr : filename);
}

void set_current_config_path(const char* filename)
{
	if (!filename || !filename[0]) {
		current_config_path.clear();
		return;
	}
	// A host path: UTF-8 from the native UI, ANSI from older configurations.
	// host_path() reads either and the stored path is UTF-8.
	std::error_code ec;
	const auto absolute = std::filesystem::absolute(host_path(filename), ec);
	current_config_path = ec ? std::string(filename) : host_path_utf8(absolute.lexically_normal());
}

void forget_loaded_config()
{
	// A new machine (a model picked, or a file played on its own) is no
	// file's: its title and save name must not stay the machine loaded
	// before, and the media it is given may name it.
	last_loaded_config[0] = 0;
	last_loaded_config_is_automatic_default = false;
	last_active_config[0] = 0;
	set_current_config_path(nullptr);
	amiberry_revert_content_custom_controls();
}

std::string get_current_config_path()
{
	return current_config_path;
}

void set_last_active_config(const char* filename)
{
	extract_filename(filename, last_active_config);
	remove_file_extension(last_active_config);
}

static bool is_physical_media_device(const char* filename)
{
#ifndef _WIN32
	if (strncmp(filename, "/dev/", 5) == 0)
	{
		std::string device_path(filename);
		if (const auto options = device_path.find(','); options != std::string::npos)
			device_path.resize(options);

		struct stat st{};
		return stat(device_path.c_str(), &st) == 0 && (S_ISBLK(st.st_mode) || S_ISCHR(st.st_mode));
	}
#endif

	const char drive_letter = filename[0];
	return ((drive_letter >= 'A' && drive_letter <= 'Z') || (drive_letter >= 'a' && drive_letter <= 'z'))
		&& filename[1] == ':'
		&& (filename[2] == '\\' || filename[2] == '/')
		&& (filename[3] == '\0' || filename[3] == ',');
}

void set_last_active_config_from_media(const char* filename)
{
	// Media names are save-as defaults; they must not replace an explicitly loaded configuration
	// or use a physical device path as a configuration name.
	const bool explicit_config_loaded = last_loaded_config[0] && !last_loaded_config_is_automatic_default;
	if (filename && filename[0] && !explicit_config_loaded && !is_physical_media_device(filename))
		set_last_active_config(filename);
}

int getdpiformonitor(SDL_DisplayID displayID)
{
	float scale = SDL_GetDisplayContentScale(displayID);
	if (scale > 0.0f) {
		return static_cast<int>(96.0f * scale);
	}
	return 96; // Common default DPI value
}

int getdpiforwindow(const int monid)
{
	SDL_DisplayID displayID = SDL_GetPrimaryDisplay();
	if (AMonitors[monid].amiga_window) {
		SDL_DisplayID winDisplay = SDL_GetDisplayForWindow(AMonitors[monid].amiga_window);
		if (winDisplay) displayID = winDisplay;
	}
	return getdpiformonitor(displayID);
}

uae_s64 spincount;
extern bool calculated_scanline;

void target_spin(int total)
{
	if (!spincount || calculated_scanline)
		return;
	total = std::min(total, 10);
	while (total-- >= 0) {
		uae_s64 v1 = read_processor_time_rdtsc();
		v1 += spincount;
		while (v1 > read_processor_time_rdtsc());
	}
}

extern int vsync_activeheight;

void target_calibrate_spin()
{
	struct amigadisplay* ad = &adisplays[0];
	struct apmode* ap = ad->picasso_on ? &currprefs.gfx_apmode[APMODE_RTG] : &currprefs.gfx_apmode[APMODE_NATIVE];
	int vp;
	const int cntlines = 1;
	uae_u64 sc;

	spincount = 0;
	if (!ap->gfx_vsyncmode)
		return;
	extern bool calculated_scanline;
	if (calculated_scanline) {
		write_log(_T("target_calibrate_spin() skipped (%d)\n"), calculated_scanline);
		return;
	}
	write_log(_T("target_calibrate_spin() start (%d)\n"), calculated_scanline);
	sc = 0x800000000000LL;
	for (int i = 0; i < 50; i++) {
		for (;;) {
			vp = target_get_display_scanline(-1);
			if (vp <= -10)
				goto fail;
			if (vp >= 1 && vp < vsync_activeheight - 10)
				break;
		}
		uae_u64 v1;
		int vp2;
		for (;;) {
			v1 = read_processor_time_rdtsc();
			vp2 = target_get_display_scanline(-1);
			if (vp2 <= -10)
				goto fail;
			if (vp2 == vp + cntlines)
				break;
			if (vp2 < vp || vp2 > vp + cntlines)
				goto trynext;
		}
		for (;;) {
			int vp2 = target_get_display_scanline(-1);
			if (vp2 <= -10)
				goto fail;
			if (vp2 == vp + cntlines * 2) {
				uae_u64 scd = (read_processor_time_rdtsc() - v1) / cntlines;
				if (sc > scd)
					sc = scd;
			}
			if (vp2 < vp)
				break;
			if (vp2 > vp + cntlines * 2)
				break;
		}
trynext:;
	}
	if (sc == 0x800000000000LL) {
		write_log(_T("Spincount calculation error, spinloop not used.\n"));
		spincount = 0;
	} else {
		spincount = sc;
		write_log(_T("Spincount = %llu\n"), sc);
	}
	return;
fail:
	write_log(_T("Scanline read failed: %d!\n"), vp);
	spincount = 0;
}

static int init_mmtimer()
{
	cpu_wakeup_event = SDL_CreateCondition();
	cpu_wakeup_mutex = SDL_CreateMutex();
	if (!cpu_wakeup_event || !cpu_wakeup_mutex) {
		write_log(_T("Failed to create CPU wakeup event/mutex\n"));
		return 0;
	}
	return 1;
}

void sleep_cpu_wakeup()
{
	SDL_LockMutex(cpu_wakeup_mutex);
	if (!cpu_wakeup_event_triggered) {
		cpu_wakeup_event_triggered = true;
		SDL_SignalCondition(cpu_wakeup_event);
	}
	SDL_UnlockMutex(cpu_wakeup_mutex);
}

int get_sound_event();

static int sleep_millis2(int ms, const bool main)
{
	frame_time_t start = 0;

	if (ms < 0)
		ms = -ms;
	if (main) {
		SDL_LockMutex(cpu_wakeup_mutex);
		if (cpu_wakeup_event_triggered) {
			cpu_wakeup_event_triggered = false;
			SDL_UnlockMutex(cpu_wakeup_mutex);
			return 0;
		}
		SDL_UnlockMutex(cpu_wakeup_mutex);
		start = read_processor_time();

		SDL_Delay(ms);
		SDL_LockMutex(cpu_wakeup_mutex);
		cpu_wakeup_event_triggered = false;
		SDL_UnlockMutex(cpu_wakeup_mutex);
	}
	else {
		SDL_Delay(ms);
	}

	if (main)
		idletime += read_processor_time() - start;
	return 0;
}

int busywait;

int target_sleep_nanos(int us)
{
	if (us < 0)
		return 800; // Microseconds threshold

	struct timespec req;
	req.tv_sec = us / 1000000;
	req.tv_nsec = (us % 1000000) * 1000;
	nanosleep(&req, nullptr);
	return 0;
}

void sleep_micros(const int ms)
{
	usleep(ms);
}

int sleep_millis_main(const int ms)
{
	return sleep_millis2(ms, true);
}
int sleep_millis(const int ms)
{
	return sleep_millis2(ms, false);
}

static void setcursor(AmigaMonitor* mon, int oldx, int oldy)
{
	const int dx = (mon->amigawinclip_rect.x - mon->amigawin_rect.x) + ((mon->amigawinclip_rect.x + mon->amigawinclip_rect.w) - mon->amigawinclip_rect.x) / 2;
	const int dy = (mon->amigawinclip_rect.y - mon->amigawin_rect.y) + ((mon->amigawinclip_rect.y + mon->amigawinclip_rect.h) - mon->amigawinclip_rect.y) / 2;
	mon->mouseposx = oldx - dx;
	mon->mouseposy = oldy - dy;

	mon->windowmouse_max_w = mon->amigawinclip_rect.w / 2 - 50;
	mon->windowmouse_max_h = mon->amigawinclip_rect.h / 2 - 50;
	mon->windowmouse_max_w = std::max(mon->windowmouse_max_w, 10);
	mon->windowmouse_max_h = std::max(mon->windowmouse_max_h, 10);

	if ((currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC) && currprefs.input_tablet > 0 && mousehack_alive() && isfullscreen() == 0) {
		mon->mouseposx = mon->mouseposy = 0;
		return;
	}

	if (oldx >= 30000 || oldy >= 30000 || oldx <= -30000 || oldy <= -30000) {
		oldx = oldy = 0;
	} else {
		if (abs(mon->mouseposx) < mon->windowmouse_max_w && abs(mon->mouseposy) < mon->windowmouse_max_h)
			return;
	}
	mon->mouseposx = mon->mouseposy = 0;
	if (oldx < 0 || oldy < 0 || oldx > mon->amigawin_rect.w || oldy > mon->amigawin_rect.h) {
		write_log(_T("Mouse out of range: mon=%d %dx%d (%dx%d %dx%d)\n"), mon->monitor_id, oldx, oldy,
			mon->amigawin_rect.x, mon->amigawin_rect.y, mon->amigawin_rect.w, mon->amigawin_rect.h);
		return;
	}
	const int cx = mon->amigawinclip_rect.w / 2 + mon->amigawin_rect.x + (mon->amigawinclip_rect.x - mon->amigawin_rect.x);
	const int cy = mon->amigawinclip_rect.h / 2 + mon->amigawin_rect.y + (mon->amigawinclip_rect.y - mon->amigawin_rect.y);

	SDL_WarpMouseGlobal(cx, cy);
}

static int mon_cursorclipped;
static int pausemouseactive;
void resumesoundpaused()
{
	resume_sound();
#ifdef AHI
	ahi_open_sound();
#endif
}

void setsoundpaused()
{
	pause_sound();
#ifdef AHI
	ahi_close_sound();
#endif
}

static bool cpu_pause_held;

static bool resumepaused_internal(const int priority, const bool restorecapture)
{
	const AmigaMonitor* mon = &AMonitors[0];
	if (pause_emulation > priority)
		return false;
	if (!pause_emulation)
		return false;
	devices_unpause();
	resumesoundpaused();
	if (pausemouseactive)
	{
		pausemouseactive = 0;
		// This is a programmatic restore, so bypass the click-to-capture
		// cursor check. KMSDRM also relies on this after resuming from the GUI.
		if (restorecapture)
			setmouseactive(mon->monitor_id, -1);
	}
	pause_emulation = 0;
	setsystime();
	wait_keyrelease();
	if (cpu_pause_held) {
		cpu_pause_held = false;
		cpu_thread_resume();
	}
	return true;
}

bool resumepaused(const int priority)
{
	return resumepaused_internal(priority, true);
}

bool resumepaused_without_mouse_capture(const int priority)
{
	return resumepaused_internal(priority, false);
}

bool setpaused(const int priority)
{
	const AmigaMonitor* mon = &AMonitors[0];
	if (pause_emulation > priority)
		return false;
	if (!pause_emulation) {
		wait_keyrelease();
	}
	if (!cpu_pause_held)
		cpu_pause_held = cpu_thread_pause();
	pause_emulation = priority;
	devices_pause();
	setsoundpaused();
	pausemouseactive = mouseactive;
	if (isfullscreen() <= 0) {
		setmouseactive(mon->monitor_id, 0);
	}
	return true;
}

void setminimized(const int monid)
{
	if (!minimized)
		minimized = 1;
}

void unsetminimized(const int monid)
{
	if (minimized < 0)
		gfx_DisplayChangeRequested(2);
	else if (minimized > 0)
		full_redraw_all();
	minimized = 0;
}

void setpriority(const int prio)
{
// SDL_SetCurrentThreadPriority() maps to pthread_setschedparam() on macOS,
// which can block indefinitely in thread_policy while the app transitions to
// the background (e.g. AppNap), stalling the emulation thread. Raising to
// HIGH requires SCHED_RR there, which macOS rejects for non-root processes,
// so the boost never worked anyway. See GitHub issue #2590.
#ifndef __APPLE__
	if (prio >= 0 && prio <= 2)
	{
		switch (prio)
		{
		case 0:
			SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
			break;
		case 1:
			SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
			break;
		case 2:
			SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
			break;
		default:
			break;
		}
	}
#else
	(void)prio;
#endif
}

static void setcursorshape(const int monid)
{
	const AmigaMonitor* mon = &AMonitors[monid];
	if (currprefs.input_tablet && currprefs.input_magic_mouse_cursor == MAGICMOUSE_NATIVE_ONLY) {
		SDL_HideCursor();
	}
	else if (!picasso_setwincursor(monid)) {
		SDL_SetCursor(normalcursor);
		// When the mouse is captured in relative mode the OS pointer must stay
		// hidden; SDL hides it internally, but on Windows the explicit
		// HideCursor call keeps SDL's cursor-visibility intent in sync so the
		// Windows pointer does not remain drawn alongside the Amiga pointer
		// after re-grabbing (issue #1969).
		if (mouseactive && !currprefs.input_tablet) {
			SDL_HideCursor();
		} else {
			SDL_ShowCursor();
		}
	}
}

void set_showcursor(const BOOL v)
{
	if (v) {
		SDL_ShowCursor();
	}
	else {
		SDL_HideCursor();
	}
}

void updatemouseclip(AmigaMonitor* mon);
void updatewinrect(AmigaMonitor* mon, const bool allowfullscreen);
void releasecapture(const AmigaMonitor* mon);

static void clear_pending_mouse_capture()
{
	pending_mousecapture_monid = -1;
	pending_mousecapture_active = 0;
}

static void queue_pending_mouse_capture(const int monid, const int active)
{
	if (pending_mousecapture_monid != monid || pending_mousecapture_active != active) {
		write_log("Deferring mouse capture until focus is gained on monitor %d (active=%d)\n", monid, active);
	}
	pending_mousecapture_monid = monid;
	pending_mousecapture_active = active;
}

static bool consume_pending_mouse_capture(const int monid, int* active)
{
	if (pending_mousecapture_monid != monid)
		return false;
	if (active)
		*active = pending_mousecapture_active;
	pending_mousecapture_monid = -1;
	pending_mousecapture_active = 0;
	return true;
}

#ifndef LIBRETRO
static bool window_visible_for_capture(SDL_Window* window)
{
	// Wayland does not expose global window coordinates. Only check backends
	// where the client position and display bounds share a desktop space.
	const char* driver = SDL_GetCurrentVideoDriver();
	if (!driver || (strcmpi(driver, "x11") && strcmpi(driver, "windows") && strcmpi(driver, "cocoa")))
		return true;

	AmiberryGfxRect client{};
	if (!SDL_GetWindowPosition(window, &client.x, &client.y)
		|| !SDL_GetWindowSize(window, &client.w, &client.h))
		return false;

	const auto overlaps = [&](SDL_DisplayID id) {
		SDL_Rect bounds;
		return SDL_GetDisplayBounds(id, &bounds)
			&& amiberry_gfx_window_visible(client, {bounds.x, bounds.y, bounds.w, bounds.h});
	};
	const SDL_DisplayID current = SDL_GetDisplayForWindow(window);
	if (current && overlaps(current))
		return true;

	// SDL can return the nearest display even for a window outside it.
	int count = 0;
	SDL_DisplayID* displays = SDL_GetDisplays(&count);
	bool visible = false;
	for (int i = 0; i < count && !visible; ++i)
		visible = displays[i] != current && overlaps(displays[i]);
	SDL_free(displays);
	if (!visible)
		write_log("Skipping input capture: window %dx%d at (%d,%d) is off-screen\n",
			client.w, client.h, client.x, client.y);
	return visible;
}

static bool apply_mouse_capture_grabs(AmigaMonitor* mon)
{
	if (!window_visible_for_capture(mon->amiga_window)) {
		releasecapture(mon);
		return false;
	}
#ifdef __ANDROID__
	// A new capture session must not inherit a stale sub-pixel residual
	// from the previous one.
	amiberry_android_reset_mouse_deltas();
#endif
	// SDL3's Haiku backend cannot confine the pointer: HAIKU_SetWindowMouseGrab()
	// returns SDL_Unsupported(), so SDL_SetWindowMouseGrab(true) always fails
	// there. Treating that as a capture failure cleared focus on every capture
	// attempt and left the keyboard and mouse buttons dead (#2609). Relative
	// mode, which the Haiku backend implements by re-centring the pointer,
	// still keeps it inside the window.
	constexpr bool capture_requires_mouse_grab =
#ifdef __HAIKU__
		false;
#else
		true;
#endif
	const bool mouse_grab_ok = SDL_SetWindowMouseGrab(mon->amiga_window, true)
		|| !capture_requires_mouse_grab;
	if (!mouse_grab_ok) {
		write_log("SDL_SetWindowMouseGrab(true) failed on monitor %d: %s\n", mon->monitor_id, SDL_GetError());
	}
	// Skip keyboard grab when alt_tab_release is on so the
	// compositor handles Alt-Tab; focus-loss tears down capture
	// safely after pointer focus has already moved (see #1829).
	if (!SDL_SetWindowKeyboardGrab(mon->amiga_window, !currprefs.alt_tab_release)) {
		write_log("SDL_SetWindowKeyboardGrab(%d) failed on monitor %d: %s\n",
			currprefs.alt_tab_release ? 0 : 1, mon->monitor_id, SDL_GetError());
	}
	// SDL hides the cursor when Relative mode is enabled.
	// This means that the RTG hardware sprite will no longer be shown,
	// unless it's configured to use Virtual Mouse (absolute movement).
	constexpr bool capture_platform_is_android =
#ifdef __ANDROID__
		true;
#else
		false;
#endif
	bool relative_ok = true;
	if (amiberry_capture_uses_relative_mouse_mode(capture_platform_is_android, currprefs.input_tablet)) {
		relative_ok = SDL_SetWindowRelativeMouseMode(mon->amiga_window, true);
		if (!relative_ok) {
			write_log("SDL_SetWindowRelativeMouseMode(true) failed on monitor %d: %s\n",
				mon->monitor_id, SDL_GetError());
		}
		// Keep the cursor-visibility intent synced with relative mode so a
		// previous SDL_ShowCursor() call (e.g. from releasecapture) doesn't
		// leave the OS pointer visible on top of the Amiga pointer after a
		// re-grab on Windows (issue #1969).
		SDL_HideCursor();
	}

	if (!mouse_grab_ok || !relative_ok) {
		releasecapture(mon);
		return false;
	}

	updatewinrect(mon, false);
	mon_cursorclipped = mon->monitor_id + 1;
	updatemouseclip(mon);
	setcursor(mon, -30000, -30000);
	return true;
}
#else
static bool apply_mouse_capture_grabs(AmigaMonitor*) { return true; }
#endif

void releasecapture(const AmigaMonitor* mon)
{
#ifdef __ANDROID__
	// Capture teardown (focus loss, GUI open, user release) ends the
	// session: drop any pending sub-pixel residual.
	amiberry_android_reset_mouse_deltas();
#endif
	if (mon && mon->amiga_window) {
		SDL_SetWindowMouseGrab(mon->amiga_window, false);
		SDL_SetWindowKeyboardGrab(mon->amiga_window, false);
		SDL_SetWindowRelativeMouseMode(mon->amiga_window, false);
	}
	set_showcursor(TRUE);
	mon_cursorclipped = 0;
}

static void releasecapture_state_only()
{
	AmigaMonitor* mon = &AMonitors[0];
	if (mouseactive > 0 && mouseactive <= MAX_AMIGAMONITORS)
		mon = &AMonitors[mouseactive - 1];
	releasecapture(mon);
	mouseactive = 0;
	recapture = 0;
	suppress_capture_click_release = false;
	clear_pending_mouse_capture();
}

static void restore_active_mouse_capture(AmigaMonitor* mon)
{
#ifndef LIBRETRO
	if (!mon || !mon->amiga_window)
		return;
	if (mouseactive != mon->monitor_id + 1 || !focus || currprefs.input_tablet)
		return;
	if (SDL_GetWindowRelativeMouseMode(mon->amiga_window))
		return;

	write_log("Restoring relative mouse capture on monitor %d\n", mon->monitor_id);
	if (!apply_mouse_capture_grabs(mon)) {
		write_log("Mouse capture restore failed on monitor %d, keeping window uncaptured\n", mon->monitor_id);
		focus = 0;
		mouseactive = 0;
		recapture = 0;
	}
#endif
}

void updatemouseclip(AmigaMonitor* mon)
{
	if (mon_cursorclipped) {
		mon->amigawinclip_rect = mon->amigawin_rect;
		if (!isfullscreen()) {
			GetWindowRect(mon->amiga_window, &mon->amigawinclip_rect);
			// Too small or invalid?
			if (mon->amigawinclip_rect.w <= mon->amigawinclip_rect.x + 7 || mon->amigawinclip_rect.h <= mon->amigawinclip_rect.y + 7)
				mon->amigawinclip_rect = mon->amigawin_rect;
		}
	}
}

void updatewinrect(AmigaMonitor* mon, const bool allowfullscreen)
{
	int f = isfullscreen();
	if (!allowfullscreen && f > 0)
		return;
	GetWindowRect(mon->amiga_window, &mon->amigawin_rect);
	GetWindowRect(mon->amiga_window, &mon->amigawinclip_rect);
#if MOUSECLIP_LOG
	write_log(_T("GetWindowRect mon=%d %dx%d %dx%d %d\n"), mon->monitor_id, mon->amigawin_rect.left, mon->amigawin_rect.top, mon->amigawin_rect.right, mon->amigawin_rect.bottom, f);
#endif
	if (f == 0 && mon->monitor_id == 0) {
		changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.x = mon->amigawin_rect.x;
		changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.y = mon->amigawin_rect.y;
		currprefs.gfx_monitor[mon->monitor_id].gfx_size_win.x = changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.x;
		currprefs.gfx_monitor[mon->monitor_id].gfx_size_win.y = changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.y;
	}
}

static bool iswindowfocus(const AmigaMonitor* mon)
{
	bool donotfocus = false;
	const SDL_WindowFlags flags = SDL_GetWindowFlags(mon->amiga_window);

	if (!(flags & SDL_WINDOW_INPUT_FOCUS)) {
		donotfocus = true;
	}

	if (isfullscreen() > 0)
		donotfocus = false;
	return donotfocus == false;
}

bool ismouseactive ()
{
	return mouseactive > 0;
}

bool was_capture_user_released()
{
	return user_released_capture;
}

static bool accepts_uncaptured_guest_input()
{
	return currprefs.input_tablet >= TABLET_MOUSEHACK
		&& (currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC)
		&& mousehack_alive();
}

void target_inputdevice_unacquire(const bool full)
{
	// Releases consumed by the GUI/background event loop cannot update OSK
	// ownership. End the session before transferring input away from emulation.
	imgui_osk_hide();
#ifdef AMIBERRY_NATIVE_HOST
	native_host_hide_keyboard();
#endif
#ifdef __ANDROID__
	android_osk_hide();
	amiberry_android_touch_mouse_neutralize();
	amiberry_android_clear_all_mouse_button_sources();
#endif
	close_tablet(tablet);
	tablet = NULL;
	if (full) {
		releasecapture_state_only();
	}
}
void target_inputdevice_acquire()
{
	const AmigaMonitor* mon = &AMonitors[0];
	target_inputdevice_unacquire(false);
	tablet = open_tablet(mon->amiga_window);
	osk_clear_controller_holds();
}

static void setmouseactive2(AmigaMonitor* mon, int active, const bool allowpause)
{
#ifdef RETROPLATFORM
	bool isrp = rp_isactive() != 0;
#else
	bool isrp = false;
#endif
	if (osdep_platform_require_window_for_mouse() && !mon->amiga_window)
		return;
	const int lastmouseactive = mouseactive;

	if (active == 0) {
		AmigaMonitor* capture_mon = mon;
		if (lastmouseactive > 0 && lastmouseactive <= MAX_AMIGAMONITORS)
			capture_mon = &AMonitors[lastmouseactive - 1];
		releasecapture(capture_mon);
		suppress_capture_click_release = false;
		if (lastmouseactive)
			wait_keyrelease();
	}
	if (mouseactive == active && active >= 0)
		return;

	if (!isrp && active == 1 && !(currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC)) {
		if (normalcursor && SDL_GetCursor() != normalcursor)
			return;
	}
	if (active) {
		if (!isrp && (SDL_GetWindowFlags(mon->amiga_window) & SDL_WINDOW_HIDDEN))
			return;
	}
	
	if (active < 0)
		active = 1;

	mouseactive = active ? mon->monitor_id + 1 : 0;
	// Any successful capture transition clears the user-release intent so
	// later focus events can apply capture_always normally again.
	if (mouseactive)
		user_released_capture = false;

	mon->mouseposx = mon->mouseposy = 0;

	if (isfullscreen() == 0 && (currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC)) {
		if (currprefs.input_tablet > 0) {
			if (mousehack_alive()) {
				releasecapture(mon);
				recapture = 0;
				return;
			}
			SDL_SetCursor(normalcursor);
		} else {
			recapture = 0;
		}
	}

	if (mouseactive) {
		bool gotfocus = false;
		for (int i = 0; i < MAX_AMIGAMONITORS; i++) {
			if (AMonitors[i].amiga_window && iswindowfocus(&AMonitors[i])) {
				gotfocus = true;
				mon = &AMonitors[i];
				break;
			}
		}
		if (!gotfocus) {
			write_log(_T("Tried to capture mouse but window didn't have focus! F=%d A=%d\n"), focus, mouseactive);
			focus = 0;
			mouseactive = 0;
			active = 0;
			releasecapture(mon);
			recapture = 0;
		}
	}

	if (mouseactive > 0)
		focus = mon->monitor_id + 1;

	if (mouseactive && focus) {
#if MOUSECLIP_HIDE
		set_showcursor(FALSE);
#endif
		if (!apply_mouse_capture_grabs(mon)) {
			write_log("Mouse capture activation failed on monitor %d, keeping window uncaptured\n", mon->monitor_id);
			focus = 0;
			mouseactive = 0;
			active = 0;
			recapture = 0;
		}
	}

	if (mouseactive) {
		if (lastmouseactive != mouseactive) {
			wait_keyrelease();
		}
		inputdevice_acquire(TRUE);
		setpriority(currprefs.active_capture_priority);
		if (currprefs.active_nocapture_pause)
			resumepaused(2);
		else if (currprefs.active_nocapture_nosound && sound_closed < 0)
			resumesoundpaused();
	}
	else {
		inputdevice_acquire(FALSE);
		inputdevice_releasebuttons();
	}
	if (!active && allowpause)
	{
		if (currprefs.active_nocapture_pause)
			setpaused(2);
		else if (currprefs.active_nocapture_nosound)
		{
			setsoundpaused();
			sound_closed = -1;
		}
	}
#ifdef RETROPLATFORM
	rp_mouse_capture(active);
	rp_mouse_magic(magicmouse_alive());
#endif
}

void setmouseactive(const int monid, const int active)
{
	AmigaMonitor* mon = &AMonitors[monid];
	monitor_off = 0;
	if (active <= 0)
		clear_pending_mouse_capture();
	if (osdep_platform_require_window_for_mouse() && !mon->amiga_window)
		return;
	if (active > 1)
		SDL_RaiseWindow(mon->amiga_window);
	if (active != 0 && !iswindowfocus(mon)) {
		queue_pending_mouse_capture(monid, active);
		return;
	}
	if (active != 0 && pending_mousecapture_monid == monid)
		clear_pending_mouse_capture();
	setmouseactive2(mon, active, true);
	setcursorshape(monid);
}

void setmouseinactive_running(const int monid)
{
	AmigaMonitor* mon = &AMonitors[monid];
	monitor_off = 0;
	clear_pending_mouse_capture();
	if (osdep_platform_require_window_for_mouse() && !mon->amiga_window)
		return;
	setmouseactive2(mon, 0, false);
	setcursorshape(monid);
}

static void amiberry_active(const AmigaMonitor* mon, const int is_minimized)
{
	monitor_off = 0;
	
	focus = mon->monitor_id + 1;
	auto pri = currprefs.inactive_priority;
	if (!is_minimized)
		pri = currprefs.active_capture_priority;
	setpriority(pri);

	if (sound_closed != 0) {
		if (sound_closed < 0) {
			resumesoundpaused();
		} else {
			if (currprefs.active_nocapture_pause)
			{
				if (mouseactive)
					resumepaused(2);
			} else if (currprefs.minimized_pause && !currprefs.inactive_pause)
				resumepaused(1);
			else if (currprefs.inactive_pause)
				resumepaused(2);
		}
		sound_closed = 0;
	}
	getcapslock();
	wait_keyrelease();
	if (!user_released_capture && (currprefs.capture_always || (isfullscreen() != 0 && !currprefs.start_uncaptured))) {
		// Programmatic capture must bypass the cursor-identity gate used for
		// click-to-capture, especially after a Full-window focus transition.
		setmouseactive(mon->monitor_id, -1);
	}
}

static void amiberry_inactive(const AmigaMonitor* mon, const int is_minimized)
{
	neutralize_touch_controls();
	focus = 0;
	recapture = 0;
	wait_keyrelease();
	setmouseactive(mon->monitor_id, 0);
	auto pri = currprefs.inactive_priority;
	if (!quit_program) {
		if (is_minimized) {
			pri = currprefs.minimized_priority;
			if (currprefs.minimized_pause) {
				inputdevice_unacquire();
				setpaused(1);
				sound_closed = 1;
			}
			else if (currprefs.minimized_nosound) {
				inputdevice_unacquire(currprefs.minimized_input);
				setsoundpaused();
				sound_closed = -1;
			}
			else {
				inputdevice_unacquire(currprefs.minimized_input);
			}
		}
		else if (mouseactive) {
			inputdevice_unacquire();
			if (currprefs.active_nocapture_pause)
			{
				setpaused(2);
				sound_closed = 1;
			}
			else if (currprefs.active_nocapture_nosound)
			{
				setsoundpaused();
				sound_closed = -1;
			}
		}
		else {
			if (currprefs.inactive_pause)
			{
				inputdevice_unacquire();
				setpaused(2);
				sound_closed = 1;
			}
			else if (currprefs.inactive_nosound)
			{
				inputdevice_unacquire(currprefs.inactive_input);
				setsoundpaused();
				sound_closed = -1;
			}
			else {
				inputdevice_unacquire(currprefs.inactive_input);
			}
		}
	}
	else {
		inputdevice_unacquire();
	}
	setpriority(pri);
#ifdef FILESYS
	filesys_flush_cache();
#endif
#ifdef LOGITECHLCD
	lcd_priority(0);
#endif
}

void minimizewindow(const int monid)
{
	const AmigaMonitor* mon = &AMonitors[monid];
	if (mon->amiga_window)
		SDL_MinimizeWindow(mon->amiga_window);
}

void enablecapture(const int monid)
{
	if (pause_emulation > 2)
		return;
	user_released_capture = false;
	setmouseactive(monid, 1);
	if (sound_closed < 0) {
		resumesoundpaused();
		sound_closed = 0;
	}
	if (currprefs.inactive_pause || currprefs.active_nocapture_pause)
		resumepaused(2);
}

void disablecapture()
{
	user_released_capture = true;
	setmouseactive(0, 0);
	focus = 0;
	mouseinside = false;
	if (currprefs.active_nocapture_pause && sound_closed == 0) {
		setpaused(2);
		sound_closed = 1;
	}
	else if (currprefs.active_nocapture_nosound && sound_closed == 0) {
		setsoundpaused();
		sound_closed = -1;
	}
}

void suppresscapture()
{
	user_released_capture = true;
	clear_pending_mouse_capture();
}

void setmouseactivexy(const int monid, int x, int y, const int dir)
{
	const AmigaMonitor* mon = &AMonitors[monid];
	constexpr int diff = 8;

	if (isfullscreen() != 0)
		return;
	x += mon->amigawin_rect.x;
	y += mon->amigawin_rect.y;
	if (dir & 1)
		x = mon->amigawin_rect.x - diff;
	if (dir & 2)
		x = mon->amigawin_rect.x + mon->amigawin_rect.w + diff;
	if (dir & 4)
		y = mon->amigawin_rect.y - diff;
	if (dir & 8)
		y = mon->amigawin_rect.y + mon->amigawin_rect.h + diff;
	if (!dir) {
		x += mon->amigawin_rect.w / 2;
		y += mon->amigawin_rect.h / 2;
	}
	if (isfullscreen() < 0) {
		SDL_Point pt;
		pt.x = x;
		pt.y = y;
		if (!MonitorFromPoint(pt))
			return;
	}
	if (mouseactive) {
		disablecapture();
		// Magic mouse edge release needs the host cursor to leave the window.
		// Window-relative warps cannot do that; use global coordinates instead.
		if (!SDL_WarpMouseGlobal((float)x, (float)y)) {
			write_log("SDL_WarpMouseGlobal(%d, %d) failed on monitor %d: %s\n",
				x, y, mon->monitor_id, SDL_GetError());
		}
		if (dir) {
			recapture = 1;
		}
	}
}

int isfocus()
{
	if (isfullscreen() > 0) {
		if (!minimized)
			return 2;
		return 0;
	}
	if (isfullscreen() == 0 && currprefs.input_tablet >= TABLET_MOUSEHACK
		&& (currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC)) {
		if (mouseinside)
			return 2;
		if (focus)
			return 1;
		return 0;
	}
	if (focus && mouseactive > 0)
		return 2;
	if (focus)
		return -1;
	return 0;
}

void activationtoggle(const int monid, const bool inactiveonly)
{
	if (mouseactive) {
		if ((isfullscreen() > 0) || (isfullscreen() < 0 && currprefs.minimize_inactive)) {
			// disablecapture() sets user_released_capture itself.
			disablecapture();
			minimizewindow(monid);
		} else {
			user_released_capture = true;
			setmouseactive(monid, 0);
		}
	} else {
		if (!inactiveonly) {
			// Pre-clear so that if setmouseactive2 rejects this re-capture
			// attempt (e.g. window hidden, cursor not normalcursor), the
			// next focus_gained can still apply capture_always normally.
			user_released_capture = false;
			setmouseactive(monid, 1);
		}
	}
}

#define MEDIA_INSERT_QUEUE_SIZE 10
static TCHAR* media_insert_queue[MEDIA_INSERT_QUEUE_SIZE];
static int media_insert_queue_type[MEDIA_INSERT_QUEUE_SIZE];
static SDL_TimerID media_change_timer;
static SDL_TimerID device_change_timer;

static int is_in_media_queue(const TCHAR* drvname)
{
	for (int i = 0; i < MEDIA_INSERT_QUEUE_SIZE; i++) {
		if (media_insert_queue[i] != nullptr) {
			if (!_tcsicmp(drvname, media_insert_queue[i]))
				return i;
		}
	}
	return -1;
}

static void start_media_insert_timer();

//uint32_t timer_callbackfunc(uint32_t interval, void* param)
//{
//	if ((*(int*)&param) == 2) {
//		bool restart = false;
//		SDL_RemoveTimer(media_change_timer);
//		media_change_timer = 0;
//
//		for (int i = 0; i < MEDIA_INSERT_QUEUE_SIZE; i++) {
//			if (media_insert_queue[i]) {
//				TCHAR* drvname = media_insert_queue[i];
//				int r = my_getvolumeinfo(drvname);
//				if (r < 0) {
//					if (media_insert_queue_type[i] > 0) {
//						write_log(_T("Mounting %s but drive is not ready, %d.. retrying %d..\n"), drvname, r, media_insert_queue_type[i]);
//						media_insert_queue_type[i]--;
//						restart = true;
//						continue;
//					}
//					else {
//						write_log(_T("Mounting %s but drive is not ready, %d.. aborting..\n"), drvname, r);
//					}
//				}
//				else {
//					int inserted = 1;
//					//DWORD type = GetDriveType(drvname);
//					//if (type == DRIVE_CDROM)
//					//	inserted = -1;
//					r = filesys_media_change(drvname, inserted, NULL);
//					if (r < 0) {
//						write_log(_T("Mounting %s but previous media change is still in progress..\n"), drvname);
//						restart = true;
//						break;
//					}
//					else if (r > 0) {
//						write_log(_T("%s mounted\n"), drvname);
//					}
//					else {
//						write_log(_T("%s mount failed\n"), drvname);
//					}
//				}
//				xfree(media_insert_queue[i]);
//				media_insert_queue[i] = NULL;
//			}
//		}
//
//		if (restart)
//			start_media_insert_timer();
//	}
//	else if ((*(int*)&param) == 4) {
//		SDL_RemoveTimer(device_change_timer);
//		device_change_timer = 0;
//		inputdevice_devicechange(&changed_prefs);
//		inputdevice_copyjports(&changed_prefs, &currprefs);
//	}
//	else if ((*(int*)&param) == 1) {
//#ifdef PARALLEL_PORT
//		finishjob();
//#endif
//	}
//	return 0;
//}

static void start_media_insert_timer()
{
	//if (!media_change_timer) {
	//	media_change_timer = SDL_AddTimer(1000, timer_callbackfunc, (void*)2);
	//}
}

static void add_media_insert_queue(const TCHAR* drvname, const int retrycnt)
{
	const int idx = is_in_media_queue(drvname);
	if (idx >= 0) {
		media_insert_queue_type[idx] = std::max(retrycnt, media_insert_queue_type[idx]);
		write_log(_T("%s already queued for insertion, cnt=%d.\n"), drvname, retrycnt);
		start_media_insert_timer();
		return;
	}
	for (int i = 0; i < MEDIA_INSERT_QUEUE_SIZE; i++) {
		if (media_insert_queue[i] == nullptr) {
			media_insert_queue[i] = my_strdup(drvname);
			media_insert_queue_type[i] = retrycnt;
			start_media_insert_timer();
			return;
		}
	}
}

static int touch_touched;
static unsigned long touch_time;

#define MAX_TOUCHES 10
struct touch_store
{
	bool inuse;
	unsigned long id;
	int port;
	int button;
	int axis;
};
static touch_store touches[MAX_TOUCHES];

static void touch_release(touch_store* ts, const SDL_Rect* rcontrol)
{
	if (ts->port == 0) {
		if (ts->button == 0)
			inputdevice_uaelib(_T("JOY1_FIRE_BUTTON"), 0, 1, false);
		if (ts->button == 1)
			inputdevice_uaelib(_T("JOY1_2ND_BUTTON"), 0, 1, false);
	}
	else if (ts->port == 1) {
		if (ts->button == 0)
			inputdevice_uaelib(_T("JOY2_FIRE_BUTTON"), 0, 1, false);
		if (ts->button == 1)
			inputdevice_uaelib(_T("JOY2_2ND_BUTTON"), 0, 1, false);
	}
	if (ts->axis >= 0) {
		if (ts->port == 0) {
			inputdevice_uaelib(_T("MOUSE1_HORIZ"), 0, -1, false);
			inputdevice_uaelib(_T("MOUSE1_VERT"), 0, -1, false);
		}
		else {
			inputdevice_uaelib(_T("JOY2_HORIZ"), 0, 1, false);
			inputdevice_uaelib(_T("JOY2_VERT"), 0, 1, false);
		}
	}
	ts->button = -1;
	ts->axis = -1;
}

static void tablet_touch(unsigned long id, int pressrel, const int x, const int y, const SDL_Rect* rcontrol)
{
	touch_store* ts = nullptr;
	const int buttony = rcontrol->h - (rcontrol->h - rcontrol->y) / 4;

	int new_slot = -1;
	for (int i = 0; i < MAX_TOUCHES; i++) {
		touch_store* tts = &touches[i];
		if (!tts->inuse && new_slot < 0)
			new_slot = i;
		if (tts->inuse && tts->id == id) {
			ts = tts;
#if TOUCH_DEBUG > 1
			write_log(_T("touch_event: old touch event %d\n"), id);
#endif
			break;
		}
	}
	if (!ts) {
		// do not allocate new if release
		if (pressrel == 0)
			return;
		if (new_slot < 0)
			return;
#if TOUCH_DEBUG > 1
		write_log(_T("touch_event: new touch event %d\n"), id);
#endif
		ts = &touches[new_slot];
		ts->inuse = true;
		ts->axis = -1;
		ts->button = -1;
		ts->id = id;

	}

	// Touch release? Release buttons, center stick/mouse.
	if (ts->inuse && ts->id == id && pressrel < 0) {
		touch_release(ts, rcontrol);
		ts->inuse = false;
		return;
	}

	// Check hit boxes if new touch.
	for (int i = 0; i < 2; i++) {
		const SDL_Rect* r = &rcontrol[i];
		if (x >= r->x && x < r->w && y >= r->y && y < r->h) {

#if TOUCH_DEBUG > 1
			write_log(_T("touch_event: press=%d rect=%d wm=%d\n"), pressrel, i, dinput_winmouse());
#endif
			if (pressrel == 0) {
				// move? port can't change, axis<>button not allowed
				if (ts->port == i) {
					if (y >= buttony && ts->button >= 0) {
						const int button = x > r->x + (r->w - r->x) / 2 ? 1 : 0;
						if (button != ts->button) {
							// button change, release old button
							touch_release(ts, rcontrol);
							ts->button = button;
							pressrel = 1;
						}
					}
				}
			}
			else if (pressrel > 0) {
				// new touch
				ts->port = i;
				if (ts->button < 0 && y >= buttony) {
					ts->button = x > r->x + (r->w - r->x) / 2 ? 1 : 0;
				}
				else if (ts->axis < 0 && y < buttony) {
					ts->axis = 1;
				}
			}
		}
	}

	// Directions hit?
	if (ts->inuse && ts->id == id && ts->axis >= 0) {
		const SDL_Rect* r = &rcontrol[ts->port];
		int xdiff = (r->x + (r->w - r->x) / 2) - x;
		int ydiff = (r->y + (buttony - r->y) / 2) - y;

#if TOUCH_DEBUG > 1
		write_log(_T("touch_event: rect=%d xdiff %03d ydiff %03d\n"), ts->port, xdiff, ydiff);
#endif
		xdiff = -xdiff;
		ydiff = -ydiff;

		if (ts->port == 0) {

			int div = (r->h - r->y) / (2 * 5);
			if (div <= 0)
				div = 1;
			int vx = xdiff / div;
			int vy = ydiff / div;

#if TOUCH_DEBUG > 1
			write_log(_T("touch_event: xdiff %03d ydiff %03d div %03d vx %03d vy %03d\n"), xdiff, ydiff, div, vx, vy);
#endif
			inputdevice_uaelib(_T("MOUSE1_HORIZ"), vx, -1, false);
			inputdevice_uaelib(_T("MOUSE1_VERT"), vy, -1, false);

		}
		else {

			int div = (r->h - r->y) / (2 * 3);
			if (div <= 0)
				div = 1;
			if (xdiff <= -div)
				inputdevice_uaelib(_T("JOY2_HORIZ"), -1, 1, false);
			else if (xdiff >= div)
				inputdevice_uaelib(_T("JOY2_HORIZ"), 1, 1, false);
			else
				inputdevice_uaelib(_T("JOY2_HORIZ"), 0, 1, false);
			if (ydiff <= -div)
				inputdevice_uaelib(_T("JOY2_VERT"), -1, 1, false);
			else if (ydiff >= div)
				inputdevice_uaelib(_T("JOY2_VERT"), 1, 1, false);
			else
				inputdevice_uaelib(_T("JOY2_VERT"), 0, 1, false);
		}
	}

	// Buttons hit?
	if (ts->inuse && ts->id == id && pressrel > 0) {
		if (ts->port == 0) {
			if (ts->button == 0)
				inputdevice_uaelib(_T("JOY1_FIRE_BUTTON"), 1, 1, false);
			if (ts->button == 1)
				inputdevice_uaelib(_T("JOY1_2ND_BUTTON"), 1, 1, false);
		}
		else if (ts->port == 1) {
			if (ts->button == 0)
				inputdevice_uaelib(_T("JOY2_FIRE_BUTTON"), 1, 1, false);
			if (ts->button == 1)
				inputdevice_uaelib(_T("JOY2_2ND_BUTTON"), 1, 1, false);
		}
	}
}

static void touch_event(const unsigned long id, const int pressrel, const int x, const int y, const SDL_Rect* rcontrol)
{
	if (is_touch_lightpen()) {
		//tablet_lightpen(x, y, -1, -1, pressrel, pressrel > 0, true, dinput_lightpen(), -1);
	}
	else {
		tablet_touch(id, pressrel, x, y, rcontrol);
	}
}

static bool hasresizelimit(struct AmigaMonitor* mon)
{
	if (!mon->ratio_sizing || !mon->ratio_width || !mon->ratio_height)
		return false;
	return true;
}

static int canstretch(const AmigaMonitor* mon)
{
	if (isfullscreen() != 0)
		return 0;
	if (!mon->screen_is_picasso) {
		if (!currprefs.gfx_windowed_resize)
			return 0;
		if (currprefs.gf[GF_NORMAL].gfx_filter_autoscale == AUTOSCALE_RESIZE)
			return 0;
		return 1;
	}
	else {
		if (currprefs.rtgallowscaling || currprefs.gf[GF_RTG].gfx_filter_autoscale)
			return 1;
	}
	return 0;
}

static void getsizemove(AmigaMonitor* mon)
{
	mon->ratio_width = mon->amigawin_rect.w;
	mon->ratio_height = mon->amigawin_rect.h;
	mon->ratio_adjust_x = mon->ratio_width - mon->mainwin_rect.w;
	mon->ratio_adjust_y = mon->ratio_height - mon->mainwin_rect.h;
	const bool* state = SDL_GetKeyboardState(nullptr);
	mon->ratio_sizing = state[SDL_SCANCODE_LCTRL] || state[SDL_SCANCODE_RCTRL];
}

static int setsizemove(AmigaMonitor* mon, SDL_Window* hWnd)
{
	if (isfullscreen() > 0)
		return 0;
	if (mon->in_sizemove > 0)
		return 0;
	int iconic = (SDL_GetWindowFlags(hWnd) & SDL_WINDOW_MINIMIZED) != 0;
	if (mon->amiga_window && !iconic) {
		//write_log (_T("WM_WINDOWPOSCHANGED MAIN\n"));
		GetWindowRect(mon->amiga_window, &mon->mainwin_rect);
		updatewinrect(mon, false);
		updatemouseclip(mon);
		if (minimized) {
			unsetminimized(mon->monitor_id);
			amiberry_active(mon, minimized);
		}
		if (isfullscreen() == 0) {
			static int store_xy;
			SDL_Rect rc2;
			GetWindowRect(mon->amiga_window, &rc2);
			const int left = rc2.x;
			const int top = rc2.y;
			int width = rc2.w;
			int height = rc2.h;
			if (store_xy++) {
				if (!mon->monitor_id) {
					regsetint(nullptr, _T("MainPosX"), left);
					regsetint(nullptr, _T("MainPosY"), top);
				}
				else {
					TCHAR buf[100];
					_sntprintf(buf, sizeof buf, _T("MainPosX_%d"), mon->monitor_id);
					regsetint(nullptr, buf, left);
					_sntprintf(buf, sizeof buf, _T("MainPosY_%d"), mon->monitor_id);
					regsetint(nullptr, buf, top);
				}
			}
			changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.x = left;
			changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.y = top;
			if (canstretch(mon)) {
				int w = mon->mainwin_rect.w;
				int h = mon->mainwin_rect.h;
#ifdef __ANDROID__
				// Android's activity surface is already the client area. Desktop frame
				// deltas are invalid while the surface changes orientation.
				const int content_w = w;
				const int content_h = h;
#else
				const int content_w = w - mon->window_extra_width;
				const int content_h = h - mon->window_extra_height;
#endif
				if (content_w != changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.width ||
					content_h != changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.height) {
					changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.width = content_w;
					changed_prefs.gfx_monitor[mon->monitor_id].gfx_size_win.height = content_h;
					if (pause_emulation) {
						// A paused machine cannot redraw its picture: a display
						// reopen resets the drawing and clears the frame, leaving
						// the window black until the machine resumes. The renderer
						// scales to the window by itself, so only note the size
						// (handle_resized_event() repaints the retained frame).
						currprefs.gfx_monitor[mon->monitor_id].gfx_size_win.width = content_w;
						currprefs.gfx_monitor[mon->monitor_id].gfx_size_win.height = content_h;
					} else {
						set_config_changed();
					}
				}
				//if (mon->hStatusWnd)
				//	SendMessage(mon->hStatusWnd, WM_SIZE, SIZE_RESTORED, MAKELONG(w, h));
			}

			return 0;
		}
	}
	return 1;
}

static void handle_focus_gained_event(AmigaMonitor* mon)
{
#ifdef __ANDROID__
	amiberry_android_clear_touch_drain();
#endif
	amiberry_active(mon, minimized);
	unsetminimized(mon->monitor_id);

	if (mon->focus_transitioning && isfullscreen() <= 0 && mon->amiga_window) {
		if (mon->moved_during_focus_transition) {
			// User intentionally moved the window while focus was lost
			// (e.g. dragging by the title bar on Windows). Keep the new
			// position and persist it to prefs, since handle_moved_event
			// skipped setsizemove during the transition.
			setsizemove(mon, mon->amiga_window);
		} else if (!user_released_capture) {
			// Snap-back is only safe for involuntary focus losses such as
			// alt-tab. If the user explicitly released capture, treat any
			// position change as deliberate (e.g. a title-bar drag whose
			// MOVED events are still queued behind this focus_gained on
			// Windows' modal drag loop) and leave the new position alone.
			int cur_x, cur_y;
			SDL_GetWindowPosition(mon->amiga_window, &cur_x, &cur_y);
			if (cur_x != mon->pre_focus_x || cur_y != mon->pre_focus_y) {
				mon->in_sizemove++;
				SDL_SetWindowPosition(mon->amiga_window, mon->pre_focus_x, mon->pre_focus_y);
			}
		}
	}
	mon->focus_transitioning = false;
	mon->moved_during_focus_transition = false;

	int pending_active = 0;
	if (consume_pending_mouse_capture(mon->monitor_id, &pending_active) && !mouseactive) {
		write_log("Focus gained on monitor %d, completing deferred mouse capture (active=%d)\n",
			mon->monitor_id, pending_active);
		setmouseactive(mon->monitor_id, pending_active);
	}
	restore_active_mouse_capture(mon);
}

static void handle_minimized_event(const AmigaMonitor* mon)
{
	if (!minimized)
	{
		write_log(_T("SIZE_MINIMIZED\n"));
		setminimized(mon->monitor_id);
		amiberry_inactive(mon, minimized);
	}
}

static void handle_restored_event(AmigaMonitor* mon)
{
	amiberry_active(mon, minimized);
	unsetminimized(mon->monitor_id);
	amiberry_mark_rtg_full_render(mon);
}

static void handle_moved_event(AmigaMonitor* mon)
{
	if (mon->focus_transitioning) {
		mon->moved_during_focus_transition = true;
		return;
	}
	setsizemove(mon, mon->amiga_window);
}

static void update_hidpi_scale(AmigaMonitor* mon)
{
	mon->hidpi_needs_scaling = false;
	mon->hidpi_scale_x = 1.0f;
	mon->hidpi_scale_y = 1.0f;
	IRenderer* renderer = get_renderer(mon->monitor_id);
	if (renderer && mon->amiga_window) {
		int win_w, win_h, draw_w, draw_h;
		SDL_GetWindowSize(mon->amiga_window, &win_w, &win_h);
		mon->logical_window_width = win_w;
		mon->logical_window_height = win_h;
		renderer->get_drawable_size(mon->amiga_window, &draw_w, &draw_h);
		if (win_w > 0 && draw_w > 0 && win_w != draw_w) {
			mon->hidpi_scale_x = (float)draw_w / (float)win_w;
			mon->hidpi_needs_scaling = true;
		}
		if (win_h > 0 && draw_h > 0 && win_h != draw_h) {
			mon->hidpi_scale_y = (float)draw_h / (float)win_h;
			mon->hidpi_needs_scaling = true;
		}
	}
}

static void handle_resized_event(AmigaMonitor* mon, int width, int height)
{
	write_log("Window resized to: %dx%d\n", width, height);
	amiberry_gui_geometry_invalidate(mon->monitor_id);
	setsizemove(mon, mon->amiga_window);
	update_hidpi_scale(mon);
	if (IRenderer* renderer = get_renderer(mon->monitor_id))
		renderer->refresh_scaling_after_resize(mon->monitor_id);
	// A running machine presents its next frame at the new size; a paused one
	// has none coming, so repaint the retained frame now.
	amiberry_mark_rtg_full_render(mon);
	if (pause_emulation)
		redraw_display(mon->monitor_id);
}

static void handle_enter_event(AmigaMonitor* mon)
{
	mouseinside = true;
	if (currprefs.input_tablet > 0 && currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC && isfullscreen() == 0)
	{
		if (mousehack_alive())
			setcursorshape(0);
	}
	restore_active_mouse_capture(mon);
}

static void handle_leave_event(AmigaMonitor* mon)
{
	mouseinside = false;
#ifndef LIBRETRO
	// SDL3 < 3.4.2 Wayland crash workaround: turn off relative mouse mode
	// when the pointer leaves, so subsequent pump cycles don't hit a NULL
	// window in pointer_dispatch_relative_motion. See SDL fab42a14, #1829.
	const char* video_driver = SDL_GetCurrentVideoDriver();
	if (video_driver && strcmpi(video_driver, "wayland") == 0
		&& mon->amiga_window && SDL_GetWindowRelativeMouseMode(mon->amiga_window)) {
		SDL_SetWindowRelativeMouseMode(mon->amiga_window, false);
	}
#endif
}

static void handle_focus_lost_event(AmigaMonitor* mon)
{
	if (isfullscreen() <= 0 && mon->amiga_window) {
		SDL_GetWindowPosition(mon->amiga_window, &mon->pre_focus_x, &mon->pre_focus_y);
		mon->focus_transitioning = true;
		mon->moved_during_focus_transition = false;
	}
	amiberry_inactive(mon, minimized);
	if (isfullscreen() <= 0 && currprefs.minimize_inactive)
		minimizewindow(mon->monitor_id);
}

static void handle_close_event()
{
	neutralize_touch_controls();
	wait_keyrelease();
	inputdevice_unacquire();
	uae_quit();
}

static void handle_window_event(const SDL_Event& event, AmigaMonitor* mon)
{
	switch (event.type)
	{
	case SDL_EVENT_WINDOW_FOCUS_GAINED:
		handle_focus_gained_event(mon);
		break;
	case SDL_EVENT_WINDOW_MINIMIZED:
		handle_minimized_event(mon);
		break;
	case SDL_EVENT_WINDOW_RESTORED:
		handle_restored_event(mon);
		break;
#ifndef LIBRETRO
	case SDL_EVENT_WINDOW_EXPOSED:
	case SDL_EVENT_WINDOW_SHOWN:
	case SDL_EVENT_WINDOW_MAXIMIZED:
		amiberry_mark_rtg_full_render(mon);
		break;
#endif
	case SDL_EVENT_WINDOW_MOVED:
		handle_moved_event(mon);
		break;
#ifndef LIBRETRO
	case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
		// Window migrated to a different display — force the hw VSync pacing
		// decision to re-probe against the new display's refresh rate.
		amiberry_hw_vsync_pacing_invalidate();
		amiberry_gui_geometry_invalidate(mon->monitor_id);
		amiberry_mark_rtg_full_render(mon);
		break;
#endif
	case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
	case SDL_EVENT_WINDOW_RESIZED:
		handle_resized_event(mon, event.window.data1, event.window.data2);
		break;
	case SDL_EVENT_WINDOW_MOUSE_ENTER:
		handle_enter_event(mon);
		break;
	case SDL_EVENT_WINDOW_MOUSE_LEAVE:
		handle_leave_event(mon);
		break;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		handle_focus_lost_event(mon);
		break;
	case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
	{
		// Sync internal state when entering fullscreen via OS mechanism (e.g. macOS green button)
		const auto* ad = &adisplays[mon->monitor_id];
		auto* p = ad->picasso_on
			? &changed_prefs.gfx_apmode[APMODE_RTG].gfx_fullscreen
			: &changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_fullscreen;
		if (*p == GFX_WINDOW) {
			*p = GFX_FULLWINDOW;
			set_config_changed();
		}
		amiberry_mark_rtg_full_render(mon);
		break;
	}
	case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
	{
		// Sync internal state when leaving fullscreen via OS mechanism (e.g. macOS green button)
		const auto* ad = &adisplays[mon->monitor_id];
		auto* p = ad->picasso_on
			? &changed_prefs.gfx_apmode[APMODE_RTG].gfx_fullscreen
			: &changed_prefs.gfx_apmode[APMODE_NATIVE].gfx_fullscreen;
		if (*p == GFX_FULLWINDOW) {
			*p = GFX_WINDOW;
			set_config_changed();
		}
		amiberry_mark_rtg_full_render(mon);
		break;
	}
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		handle_close_event();
		break;
	default:
		break;
	}
}

static void handle_quit_event()
{
	neutralize_touch_controls();
	uae_quit();
}

#ifndef LIBRETRO
static void handle_clipboard_update_event(const SDL_ClipboardEvent& event)
{
	osdep_platform_clipboard_update(event);
}
#endif

struct OskControllerState {
	enum AxisOwner { Neutral, Gameplay, Osk };
	int buttons = 0;
	int stick = 0;
	AxisOwner axis_owner[2] = {};
};

struct OskHatState {
	int physical = SDL_HAT_CENTERED;
	int gameplay = SDL_HAT_CENTERED;
};

static std::unordered_map<SDL_JoystickID, OskControllerState> osk_controllers;
static std::unordered_map<Uint64, OskHatState> osk_hats;

static void osk_publish_controller_state()
{
	int state = 0;
	for (const auto& entry : osk_controllers)
		state |= entry.second.buttons | entry.second.stick;
	const int dx = (state & OSK_LEFT) ? -1 : (state & OSK_RIGHT) ? 1 : 0;
	const int dy = (state & OSK_UP) ? -1 : (state & OSK_DOWN) ? 1 : 0;
	osk_control(dx, dy, 0, 0, OskInputSource::Gamepad);
	osk_control(0, 0, 1, (state & OSK_BUTTON) != 0, OskInputSource::Gamepad);
}

static bool osk_axis_is_held(const int id, const int axis, const int value)
{
	return abs(value) > SDL_JOYSTICK_AXIS_MAX * 2 / 5
		|| controller_axis_has_gameplay_input(id, axis, value);
}

void osk_clear_controller_holds()
{
	for (auto& entry : osk_controllers) {
		entry.second.buttons = 0;
		entry.second.stick = 0;
	}
	// Clear session navigation, not gesture ownership. Polling can observe a
	// release consumed by the GUI, but cannot give a held OSK gesture to UAE.
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		auto& did = di_joystick[id];
		if (did.name.empty() || !did.is_controller)
			continue;
		auto& state = osk_controllers[did.joystick_id];
		for (int axis = SDL_GAMEPAD_AXIS_LEFTX; axis <= SDL_GAMEPAD_AXIS_LEFTY; ++axis) {
			int value = 0;
			if (did.mapping.is_retroarch) {
				const int raw = did.mapping.axis[axis];
				if (raw >= 0 && raw < did.axles)
					value = SDL_GetJoystickAxis(did.joystick, raw);
			} else {
				value = SDL_GetGamepadAxis(did.controller, static_cast<SDL_GamepadAxis>(axis));
			}
			if (state.axis_owner[axis] != OskControllerState::Osk
				|| !osk_axis_is_held(id, axis, value)) {
				state.axis_owner[axis] = controller_axis_has_gameplay_input(id, axis, value)
					? OskControllerState::Gameplay : OskControllerState::Neutral;
			}
		}
		if (did.mapping.is_retroarch) {
			for (int hat = 0; hat < SDL_GetNumJoystickHats(did.joystick); ++hat) {
				const int value = SDL_GetJoystickHat(did.joystick, hat);
				const Uint64 key = (static_cast<Uint64>(did.joystick_id) << 8) | hat;
				auto& state = osk_hats[key];
				state.gameplay = value & ~(state.physical & ~state.gameplay);
				state.physical = value;
			}
		}
		// Reconcile the modifier with the physical stick instead of dropping
		// it: a remapped press must meet its release at the same offset.
		bool held = false;
		if (did.mapping.hotkey_button >= 0) {
			held = did.mapping.is_retroarch
				? (did.joystick && SDL_GetJoystickButton(did.joystick, did.mapping.hotkey_button))
				: (did.controller && SDL_GetGamepadButton(did.controller, static_cast<SDL_GamepadButton>(did.mapping.hotkey_button)));
		}
		did.hotkey_held = held;
		if (!held && did.remapped_press_mask) {
			// The modifier is gone — its release may have been consumed by
			// another event loop — so pending remapped releases would miss
			// their offset. Neutralize those presses explicitly.
			for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button)
				if (did.remapped_press_mask & (1u << button))
					setjoybuttonstate(id, button + REMAP_BUTTONS, 0);
			did.remapped_press_mask = 0;
		}
	}
}

void handle_joy_device_event(const SDL_JoystickID which, const bool removed)
{
	if (removed) {
		osk_controllers.erase(which);
		for (auto it = osk_hats.begin(); it != osk_hats.end();) {
			if ((it->first >> 8) == static_cast<Uint64>(which))
				it = osk_hats.erase(it);
			else
				++it;
		}
		if (imgui_osk_is_active())
			osk_publish_controller_state();
	}
	bool known_device = false;
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		const didata* did = &di_joystick[id];
		if (!did->guid.empty() && did->joystick_id == which) {
			known_device = true;
			break;
		}
	}
	if (!known_device || removed) {
		write_log("SDL Gamepad/Joystick added or removed, re-enumerating input devices...\n");
		if (inputdevice_devicechange(&changed_prefs))
			joystick_refresh_needed = true;
	}
}

// Return true only for OSK-owned input. A release of a gameplay-held control
// continues to the device reader, whose passthrough scope prevents recapture.
static bool handle_osk_button(const SDL_JoystickID which, const int button, const bool down)
{
	if (!imgui_osk_should_render())
		return false;
	if (!imgui_osk_is_active())
		return down;

	int bit = 0;
	switch (button) {
	case SDL_GAMEPAD_BUTTON_DPAD_UP: bit = OSK_UP; break;
	case SDL_GAMEPAD_BUTTON_DPAD_DOWN: bit = OSK_DOWN; break;
	case SDL_GAMEPAD_BUTTON_DPAD_LEFT: bit = OSK_LEFT; break;
	case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: bit = OSK_RIGHT; break;
	case SDL_GAMEPAD_BUTTON_SOUTH: bit = OSK_BUTTON; break;
	default: break;
	}
	if (bit) {
		auto& state = osk_controllers[which];
		const bool owned = (state.buttons & bit) != 0;
		if (down)
			state.buttons |= bit;
		else
			state.buttons &= ~bit;
		osk_publish_controller_state();
		return down || owned;
	}
	if (button == SDL_GAMEPAD_BUTTON_EAST && down)
		imgui_osk_hide();
	return down;
}

static bool handle_gamepad_button(const SDL_JoystickID which, const int button, const bool down)
{
	// Explicit OSK binding wins over menu/other shortcuts. AKS_OSK toggles on
	// either state, so consume both edges but enqueue only the press.
	if (vkbd_button != SDL_GAMEPAD_BUTTON_INVALID && button == vkbd_button) {
		if (down)
			inputdevice_add_inputcode(AKS_OSK, 1, nullptr);
	}
#ifdef __ANDROID__
	else if (button == SDL_GAMEPAD_BUTTON_GUIDE) {
		inputdevice_add_inputcode(AKS_ENTERGUI, down, nullptr);
	}
#endif
	else if (button == enter_gui_button) {
		inputdevice_add_inputcode(AKS_ENTERGUI, down, nullptr);
	}
	else if (quit_key.button >= 0 && button == quit_key.button) {
		uae_quit();
	}
	else if (action_replay_key.button >= 0 && button == action_replay_key.button) {
		inputdevice_add_inputcode(AKS_FREEZEBUTTON, down, nullptr);
	}
	else if (fullscreen_key.button >= 0 && button == fullscreen_key.button) {
		inputdevice_add_inputcode(AKS_TOGGLEWINDOWFULLWINDOW, down, nullptr);
	}
	else if (minimize_key.button >= 0 && button == minimize_key.button) {
		minimizewindow(0);
	}
	else if (screenshot_key.button >= 0 && button == screenshot_key.button) {
		inputdevice_add_inputcode(AKS_SCREENSHOT_FILE, down, nullptr);
	}
	else if (debugger_key.button >= 0 && button == debugger_key.button) {
		inputdevice_add_inputcode(AKS_ENTERDEBUGGER, down, nullptr);
	}
	else if (imgui_osk_should_render()) {
		return handle_osk_button(which, button, down);
	}
	else {
		return false;
	}
	return true;
}

static void handle_controller_button_event(const SDL_Event& event)
{
	const auto button = event.gbutton.button;
	const auto down = event.gbutton.down;
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		auto& did = di_joystick[id];
		if (did.name.empty() || did.joystick_id != event.gbutton.which || !did.is_controller)
			continue;
		// RetroArch's logical mapping need not match SDL's. Its raw event path
		// is the sole owner of both OSK navigation and gameplay dispatch.
		if (did.mapping.is_retroarch)
			return;
		if (handle_gamepad_button(did.joystick_id, button, down))
			return;
		if (button == did.mapping.hotkey_button)
			did.hotkey_held = down;
		else
			read_controller_button(id, button, down);
		return;
	}
}

static void handle_joy_button_event(const SDL_Event& event)
{
	const auto button = event.jbutton.button;
	const auto down = event.jbutton.down;
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		auto& did = di_joystick[id];
		if (did.name.empty() || did.joystick_id != event.jbutton.which
			|| (!did.mapping.is_retroarch && did.is_controller))
			continue;

		const bool configured_toggle = vkbd_button != SDL_GAMEPAD_BUTTON_INVALID
			&& did.mapping.button_unmasked[vkbd_button] == button;
#ifdef __ANDROID__
		const bool direct_toggle = configured_toggle;
#else
		const bool direct_toggle = configured_toggle && did.is_controller;
#endif
		if (direct_toggle) {
			if (down)
				inputdevice_add_inputcode(AKS_OSK, 1, nullptr);
			return;
		}
		// Raw shortcuts are independent of the global-derived mapping.
		// Do not destroy RetroArch's saved binding on disable, but do gate use.
		if (button == did.mapping.vkbd_button && currprefs.vkbd_enabled
			&& currprefs.vkbd_toggle[0]
			&& (did.hotkey_held || did.mapping.hotkey_button == SDL_GAMEPAD_BUTTON_INVALID)) {
			if (down)
				inputdevice_add_inputcode(AKS_OSK, 1, nullptr);
			return;
		}
#ifdef __ANDROID__
		if (button == did.mapping.menu_button && down) {
			inputdevice_add_inputcode(AKS_ENTERGUI, 1, nullptr);
			return;
		}
#endif
		if (button == did.mapping.hotkey_button) {
			did.hotkey_held = down;
			return;
		}
		if (button == did.mapping.menu_button && did.hotkey_held && down) {
			did.hotkey_held = false;
			inputdevice_add_inputcode(AKS_ENTERGUI, 1, nullptr);
			return;
		}
		if (did.is_controller) {
			const int logical = find_in_array(did.mapping.button_unmasked.data(), SDL_GAMEPAD_BUTTON_COUNT, button);
			if (handle_gamepad_button(did.joystick_id, logical, down))
				return;
		}
		read_joystick_button_single(id, button, down);
		return;
	}
}

static bool handle_osk_axis(const int id, const int axis, int& value)
{
	if (axis != SDL_GAMEPAD_AXIS_LEFTX && axis != SDL_GAMEPAD_AXIS_LEFTY)
		return false;
	auto& state = osk_controllers[di_joystick[id].joystick_id];
	const int mask = axis == SDL_GAMEPAD_AXIS_LEFTX ? OSK_LEFT | OSK_RIGHT : OSK_UP | OSK_DOWN;
	state.stick &= ~mask;
	if (!imgui_osk_is_active()) {
		if (state.axis_owner[axis] == OskControllerState::Osk) {
			if (!osk_axis_is_held(id, axis, value))
				state.axis_owner[axis] = OskControllerState::Neutral;
			return true;
		}
		// Closing animation still owns navigation. Only neutralization may
		// reach gameplay until the keyboard has left the screen.
		if (imgui_osk_should_render())
			value = 0;
		state.axis_owner[axis] = controller_axis_has_gameplay_input(id, axis, value)
			? OskControllerState::Gameplay : OskControllerState::Neutral;
		return false;
	}
	const bool pressed = abs(value) > SDL_JOYSTICK_AXIS_MAX * 2 / 5;
	if (state.axis_owner[axis] == OskControllerState::Gameplay) {
		if (!pressed) {
			// Explicitly neutralize the mapped consumer before handing the
			// axis to the OSK; forwarding a small nonzero value can keep a
			// mouse-mode controller moving indefinitely.
			value = 0;
			state.axis_owner[axis] = OskControllerState::Neutral;
		}
		return false;
	}
	state.axis_owner[axis] = osk_axis_is_held(id, axis, value)
		? OskControllerState::Osk : OskControllerState::Neutral;
	if (pressed) {
		if (axis == SDL_GAMEPAD_AXIS_LEFTX)
			state.stick |= value < 0 ? OSK_LEFT : OSK_RIGHT;
		else
			state.stick |= value < 0 ? OSK_UP : OSK_DOWN;
	}
	osk_publish_controller_state();
	return true;
}

static void handle_controller_axis_motion_event(const SDL_Event& event)
{
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		const auto& did = di_joystick[id];
		if (did.name.empty() || did.joystick_id != event.gaxis.which
			|| did.mapping.is_retroarch || !did.is_controller)
			continue;
		int value = event.gaxis.value;
		const bool invert = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? did.mapping.lstick_axis_x_invert
			: event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY && did.mapping.lstick_axis_y_invert;
		int normalized = invert ? -value : value;
		if (!handle_osk_axis(id, event.gaxis.axis, normalized)) {
			if (normalized == 0)
				value = 0;
			read_controller_axis(id, event.gaxis.axis, value);
		}
		return;
	}
}

static void handle_joy_axis_motion_event(const SDL_Event& event)
{
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		const auto& did = di_joystick[id];
		if (did.name.empty() || did.joystick_id != event.jaxis.which
			|| (!did.mapping.is_retroarch && did.is_controller))
			continue;
		int value = event.jaxis.value;
		if (did.is_controller) {
			for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis) {
				if (did.mapping.axis[axis] != event.jaxis.axis)
					continue;
				const bool invert = axis == SDL_GAMEPAD_AXIS_LEFTX ? did.mapping.lstick_axis_x_invert
					: axis == SDL_GAMEPAD_AXIS_LEFTY && did.mapping.lstick_axis_y_invert;
				int normalized = invert ? -value : value;
				if (handle_osk_axis(id, axis, normalized))
					return;
				if (normalized == 0)
					value = 0;
				break;
			}
		}
		read_joystick_axis(id, event.jaxis.axis, value);
		return;
	}
}

static void handle_joy_hat_motion_event(const SDL_Event& event)
{
	for (int id = 0; id < MAX_INPUT_DEVICES; ++id) {
		const auto& did = di_joystick[id];
		if (did.name.empty() || did.joystick_id != event.jhat.which
			|| (!did.mapping.is_retroarch && did.is_controller))
			continue;
		int value = event.jhat.value;
		if (did.is_controller) {
			const Uint64 key = (static_cast<Uint64>(did.joystick_id) << 8) | event.jhat.hat;
			auto& hat = osk_hats[key];
			const int changed = hat.physical ^ value;
			const int osk_owned = hat.physical & ~hat.gameplay;
			hat.physical = value;
			constexpr int bits[] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT};
			for (int b = 0; b < 4; ++b) {
				if (changed & bits[b])
					handle_osk_button(did.joystick_id, SDL_GAMEPAD_BUTTON_DPAD_UP + b, (value & bits[b]) != 0);
			}
			// While captured, raw hats may only release guest-held directions.
			// A diagonal snapshot must never assert an OSK-owned direction.
			if (imgui_osk_should_render())
				value &= hat.gameplay;
			else
				value &= ~osk_owned;
			hat.gameplay = value;
		}
		read_joystick_hat(id, event.jhat.hat, value);
		return;
	}
}

static int normalize_host_key_scancode(int scancode)
{
	if (key_swap_hack == 1) {
		if (scancode == SDL_SCANCODE_F11) {
			scancode = SDL_SCANCODE_BACKSLASH;
		}
		else if (scancode == SDL_SCANCODE_BACKSLASH) {
			scancode = SDL_SCANCODE_F11;
		}
	}
	if (key_swap_end_pgup) {
		if (scancode == SDL_SCANCODE_END) {
			scancode = SDL_SCANCODE_PAGEUP;
		}
		else if (scancode == SDL_SCANCODE_PAGEUP) {
			scancode = SDL_SCANCODE_END;
		}
	}
	if (left_amiga_key.scancode && scancode == left_amiga_key.scancode) {
		scancode = SDL_SCANCODE_LGUI;
	}
	if ((amiberry_options.rctrl_as_ramiga || currprefs.right_control_is_right_win_key) && scancode == SDL_SCANCODE_RCTRL)
	{
		scancode = SDL_SCANCODE_RGUI;
	}
	if (right_amiga_key.scancode && scancode == right_amiga_key.scancode)
	{
		scancode = SDL_SCANCODE_RGUI;
	}
	return scancode;
}

static void apply_host_modifier_state(const int scancode,
	bool& ctrl_state, bool& shift_state, bool& alt_state, bool& win_state)
{
	switch (scancode)
	{
	case SDL_SCANCODE_LCTRL:
	case SDL_SCANCODE_RCTRL:
		ctrl_state = true;
		break;
	case SDL_SCANCODE_LSHIFT:
	case SDL_SCANCODE_RSHIFT:
		shift_state = true;
		break;
	case SDL_SCANCODE_LALT:
	case SDL_SCANCODE_RALT:
		alt_state = true;
		break;
	case SDL_SCANCODE_LGUI:
	case SDL_SCANCODE_RGUI:
		win_state = true;
		break;
	default:
		break;
	}
}

static void get_host_hotkey_modifier_state(const int event_scancode, const bool pressed,
	bool& ctrl_state, bool& shift_state, bool& alt_state, bool& win_state)
{
	ctrl_state = false;
	shift_state = false;
	alt_state = false;
	win_state = false;

	const bool* state = SDL_GetKeyboardState(nullptr);
	for (int i = 0; i < SDL_SCANCODE_COUNT; ++i) {
		if (state[i])
			apply_host_modifier_state(normalize_host_key_scancode(i), ctrl_state, shift_state, alt_state, win_state);
	}
	if (pressed)
		apply_host_modifier_state(event_scancode, ctrl_state, shift_state, alt_state, win_state);
}

static void handle_key_event(const SDL_Event& event)
{
#ifdef __ANDROID__
	// SDL3 traps the Android back button (SDL_HINT_ANDROID_TRAP_BACK_BUTTON=1)
	// and delivers it as SDL_SCANCODE_AC_BACK. Close or consume the on-screen
	// keyboard while it is visible or animating, then keep Back as the GUI shortcut.
	if (event.key.scancode == SDL_SCANCODE_AC_BACK) {
		if (event.key.down && !event.key.repeat) {
			// The native keyboard takes Back while it shows (the overlay
			// has the focus); a predictive Back reaches SDL directly.
			if (android_osk_is_active())
				android_osk_hide();
			else if (imgui_osk_should_render())
				imgui_osk_hide();
			else
				inputdevice_add_inputcode(AKS_ENTERGUI, 1, nullptr);
		}
		return;
	}
#endif

	// Allow keyboard input if we have any focus level
	const int focus_level = isfocus();
	if (event.key.repeat || !focus_level)
		return;

	int scancode = event.key.scancode;
	const auto pressed = event.key.down;

	// Ctrl+Alt releases mouse capture (like QEMU). Works on trackpads
	// where there is no middle mouse button available.
	if (currprefs.ctrl_alt_release && pressed && mouseactive)
	{
		const bool* kbstate = SDL_GetKeyboardState(nullptr);
		const bool ctrl_held = kbstate[SDL_SCANCODE_LCTRL] || kbstate[SDL_SCANCODE_RCTRL];
		const bool alt_held = kbstate[SDL_SCANCODE_LALT] || kbstate[SDL_SCANCODE_RALT];
		const bool is_ctrl = (scancode == SDL_SCANCODE_LCTRL || scancode == SDL_SCANCODE_RCTRL);
		const bool is_alt = (scancode == SDL_SCANCODE_LALT || scancode == SDL_SCANCODE_RALT);

		if ((is_ctrl && alt_held) || (is_alt && ctrl_held))
		{
			activationtoggle(0, true);
			// Release both modifiers in the emulator so they don't stick
			my_kbd_handler(0, SDL_SCANCODE_LCTRL, 0, true);
			my_kbd_handler(0, SDL_SCANCODE_RCTRL, 0, true);
			my_kbd_handler(0, SDL_SCANCODE_LALT, 0, true);
			my_kbd_handler(0, SDL_SCANCODE_RALT, 0, true);
			return;
		}
	}

	scancode = normalize_host_key_scancode(scancode);

	if (!mouseactive) {
		bool ctrl_state, shift_state, alt_state, win_state;
		get_host_hotkey_modifier_state(scancode, pressed, ctrl_state, shift_state, alt_state, win_state);
		if (my_kbd_host_hotkey_handler(scancode, pressed, ctrl_state, shift_state, alt_state, win_state)
			|| !accepts_uncaptured_guest_input())
			return;
	}

	// Only apply the virtual mouse focus restriction in windowed mode.
	// In fullscreen/full-window modes (including KMSDRM console), keyboard should work
	// because console mode never receives SDL_EVENT_WINDOW_MOUSE_ENTER, leaving mouseinside false.
	if (isfullscreen() == 0 && focus_level < 2 &&
		currprefs.input_tablet >= TABLET_MOUSEHACK && (currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC))
		return;

	scancode = keyhack(scancode, pressed, 0);
	if (scancode >= 0)
	{
		my_kbd_handler(0, scancode, pressed, true);
	}

}

#ifndef LIBRETRO
static int pen_in_proximity;
#endif

#ifndef LIBRETRO
// With a tablet mode active the pen is driven by handle_pen_event(), so SDL's
// pen-synthesized mouse events are duplicates, and touch-synthesized ones are
// palm contacts while the pen hovers. Real mice are never gated on pen
// proximity: a pen resting on the tablet stays in range, and SDL's X11 backend
// reports pens whose proximity it cannot query as permanently in range, which
// left the mouse buttons dead whenever the virtual mouse driver was on (#2512).
static bool pen_suppresses_mouse_event(const SDL_MouseID which)
{
	if (currprefs.input_tablet <= 0)
		return false;
	if (which == SDL_PEN_MOUSEID)
		return true;
	return which == SDL_TOUCH_MOUSEID && pen_in_proximity;
}
#endif

#ifndef __ANDROID__
static void handle_finger_event(const SDL_Event& event)
{
	if (!mouseactive || isfocus() <= 0)
		return;
#ifndef LIBRETRO
	if (pen_in_proximity && currprefs.input_tablet > 0)
		return;
#endif

    // Simple single-finger tap for Left Click
	if (event.tfinger.fingerID == 0)
	{
        if (event.tfinger.type == SDL_EVENT_FINGER_DOWN)
        {
            setmousebuttonstate(0, 0, 1);
        }
        else if (event.tfinger.type == SDL_EVENT_FINGER_UP)
        {
            setmousebuttonstate(0, 0, 0);
        }
	}
    // 2nd finger tap for Right Click
    else if (event.tfinger.fingerID == 1)
    {
        if (event.tfinger.type == SDL_EVENT_FINGER_DOWN)
        {
            setmousebuttonstate(0, 1, 1);
        }
        else if (event.tfinger.type == SDL_EVENT_FINGER_UP)
        {
            setmousebuttonstate(0, 1, 0);
        }
    }
}
#endif

#if defined(AMIBERRY_MACOS) && !defined(LIBRETRO)
struct MacosSyntheticMouseButton
{
	bool synthetic = false;
	bool release_pending = false;
	bool press_pending = false;
	bool release_requested = false;
	int queued_presses = 0;
	Uint64 transition_at = 0;
};

static MacosSyntheticMouseButton macos_synthetic_mouse_buttons[MAX_INPUT_DEVICES][5];
static std::mutex macos_synthetic_mouse_mutex;
static std::atomic_bool macos_synthetic_mouse_pending;
static constexpr Uint64 MACOS_SYNTHETIC_MOUSE_TRANSITION_NS = 40'000'000ULL;

void flush_macos_synthetic_mouse_releases()
{
	if (!macos_synthetic_mouse_pending.load(std::memory_order_acquire))
		return;
	const std::lock_guard lock(macos_synthetic_mouse_mutex);
	const Uint64 now = SDL_GetTicksNS();
	bool any_pending = false;
	for (int mouse = 0; mouse < MAX_INPUT_DEVICES; ++mouse) {
		for (int button = 0; button < 5; ++button) {
			auto& pending = macos_synthetic_mouse_buttons[mouse][button];
			if (pending.press_pending && now >= pending.transition_at) {
				setmousebuttonstate(mouse, button, 1);
				pending.press_pending = false;
				if (pending.release_requested) {
					pending.release_pending = true;
					pending.transition_at = now + MACOS_SYNTHETIC_MOUSE_TRANSITION_NS;
				}
			}
			else if (pending.release_pending && now >= pending.transition_at) {
				setmousebuttonstate(mouse, button, 0);
				pending.release_pending = false;
				if (pending.queued_presses > 0) {
					--pending.queued_presses;
					pending.press_pending = true;
					pending.release_requested = true;
					pending.transition_at = now + MACOS_SYNTHETIC_MOUSE_TRANSITION_NS;
				}
				else {
					pending = {};
				}
			}
			any_pending |= pending.synthetic;
		}
	}
	macos_synthetic_mouse_pending.store(any_pending, std::memory_order_release);
}

static void set_macos_mouse_button_state(const int mouse, const int button,
	const bool down, const bool position_was_uncached, const int clicks)
{
	const std::lock_guard lock(macos_synthetic_mouse_mutex);
	const int safe_mouse = mouse >= 0 && mouse < MAX_INPUT_DEVICES ? mouse : 0;
	auto& pending = macos_synthetic_mouse_buttons[safe_mouse][button];
	if (down) {
		if (pending.synthetic && position_was_uncached) {
			++pending.queued_presses;
			return;
		}
		if (pending.synthetic)
			setmousebuttonstate(safe_mouse, button, 0);
		pending = {};
		pending.synthetic = position_was_uncached;
		if (pending.synthetic) {
			macos_synthetic_mouse_pending.store(true, std::memory_order_release);
			pending.press_pending = true;
			pending.transition_at = SDL_GetTicksNS();
			if (clicks > 1)
				pending.queued_presses = clicks - 1;
			return;
		}
		setmousebuttonstate(safe_mouse, button, 1);
	}
	else if (pending.synthetic) {
		if (clicks > 1 && pending.queued_presses == 0)
			pending.queued_presses = clicks - 1;
		pending.release_requested = true;
		// Synthetic macOS clicks commonly deliver down and up in one SDL event
		// drain. Keep the button asserted long enough for the guest to sample it.
		if (!pending.release_pending && !pending.press_pending) {
			pending.release_pending = true;
			pending.transition_at = SDL_GetTicksNS() + MACOS_SYNTHETIC_MOUSE_TRANSITION_NS;
		}
	}
	else {
		setmousebuttonstate(safe_mouse, button, 0);
		pending = {};
	}
}
#endif

static void set_host_mouse_button_state(const int mouse, const int button,
	const bool down, const bool position_was_uncached, const int clicks)
{
#if defined(AMIBERRY_MACOS) && !defined(LIBRETRO)
	set_macos_mouse_button_state(mouse, button, down, position_was_uncached, clicks);
#else
	(void)position_was_uncached;
	(void)clicks;
	setmousebuttonstate(mouse, button, down);
#endif
}

static void handle_mouse_button_event(const SDL_Event& event, const AmigaMonitor* mon)
{
#ifndef LIBRETRO
	if (pen_suppresses_mouse_event(event.button.which))
		return;
#endif

	const auto button = event.button.button;
	const auto state = event.button.down;
	const auto clicks = event.button.clicks;
	const int midx = get_mouse_index_from_sdl_id(event.button.which);
	bool position_was_uncached = false;

#if defined(AMIBERRY_MACOS) && !defined(LIBRETRO)
	// macOS automation can post a button event at a new location without a
	// preceding motion event. SDL then exposes its stale cached coordinates,
	// while the native NSEvent still contains the actual click position.
	if ((mouseactive || accepts_uncaptured_guest_input()) && isfocus() > 0
		&& currprefs.input_tablet >= TABLET_MOUSEHACK && mon->amiga_window) {
		float x = 0.0f;
		float y = 0.0f;
		int window_w = 0;
		int window_h = 0;
		SDL_GetWindowSize(mon->amiga_window, &window_w, &window_h);
		if (macos_get_current_mouse_position(mon->amiga_window, &x, &y)
			&& x >= 0.0f && y >= 0.0f && x < window_w && y < window_h) {
			position_was_uncached = std::fabs(x - event.button.x) > 1.0f
				|| std::fabs(y - event.button.y) > 1.0f;
			if (mon->amiga_renderer) {
				float render_x = 0.0f;
				float render_y = 0.0f;
				if (SDL_RenderCoordinatesFromWindow(mon->amiga_renderer, x, y, &render_x, &render_y)) {
					x = render_x;
					y = render_y;
				}
			}
			else if (mon->hidpi_needs_scaling) {
				x *= mon->hidpi_scale_x;
				y *= mon->hidpi_scale_y;
			}

			setmousestate(midx, 0, static_cast<int32_t>(x), 1);
			setmousestate(midx, 1, static_cast<int32_t>(y), 1);
		}
	}
#endif

	if (suppress_capture_click_release && button == SDL_BUTTON_LEFT
		&& event.button.which == suppress_capture_click_mouse_id) {
		suppress_capture_click_release = false;
		if (!state)
			return;
	}

	if (button == SDL_BUTTON_LEFT && !mouseactive && (isfullscreen() != 0 || !mousehack_alive()
		|| currprefs.input_tablet != TABLET_MOUSEHACK
		|| (currprefs.input_tablet == TABLET_MOUSEHACK && !(currprefs.input_mouse_untrap & MOUSEUNTRAP_MAGIC))))
	{
		if (!state)
			return;
		mouseinside = true;
		if (!pause_emulation || currprefs.active_nocapture_pause) {
			setmouseactive(mon->monitor_id, (clicks == 1 || isfullscreen() != 0) ? 2 : 1);
			if (mouseactive) {
				suppress_capture_click_release = true;
				suppress_capture_click_mouse_id = event.button.which;
			}
		}
	}
	else if ((mouseactive || accepts_uncaptured_guest_input()) && isfocus() > 0)
	{
		switch (button)
		{
		case SDL_BUTTON_LEFT:
#ifdef __ANDROID__
			amiberry_android_set_composed_mouse_button(midx,
				android_touch_mouse::ButtonSource::physical,
				android_touch_mouse::MouseButton::left, state);
#else
			set_host_mouse_button_state(midx, 0, state, position_was_uncached, clicks);
#endif
			break;
		case SDL_BUTTON_RIGHT:
#ifdef __ANDROID__
			amiberry_android_set_composed_mouse_button(midx,
				android_touch_mouse::ButtonSource::physical,
				android_touch_mouse::MouseButton::right, state);
#else
			set_host_mouse_button_state(midx, 1, state, position_was_uncached, clicks);
#endif
			break;
		case SDL_BUTTON_MIDDLE:
			if (currprefs.input_mouse_untrap & MOUSEUNTRAP_MIDDLEBUTTON)
				activationtoggle(0, true);
			else
				set_host_mouse_button_state(midx, 2, state, position_was_uncached, clicks);
			break;
		case SDL_BUTTON_X1:
			set_host_mouse_button_state(midx, 3, state, position_was_uncached, clicks);
			break;
		case SDL_BUTTON_X2:
			set_host_mouse_button_state(midx, 4, state, position_was_uncached, clicks);
			break;
		default: break;
		}
	}

}

#ifndef __ANDROID__
static void handle_finger_motion_event(const SDL_Event& event, int window_width, int window_height)
{
#ifndef LIBRETRO
	if (pen_in_proximity && currprefs.input_tablet > 0)
		return;
#endif
	if (mouseactive && isfocus() > 0 && event.tfinger.fingerID == 0)
	{
		// Use relative movement for better control (Laptop touchpad style)
		// Scale normalized coords (0..1) to window pixels
		if (window_width <= 0 || window_height <= 0) {
			window_width = 640;
			window_height = 480;
		}

		int relX = (int)(event.tfinger.dx * window_width);
		int relY = (int)(event.tfinger.dy * window_height);

		setmousestate(0, 0, relX, 0); // 0 = relative
		setmousestate(0, 1, relY, 0);
	}
}
#endif

static bool handle_mouse_motion_event(const SDL_Event& event, const AmigaMonitor* mon)
{
	monitor_off = 0;

#ifndef LIBRETRO
	if (pen_suppresses_mouse_event(event.motion.which))
		return false;
#endif

	if (mouseinside && recapture && isfullscreen() == 0) {
		enablecapture(mon->monitor_id);
		return false;
	}

	if ((!mouseactive && !accepts_uncaptured_guest_input()) || isfocus() <= 0)
		return false;

	const int midx = get_mouse_index_from_sdl_id(event.motion.which);

#ifdef __ANDROID__
	// SDL3 mouse motion is floating point, and the captured absolute-hover
	// path (#2285) can deliver fractional deltas below one pixel per
	// event. Keep the floats here so the accumulator in the relative
	// dispatch below can carry the un-emitted fraction forward instead of
	// truncating every event to zero.
	float x = event.motion.x;
	float y = event.motion.y;
	float xrel = event.motion.xrel;
	float yrel = event.motion.yrel;
#else
	int32_t x = event.motion.x;
	int32_t y = event.motion.y;
	int32_t xrel = event.motion.xrel;
	int32_t yrel = event.motion.yrel;
#endif

	// HiDPI / Retina: scale from screen coordinates (points) to drawable pixels.
	// Only needed for OpenGL path — SDL_RenderCoordinatesFromWindow handles this
	// internally when the SDL renderer is active.
	// Scale factors cached per-monitor in update_hidpi_scale(), updated on window resize.
	if (!mon->amiga_renderer && mon->hidpi_needs_scaling) {
#ifdef __ANDROID__
		x *= mon->hidpi_scale_x;
		xrel *= mon->hidpi_scale_x;
		y *= mon->hidpi_scale_y;
		yrel *= mon->hidpi_scale_y;
#else
		x = (int32_t)(x * mon->hidpi_scale_x);
		xrel = (int32_t)(xrel * mon->hidpi_scale_x);
		y = (int32_t)(y * mon->hidpi_scale_y);
		yrel = (int32_t)(yrel * mon->hidpi_scale_y);
#endif
	}

#ifndef LIBRETRO
	// SDL3 logical presentation: convert window coordinates to render coordinates
	if (mon->amiga_renderer) {
		float rx, ry, rx0, ry0;
		if (SDL_RenderCoordinatesFromWindow(mon->amiga_renderer, (float)x, (float)y, &rx, &ry)) {
			SDL_RenderCoordinatesFromWindow(mon->amiga_renderer, (float)(x - xrel), (float)(y - yrel), &rx0, &ry0);
#ifdef __ANDROID__
			xrel = rx - rx0;
			yrel = ry - ry0;
			x = rx;
			y = ry;
#else
			xrel = (int32_t)(rx - rx0);
			yrel = (int32_t)(ry - ry0);
			x = (int32_t)rx;
			y = (int32_t)ry;
#endif
		}
	}
#endif

	if (currprefs.input_tablet >= TABLET_MOUSEHACK)
	{
#ifdef __ANDROID__
		// Absolute/tablet dispatch carries positions, not deltas; drop any
		// pending relative residual so a mode switch back stays clean.
		amiberry_android_mouse_delta(midx).reset();
		setmousestate(midx, 0, static_cast<int32_t>(x), 1);
		setmousestate(midx, 1, static_cast<int32_t>(y), 1);
#else
		setmousestate(midx, 0, x, 1);
		setmousestate(midx, 1, y, 1);
#endif
	}
	else
	{
#ifdef __ANDROID__
		// Accumulate the fractional deltas and emit whole guest steps; the
		// core applies input_mouse_speed on this relative path, so
		// no speed scaling happens here.
		const amiberry_mouse_delta whole =
			amiberry_android_mouse_delta(midx).feed(xrel, yrel);
		setmousestate(midx, 0, whole.dx, 0);
		setmousestate(midx, 1, whole.dy, 0);
#else
		setmousestate(midx, 0, xrel, 0);
		setmousestate(midx, 1, yrel, 0);
#endif
	}

	return true;
}

int amiberry_resolve_active_input_monitor()
{
	int monid = 0;
	if (mouseactive > 0 && mouseactive <= MAX_AMIGAMONITORS)
		monid = mouseactive - 1;
	else if (focus > 0 && focus <= MAX_AMIGAMONITORS)
		monid = focus - 1;
	else if (mouse_monid >= 0 && mouse_monid < MAX_AMIGAMONITORS)
		monid = mouse_monid;

	if (!AMonitors[monid].active) {
		if (!AMonitors[0].active)
			return -1;
		monid = 0;
	}
	return monid;
}

int amiberry_get_active_input_monitor()
{
	const int monid = amiberry_resolve_active_input_monitor();
	if (monid >= 0)
		amiberry_gui_geometry_set_active_monitor(monid);
	return monid;
}

#ifdef USE_IPC_SOCKET
bool amiberry_send_mouse_abs_to_monitor(
	const int monid, const int x, const int y)
{
	if (currprefs.input_tablet < TABLET_MOUSEHACK)
		return false;

	if (monid < 0 || monid >= MAX_AMIGAMONITORS
		|| !AMonitors[monid].active)
		return false;

	auto* mon = &AMonitors[monid];
	if (!mon->amiga_window)
		return false;

	int window_width = 0;
	int window_height = 0;
	SDL_GetWindowSize(mon->amiga_window, &window_width, &window_height);
	if (window_width <= 0 || window_height <= 0
		|| x < 0 || x >= window_width || y < 0 || y >= window_height)
		return false;

	mouse_monid = mon->monitor_id;

	SDL_Event event{};
	event.type = SDL_EVENT_MOUSE_MOTION;
	event.motion.windowID = SDL_GetWindowID(mon->amiga_window);
	event.motion.which = 0;
	event.motion.x = static_cast<float>(x);
	event.motion.y = static_cast<float>(y);
	// A requested position is a jump, not host motion to smooth. Without a
	// previous position no relative delta is fed to the mouse counters; the
	// guest could apply that delta after the absolute event and overshoot.
	input_mousehack_invalidate_last_abs_position();
	return handle_mouse_motion_event(event, mon);
}

bool amiberry_send_mouse_abs(const int x, const int y)
{
	const int monid = amiberry_get_active_input_monitor();
	return monid >= 0 && amiberry_send_mouse_abs_to_monitor(monid, x, y);
}
#endif

static int get_mouse_wheel_ticks(const SDL_MouseWheelEvent& wheel, const int midx, const int axis)
{
#if !defined(LIBRETRO) && SDL_VERSION_ATLEAST(3, 2, 12)
	return axis == 0 ? wheel.integer_x : wheel.integer_y;
#else
	// SDL 3.2.12 added integer_x/y. Older SDL and libretro only expose
	// float x/y, so accumulate fractional wheel motion locally.
	static float wheel_fraction[MAX_INPUT_DEVICES][2];
	const int mouse = midx >= 0 && midx < MAX_INPUT_DEVICES ? midx : 0;
	const float value = axis == 0 ? wheel.x : wheel.y;
	const int whole_ticks = static_cast<int>(value);

	wheel_fraction[mouse][axis] += value - whole_ticks;
	const int accumulated_ticks = static_cast<int>(wheel_fraction[mouse][axis]);
	wheel_fraction[mouse][axis] -= accumulated_ticks;

	return whole_ticks + accumulated_ticks;
#endif
}

static void handle_mouse_wheel_event(const SDL_Event& event)
{
	if ((!mouseactive && !accepts_uncaptured_guest_input()) || isfocus() <= 0) return;

	const int midx = get_mouse_index_from_sdl_id(event.wheel.which);
	const int val_y = get_mouse_wheel_ticks(event.wheel, midx, 1);
	const int val_x = get_mouse_wheel_ticks(event.wheel, midx, 0);

	setmousestate(midx, 2, val_y, 0);
	setmousestate(midx, 3, val_x, 0);

	if (val_y < 0)
		setmousebuttonstate(midx, 3, -1);
	else if (val_y > 0)
		setmousebuttonstate(midx, 4, -1);

	if (val_x < 0)
		setmousebuttonstate(midx, 5, -1);
	else if (val_x > 0)
		setmousebuttonstate(midx, 6, -1);
}

static AmigaMonitor* monitor_from_window_id(SDL_WindowID window_id);

#ifndef LIBRETRO
static float pen_pressure;
static float pen_xtilt;
static float pen_ytilt;
static float pen_rotation;
static uae_u32 pen_buttons;
static int pen_eraser;

static void pen_coords_to_tablet(const AmigaMonitor* mon, float x, float y, int* tx, int* ty)
{
	IRenderer* renderer = get_renderer(mon->monitor_id);
	if (renderer) {
		// Transform window coordinates to match render_quad's coordinate space.
		// SDL renderer: logical presentation space (via SDL_RenderCoordinatesFromWindow).
		// OpenGL: drawable pixel space (via cached HiDPI scale factors).
		if (mon->amiga_renderer) {
			float rx, ry;
			if (SDL_RenderCoordinatesFromWindow(mon->amiga_renderer, x, y, &rx, &ry)) {
				x = rx;
				y = ry;
			}
		} else if (mon->hidpi_needs_scaling) {
			x *= mon->hidpi_scale_x;
			y *= mon->hidpi_scale_y;
		}

		// Map relative to the Amiga display area within the render target
		const SDL_Rect& rq = renderer->render_quad;
		if (rq.w > 0 && rq.h > 0) {
			float rx = (x - static_cast<float>(rq.x)) * 4095.0f / static_cast<float>(rq.w);
			float ry = (y - static_cast<float>(rq.y)) * 4095.0f / static_cast<float>(rq.h);
			*tx = static_cast<int>(std::clamp(rx, 0.0f, 4095.0f));
			*ty = static_cast<int>(std::clamp(ry, 0.0f, 4095.0f));
			return;
		}
	}

	// Fallback: map to full window
	int win_w, win_h;
	SDL_GetWindowSize(mon->amiga_window, &win_w, &win_h);
	*tx = (win_w > 0) ? static_cast<int>(std::clamp(x * 4095.0f / static_cast<float>(win_w), 0.0f, 4095.0f)) : 0;
	*ty = (win_h > 0) ? static_cast<int>(std::clamp(y * 4095.0f / static_cast<float>(win_h), 0.0f, 4095.0f)) : 0;
}

static void pen_send_current(const AmigaMonitor* mon, float x, float y)
{
	int tx, ty;
	pen_coords_to_tablet(mon, x, y, &tx, &ty);
	int pres = static_cast<int>(pen_pressure * 255.0f);
	int flags = pen_eraser ? 1 : 0;
	int ax = static_cast<int>((pen_xtilt + 90.0f) * 255.0f / 180.0f);
	int ay = static_cast<int>((pen_ytilt + 90.0f) * 255.0f / 180.0f);
	int az = static_cast<int>((pen_rotation + 180.0f) * 255.0f / 360.0f);
	send_tablet(tx, ty, 0, pres, pen_buttons, flags, ax, ay, az, 0, 0, 0, nullptr);
}

static void pen_position_via_mouse(const AmigaMonitor* mon, float x, float y)
{
	int32_t px = static_cast<int32_t>(x);
	int32_t py = static_cast<int32_t>(y);

	// Match mouse handler coordinate paths:
	// SDL renderer handles HiDPI + logical presentation in one call.
	// OpenGL uses cached per-monitor HiDPI scale factors.
	if (mon->amiga_renderer) {
		float rx, ry;
		if (SDL_RenderCoordinatesFromWindow(mon->amiga_renderer, x, y, &rx, &ry)) {
			px = static_cast<int32_t>(rx);
			py = static_cast<int32_t>(ry);
		}
	} else if (mon->hidpi_needs_scaling) {
		px = static_cast<int32_t>(x * mon->hidpi_scale_x);
		py = static_cast<int32_t>(y * mon->hidpi_scale_y);
	}

	setmousestate(0, 0, px, 1);
	setmousestate(0, 1, py, 1);
}

static void handle_pen_event(const SDL_Event& event)
{
	if (currprefs.input_tablet <= 0)
		return;

	const bool tablet_real = inputdevice_is_tablet() > 0;
	AmigaMonitor* mon = monitor_from_window_id(event.pproximity.windowID);

	switch (event.type) {
	case SDL_EVENT_PEN_PROXIMITY_IN:
#ifdef __ANDROID__
		neutralize_touch_controls();
		android_pen_blocks_touch = true;
#endif
		pen_in_proximity = 1;
		if (tablet_real)
			send_tablet_proximity(1);
		break;

	case SDL_EVENT_PEN_PROXIMITY_OUT:
		pen_in_proximity = 0;
		pen_pressure = 0;
#ifdef __ANDROID__
		android_pen_blocks_touch = false;
		amiberry_android_clear_touch_drain();
#endif
		if (tablet_real)
			send_tablet_proximity(0);
		break;

	case SDL_EVENT_PEN_DOWN:
		pen_eraser = event.ptouch.eraser ? 1 : 0;
		pen_buttons |= 1;
		if (tablet_real) {
			pen_send_current(mon, event.ptouch.x, event.ptouch.y);
		} else {
			pen_position_via_mouse(mon, event.ptouch.x, event.ptouch.y);
#ifdef __ANDROID__
			amiberry_android_set_composed_mouse_button(0,
				android_touch_mouse::ButtonSource::pen,
				android_touch_mouse::MouseButton::left, true);
#else
			setmousebuttonstate(0, 0, 1);
#endif
		}
		break;

	case SDL_EVENT_PEN_UP:
		pen_pressure = 0;
		pen_buttons &= ~1u;
		if (tablet_real) {
			pen_send_current(mon, event.ptouch.x, event.ptouch.y);
		} else {
			pen_position_via_mouse(mon, event.ptouch.x, event.ptouch.y);
#ifdef __ANDROID__
			amiberry_android_set_composed_mouse_button(0,
				android_touch_mouse::ButtonSource::pen,
				android_touch_mouse::MouseButton::left, false);
#else
			setmousebuttonstate(0, 0, 0);
#endif
		}
		break;

	case SDL_EVENT_PEN_MOTION:
		if (tablet_real)
			pen_send_current(mon, event.pmotion.x, event.pmotion.y);
		else
			pen_position_via_mouse(mon, event.pmotion.x, event.pmotion.y);
		break;

	case SDL_EVENT_PEN_AXIS:
		switch (event.paxis.axis) {
		case SDL_PEN_AXIS_PRESSURE:
			pen_pressure = event.paxis.value;
			break;
		case SDL_PEN_AXIS_XTILT:
			pen_xtilt = event.paxis.value;
			break;
		case SDL_PEN_AXIS_YTILT:
			pen_ytilt = event.paxis.value;
			break;
		case SDL_PEN_AXIS_ROTATION:
			pen_rotation = event.paxis.value;
			break;
		default:
			break;
		}
		if (tablet_real)
			pen_send_current(mon, event.paxis.x, event.paxis.y);
		break;

	case SDL_EVENT_PEN_BUTTON_DOWN:
	{
		Uint8 btn = event.pbutton.button;
		if (tablet_real) {
			if (btn >= 1 && btn <= 5)
				pen_buttons |= (1u << (btn - 1));
			pen_send_current(mon, event.pbutton.x, event.pbutton.y);
		} else {
			pen_position_via_mouse(mon, event.pbutton.x, event.pbutton.y);
			if (btn == 1)
				setmousebuttonstate(0, 2, 1);
			else if (btn == 2) {
#ifdef __ANDROID__
				amiberry_android_set_composed_mouse_button(0,
					android_touch_mouse::ButtonSource::pen,
					android_touch_mouse::MouseButton::right, true);
#else
				setmousebuttonstate(0, 1, 1);
#endif
			}
		}
		break;
	}

	case SDL_EVENT_PEN_BUTTON_UP:
	{
		Uint8 btn = event.pbutton.button;
		if (tablet_real) {
			if (btn >= 1 && btn <= 5)
				pen_buttons &= ~(1u << (btn - 1));
			pen_send_current(mon, event.pbutton.x, event.pbutton.y);
		} else {
			pen_position_via_mouse(mon, event.pbutton.x, event.pbutton.y);
			if (btn == 1)
				setmousebuttonstate(0, 2, 0);
			else if (btn == 2) {
#ifdef __ANDROID__
				amiberry_android_set_composed_mouse_button(0,
					android_touch_mouse::ButtonSource::pen,
					android_touch_mouse::MouseButton::right, false);
#else
				setmousebuttonstate(0, 1, 0);
#endif
			}
		}
		break;
	}

	default:
		break;
	}
}
#endif

std::string get_filename_extension(const TCHAR* filename);

static void handle_drop_file_event(const SDL_Event& event)
{
	const char* dropped_file = event.drop.data;
	const auto ext = get_filename_extension(dropped_file);
	// A drop grants a Mac App Store build the file for this run only; the
	// bookmark keeps it usable after a restart (a no-op elsewhere).
	macos_bookmark_store(dropped_file);

	if (strcasecmp(ext.c_str(), ".uae") == 0 || strcasecmp(ext.c_str(), ".rp9") == 0)
	{
		// Load configuration or self-contained RP9 package
		uae_restart(&currprefs, 1, dropped_file);
		gui_running = false;
	}
	else if (strcasecmp(ext.c_str(), ".adf") == 0 || strcasecmp(ext.c_str(), ".adz") == 0 || strcasecmp(ext.c_str(), ".dms") == 0 || strcasecmp(ext.c_str(), ".ipf") == 0 || strcasecmp(ext.c_str(), ".zip") == 0)
	{
		// Insert floppy image
		disk_insert(0, dropped_file);
		set_last_active_config_from_media(dropped_file);
	}
	else if (strcasecmp(ext.c_str(), ".lha") == 0)
	{
		// WHDLoad archive
		whdload_auto_prefs(&currprefs, dropped_file);
		uae_restart(&currprefs, 0, nullptr);
		gui_running = false;
	}
	else if (strcasecmp(ext.c_str(), ".cue") == 0 || strcasecmp(ext.c_str(), ".iso") == 0 || strcasecmp(ext.c_str(), ".chd") == 0)
	{
		// CD image
		cd_auto_prefs(&currprefs, const_cast<char*>(dropped_file));
		uae_restart(&currprefs, 0, nullptr);
		gui_running = false;
	}
}

static AmigaMonitor* monitor_from_window_id(SDL_WindowID window_id)
{
	SDL_Window* win = SDL_GetWindowFromID(window_id);
	if (win) {
		for (int i = 0; i < MAX_AMIGAMONITORS; i++) {
			if (AMonitors[i].active && AMonitors[i].amiga_window == win)
				return &AMonitors[i];
		}
	}
	return &AMonitors[0];
}

static void process_event(const SDL_Event& event)
{
	drain_pending_touch_neutralization();
#ifdef __ANDROID__
	amiberry_android_retire_gui_swipe_filter_contact(event);
#endif
	AmigaMonitor* mon = &AMonitors[0];

	if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) {
		mon = monitor_from_window_id(event.window.windowID);
		if (mon->amiga_window && SDL_GetWindowFromID(event.window.windowID) == mon->amiga_window) {
			handle_window_event(event, mon);
			return;
		}
	}
	else
	{
		// Handle other types of events
		switch (event.type)
		{
		case SDL_EVENT_TERMINATING:
		case SDL_EVENT_QUIT:
			handle_quit_event();
			break;

		// The app lifecycle events (background, foreground) never reach the
		// queue in SDL3: see app_lifecycle_watch(), and Android's event filter.

		case SDL_EVENT_CLIPBOARD_UPDATE:
#ifndef LIBRETRO
			handle_clipboard_update_event(event.clipboard);
#endif
			break;

#ifndef LIBRETRO
		case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
			// Display refresh-mode changed (user switched Hz in OS display
			// settings, or HDMI re-linked at a new mode). Force the hw VSync
			// pacing decision to re-probe without waiting for the window to
			// move or the Amiga target refresh to change.
			amiberry_hw_vsync_pacing_invalidate();
			break;

		case SDL_EVENT_RENDER_TARGETS_RESET:
		case SDL_EVENT_RENDER_DEVICE_RESET:
			for (int i = 0; i < MAX_AMIGAMONITORS; ++i)
				amiberry_mark_rtg_full_render(&AMonitors[i]);
			break;
#endif

		case SDL_EVENT_JOYSTICK_ADDED:
			handle_joy_device_event(event.jdevice.which, false);
			break;

#ifndef LIBRETRO
		case SDL_EVENT_KEYBOARD_ADDED:
			install_fault_signal_handlers();
			break;
#endif

		case SDL_EVENT_JOYSTICK_REMOVED:
			handle_joy_device_event(event.jdevice.which, true);
			break;

		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_BUTTON_UP:
			handle_controller_button_event(event);
			break;

		case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
		case SDL_EVENT_JOYSTICK_BUTTON_UP:
			handle_joy_button_event(event);
			break;

		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			handle_controller_axis_motion_event(event);
			break;

		case SDL_EVENT_JOYSTICK_AXIS_MOTION:
			handle_joy_axis_motion_event(event);
			break;

		case SDL_EVENT_JOYSTICK_HAT_MOTION:
			handle_joy_hat_motion_event(event);
			break;

		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
			handle_key_event(event);
			break;

		case SDL_EVENT_FINGER_CANCELED:
			neutralize_touch_controls();
#ifdef __ANDROID__
			amiberry_android_clear_touch_drain();
#endif
			break;

		case SDL_EVENT_FINGER_DOWN:
		case SDL_EVENT_FINGER_UP:
		{
			mon = monitor_from_window_id(event.tfinger.windowID);
			mouse_monid = mon->monitor_id;
			int ww = 0, wh = 0;
			if (mon->amiga_window)
				SDL_GetWindowSize(mon->amiga_window, &ww, &wh);
#ifdef __ANDROID__
			if (amiberry_android_handle_drained_touch(event))
				break;
			if (amiberry_android_touch_mouse_owns(event)) {
				amiberry_android_route_touch_mouse(event);
				break;
			}
			amiberry_android_touch_mouse_prepare_added_contact(event);
#endif
			bool consumed = false;

			// Let ImGui on-screen keyboard consume the event first when visible.
			// OSK geometry uses ImGui's logical window coordinate space.
			if (imgui_osk_should_render() && mon->amiga_window) {
				float sx = event.tfinger.x * ww;
				float sy = event.tfinger.y * wh;
				int fid = static_cast<int>(event.tfinger.fingerID);
				if (event.type == SDL_EVENT_FINGER_DOWN)
					consumed = imgui_osk_handle_finger_down(sx, sy, fid);
				else
					consumed = imgui_osk_handle_finger_up(sx, sy, fid);
				if (!consumed && imgui_osk_hit_test(sx, sy))
					consumed = true;
			}

			// Then let on-screen joystick try
			if (!consumed && !imgui_osk_should_render() && on_screen_joystick_is_enabled() && ww > 0 && wh > 0) {
				if (event.type == SDL_EVENT_FINGER_DOWN)
					consumed = on_screen_joystick_handle_finger_down(event);
				else
					consumed = on_screen_joystick_handle_finger_up(event);
			}
			// Check if the on-screen keyboard button was tapped
			if (on_screen_joystick_keyboard_tapped()) {
				if (vkbd_allowed(0)) {
					neutralize_touch_controls();
#if defined(AMIBERRY_NATIVE_HOST)
					native_host_toggle_keyboard();
#elif defined(__ANDROID__)
					android_osk_toggle();
#else
					imgui_osk_toggle();
#endif
				}
			}
			if (!consumed) {
#ifdef __ANDROID__
				amiberry_android_route_touch_mouse(event);
#else
				handle_finger_event(event);
#endif
			}
			break;
		}

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
#ifdef __ANDROID__
			if (amiberry_android_touch_mouse_route_eligible()
				&& event.button.which == SDL_TOUCH_MOUSEID)
				break;
#endif
			// Skip touch-synthesized mouse events when the on-screen keyboard or joystick is active,
			// otherwise touches also inject unwanted mouse input into Amiga port 1
			if ((imgui_osk_should_render() || on_screen_joystick_is_enabled()) && event.button.which == SDL_TOUCH_MOUSEID)
				break;
			mon = monitor_from_window_id(event.button.windowID);
			mouse_monid = mon->monitor_id;
			handle_mouse_button_event(event, mon);
			break;

		case SDL_EVENT_FINGER_MOTION:
		{
			mon = monitor_from_window_id(event.tfinger.windowID);
			mouse_monid = mon->monitor_id;
			int ww = 0, wh = 0;
			if (mon->amiga_window)
				SDL_GetWindowSize(mon->amiga_window, &ww, &wh);
#ifdef __ANDROID__
			if (amiberry_android_handle_drained_touch(event))
				break;
			if (amiberry_android_touch_mouse_owns(event)) {
				amiberry_android_route_touch_mouse(event);
				break;
			}
#endif
			bool consumed = false;
			// Let ImGui on-screen keyboard consume motion first (logical window space)
			if (imgui_osk_should_render() && mon->amiga_window) {
				float sx = event.tfinger.x * ww;
				float sy = event.tfinger.y * wh;
				int fid = static_cast<int>(event.tfinger.fingerID);
				consumed = imgui_osk_handle_finger_motion(sx, sy, fid);
				if (!consumed && imgui_osk_hit_test(sx, sy))
					consumed = true;
			}
			if (!consumed && !imgui_osk_should_render() && on_screen_joystick_is_enabled() && ww > 0 && wh > 0)
				consumed = on_screen_joystick_handle_finger_motion(event);
			if (!consumed) {
#ifdef __ANDROID__
				amiberry_android_route_touch_mouse(event);
#else
				handle_finger_motion_event(event, ww, wh);
#endif
			}
			break;
		}

		case SDL_EVENT_MOUSE_MOTION:
#ifdef __ANDROID__
			if (amiberry_android_touch_mouse_route_eligible()
				&& event.motion.which == SDL_TOUCH_MOUSEID)
				break;
#endif
			// Skip touch-synthesized mouse events when touch overlays are active,
			// otherwise overlay touches also inject unwanted mouse input into Amiga port 1
			if ((imgui_osk_should_render() || on_screen_joystick_is_enabled()) && event.motion.which == SDL_TOUCH_MOUSEID)
				break;
			mon = monitor_from_window_id(event.motion.windowID);
			mouse_monid = mon->monitor_id;
			handle_mouse_motion_event(event, mon);
			break;

		case SDL_EVENT_MOUSE_WHEEL:
			handle_mouse_wheel_event(event);
			break;

#ifndef LIBRETRO
		case SDL_EVENT_MOUSE_ADDED:
			handle_sdl_mouse_added(event.mdevice.which);
			break;
		case SDL_EVENT_MOUSE_REMOVED:
#ifdef __ANDROID__
			amiberry_android_handle_removed_mouse_index(
				get_tracked_mouse_index_from_sdl_id(event.mdevice.which));
#endif
			handle_sdl_mouse_removed(event.mdevice.which);
			break;
#endif

		case SDL_EVENT_DROP_FILE:
			handle_drop_file_event(event);
			break;

#ifndef LIBRETRO
		case SDL_EVENT_PEN_PROXIMITY_IN:
		case SDL_EVENT_PEN_PROXIMITY_OUT:
		case SDL_EVENT_PEN_DOWN:
		case SDL_EVENT_PEN_UP:
		case SDL_EVENT_PEN_BUTTON_DOWN:
		case SDL_EVENT_PEN_BUTTON_UP:
		case SDL_EVENT_PEN_MOTION:
		case SDL_EVENT_PEN_AXIS:
			handle_pen_event(event);
			break;
#endif

		default:
			break;
		}
	}
}

void update_clipboard()
{
	osdep_platform_update_clipboard();
}

int handle_msgpump(bool vblank)
{
	if (!osdep_platform_use_event_pump())
		return 0;
	/* SDL/Cocoa event pumping must only ever run on the main thread.
	 * Several worker threads can reach here while the main thread is blocked
	 * waiting on them, e.g.:
	 *   - the qemu-uae PPC CPU thread, via a CIA register read
	 *     (uae_ppc_io_mem_read -> ReadCIAA -> handle_joystick_buttons);
	 *   - a bsdsocket/uaeserial extended-trap thread, which advances the
	 *     cycle-exact chipset clock from trap_Call68k -> fill_prefetch and so
	 *     reaches the hsync handler (inputdevice_hsync -> handle_msgpump).
	 * On macOS, calling the Cocoa event loop off the main thread aborts the
	 * process ("nextEventMatchingMask should only be called from the Main
	 * Thread!"). The host event loop is pumped by the main emulation thread
	 * every frame, so skipping it on any other thread is safe. */
	if (!is_mainthread())
		return 0;
	if (vblank) {
		// inputdevice_read_msg() calls this repeatedly in one vblank until the
		// event queue is drained; advance the latch clock once per frame so a
		// release deferred by the first call is not delivered by the next one.
		static uae_u32 osj_latch_vsync = ~0u;
		if (vsync_counter != osj_latch_vsync) {
			osj_latch_vsync = vsync_counter;
			on_screen_joystick_advance_frame();
		}
#ifdef __ANDROID__
		android_remote_joystick_pump();
#endif
	}
#if defined(AMIBERRY_MACOS) && !defined(LIBRETRO)
	flush_macos_synthetic_mouse_releases();
#endif
	drain_pending_touch_neutralization();
#ifdef __ANDROID__
	amiberry_android_check_touch_overlay_transitions();
	amiberry_android_touch_mouse_begin_pump();
#endif
	lctrl_pressed = rctrl_pressed = lalt_pressed = ralt_pressed = lshift_pressed = rshift_pressed = lgui_pressed = rgui_pressed = false;
	auto got_event = 0;
	SDL_Event event;

	while (SDL_PollEvent(&event))
	{
		got_event = 1;
		process_event(event);
	}
	imgui_osk_update();
	drain_pending_touch_neutralization();
#ifdef __ANDROID__
	amiberry_android_touch_mouse_tick();
#endif
	if (currprefs.clipboard_sharing)
		update_clipboard();
	return got_event;
}

bool handle_events()
{
	gdb_server_poll();
	const AmigaMonitor* mon = &AMonitors[0];
	static auto was_paused = 0;

#if defined(AMIBERRY_MACOS) && !defined(LIBRETRO)
	if (is_mainthread())
		flush_macos_synthetic_mouse_releases();
#endif

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (deferred_app_pause_event) {
		const auto event = deferred_app_pause_event;
		deferred_app_pause_event = 0;
		apply_app_lifecycle_event(event);
	}
#endif

#ifdef USE_IPC_SOCKET
	Amiberry::IPC::IPCHandle();
#endif
	// Runtime actions posted from other threads (native front ends, IPC)
	// run here, in order, between frames; this also refreshes the status
	// snapshot. Runs in every handle_events() pass, including while paused.
	amiberry_actions_run_pending();
#ifdef AMIBERRY_NATIVE_HOST
	native_host_service_autosave();
#endif
#if defined(__ANDROID__) && !defined(LIBRETRO)
	android_overlay_service();
#endif

	if (pause_emulation)
	{
		if (was_paused == 0)
		{
			setpaused(pause_emulation);
			was_paused = pause_emulation;
			gui_fps(0, gui_data.lines, gui_data.lace, 0, 0);
			gui_led(LED_SND, 0, -1);
			// we got just paused, report it to caller.
			return true;
		}
		lctrl_pressed = rctrl_pressed = lalt_pressed = ralt_pressed = lshift_pressed = rshift_pressed = lgui_pressed = rgui_pressed = false;
		if (osdep_platform_use_event_pump()) {
			SDL_Event event;
			while (SDL_PollEvent(&event))
			{
				process_event(event);
			}
			imgui_osk_update();
		}

		// Keyboard, mouse and joystick read events are handled in process_event in Amiberry
		//inputdevicefunc_keyboard.read();
		//inputdevicefunc_mouse.read();
		//inputdevicefunc_joystick.read();
		inputdevice_handle_inputcode();
	}
	if (was_paused && (!pause_emulation || quit_program))
	{
		updatedisplayarea(mon->monitor_id);
		pause_emulation = was_paused;
		resumepaused(was_paused);
		sound_closed = 0;
		was_paused = 0;
	}
#if defined(_WIN32) && !defined(LIBRETRO)
	if (is_mainthread() && windows_clock_sync_pending) {
		windows_clock_sync_pending = false;
		if (!quit_program)
			setsystime();
	}
#endif
	// Insert a 10ms delay to prevent 100% CPU usage
	if (pause_emulation && osdep_platform_should_delay_on_pause())
		SDL_Delay(10);
	return pause_emulation != 0;
}

void logging_init()
{
	if (amiberry_options.write_logfile)
	{
		static int first = 0;
		// A later amiberry_main() run (libretro reload) arrives here after
		// logging_cleanup() closed the file, so only skip reopening while it is open.
		if (first > 1 && debugfile)
		{
			write_log("***** RESTART *****\n");
			write_log_end_startup_capture();
			return;
		}
		if (first == 1)
		{
			if (debugfile)
				fclose(debugfile);
			debugfile = nullptr;
		}

		if (!debugfile)
			debugfile = fopen(logfile_path.c_str(), "wt");

		logging_started = 1;
		first++;
		write_log("%s Logfile\n\n", VersionStr);
		write_log("%s\n", get_sdl_version_string().c_str());
		write_log_end_startup_capture();
		regstatus();
	}
	else
	{
		write_log_end_startup_capture();
	}
}

void logging_cleanup()
{
	if (debugfile)
		fclose(debugfile);
	debugfile = nullptr;
}

static void reopen_active_logfile_if_needed()
{
	if (!amiberry_options.write_logfile || logfile_path.empty())
		return;

	if (debugfile)
		fclose(debugfile);
	debugfile = fopen(logfile_path.c_str(), "at");
	if (debugfile)
	{
		logging_started = 1;
		write_log("***** LOGFILE PATH UPDATED *****\n");
	}
}

uae_u8* save_log(int bootlog, size_t* len)
{
	uae_u8* dst = nullptr;

	if (!logging_started)
		return nullptr;
	FILE* f = fopen(logfile_path.c_str(), _T("rb"));
	if (!f)
		return nullptr;
	fseek(f, 0, SEEK_END);
	size_t size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (*len > 0 && size > *len)
		size = *len;
	if (size > 0) {
		dst = xcalloc(uae_u8, size + 1);
		if (dst)
			fread(dst, 1, size, f);
		fclose(f);
		*len = size + 1;
	}
	return dst;
}

void strip_slashes(TCHAR* p)
{
	// Remove trailing path separators, but keep a bare root "/".
	size_t len = _tcslen(p);
	while (len > 1 && (p[len - 1] == '/' || p[len - 1] == '\\')) {
		p[--len] = 0;
	}
}

void stripslashes(TCHAR* p)
{
	strip_slashes(p);
}

void fix_trailing(TCHAR* p)
{
	if (_tcslen(p) == 0)
		return;
	if (p[_tcslen(p) - 1] == '/' || p[_tcslen(p) - 1] == '\\')
		return;
#ifdef _WIN32
	_tcscat(p, "\\");
#else
	_tcscat(p, "/");
#endif
}

std::string fix_trailing(std::string& input)
{
	if (!input.empty() && input.back() != '/' && input.back() != '\\')
	{
#ifdef _WIN32
		return input + "\\";
#else
		return input + "/";
#endif
	}
	return input;
}

static std::string normalize_path_string(const std::string& input)
{
	if (input.empty())
		return {};

	const auto normalized = std::filesystem::path(input).lexically_normal().string();
	return normalized.empty() ? input : normalized;
}

static std::string join_path(const std::string& base, const std::string& leaf)
{
	if (base.empty())
		return {};

	return (std::filesystem::path(base) / leaf).string();
}

static void ensure_directory_exists(const std::string& directory_path)
{
	if (directory_path.empty())
		return;

	std::error_code ec;
	std::filesystem::create_directories(host_path(directory_path), ec);
}

static void ensure_parent_directory_exists(const std::string& file_path)
{
	if (file_path.empty())
		return;

	const auto parent_path = std::filesystem::path(file_path).parent_path();
	if (parent_path.empty())
		return;

	ensure_directory_exists(parent_path.string());
}

struct base_content_path_set
{
	std::string config_path;
	std::string controllers_path;
	std::string whdboot_path;
	std::string whdload_arch_path;
	std::string floppy_path;
	std::string harddrive_path;
	std::string cdrom_path;
	std::string logfile_path;
	std::string rom_path;
	std::string rp9_path;
	std::string saveimage_dir;
	std::string savestate_dir;
	std::string ripper_path;
	std::string input_dir;
	std::string screenshot_dir;
	std::string nvram_dir;
	std::string video_dir;
	std::string themes_path;
	std::string shaders_path;
	std::string bezels_path;
};

struct visual_asset_path_set
{
	std::string themes_path;
	std::string shaders_path;
	std::string bezels_path;
};

static const char* get_visual_assets_directory_name()
{
	return "Visuals";
}

static const char* get_configurations_directory_name()
{
	return "Configurations";
}

static const char* get_controllers_directory_name()
{
	return "Controllers";
}

static const char* get_whdboot_directory_name()
{
	return "WHDBoot";
}

static const char* get_whdload_archives_directory_name()
{
	return "LHA";
}

static const char* get_floppies_directory_name()
{
	return "Floppies";
}

static const char* get_harddrives_directory_name()
{
	return "HardDrives";
}

static const char* get_cdroms_directory_name()
{
	return "CDROMs";
}

static const char* get_roms_directory_name()
{
	return "ROMs";
}

static const char* get_rp9_directory_name()
{
	return "RP9";
}

static const char* get_savestates_directory_name()
{
	return "SaveStates";
}

static const char* get_ripper_directory_name()
{
	return "Ripper";
}

static const char* get_inputrecordings_directory_name()
{
	return "InputRecordings";
}

static const char* get_screenshots_directory_name()
{
	return "Screenshots";
}

// The NVRAM directory's name in the content base (the default nvram_dir),
// also the base-relative spelling of NVRAM files the settings schema exports.
const char* get_nvram_directory_name()
{
	return "NVRAM";
}

static const char* get_videos_directory_name()
{
	return "Videos";
}

static const char* get_logfile_name()
{
	return "Amiberry.log";
}

static const char* get_themes_directory_name()
{
	return "Themes";
}

static const char* get_shaders_directory_name()
{
	return "Shaders";
}

static const char* get_bezels_directory_name()
{
	return "Bezels";
}

static visual_asset_path_set get_visual_asset_paths_from_content_root(const std::string& content_root)
{
	visual_asset_path_set paths;
	const auto normalized_root = normalize_path_string(content_root);
	if (normalized_root.empty())
		return paths;

	const auto visuals_root = join_path(normalized_root, get_visual_assets_directory_name());
	paths.themes_path = join_path(visuals_root, get_themes_directory_name());
	paths.shaders_path = join_path(visuals_root, get_shaders_directory_name());
	paths.bezels_path = join_path(visuals_root, get_bezels_directory_name());
	return paths;
}

static visual_asset_path_set get_legacy_visual_asset_paths_from_root(const std::string& legacy_root)
{
	visual_asset_path_set paths;
	const auto normalized_root = normalize_path_string(legacy_root);
	if (normalized_root.empty())
		return paths;

	paths.themes_path = join_path(normalized_root, get_themes_directory_name());
	paths.shaders_path = join_path(normalized_root, get_shaders_directory_name());
	paths.bezels_path = join_path(normalized_root, get_bezels_directory_name());
	return paths;
}

static void apply_visual_asset_paths(base_content_path_set& paths, const visual_asset_path_set& visual_paths)
{
	paths.themes_path = visual_paths.themes_path;
	paths.shaders_path = visual_paths.shaders_path;
	paths.bezels_path = visual_paths.bezels_path;
}

struct managed_path_option_descriptor
{
	const char* name;
	std::string base_content_path_set::*member;
};

static constexpr managed_path_option_descriptor base_content_managed_path_options[] = {
	{"config_path", &base_content_path_set::config_path},
	{"controllers_path", &base_content_path_set::controllers_path},
	{"whdboot_path", &base_content_path_set::whdboot_path},
	{"whdload_arch_path", &base_content_path_set::whdload_arch_path},
	{"floppy_path", &base_content_path_set::floppy_path},
	{"harddrive_path", &base_content_path_set::harddrive_path},
	{"cdrom_path", &base_content_path_set::cdrom_path},
	{"logfile_path", &base_content_path_set::logfile_path},
	{"rom_path", &base_content_path_set::rom_path},
	{"rp9_path", &base_content_path_set::rp9_path},
	{"saveimage_dir", &base_content_path_set::saveimage_dir},
	{"savestate_dir", &base_content_path_set::savestate_dir},
	{"ripper_path", &base_content_path_set::ripper_path},
	{"inputrecordings_dir", &base_content_path_set::input_dir},
	{"screenshot_dir", &base_content_path_set::screenshot_dir},
	{"nvram_dir", &base_content_path_set::nvram_dir},
	{"video_dir", &base_content_path_set::video_dir},
	{"themes_path", &base_content_path_set::themes_path},
	{"shaders_path", &base_content_path_set::shaders_path},
	{"bezels_path", &base_content_path_set::bezels_path},
};

static base_content_path_set default_base_content_paths;

static base_content_path_set get_base_content_path_set(const std::string& base_path)
{
	base_content_path_set paths;
	if (base_path.empty())
		return paths;

	const auto normalized_base = normalize_path_string(base_path);
	if (normalized_base.empty())
		return paths;

	paths.config_path = join_path(normalized_base, get_configurations_directory_name());
	paths.controllers_path = join_path(normalized_base, get_controllers_directory_name());
	paths.whdboot_path = join_path(normalized_base, get_whdboot_directory_name());
	paths.whdload_arch_path = join_path(normalized_base, get_whdload_archives_directory_name());
	paths.floppy_path = join_path(normalized_base, get_floppies_directory_name());
	paths.harddrive_path = join_path(normalized_base, get_harddrives_directory_name());
	paths.cdrom_path = join_path(normalized_base, get_cdroms_directory_name());
	paths.logfile_path = join_path(normalized_base, get_logfile_name());
	paths.rom_path = join_path(normalized_base, get_roms_directory_name());
	paths.rp9_path = join_path(normalized_base, get_rp9_directory_name());
	paths.saveimage_dir = normalized_base;
	paths.savestate_dir = join_path(normalized_base, get_savestates_directory_name());
	paths.ripper_path = join_path(normalized_base, get_ripper_directory_name());
	paths.input_dir = join_path(normalized_base, get_inputrecordings_directory_name());
	paths.screenshot_dir = join_path(normalized_base, get_screenshots_directory_name());
	paths.nvram_dir = join_path(normalized_base, get_nvram_directory_name());
	paths.video_dir = join_path(normalized_base, get_videos_directory_name());
	apply_visual_asset_paths(paths, get_visual_asset_paths_from_content_root(normalized_base));
	return paths;
}

static base_content_path_set get_legacy_base_content_path_set(const std::string& base_path)
{
	auto paths = get_base_content_path_set(base_path);
	if (base_path.empty())
		return paths;

	apply_visual_asset_paths(paths, get_legacy_visual_asset_paths_from_root(paths.config_path));
	return paths;
}

static visual_asset_path_set get_current_visual_asset_path_set()
{
	visual_asset_path_set paths;
	paths.themes_path = themes_path;
	paths.shaders_path = shaders_path;
	paths.bezels_path = bezels_path;
	return paths;
}

static visual_asset_path_set get_visual_asset_path_set(const base_content_path_set& paths)
{
	visual_asset_path_set visual_paths;
	visual_paths.themes_path = paths.themes_path;
	visual_paths.shaders_path = paths.shaders_path;
	visual_paths.bezels_path = paths.bezels_path;
	return visual_paths;
}

static void apply_current_visual_asset_paths(const visual_asset_path_set& paths)
{
	themes_path = paths.themes_path;
	shaders_path = paths.shaders_path;
	bezels_path = paths.bezels_path;
}

std::string get_config_directory(bool portable_mode);
static std::string get_xdg_config_home();

static const managed_path_option_descriptor* const themes_path_descriptor = &base_content_managed_path_options[17];
static const managed_path_option_descriptor* const shaders_path_descriptor = &base_content_managed_path_options[18];
static const managed_path_option_descriptor* const bezels_path_descriptor = &base_content_managed_path_options[19];

static std::string get_current_visual_assets_root_path()
{
	if (!themes_path.empty())
	{
		const auto visuals_root = normalize_path_string(std::filesystem::path(themes_path).parent_path().string());
		if (!visuals_root.empty())
			return visuals_root;
	}

	if (!home_dir.empty())
		return join_path(home_dir, get_visual_assets_directory_name());

	return {};
}

static bool is_visual_managed_path_option(const managed_path_option_descriptor* descriptor)
{
	return descriptor == themes_path_descriptor
		|| descriptor == shaders_path_descriptor
		|| descriptor == bezels_path_descriptor;
}

static std::string get_visual_asset_path_for_descriptor(const visual_asset_path_set& paths,
	const managed_path_option_descriptor* descriptor)
{
	if (descriptor == themes_path_descriptor)
		return paths.themes_path;
	if (descriptor == shaders_path_descriptor)
		return paths.shaders_path;
	if (descriptor == bezels_path_descriptor)
		return paths.bezels_path;
	return {};
}

static visual_asset_path_set get_legacy_default_visual_asset_paths(const bool portable_mode)
{
#if defined(__MACH__) || defined(_WIN32) || defined(__ANDROID__)
	return get_legacy_visual_asset_paths_from_root(get_config_directory(portable_mode));
#else
	if (portable_mode)
		return get_legacy_visual_asset_paths_from_root(get_config_directory(true));
	return get_legacy_visual_asset_paths_from_root(get_xdg_config_home() + "/amiberry");
#endif
}

static base_content_path_set get_current_base_content_path_set()
{
	base_content_path_set paths;
	paths.config_path = config_path;
	paths.controllers_path = controllers_path;
	paths.whdboot_path = whdboot_path;
	paths.whdload_arch_path = whdload_arch_path;
	paths.floppy_path = floppy_path;
	paths.harddrive_path = harddrive_path;
	paths.cdrom_path = cdrom_path;
	paths.logfile_path = logfile_path;
	paths.rom_path = rom_path;
	paths.rp9_path = rp9_path;
	paths.saveimage_dir = saveimage_dir;
	paths.savestate_dir = savestate_dir;
	paths.ripper_path = ripper_path;
	paths.input_dir = input_dir;
	paths.screenshot_dir = screenshot_dir;
	paths.nvram_dir = nvram_dir;
	paths.video_dir = video_dir;
	paths.themes_path = themes_path;
	paths.shaders_path = shaders_path;
	paths.bezels_path = bezels_path;
	return paths;
}

static std::string normalize_path_for_compare(const std::string& input)
{
	if (input.empty())
		return {};

	auto normalized = std::filesystem::path(input).lexically_normal().generic_string();
	if (normalized.empty())
		normalized = input;

	while (normalized.size() > 1 && normalized.back() == '/')
	{
#ifdef _WIN32
		if (normalized.size() == 3
			&& std::isalpha(static_cast<unsigned char>(normalized[0]))
			&& normalized[1] == ':'
			&& normalized[2] == '/')
		{
			break;
		}
#endif
		normalized.pop_back();
	}

	return normalized;
}

static bool path_strings_match(const std::string& lhs, const std::string& rhs)
{
	return normalize_path_for_compare(lhs) == normalize_path_for_compare(rhs);
}

static const char* get_configured_install_datadir();
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
static std::string get_relocated_installed_data_root();
#endif

// Earlier versions persisted the derived floppy-sound location. A saved value
// is a stale default only where Amiberry itself computed it: a known
// installation root or an AppImage runtime directory. Any other directory is a
// user choice, even when it is temporarily unavailable.
static bool is_computed_floppy_sounds_dir(const std::string& path)
{
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	if (path.empty())
		return false;

	const auto normalized = normalize_path_for_compare(path);
	const auto is_floppy_sounds_of = [&](const std::string& root)
	{
		return !root.empty()
			&& path_strings_match(normalized, join_path(join_path(root, "data"), "floppy_sounds"));
	};
	if (is_floppy_sounds_of(AMIBERRY_DATADIR)
		|| is_floppy_sounds_of(get_relocated_installed_data_root())
		|| is_floppy_sounds_of("/usr/share/amiberry")
		|| is_floppy_sounds_of("/usr/local/share/amiberry"))
		return true;

	// The AppImage runtime mounts or extracts the image to a fresh
	// <tmp>/.mount_*/usr/<datadir>/amiberry directory on every launch.
	const std::filesystem::path normalized_path(normalized);
	const auto appdir_suffix = (std::filesystem::path("usr") / get_configured_install_datadir()
		/ "amiberry" / "data" / "floppy_sounds").lexically_normal();
	const std::vector<std::filesystem::path> path_components(normalized_path.begin(), normalized_path.end());
	const std::vector<std::filesystem::path> suffix_components(appdir_suffix.begin(), appdir_suffix.end());
	if (suffix_components.size() >= path_components.size()
		|| !std::equal(suffix_components.rbegin(), suffix_components.rend(), path_components.rbegin()))
		return false;
	const auto appdir_name = path_components[path_components.size() - suffix_components.size() - 1].string();
	return appdir_name.rfind(".mount_", 0) == 0 || appdir_name.rfind("appimage_extracted_", 0) == 0;
#else
	(void)path;
	return false;
#endif
}

static std::string lowercase_path_for_compare(const std::string& path)
{
	auto normalized = normalize_path_for_compare(path);
	std::transform(normalized.begin(), normalized.end(), normalized.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return normalized;
}

static bool path_strings_match_case_insensitive(const std::string& lhs, const std::string& rhs)
{
	return lowercase_path_for_compare(lhs) == lowercase_path_for_compare(rhs);
}

static base_content_path_set get_base_content_override_baseline()
{
	if (!base_content_path.empty())
		return get_base_content_path_set(base_content_path);
	return default_base_content_paths;
}

static base_content_path_set merge_base_content_path_overrides(const base_content_path_set& target_paths,
	const base_content_path_set& previous_paths,
	const base_content_path_set& baseline_paths)
{
	auto merged_paths = target_paths;
	for (const auto& descriptor : base_content_managed_path_options)
	{
		const auto& previous_value = previous_paths.*(descriptor.member);
		const auto& baseline_value = baseline_paths.*(descriptor.member);
		if (!path_strings_match(previous_value, baseline_value))
			merged_paths.*(descriptor.member) = previous_value;
	}
	return merged_paths;
}

static std::string try_extract_base_content_root(const std::string& value, const std::string& suffix)
{
	const auto normalized_value = normalize_path_for_compare(value);
	if (normalized_value.empty())
		return {};

	const auto normalized_suffix = normalize_path_for_compare(suffix);
	if (normalized_suffix.empty())
		return normalize_path_string(normalized_value);

	const auto value_for_compare = lowercase_path_for_compare(normalized_value);
	const auto suffix_with_separator = "/" + lowercase_path_for_compare(normalized_suffix);
	if (value_for_compare.size() <= suffix_with_separator.size())
		return {};
	if (value_for_compare.compare(value_for_compare.size() - suffix_with_separator.size(),
		suffix_with_separator.size(), suffix_with_separator) != 0)
		return {};

	return normalize_path_string(normalized_value.substr(0,
		normalized_value.size() - suffix_with_separator.size()));
}

static std::string get_base_content_path_suffix(const std::string& placeholder_path, const std::string& placeholder_base)
{
	const auto normalized_path = normalize_path_for_compare(placeholder_path);
	if (normalized_path.empty())
		return {};

	const auto normalized_base = normalize_path_for_compare(placeholder_base);
	if (normalized_base.empty())
		return normalized_path;

	const auto path_for_compare = lowercase_path_for_compare(normalized_path);
	const auto base_for_compare = lowercase_path_for_compare(normalized_base);
	if (path_for_compare == base_for_compare)
		return {};

	const auto base_with_separator = base_for_compare + "/";
	if (path_for_compare.rfind(base_with_separator, 0) == 0)
		return normalize_path_string(normalized_path.substr(normalized_base.size() + 1));

	return normalized_path;
}

static const managed_path_option_descriptor* find_base_content_managed_path_option(const TCHAR* option)
{
	for (const auto& descriptor : base_content_managed_path_options)
	{
		if (!_tcscmp(option, descriptor.name))
			return &descriptor;
	}
	return nullptr;
}

struct managed_path_option_line
{
	const managed_path_option_descriptor* descriptor{};
	std::string value;
};

static std::string infer_serialized_base_content_path(const std::vector<managed_path_option_line>& managed_path_lines)
{
	if (managed_path_lines.empty())
		return {};

	constexpr auto placeholder_base = "__amiberry_base__";
	const auto suffix_paths = get_base_content_path_set(placeholder_base);
	std::map<std::string, int> candidate_counts;

	for (const auto& line : managed_path_lines)
	{
		if (line.descriptor == nullptr)
			continue;

		const auto suffix = get_base_content_path_suffix(suffix_paths.*(line.descriptor->member), placeholder_base);
		const auto candidate_root = try_extract_base_content_root(line.value, suffix);
		if (!candidate_root.empty())
			++candidate_counts[candidate_root];
	}

	std::string best_candidate;
	int best_count = 0;
	for (const auto& [candidate, count] : candidate_counts)
	{
		if (count > best_count)
		{
			best_candidate = candidate;
			best_count = count;
		}
	}

	return best_count >= 3 ? best_candidate : std::string{};
}

static bool managed_path_line_matches_visual_paths(const managed_path_option_line& line,
	const visual_asset_path_set& visual_paths)
{
	if (!is_visual_managed_path_option(line.descriptor))
		return false;

	return path_strings_match(line.value,
		get_visual_asset_path_for_descriptor(visual_paths, line.descriptor));
}

static bool any_managed_path_line_matches_visual_paths(const std::vector<managed_path_option_line>& managed_path_lines,
	const visual_asset_path_set& visual_paths)
{
	for (const auto& line : managed_path_lines)
	{
		if (managed_path_line_matches_visual_paths(line, visual_paths))
			return true;
	}
	return false;
}

static std::string infer_content_root_from_configuration_path(const std::string& configuration_path)
{
	constexpr auto placeholder_base = "__amiberry_base__";
	const auto placeholder_paths = get_base_content_path_set(placeholder_base);
	const auto suffix = get_base_content_path_suffix(placeholder_paths.config_path, placeholder_base);
	return try_extract_base_content_root(configuration_path, suffix);
}

static std::vector<std::string> get_base_content_directories(const base_content_path_set& paths)
{
	std::vector<std::string> directories;
	const std::string candidates[] = {
		paths.saveimage_dir,
		paths.config_path,
		paths.controllers_path,
		paths.whdboot_path,
		paths.whdload_arch_path,
		paths.floppy_path,
		paths.harddrive_path,
		paths.cdrom_path,
		paths.rom_path,
		paths.rp9_path,
		paths.savestate_dir,
		paths.ripper_path,
		paths.input_dir,
		paths.screenshot_dir,
		paths.nvram_dir,
		paths.video_dir,
		paths.themes_path,
		paths.shaders_path,
		paths.bezels_path,
	};

	for (const auto& candidate : candidates)
	{
		if (candidate.empty())
			continue;

		bool already_added = false;
		for (const auto& existing : directories)
		{
			if (path_strings_match(existing, candidate))
			{
				already_added = true;
				break;
			}
		}
		if (!already_added)
			directories.emplace_back(candidate);
	}
	return directories;
}

static base_content_path_set preview_base_content_path_set(const std::string& base_path)
{
	const auto previous_paths = get_current_base_content_path_set();
	const auto previous_baseline_paths = get_base_content_override_baseline();

	if (base_path.empty())
		return merge_base_content_path_overrides(default_base_content_paths,
			previous_paths, previous_baseline_paths);

	const auto normalized_base = normalize_path_string(base_path);
	if (normalized_base.empty())
		return previous_paths;

	return merge_base_content_path_overrides(get_base_content_path_set(normalized_base),
		previous_paths, previous_baseline_paths);
}

static void create_base_content_root_directory(const std::string& base_path)
{
	const auto normalized_base = normalize_path_string(base_path);
	if (normalized_base.empty())
		return;

	std::error_code ec;
	std::filesystem::create_directories(normalized_base, ec);
}

static void apply_base_content_path_set(const base_content_path_set& paths)
{
	config_path = paths.config_path;
	controllers_path = paths.controllers_path;
	whdboot_path = paths.whdboot_path;
	whdload_arch_path = paths.whdload_arch_path;
	floppy_path = paths.floppy_path;
	harddrive_path = paths.harddrive_path;
	cdrom_path = paths.cdrom_path;
	logfile_path = paths.logfile_path;
	rom_path = paths.rom_path;
	rp9_path = paths.rp9_path;
	saveimage_dir = paths.saveimage_dir;
	savestate_dir = paths.savestate_dir;
	ripper_path = paths.ripper_path;
	input_dir = paths.input_dir;
	screenshot_dir = paths.screenshot_dir;
	nvram_dir = paths.nvram_dir;
	video_dir = paths.video_dir;
	themes_path = paths.themes_path;
	shaders_path = paths.shaders_path;
	bezels_path = paths.bezels_path;
}

static void apply_base_content_path_defaults(const std::string& base_path)
{
	if (base_path.empty())
		return;

	const auto normalized_base = normalize_path_string(base_path);
	if (normalized_base.empty())
		return;

	base_content_path = normalized_base;
	current_dir = home_dir = normalized_base;
	apply_base_content_path_set(get_base_content_path_set(normalized_base));
}

static void apply_base_content_path_preserving_overrides(const std::string& base_path)
{
	if (base_path.empty())
		return;

	const auto normalized_base = normalize_path_string(base_path);
	if (normalized_base.empty())
		return;

	const auto previous_paths = get_current_base_content_path_set();
	const auto previous_baseline_paths = get_base_content_override_baseline();

	apply_base_content_path_defaults(normalized_base);
	const auto updated_paths = get_current_base_content_path_set();
	apply_base_content_path_set(merge_base_content_path_overrides(updated_paths,
		previous_paths, previous_baseline_paths));
}

static void clear_base_content_path_preserving_overrides()
{
	if (base_content_path.empty())
		return;

	const auto previous_paths = get_current_base_content_path_set();
	const auto previous_baseline_paths = get_base_content_override_baseline();

	const auto previous_retroarch_file = retroarch_file;
	const auto previous_floppy_sounds_dir = floppy_sounds_dir;
	const auto previous_floppy_sounds_dir_is_default = floppy_sounds_dir_is_default;
	const auto previous_plugins_dir = plugins_dir;

	base_content_path.clear();
	init_amiberry_dirs(g_portable_mode);

	retroarch_file = previous_retroarch_file;
	floppy_sounds_dir = previous_floppy_sounds_dir;
	floppy_sounds_dir_is_default = previous_floppy_sounds_dir_is_default;
	plugins_dir = previous_plugins_dir;
	apply_base_content_path_set(merge_base_content_path_overrides(get_current_base_content_path_set(),
		previous_paths, previous_baseline_paths));
}

static std::string get_portable_root_directory();

static bool is_path_separator(const TCHAR c)
{
	return c == '/' || c == '\\';
}

// "./", ".\", "../" and "..\" prefixes mark paths relative to the relative path base.
static bool is_base_relative_path(const TCHAR* path)
{
	if (path[0] != '.')
		return false;
	const int dots = path[1] == '.' ? 2 : 1;
	return is_path_separator(path[dots]);
}

static bool get_absolute_path(const TCHAR* path, TCHAR* out)
{
#ifdef _WIN32
	return _fullpath(out, path, MAX_DPATH) != nullptr;
#else
	// "/dev/fd/N" names an inherited descriptor, not the file behind it, and is already
	// absolute. macOS realpath() turns it into "/dev/fd/<file name>", which does not exist.
	if (!_tcsncmp(path, _T("/dev/fd/"), 8) && _tcslen(path) < MAX_DPATH) {
		_tcscpy(out, path);
		return true;
	}
	return realpath(path, out) != nullptr;
#endif
}

static bool host_path_exists(const std::string& path)
{
	std::error_code ec;
	return std::filesystem::exists(path, ec);
}

// While command-line arguments are parsed, "./" paths mean what the user typed: relative
// to the working directory. Configuration files switch this off while they load.
static bool cmdline_path_mode = false;

bool target_set_cmdline_path_mode(const bool enable)
{
	const bool previous = cmdline_path_mode;
	cmdline_path_mode = enable;
	return previous;
}

// Existing paths become absolute now, so later loads cannot re-resolve them against the
// relative path base. Missing paths keep the pre-relative-paths handling of their option.
static bool resolve_path_from_working_directory(TCHAR* path, const int size)
{
	TCHAR absolute[MAX_DPATH];
	if (!host_path_exists(path) || !get_absolute_path(path, absolute)
		|| _tcslen(absolute) >= static_cast<size_t>(size))
		return false;
	_tcscpy(path, absolute);
	return true;
}

// Portable installs anchor relative paths to the executable directory, so they survive
// drive letter and mount point changes. Other installs anchor them to the content home.
std::string get_relative_path_base()
{
	if (g_portable_mode)
	{
		static const std::string portable_root = get_portable_root_directory();
		if (!portable_root.empty())
			return portable_root;
	}
	return home_dir;
}

#ifdef _WIN32
static constexpr char native_path_separator = '\\';
#else
static constexpr char native_path_separator = '/';
#endif

static std::string strip_trailing_separators(std::string path)
{
	while (!path.empty() && is_path_separator(path.back()))
		path.pop_back();
	return path;
}

// The relative path base without trailing separators, as configured and in canonical form.
// The spellings differ when the base is reached through a symlink.
struct relative_path_base_spellings
{
	bool available = false;
	std::string configured;
	std::string canonical;
};

static relative_path_base_spellings get_relative_path_base_spellings()
{
	relative_path_base_spellings base;
	const auto configured = get_relative_path_base();
	if (configured.empty())
		return base;
	base.available = true;
	base.configured = strip_trailing_separators(configured);
	TCHAR absolute[MAX_DPATH];
	base.canonical = strip_trailing_separators(
		get_absolute_path(configured.c_str(), absolute) ? std::string(absolute) : configured);
	return base;
}

// Roots keep their separator: "E:" alone names the drive's current directory, not its root.
static std::string get_base_directory_path(const std::string& stripped_base)
{
	if (stripped_base.empty() || (stripped_base.size() == 2 && stripped_base[1] == ':'))
		return stripped_base + native_path_separator;
	return stripped_base;
}

static bool path_chars_match(const TCHAR a, const TCHAR b)
{
	if (is_path_separator(a) && is_path_separator(b))
		return true;
#if defined(_WIN32) || defined(__APPLE__)
	return _totlower(a) == _totlower(b);
#else
	return a == b;
#endif
}

#ifdef AMIBERRY_IOS
// The iOS app's container moves (reinstall, update, restore). A path stored
// absolute in an earlier container of the app (before paths were stored
// relative) is re-rooted at the current one: the part after
// .../Containers/Data/Application/<id> is kept.
static bool rebase_ios_container_path(TCHAR* path, const int size)
{
	static const std::string marker = "/Containers/Data/Application/";
	const char* home = getenv("HOME");
	if (!home || !home[0])
		return false;
	const std::string current = strip_trailing_separators(home);
	const std::string text = path;
	const auto at = text.find(marker);
	if (at == std::string::npos || current.find(marker) == std::string::npos)
		return false;
	const auto id_end = text.find('/', at + marker.size());
	if (id_end == std::string::npos)
		return false;
	const std::string rebased = current + text.substr(id_end);
	if (rebased == text || text.compare(0, current.size(), current) == 0
		|| rebased.size() >= static_cast<size_t>(size))
		return false;
	_tcscpy(path, rebased.c_str());
	return true;
}
#endif

bool target_resolve_relative_path(TCHAR* path, const int size)
{
#ifdef AMIBERRY_IOS
	if (rebase_ios_container_path(path, size))
		return true;
#endif
	if (!is_base_relative_path(path))
		return false;
	if (cmdline_path_mode)
		return resolve_path_from_working_directory(path, size);
	const auto base = get_relative_path_base_spellings();
	if (!base.available)
		return false;

	// "./" alone names the base itself.
	const TCHAR* rest = path[1] == '.' ? path : path + 2;
	if (!rest[0])
	{
		const auto directory = get_base_directory_path(base.canonical);
		if (directory.size() >= static_cast<size_t>(size))
			return false;
		_tcscpy(path, directory.c_str());
		return true;
	}

	std::string candidate = base.canonical + native_path_separator + rest;
	// A path typed relative to the working directory (command line, launcher) still wins
	// when it only exists there.
	if (!host_path_exists(candidate) && host_path_exists(path))
		return false;

	TCHAR absolute[MAX_DPATH];
	if (get_absolute_path(candidate.c_str(), absolute))
	{
		candidate = absolute;
		// Directory entries keep their trailing separator, as callers append file names.
		if (is_path_separator(path[_tcslen(path) - 1]) && !is_path_separator(candidate.back()))
			candidate += native_path_separator;
	}
	if (candidate.size() >= static_cast<size_t>(size))
		return false;
	_tcscpy(path, candidate.c_str());
	return true;
}

static bool make_path_relative_to(const TCHAR* path, const std::string& stripped_base, std::string& relative)
{
	const size_t path_len = _tcslen(path);
	if (path_len < stripped_base.size())
		return false;
	for (size_t i = 0; i < stripped_base.size(); i++)
	{
		if (!path_chars_match(path[i], stripped_base[i]))
			return false;
	}
	if (path_len > stripped_base.size() && !is_path_separator(path[stripped_base.size()]))
		return false;

	// Forward slashes keep the stored path usable on every host.
	relative = "./";
	const TCHAR* rest = path + stripped_base.size();
	while (is_path_separator(*rest))
		rest++;
	for (; *rest; rest++)
		relative += is_path_separator(*rest) ? '/' : *rest;
	return true;
}

bool target_make_relative_path(TCHAR* path, const int size)
{
	if (!path[0] || is_base_relative_path(path))
		return false;
	if (android_shared_media::is_path(path))
		return false;
	const auto base = get_relative_path_base_spellings();
	if (!base.available)
		return false;

	// Paths derived from the configured base keep its spelling; resolved paths are canonical.
	std::string relative;
	if (!make_path_relative_to(path, base.configured, relative)
		&& !make_path_relative_to(path, base.canonical, relative))
	{
		TCHAR canonical[MAX_DPATH];
		if (!get_absolute_path(path, canonical) || !make_path_relative_to(canonical, base.canonical, relative))
			return false;
	}
	if (relative.size() >= static_cast<size_t>(size))
		return false;
	_tcscpy(path, relative.c_str());
	return true;
}

// convert path to absolute, or to base-relative when userelative is set
void fullpath(TCHAR* path, int size, bool userelative)
{
	// Empty means unset; _fullpath() would turn it into the working directory.
	if (!path[0])
		return;
	if (android_shared_media::is_path(path))
		return;
	if (!target_resolve_relative_path(path, size))
	{
		TCHAR tmp1[MAX_DPATH];
		tmp1[0] = 0;
		if (get_absolute_path(path, tmp1))
		{
			if (_tcsnicmp(path, tmp1, _tcslen(tmp1)) != 0)
				_tcscpy(path, tmp1);
		}
		else
		{
			const auto path_len = _tcslen(path);
			const bool pseudo_path = path[0] == ':';
			const bool optional_geometry_file = errno == ENOENT && path_len >= 4
				&& _tcsicmp(path + path_len - 4, _T(".geo")) == 0;
			if (!pseudo_path && !optional_geometry_file)
				write_log("fullpath: realpath() failed for '%s' (errno=%d), using path as-is.\n", path, errno);
		}
	}
	if (userelative)
		target_make_relative_path(path, size);
}

// Amiberry never changes into the relative path base, so paths used at runtime stay
// absolute. The relative form is produced only when configurations are written.
void fullpath(TCHAR* path, const int size)
{
	fullpath(path, size, false);
}

bool target_isrelativemode()
{
	return relativepaths != 0;
}

bool samepath(const TCHAR* p1, const TCHAR* p2)
{
	if (android_shared_media::is_path(p1) || android_shared_media::is_path(p2))
		return _tcscmp(p1, p2) == 0;
	if (!_tcsicmp(p1, p2))
		return true;
	return false;
}

void getpathpart(TCHAR* outpath, int size, const TCHAR* inpath)
{
	if (!outpath || size <= 0)
		return;
	outpath[0] = 0;
	if (!inpath)
		return;
	_tcsncpy(outpath, inpath, size - 1);
	outpath[size - 1] = 0;
	auto* const p = _tcsrchr(outpath, '/');
	if (p)
		p[0] = 0;
	fix_trailing(outpath);
}

void getfilepart(TCHAR* out, int size, const TCHAR* path)
{
	if (!out || size <= 0)
		return;
	out[0] = 0;
	if (!path)
		return;
	const auto* const p = _tcsrchr(path, '/');
	if (p)
		_tcsncpy(out, p + 1, size - 1);
	else
		_tcsncpy(out, path, size - 1);
	out[size - 1] = 0;
}

uae_u8* target_load_keyfile(uae_prefs* p, const char* path, int* sizep, char* name)
{
	return nullptr;
}

void replace(std::string& str, const std::string& from, const std::string& to)
{
	const auto start_pos = str.find(from);
	if (start_pos == std::string::npos)
		return;
	str.replace(start_pos, from.length(), to);
}

bool target_execute(const char* command)
{
	if (!command)
		return false;

	disablecapture();

	write_log("Target_execute received: %s\n", command);

#ifdef _WIN32
	// cmd.exe has no background operator: a trailing "&" only separates
	// commands, so system() would hold the emulation thread until the
	// program exits. Start the command interpreter detached instead.
	const char* comspec = getenv("COMSPEC");
	if (!comspec)
		comspec = "cmd.exe";
	std::string cmdline = std::string("\"") + comspec + "\" /S /C \"" + command + "\"";
	STARTUPINFOA si = {};
	si.cb = sizeof si;
	PROCESS_INFORMATION pi = {};
	if (!CreateProcessA(nullptr, &cmdline[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
			nullptr, nullptr, &si, &pi)) {
		write_log("CreateProcess failed when trying to execute: %s. Error: %lu\n", command, GetLastError());
		return false;
	}
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
#else
	std::string final_command = command;
	// Ensure this runs in the background
	final_command += " &";

	try
	{
		write_log("Executing: %s\n", final_command.c_str());
	#ifndef AMIBERRY_IOS
		const int result = system(final_command.c_str());
		if (result != 0) {
			write_log("system() failed when trying to execute: %s. Result: %d\n", command, result);
			return false;
		}
	#else
		write_log("system() not available on iOS\n");
		return false;
	#endif
	}
	catch (const std::exception& e)
	{
		write_log("Exception thrown when trying to execute: %s. Exception: %s", command, e.what());
		return false;
	}
#endif
	return true;
}

#ifdef __ANDROID__
// --- Android emulation-thread tuning -------------------------------------
//
// On big.LITTLE Android devices two scheduler behaviours hurt emulation a few
// seconds into a game, once the initial CPU boost settles:
//   1. the scheduler migrates the thread onto an efficiency ("little") core, and
//   2. a power-saving CPU profile keeps the core frequency low.
// Either way the same workload suddenly runs much slower: host CPU usage
// climbs, the emulation can no longer keep up with the Amiga refresh and audio
// underruns.  We counter (1) by pinning the thread to the performance cluster
// and (2) by raising its uclamp frequency floor.  Both only affect the calling
// thread, so they must run on the emulation thread (target_run() does).

// uclamp / sched_setattr are not wrapped by bionic, so declare the minimal bits
// we need.  The layout matches the kernel's struct sched_attr (uclamp version).
struct amiberry_sched_attr {
	uint32_t size;
	uint32_t sched_policy;
	uint64_t sched_flags;
	int32_t  sched_nice;
	uint32_t sched_priority;
	uint64_t sched_runtime;
	uint64_t sched_deadline;
	uint64_t sched_period;
	uint32_t sched_util_min;
	uint32_t sched_util_max;
};
#ifndef SCHED_FLAG_KEEP_POLICY
#define SCHED_FLAG_KEEP_POLICY 0x08
#endif
#ifndef SCHED_FLAG_KEEP_PARAMS
#define SCHED_FLAG_KEEP_PARAMS 0x10
#endif
#ifndef SCHED_FLAG_UTIL_CLAMP_MIN
#define SCHED_FLAG_UTIL_CLAMP_MIN 0x20
#endif

// Pin the calling (emulation) thread to the performance ("big") cluster.
// Note: threads created afterwards inherit this affinity mask.  That is
// acceptable here - the threads spawned later (audio, display, device I/O) are
// all emulation work that also benefits from the fast cores, and the multi-core
// big clusters this targets have ample headroom.
static void pin_emulation_thread_to_big_cores()
{
	const long ncpu = sysconf(_SC_NPROCESSORS_CONF);
	if (ncpu <= 1 || ncpu > CPU_SETSIZE)
		return;

	// Read each core's hardware max frequency; big cores clock higher than
	// little ones.  cpuinfo_max_freq is the fixed silicon ceiling, so unlike
	// scaling_max_freq it is unaffected by the governor's current power profile.
	// An offline core has no cpufreq node and stays marked unknown (-1), so we
	// never pin to a core we could not classify.
	std::vector<long> max_freq(static_cast<size_t>(ncpu), -1);
	long highest = 0;
	int read_count = 0;
	for (long i = 0; i < ncpu; i++) {
		char path[128];
		snprintf(path, sizeof path,
			"/sys/devices/system/cpu/cpu%ld/cpufreq/cpuinfo_max_freq", i);
		FILE* f = fopen(path, "r");
		if (f) {
			long v = 0;
			if (fscanf(f, "%ld", &v) == 1) {
				max_freq[i] = v;
				read_count++;
				if (v > highest)
					highest = v;
			}
			fclose(f);
		}
	}
	// Could not classify any core: leave scheduling untouched.
	if (read_count == 0 || highest == 0)
		return;

	// Treat every core within 25% of the fastest readable core as a performance
	// core.  This keeps the whole big cluster on multi-tier SoCs (e.g. the 1
	// prime + 3 big A77 cores of a Snapdragon 865) while excluding the A55
	// efficiency cores, which clock well below that threshold.
	const long threshold = highest * 3 / 4;
	cpu_set_t set;
	CPU_ZERO(&set);
	int perf_cores = 0;
	for (long i = 0; i < ncpu; i++) {
		if (max_freq[i] >= threshold) {
			CPU_SET(static_cast<int>(i), &set);
			perf_cores++;
		}
	}
	// Every core we could read is the same speed (no distinct big cluster).
	// Comparing against read_count - not ncpu - also prevents pinning to little
	// cores in the unlikely case that every big core was offline during
	// detection: those little cores would then all match and we bail out here.
	if (perf_cores == 0 || perf_cores == read_count)
		return;

	if (sched_setaffinity(0, sizeof set, &set) == 0)
		write_log("Pinned emulation thread to %d performance core(s) of %ld\n", perf_cores, ncpu);
	else
		write_log("Failed to set emulation thread CPU affinity: %s\n", strerror(errno));
}

// Raise the calling (emulation) thread's uclamp frequency floor so the cpufreq
// governor clocks its core up even under a power-saving profile - mirroring the
// device's "High performance" mode, but scoped to this thread.  Requires a
// kernel with uclamp support (5.3+); on older kernels the syscall fails and we
// simply continue without the boost.
static void boost_emulation_thread_frequency()
{
	amiberry_sched_attr attr = {};
	attr.size = sizeof attr;
	attr.sched_flags = SCHED_FLAG_KEEP_POLICY | SCHED_FLAG_KEEP_PARAMS | SCHED_FLAG_UTIL_CLAMP_MIN;
	attr.sched_util_min = 1024; // 0-1024; request maximum utilisation -> highest frequency
	if (syscall(__NR_sched_setattr, 0, &attr, 0u) == 0)
		write_log("Boosted emulation thread frequency (uclamp util_min=1024)\n");
	else
		write_log("uclamp frequency boost unavailable: %s\n", strerror(errno));
}

// Tune the CALLING thread for sustained emulation performance.  Called on the
// main thread from target_run(); also called on the dedicated CPU thread (when
// the CPU emulation runs on it) so the thread actually executing the m68k core is
// covered - target_run() runs before that thread exists, so it cannot tune it.
// On API 31+ the OS adaptively manages CPU frequency and core placement through
// the ADPF hint session.  When ADPF is unavailable for this thread (older API,
// the hint API could not be resolved or the device has no hint backend) or it
// is disabled via use_adpf, fall back to statically pinning the thread to the
// big cores and raising its uclamp frequency floor.
void amiberry_tune_emulation_thread()
{
	const bool adpf_active = amiberry_options.use_adpf && adpf_register_thread(gettid());
	if (!adpf_active) {
		pin_emulation_thread_to_big_cores();
		boost_emulation_thread_frequency();
	}
}
#endif

void target_run()
{
	// Reset counter for access violations
	init_max_signals();
#ifdef __ANDROID__
	amiberry_tune_emulation_thread();
#endif
}

void target_quit()
{
#ifdef AMIBERRY_NATIVE_WINDOWS_UI
	// Join downloads before teardown: they use the core's archive state.
	if (!uae_restart_pending())
		windows_native_shutdown_bridge();
#endif
	// A quit waits for the update check so the process exits cleanly; a
	// restart replaces the session and must not block on the network.
	cancel_async_update_check(!uae_restart_pending());

#ifdef __ANDROID__
	adpf_cleanup();
	// A normal exit consumes the background recovery state. A restart keeps
	// it: the next emulation instance is still the same session.
	if (!uae_restart_pending()) {
		android_overlay_disable_autosave();
		const std::string autosave = android_overlay_autosave_path();
		if (!autosave.empty()) {
			std::remove(autosave.c_str());
			std::remove((autosave + ".partial").c_str());
			std::remove((autosave + ".uae").c_str());
		}
		// Write a clean-exit marker so the Kotlin launcher knows this was
		// an intentional quit, not a crash. SDL3's SDLActivity calls
		// System.exit(0) after native main() returns, which kills the
		// process without running onDestroy() — so marker cleanup from
		// Java never executes. Write from native code instead.
		const char* ext = SDL_GetAndroidExternalStoragePath();
		if (ext) {
			std::string marker = std::string(ext) + "/.clean_exit";
			FILE* f = fopen(marker.c_str(), "w");
			if (f) {
				fputs("1", f);
				fclose(f);
			}
		}
	}
#endif
}

#ifdef AMIBERRY
static void heal_unavailable_display_index(int& display, const char* label)
{
	if (display <= 0)
		return;
	int display_count = 0;
	while (display_count < MAX_DISPLAYS && Displays[display_count].monitorname)
		display_count++;
	if (display_count == 0 || display <= display_count)
		return;

	const int previous_display = display;
	display = 1;
	if (previous_display != display)
		write_log("Configured %s display %d is not available, using primary display\n", label, previous_display);
}
#endif

void target_fixup_options(uae_prefs* p)
{
	if (p->automount_cddrives && !p->scsi)
		p->scsi = 1;
	if (p->uaescsimode > UAESCSI_LAST)
		p->uaescsimode = UAESCSI_SPTI;
	bool paused = false;
	bool nosound = false;
	bool nojoy = true;
	if (!paused) {
		paused = p->active_nocapture_pause;
		nosound = p->active_nocapture_nosound;
	}
	else {
		p->active_nocapture_pause = p->active_nocapture_nosound = true;
		nosound = true;
		nojoy = false;
	}
	if (!paused) {
		paused = p->inactive_pause;
		nosound = p->inactive_nosound;
		nojoy = (p->inactive_input & 4) == 0;
	}
	else {
		p->inactive_pause = p->inactive_nosound = true;
		p->inactive_input = 0;
		nosound = true;
		nojoy = true;
	}
	
#ifdef AMIBERRY
	// Some old configs might have lower values there. Ensure they are updated
	p->gfx_api = std::max(p->gfx_api, 2);

	if (p->gfx_auto_crop)
	{
		// Make sure that Auto-Center is disabled
		p->gfx_xcenter = p->gfx_ycenter = 0;
		// One cropping at a time (a default_auto_crop application setting
		// with a configuration's manual crop): the writer keeps auto crop.
		p->gfx_manual_crop = false;
	}
	heal_unavailable_display_index(p->gfx_apmode[APMODE_NATIVE].gfx_display, "native");
	heal_unavailable_display_index(p->gfx_apmode[APMODE_RTG].gfx_display, "RTG");
	for (int i = 1; i < MAX_AMIGADISPLAYS; i++) {
		if (p->gfx_monitor[i].enabled)
			heal_unavailable_display_index(p->gfx_monitor[i].gfx_display, "monitor");
	}
	// JIT and CPU Thread can now work together.
	// cpu_thread_run_jit() handles JIT execution on a separate thread,
	// while run_cpu_thread() manages cycle timing on the main thread.
#endif
	
	if (p->rtgboards[0].rtgmem_type >= GFXBOARD_HARDWARE) {
		p->rtg_hardwareinterrupt = false;
		p->rtg_hardwaresprite = false;
	}

	const MultiDisplay* md = getdisplay(p, 0);
	for (auto & j : p->gfx_monitor) {
		if (j.gfx_size_fs.special == WH_NATIVE) {
			int i;
			for (i = 0; md->DisplayModes[i].inuse; i++) {
				if (md->DisplayModes[i].res.width == md->rect.w - md->rect.x &&
					md->DisplayModes[i].res.height == md->rect.h - md->rect.y) {
					j.gfx_size_fs.width = md->DisplayModes[i].res.width;
					j.gfx_size_fs.height = md->DisplayModes[i].res.height;
					write_log(_T("Native resolution: %dx%d\n"), j.gfx_size_fs.width, j.gfx_size_fs.height);
					break;
				}
			}
			if (!md->DisplayModes[i].inuse) {
				j.gfx_size_fs.special = 0;
				write_log(_T("Native resolution not found.\n"));
			}
		}
	}

	if ((p->gfx_apmode[0].gfx_vsyncmode || p->gfx_apmode[1].gfx_vsyncmode)) {
		if (p->produce_sound && sound_devices[p->soundcard]
			&& sound_devices[p->soundcard]->type == SOUND_DEVICE_SDL) {
			p->soundcard = 0;
		}
	}
#ifdef AMIBERRY
	// Drawbridge profiles and hotkeys are global state; a settings preview
	// leaves them alone.
	if (fixup_prefs_preview_active)
		return;

	// Initialize Drawbridge if needed
	for (const auto& floppyslot : p->floppyslots)
	{
		if (floppyslot.dfxtype == DRV_FB)
			drawbridge_update_profiles(p);
	}

	set_key_configs(p);
#endif
	if (p == &currprefs && !fixup_prefs_preview_active)
		set_multithreaded_denise(p->multithreaded_denise);
}

void target_default_options(uae_prefs* p, const int type)
{
	//TCHAR buf[MAX_DPATH];
	if (type == 2 || type == 0 || type == 3) {
		//p->logfile = 0;
		p->active_nocapture_pause = false;
		p->active_nocapture_nosound = false;
		p->minimized_nosound = true;
		p->minimized_pause = true;
		p->minimized_input = 0;
		p->inactive_nosound = false;
		p->inactive_pause = false;
		p->inactive_input = 0;
		//p->ctrl_F11_is_quit = 0;
		p->soundcard = 0;
		p->samplersoundcard = -1;
		p->minimize_inactive = false;
		p->capture_always = true;
		p->start_minimized = false;
		p->start_uncaptured = false;
		p->active_capture_priority = 1;
		p->inactive_priority = 0;
		p->minimized_priority = 0;
		//p->notaskbarbutton = false;
		//p->nonotificationicon = false;
		p->main_alwaysontop = false;
		p->gui_alwaysontop = false;
		//p->guikey = -1;
		p->automount_removable = false;
		//p->automount_drives = 0;
		//p->automount_removabledrives = 0;
		p->automount_cddrives = false;
		//p->automount_netdrives = 0;
		//p->kbledmode = 1;
		p->uaescsimode = UAESCSI_CDEMU;
		p->borderless = false;
		p->blankmonitors = false;
		//p->powersavedisabled = true;
		p->sana2 = false;
		p->gf[GF_RTG].gfx_filter_autoscale = RTG_MODE_SCALE;
		p->rtgallowscaling = false;
		p->rtgscaleaspectratio = -1;
		p->rtgvblankrate = 0;
#ifdef LIBRETRO
		// libretro presents the raw surface without the RTG cursor overlay,
		// so Picasso96 must keep drawing the pointer into video memory.
		p->rtg_hardwaresprite = false;
#else
		p->rtg_hardwaresprite = true;
#endif
		p->rtg_overlay = true;
		p->rtg_vgascreensplit = true;
		p->rtg_paletteswitch = true;
		p->rtg_dacswitch = true;
		//p->commandpathstart[0] = 0;
		//p->commandpathend[0] = 0;
		//p->statusbar = 1;
#ifdef USE_VULKAN
		p->gfx_api = 5;
#else
		p->gfx_api = 4;
#endif
		if (p->gf[GF_NORMAL].gfx_filter == 0)
			p->gf[GF_NORMAL].gfx_filter = 1;
		if (p->gf[GF_RTG].gfx_filter == 0)
			p->gf[GF_RTG].gfx_filter = 1;
		if (amiberry_options.default_disable_cycle_exact)
		{
			// Slow-host default: Approximate accuracy instead of full cycle-exact.
			// Quickstart presets and explicit configs may still re-enable it.
			p->cpu_cycle_exact = false;
			p->cpu_memory_cycle_exact = false;
			p->blitter_cycle_exact = false;
		}
		//WIN32GUI_LoadUIString(IDS_INPUT_CUSTOM, buf, sizeof buf / sizeof(TCHAR));
		//for (int i = 0; i < GAMEPORT_INPUT_SETTINGS; i++)
		//	_sntprintf(p->input_config_name[i], sizeof p->input_config_name[i] / sizeof(TCHAR), buf, i + 1);
		//p->aviout_xoffset = -1;
		//p->aviout_yoffset = -1;

		p->ipc_disable_logging=false;
	}
	if (type == 1 || type == 0 || type == 3) {
		p->uaescsimode = UAESCSI_CDEMU;
		//p->midirouter = false;
		p->automount_removable = false;
		//p->automount_drives = 0;
		//p->automount_removabledrives = 0;
		p->automount_cddrives = false;
		//p->automount_netdrives = 0;
		p->picasso96_modeflags = RGBFF_CLUT | RGBFF_R5G6B5PC | RGBFF_R8G8B8A8;
		//p->filesystem_mangle_reserved_names = true;
	}

	// Global state, not prefs: a settings preview (built_in_prefs_preview)
	// computes defaults for a copy and must leave it alone.
	const bool write_globals = !fixup_prefs_preview_active;

	// libretro keeps Denise on the emulation thread: the queue flush on
	// reset stalls there.
#ifdef LIBRETRO
	p->multithreaded_denise = false;
#else
	p->multithreaded_denise = amiberry_options.default_multithreaded_denise;
#endif

	p->slirp_ftp_active = false;

	p->kbd_led_num = -1; // No status on numlock
	p->kbd_led_scr = -1; // No status on scrollock
	p->kbd_led_cap = -1;

	p->gfx_monitor[0].gfx_size_win.width = amiberry_options.default_width;
	p->gfx_monitor[0].gfx_size_win.height = amiberry_options.default_height;

	p->gfx_manual_crop = false;
	p->gfx_horizontal_offset = 0;
	p->gfx_vertical_offset = 0;
	if (amiberry_options.default_auto_crop)
	{
		p->gfx_auto_crop = amiberry_options.default_auto_crop;
	}
	
	p->gfx_correct_aspect = amiberry_options.default_correct_aspect_ratio;

	// Mode 1 is the legacy exclusive-fullscreen value and is migrated to
	// desktop Full-window mode (2).
	if (amiberry_options.default_fullscreen_mode >= 0 && amiberry_options.default_fullscreen_mode <= 2)
	{
		const int mode = amiberry_normalize_gfx_fullscreen_mode(amiberry_options.default_fullscreen_mode);
		p->gfx_apmode[0].gfx_fullscreen = mode;
		p->gfx_apmode[1].gfx_fullscreen = mode;
	}
	else
	{
		p->gfx_apmode[0].gfx_fullscreen = GFX_WINDOW;
		p->gfx_apmode[1].gfx_fullscreen = GFX_WINDOW;
	}

	//Default is Auto
	p->scaling_method = -1; 
	if (amiberry_options.default_scaling_method != -1)
	{
		// only valid values are -1 (Auto), 0 (Nearest), 1 (Linear), 2 (Integer), 3 (Stretch)
		if (amiberry_options.default_scaling_method >= 0 && amiberry_options.default_scaling_method <= 3)
			p->scaling_method = amiberry_options.default_scaling_method;
	}

	if (amiberry_options.default_gfx_autoresolution)
	{
		p->gfx_autoresolution = amiberry_options.default_gfx_autoresolution;
	}

	_tcscpy(p->shader, amiberry_options.shader[0] ? amiberry_options.shader : _T("none"));
	_tcscpy(p->shader_rtg, amiberry_options.shader_rtg[0] ? amiberry_options.shader_rtg : _T("none"));
	_tcscpy(p->custom_bezel, amiberry_options.custom_bezel[0] ? amiberry_options.custom_bezel : _T("none"));
	p->use_custom_bezel = amiberry_options.use_custom_bezel
		&& _tcsicmp(p->custom_bezel, _T("none")) != 0;
	p->use_bezel = p->use_custom_bezel ? false : amiberry_options.use_bezel;

	if (amiberry_options.default_line_mode == 1)
	{
		// Double line mode
		p->gfx_vresolution = VRES_DOUBLE;
		p->gfx_pscanlines = 0;
	}
	else if (amiberry_options.default_line_mode == 2)
	{
		// Scanlines line mode
		p->gfx_vresolution = VRES_DOUBLE;
		p->gfx_pscanlines = 1;
	}
	else
	{
		// Single line mode
		p->gfx_vresolution = VRES_NONDOUBLE;
		p->gfx_pscanlines = 0;
	}
	// The whole frame at the default resolution and line mode.
	p->gfx_manual_crop_width = AMIGA_WIDTH_MAX << p->gfx_resolution;
	p->gfx_manual_crop_height = AMIGA_HEIGHT_MAX << p->gfx_vresolution;

	if (amiberry_options.default_horizontal_centering)
		p->gfx_xcenter = 2;

	if (amiberry_options.default_vertical_centering)
		p->gfx_ycenter = 2;

	p->soundcard_default = true;

	if (amiberry_options.default_stereo_separation >= 0 && amiberry_options.default_stereo_separation <= 10)
		p->sound_stereo_separation = amiberry_options.default_stereo_separation;

	// Full volume (0) is what a fresh configuration already has. Leaving it
	// alone keeps a volume set by hand when a preset or WHDLoad title is
	// picked, as built_in_prefs() runs this over the current preferences.
	if (amiberry_options.default_sound_volume > 0 && amiberry_options.default_sound_volume <= 100)
		p->sound_volume_master = amiberry_options.default_sound_volume;

	if (amiberry_options.default_sound_buffer > 0 && amiberry_options.default_sound_buffer <= 65536)
		p->sound_maxbsiz = amiberry_options.default_sound_buffer;

	if (amiberry_options.default_sound_frequency > 0 && amiberry_options.default_sound_frequency <= 48000)
		p->sound_freq = amiberry_options.default_sound_frequency;

	if (amiberry_options.default_joystick_deadzone >= 0
		&& amiberry_options.default_joystick_deadzone <= 100
		&& amiberry_options.default_joystick_deadzone != 33)
	{
		p->input_joymouse_deadzone = amiberry_options.default_joystick_deadzone;
		p->input_joystick_deadzone = amiberry_options.default_joystick_deadzone;
	}
	
	_tcscpy(p->open_gui, amiberry_options.default_open_gui_key);
	_tcscpy(p->quit_amiberry, amiberry_options.default_quit_key);
	_tcscpy(p->action_replay, amiberry_options.default_ar_key);
	_tcscpy(p->fullscreen_toggle, amiberry_options.default_fullscreen_toggle_key);
	_tcscpy(p->screenshot, amiberry_options.default_screenshot_key);

	p->drawbridge_serial_auto = true;
	p->drawbridge_smartspeed = false;
	p->drawbridge_autocache = false;
	p->drawbridge_drive_cable = 0;
	p->drawbridge_driver = 0;

	if (write_globals)
		drawbridge_update_profiles(p); // reconfigures the FloppyBridge drivers

	p->alt_tab_release = false;
	p->ctrl_alt_release = true;
	p->sound_pullmode = 0;

	p->use_retroarch_quit = amiberry_options.default_retroarch_quit;
	p->use_retroarch_menu = amiberry_options.default_retroarch_menu;
	p->use_retroarch_reset = amiberry_options.default_retroarch_reset;
	p->use_retroarch_vkbd = amiberry_options.default_retroarch_vkbd;

	// Default IDs for ports 0 and 1: Mouse and first joystick
	p->jports[0].id = JSEM_MICE;
	p->jports[1].id = JSEM_JOYS;
#ifndef LIBRETRO
	// Global device choices are defaults for normal startup too, not just
	// autobooted content. Keep IDs and config identities in sync so a later
	// input fixup cannot restore an old device over the selected default.
	const char* const devices[MAX_JPORTS] = {
		amiberry_options.default_mouse1,
		amiberry_options.default_controller1,
		amiberry_options.default_controller3,
		amiberry_options.default_controller4
	};
	const char* const fallbacks[MAX_JPORTS] = { "mouse", "joy0", "none", "none" };
	for (int port = 0; port < MAX_JPORTS; ++port) {
		const char* value = devices[port];
		// Global option buffers are larger than the port's short ID buffer.
		// Reject oversized values rather than truncating them into a new token.
		if (!value[0] || strlen(value) >= sizeof p->jports[port].idc.shortid)
			value = fallbacks[port];
		p->jports[port].idc = {};
		inputdevice_joyport_config_store(p, value, port, -1, -1, 0);
		inputdevice_joyport_config(p, value, nullptr, port, -1, -1, 0, false);
	}
#endif

	if (write_globals) {
		whdload_prefs.button_wait = amiberry_options.default_whd_buttonwait;
		whdload_prefs.show_splash = amiberry_options.default_whd_showsplash;
		whdload_prefs.config_delay = amiberry_options.default_whd_configdelay;
		whdload_prefs.write_cache = amiberry_options.default_whd_writecache;
		whdload_prefs.quit_on_exit = amiberry_options.default_whd_quit_on_exit;
	}

	if (amiberry_options.default_soundcard > 0) p->soundcard = amiberry_options.default_soundcard;

	// On-screen joystick
	p->onscreen_joystick = amiberry_options.default_onscreen_joystick;

	// On-screen keyboard default options
	p->vkbd_enabled = amiberry_options.default_vkbd_enabled;
	p->vkbd_touch_button = true;
	p->vkbd_numpad = false;

#ifdef __ANDROID__
	// Touch-only Android: enable on-screen controls by default. If a physical
	// gamepad is already connected at startup, hide the touch joystick so it
	// doesn't obscure the emulation for users who have real hardware. The
	// on-screen keyboard stays available: a gamepad-only device (e.g. Android
	// TV) has no other way to type. User overrides from a loaded .uae config
	// still take precedence (applied after defaults).
	if (SDL_HasJoystick()) {
		p->onscreen_joystick = false;
	}
#endif
	if (amiberry_options.default_vkbd_language[0])
		_tcscpy(p->vkbd_language, amiberry_options.default_vkbd_language);
	else
		_tcscpy(p->vkbd_language, ""); // This will use the default language.
	p->vkbd_transparency = amiberry_options.default_vkbd_transparency;
	_tcscpy(p->vkbd_toggle, amiberry_options.default_vkbd_toggle);

	// Initialize multipath search directories from Amiberry's configured paths.
	// This allows configs to use bare filenames (e.g. "game.hdf") which get
	// resolved against the default directories automatically.
	auto rom = get_rom_path();
	if (!rom.empty())
		_tcsncpy(p->path_rom.path[0], rom.c_str(), PATH_MAX - 1);
	auto floppy = get_floppy_path();
	if (!floppy.empty())
		_tcsncpy(p->path_floppy.path[0], floppy.c_str(), PATH_MAX - 1);
	auto hd = get_harddrive_path();
	if (!hd.empty())
		_tcsncpy(p->path_hardfile.path[0], hd.c_str(), PATH_MAX - 1);
	auto cd = get_cdrom_path();
	if (!cd.empty())
		_tcsncpy(p->path_cd.path[0], cd.c_str(), PATH_MAX - 1);
}

static const TCHAR* scsimode[] = { _T("SCSIEMU"), _T("SPTI"), _T("SPTI+SCSISCAN"), nullptr};
//static const TCHAR* statusbarmode[] = { _T("none"), _T("normal"), _T("extended"), NULL };
//static const TCHAR* configmult[] = { _T("1x"), _T("2x"), _T("3x"), _T("4x"), _T("5x"), _T("6x"), _T("7x"), _T("8x"), NULL };

//static struct midiportinfo *getmidiport (struct midiportinfo **mi, int devid)
//{
//	for (int i = 0; i < MAX_MIDI_PORTS; i++) {
//		if (mi[i] != NULL && mi[i]->devid == devid)
//			return mi[i];
//	}
//	return NULL;
//}

int scsiromselected = 0;
int scsiromselectednum = 0;
int scsiromselectedcatnum = 0;

void target_save_options(zfile* f, uae_prefs* p)
{
	//struct midiportinfo *midp;

	cfgfile_target_write_bool(f, _T("middle_mouse"), (p->input_mouse_untrap & MOUSEUNTRAP_MIDDLEBUTTON) != 0);
	cfgfile_target_dwrite_bool(f, _T("map_drives_auto"), p->automount_removable);
	cfgfile_target_dwrite_bool(f, _T("map_cd_drives"), p->automount_cddrives);

	cfgfile_target_dwrite(f, _T("active_priority"), _T("%d"), p->active_capture_priority);
	cfgfile_target_dwrite_bool(f, _T("active_not_captured_nosound"), p->active_nocapture_nosound);
	cfgfile_target_dwrite_bool(f, _T("active_not_captured_pause"), p->active_nocapture_pause);
	cfgfile_target_dwrite(f, _T("inactive_priority"), _T("%d"), p->inactive_priority);
	cfgfile_target_dwrite_bool(f, _T("inactive_nosound"), p->inactive_nosound);
	cfgfile_target_dwrite_bool(f, _T("inactive_pause"), p->inactive_pause);
	cfgfile_target_dwrite(f, _T("inactive_input"), _T("%d"), p->inactive_input);
	cfgfile_target_dwrite(f, _T("minimized_priority"), _T("%d"), p->minimized_priority);
	cfgfile_target_dwrite_bool(f, _T("minimized_nosound"), p->minimized_nosound);
	cfgfile_target_dwrite_bool(f, _T("minimized_pause"), p->minimized_pause);
	cfgfile_target_dwrite(f, _T("minimized_input"), _T("%d"), p->minimized_input);
	cfgfile_target_dwrite_bool(f, _T("inactive_minimize"), p->minimize_inactive);
	cfgfile_target_dwrite_bool(f, _T("active_capture_automatically"), p->capture_always);
	cfgfile_target_dwrite_bool(f, _T("start_minimized"), p->start_minimized);
	cfgfile_target_dwrite_bool(f, _T("start_not_captured"), p->start_uncaptured);

#ifdef AMIBERRY
	cfgfile_target_dwrite_str_escape(f, _T("parallel_port"), p->prtname[0] ? p->prtname : _T("none"));
	cfgfile_target_dwrite_str_escape(f, _T("midiout_device_name"), p->midioutdev[0] ? p->midioutdev : _T("none"));
	cfgfile_target_dwrite_str_escape(f, _T("midiin_device_name"), p->midiindev[0] ? p->midiindev : _T("none"));

	cfgfile_target_dwrite_bool(f, _T("ipc_disable_logging"), p->ipc_disable_logging);
#else
	cfgfile_target_dwrite (f, _T("midiout_device"), _T("%d"), p->midioutdev);
	cfgfile_target_dwrite (f, _T("midiin_device"), _T("%d"), p->midiindev);

	midp = getmidiport (midioutportinfo, p->midioutdev);
	if (p->midioutdev < -1)
		cfgfile_target_dwrite_str_escape(f, _T("midiout_device_name"), _T("none"));
	else if (p->midioutdev == -1 || midp == NULL)
		cfgfile_target_dwrite_str_escape(f, _T("midiout_device_name"), _T("default"));
	else
		cfgfile_target_dwrite_str_escape(f, _T("midiout_device_name"), midp->name);

	midp = getmidiport (midiinportinfo, p->midiindev);
	if (p->midiindev < 0 || midp == NULL)
		cfgfile_target_dwrite_str_escape(f, _T("midiin_device_name"), _T("none"));
	else
		cfgfile_target_dwrite_str_escape(f, _T("midiin_device_name"), midp->name);
#endif

	cfgfile_target_dwrite_bool (f, _T("midirouter"), p->midirouter);

	cfgfile_target_dwrite_bool(f, _T("rtg_scale_allow"), p->rtgallowscaling);
	cfgfile_target_dwrite(f, _T("rtg_scale_aspect_ratio"), _T("%d:%d"),
		p->rtgscaleaspectratio >= 0 ? (p->rtgscaleaspectratio / ASPECTMULT) : -1,
		p->rtgscaleaspectratio >= 0 ? (p->rtgscaleaspectratio & (ASPECTMULT - 1)) : -1);
	if (p->rtgvblankrate <= 0)
		cfgfile_target_dwrite_str(f, _T("rtg_vblank"), p->rtgvblankrate == -1 ? _T("real") : (p->rtgvblankrate == -2 ? _T("disabled") : _T("chipset")));
	else
		cfgfile_target_dwrite(f, _T("rtg_vblank"), _T("%d"), p->rtgvblankrate);
	cfgfile_target_dwrite_bool(f, _T("borderless"), p->borderless);
	cfgfile_target_dwrite_bool(f, _T("blank_monitors"), p->blankmonitors);
	cfgfile_target_dwrite_str(f, _T("uaescsimode"), scsimode[p->uaescsimode]);
	cfgfile_target_dwrite_bool(f, _T("soundcard_default"), p->soundcard_default);
	cfgfile_target_write(f, _T("soundcard"), _T("%d"), p->soundcard);
	if (p->soundcard >= 0 && p->soundcard < MAX_SOUND_DEVICES && sound_devices[p->soundcard])
		cfgfile_target_write_str(f, _T("soundcardname"), sound_devices[p->soundcard]->cfgname);
	if (p->samplersoundcard >= 0 && p->samplersoundcard < MAX_SOUND_DEVICES) {
		cfgfile_target_write(f, _T("samplersoundcard"), _T("%d"), p->samplersoundcard);
		if (record_devices[p->samplersoundcard])
			cfgfile_target_write_str(f, _T("samplersoundcardname"), record_devices[p->samplersoundcard]->cfgname);
	}

	cfgfile_target_dwrite(f, _T("cpu_idle"), _T("%d"), p->cpu_idle);
	cfgfile_target_dwrite_bool(f, _T("always_on_top"), p->main_alwaysontop);
	cfgfile_target_dwrite_bool(f, _T("gui_always_on_top"), p->gui_alwaysontop);
	cfgfile_target_dwrite_bool(f, _T("right_control_is_right_win"), p->right_control_is_right_win_key);

	cfgfile_target_dwrite(f, _T("gfx_horizontal_offset"), _T("%d"), p->gfx_horizontal_offset);
	cfgfile_target_dwrite(f, _T("gfx_vertical_offset"), _T("%d"), p->gfx_vertical_offset);
	// Written either way: a default_auto_crop application setting would
	// otherwise turn auto crop back on for a configuration without it.
	cfgfile_target_dwrite_bool(f, _T("gfx_auto_crop"), p->gfx_auto_crop);
	// Written either way: a global default would otherwise turn it back on
	// for a configuration without it.
	cfgfile_target_write_bool(f, _T("multithreaded_denise"), p->multithreaded_denise);
	cfgfile_target_write_bool(f, _T("slirp_ftp_active"), p->slirp_ftp_active);
	if (!p->gfx_auto_crop && p->gfx_manual_crop)
	{
		cfgfile_target_dwrite_bool(f, _T("gfx_manual_crop"), p->gfx_manual_crop);
		cfgfile_target_dwrite(f, _T("gfx_manual_crop_width"), _T("%d"), p->gfx_manual_crop_width);
		cfgfile_target_dwrite(f, _T("gfx_manual_crop_height"), _T("%d"), p->gfx_manual_crop_height);
	}
	cfgfile_target_dwrite(f, _T("gfx_correct_aspect"), _T("%d"), p->gfx_correct_aspect);
	cfgfile_target_dwrite(f, _T("kbd_led_num"), _T("%d"), p->kbd_led_num);
	cfgfile_target_dwrite(f, _T("kbd_led_scr"), _T("%d"), p->kbd_led_scr);
	cfgfile_target_dwrite(f, _T("kbd_led_cap"), _T("%d"), p->kbd_led_cap);
	cfgfile_target_dwrite(f, _T("scaling_method"), _T("%d"), p->scaling_method);
	cfgfile_target_dwrite_str(f, _T("shader"), p->shader);
	cfgfile_target_dwrite_str(f, _T("shader_rtg"), p->shader_rtg);
	cfgfile_target_dwrite_bool(f, _T("use_bezel"), p->use_bezel);
	cfgfile_target_dwrite_bool(f, _T("use_custom_bezel"), p->use_custom_bezel);
	cfgfile_target_dwrite_str(f, _T("custom_bezel"), p->custom_bezel);

	cfgfile_target_dwrite_str(f, _T("open_gui"), p->open_gui);
	cfgfile_target_dwrite_str(f, _T("quit_amiberry"), p->quit_amiberry);
	cfgfile_target_dwrite_str(f, _T("action_replay"), p->action_replay);
	cfgfile_target_dwrite_str(f, _T("fullscreen_toggle"), p->fullscreen_toggle);
	cfgfile_target_dwrite_str(f, _T("minimize"), p->minimize);
	cfgfile_target_dwrite_str(f, _T("left_amiga"), p->left_amiga);
	cfgfile_target_dwrite_str(f, _T("right_amiga"), p->right_amiga);
	cfgfile_target_dwrite_str(f, _T("screenshot"), p->screenshot);
	cfgfile_target_dwrite_str(f, _T("debugger_trigger"), p->debugger_trigger);

	// Driver 0 is a real driver (the first one), so the block is written
	// whenever any option differs from its default, not only for driver 1
	// and up: driver 0's serial port, speed and cable settings were lost.
	if (p->drawbridge_driver != 0 || !p->drawbridge_serial_auto || p->drawbridge_serial_port[0]
		|| p->drawbridge_smartspeed || p->drawbridge_autocache || p->drawbridge_drive_cable != 0)
	{
		cfgfile_target_dwrite(f, _T("drawbridge_driver"), _T("%d"), p->drawbridge_driver);
		cfgfile_target_dwrite_bool(f, _T("drawbridge_serial_autodetect"), p->drawbridge_serial_auto);
		cfgfile_target_write_str(f, _T("drawbridge_serial_port"), p->drawbridge_serial_port);
		cfgfile_target_dwrite_bool(f, _T("drawbridge_smartspeed"), p->drawbridge_smartspeed);
		cfgfile_target_dwrite_bool(f, _T("drawbridge_autocache"), p->drawbridge_autocache);
		cfgfile_target_dwrite(f, _T("drawbridge_drive_cable"), _T("%d"), p->drawbridge_drive_cable);
	}

	cfgfile_target_dwrite_bool(f, _T("alt_tab_release"), p->alt_tab_release);
	cfgfile_target_dwrite_bool(f, _T("ctrl_alt_release"), p->ctrl_alt_release);

	cfgfile_target_dwrite_bool(f, _T("use_retroarch_quit"), p->use_retroarch_quit);
	cfgfile_target_dwrite_bool(f, _T("use_retroarch_menu"), p->use_retroarch_menu);
	cfgfile_target_dwrite_bool(f, _T("use_retroarch_reset"), p->use_retroarch_reset);
	cfgfile_target_dwrite_bool(f, _T("use_retroarch_vkbd"), p->use_retroarch_vkbd);

	if (scsiromselected > 0)
		cfgfile_target_write(f, _T("expansion_gui_page"), expansionroms[scsiromselected].name);

	cfgfile_target_dwrite_bool(f, _T("onscreen_joystick"), p->onscreen_joystick);
	cfgfile_target_dwrite_bool(f, _T("vkbd_enabled"), p->vkbd_enabled);
	cfgfile_target_dwrite_bool(f, _T("vkbd_touch_button"), p->vkbd_touch_button);
	cfgfile_target_dwrite_bool(f, _T("vkbd_numpad"), p->vkbd_numpad);
	cfgfile_target_dwrite(f, _T("vkbd_transparency"), "%d", p->vkbd_transparency);
	cfgfile_target_dwrite_str(f, _T("vkbd_language"), p->vkbd_language);
	cfgfile_target_dwrite_str(f, _T("vkbd_toggle"), p->vkbd_toggle);
	// Legacy keys parsed from older configurations; written back so a
	// round-trip through the current version keeps them.
	cfgfile_target_dwrite_bool(f, _T("vkbd_hires"), p->vkbd_hires);
	cfgfile_target_dwrite_bool(f, _T("vkbd_exit"), p->vkbd_exit);
	cfgfile_target_dwrite_str(f, _T("vkbd_style"), p->vkbd_style);
}

void target_restart()
{
	emulating = 0;
	gui_restart();
}

TCHAR* target_expand_environment(const TCHAR* path, TCHAR* out, int maxlen)
{
	if (!path)
		return nullptr;
	if (out == nullptr)
		return strdup(path);

	_tcscpy(out, path);
	return out;
}

static const TCHAR *obsolete[] = {
	_T("killwinkeys"), _T("sound_force_primary"), _T("iconified_highpriority"),
	_T("sound_sync"), _T("sound_tweak"), _T("directx6"), _T("sound_style"),
	_T("file_path"), _T("iconified_nospeed"), _T("activepriority"), _T("magic_mouse"),
	_T("filesystem_codepage"), _T("aspi"), _T("no_overlay"), _T("soundcard_exclusive"),
	_T("specialkey"), _T("sound_speed_tweak"), _T("sound_lag"),
	nullptr
};

static int target_parse_option_hardware(uae_prefs *p, const TCHAR *option, const TCHAR *value)
{
	TCHAR tmpbuf[CONFIG_BLEN];
	if (cfgfile_string(option, value, _T("rtg_vblank"), tmpbuf, sizeof tmpbuf / sizeof(TCHAR))) {
		if (!_tcscmp(tmpbuf, _T("real"))) {
			p->rtgvblankrate = -1;
			return 1;
		}
		if (!_tcscmp(tmpbuf, _T("disabled"))) {
			p->rtgvblankrate = -2;
			return 1;
		}
		if (!_tcscmp(tmpbuf, _T("chipset"))) {
			p->rtgvblankrate = 0;
			return 1;
		}
		p->rtgvblankrate = _tstol(tmpbuf);
		return 1;
	}

	return 0;
}

static int target_parse_option_host(uae_prefs *p, const TCHAR *option, const TCHAR *value)
{
	TCHAR tmpbuf[CONFIG_BLEN];
	bool tbool;
	
	if (cfgfile_yesno(option, value, _T("middle_mouse"), &tbool)) {
		if (tbool)
			p->input_mouse_untrap |= MOUSEUNTRAP_MIDDLEBUTTON;
		else
			p->input_mouse_untrap &= ~MOUSEUNTRAP_MIDDLEBUTTON;
		return 1;
	}
	if (cfgfile_yesno(option, value, _T("map_drives_auto"), &p->automount_removable)
		|| cfgfile_yesno(option, value, _T("map_cd_drives"), &p->automount_cddrives)
		|| cfgfile_yesno(option, value, _T("borderless"), &p->borderless)
		|| cfgfile_yesno(option, value, _T("blank_monitors"), &p->blankmonitors)
		|| cfgfile_yesno(option, value, _T("active_nocapture_pause"), &p->active_nocapture_pause)
		|| cfgfile_yesno(option, value, _T("active_nocapture_nosound"), &p->active_nocapture_nosound)
		// The spellings the writer uses; the ones above are older.
		|| cfgfile_yesno(option, value, _T("active_not_captured_pause"), &p->active_nocapture_pause)
		|| cfgfile_yesno(option, value, _T("active_not_captured_nosound"), &p->active_nocapture_nosound)
		|| cfgfile_yesno(option, value, _T("inactive_minimize"), &p->minimize_inactive)
		|| cfgfile_yesno(option, value, _T("inactive_pause"), &p->inactive_pause)
		|| cfgfile_yesno(option, value, _T("inactive_nosound"), &p->inactive_nosound)
		|| cfgfile_intval(option, value, _T("inactive_input"), &p->inactive_input, 1)
		|| cfgfile_yesno(option, value, _T("minimized_pause"), &p->minimized_pause)
		|| cfgfile_yesno(option, value, _T("minimized_nosound"), &p->minimized_nosound)
		|| cfgfile_intval(option, value, _T("minimized_input"), &p->minimized_input, 1)
		|| cfgfile_yesno(option, value, _T("midirouter"), &p->midirouter)
		|| cfgfile_yesno(option, value, _T("right_control_is_right_win"), &p->right_control_is_right_win_key)
		|| cfgfile_yesno(option, value, _T("always_on_top"), &p->main_alwaysontop)
		|| cfgfile_yesno(option, value, _T("gui_always_on_top"), &p->gui_alwaysontop)
		|| cfgfile_intval(option, value, _T("drawbridge_driver"), &p->drawbridge_driver, 1)
		|| cfgfile_yesno(option, value, _T("drawbridge_serial_autodetect"), &p->drawbridge_serial_auto)
		|| cfgfile_string(option, value, _T("drawbridge_serial_port"), p->drawbridge_serial_port, sizeof p->drawbridge_serial_port)
		|| cfgfile_yesno(option, value, _T("drawbridge_smartspeed"), &p->drawbridge_smartspeed)
		|| cfgfile_yesno(option, value, _T("drawbridge_autocache"), &p->drawbridge_autocache)
		|| cfgfile_intval(option, value, _T("drawbridge_drive_cable"), &p->drawbridge_drive_cable, 1)
		|| cfgfile_yesno(option, value, _T("alt_tab_release"), &p->alt_tab_release)
		|| cfgfile_yesno(option, value, _T("ctrl_alt_release"), &p->ctrl_alt_release)
		|| cfgfile_yesno(option, value, _T("use_retroarch_quit"), &p->use_retroarch_quit)
		|| cfgfile_yesno(option, value, _T("use_retroarch_menu"), &p->use_retroarch_menu)
		|| cfgfile_yesno(option, value, _T("use_retroarch_reset"), &p->use_retroarch_reset)
		|| cfgfile_yesno(option, value, _T("use_retroarch_vkbd"), &p->use_retroarch_vkbd)
		|| cfgfile_intval(option, value, _T("samplersoundcard"), &p->samplersoundcard, 1)
		|| cfgfile_intval(option, value, "kbd_led_num", &p->kbd_led_num, 1)
		|| cfgfile_intval(option, value, "kbd_led_scr", &p->kbd_led_scr, 1)
		|| cfgfile_intval(option, value, "kbd_led_cap", &p->kbd_led_cap, 1)
		|| cfgfile_intval(option, value, "gfx_horizontal_offset", &p->gfx_horizontal_offset, 1)
		|| cfgfile_intval(option, value, "gfx_vertical_offset", &p->gfx_vertical_offset, 1)
		|| cfgfile_intval(option, value, "gfx_manual_crop_width", &p->gfx_manual_crop_width, 1)
		|| cfgfile_intval(option, value, "gfx_manual_crop_height", &p->gfx_manual_crop_height, 1)
		|| cfgfile_yesno(option, value, _T("gfx_auto_height"), &p->gfx_auto_crop)
		|| cfgfile_yesno(option, value, _T("gfx_auto_crop"), &p->gfx_auto_crop)
		|| cfgfile_yesno(option, value, _T("gfx_manual_crop"), &p->gfx_manual_crop)
		|| cfgfile_yesno(option, value, _T("multithreaded_denise"), &p->multithreaded_denise)
		|| cfgfile_yesno(option, value, _T("slirp_ftp_active"), &p->slirp_ftp_active)
		|| cfgfile_intval(option, value, "gfx_correct_aspect", &p->gfx_correct_aspect, 1)
		|| cfgfile_intval(option, value, "scaling_method", &p->scaling_method, 1)
		|| cfgfile_string(option, value, "open_gui", p->open_gui, sizeof p->open_gui)
		|| cfgfile_string(option, value, "quit_amiberry", p->quit_amiberry, sizeof p->quit_amiberry)
		|| cfgfile_string(option, value, "action_replay", p->action_replay, sizeof p->action_replay)
		|| cfgfile_string(option, value, "fullscreen_toggle", p->fullscreen_toggle, sizeof p->fullscreen_toggle)
		|| cfgfile_string(option, value, "minimize", p->minimize, sizeof p->minimize)
		|| cfgfile_string(option, value, "left_amiga", p->left_amiga, sizeof p->left_amiga)
		|| cfgfile_string(option, value, "right_amiga", p->right_amiga, sizeof p->right_amiga)
		|| cfgfile_string(option, value, "screenshot", p->screenshot, sizeof p->screenshot)
		|| cfgfile_string(option, value, "debugger_trigger", p->debugger_trigger, sizeof p->debugger_trigger)
		// Android launcher records (its joyport 1 choice and the preset it
		// started from, "<id>:<configuration>"): accepted and not kept.
		|| cfgfile_string(option, value, "android_joyport1", tmpbuf, sizeof tmpbuf)
		|| cfgfile_string(option, value, "android_preset", tmpbuf, sizeof tmpbuf)
		|| cfgfile_intval(option, value, _T("cpu_idle"), &p->cpu_idle, 1))
		return 1;

	// The MIDI device names, written escaped and as "none" when there is
	// none (which the MIDI emulation would try to open as a device).
	{
		struct named_device { const TCHAR* name; TCHAR* field; int size; };
		const named_device devices[] = {
			{_T("midi_device"), p->midioutdev, static_cast<int>(sizeof p->midioutdev)},
			{_T("midiout_device_name"), p->midioutdev, static_cast<int>(sizeof p->midioutdev)},
			{_T("midiin_device_name"), p->midiindev, static_cast<int>(sizeof p->midiindev)},
		};
		for (const named_device& d : devices) {
			if (cfgfile_string_escape(option, value, d.name, d.field, d.size)) {
				if (!_tcsicmp(d.field, _T("none")))
					d.field[0] = 0;
				return 1;
			}
		}
	}

	if (cfgfile_string(option, value, _T("shader"), p->shader, sizeof p->shader)) {
		if (!p->shader[0])
			_tcscpy(p->shader, _T("none"));
		return 1;
	}

	if (cfgfile_string(option, value, _T("shader_rtg"), p->shader_rtg, sizeof p->shader_rtg)) {
		if (!p->shader_rtg[0])
			_tcscpy(p->shader_rtg, _T("none"));
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("use_bezel"), &p->use_bezel)) {
		if (p->use_bezel)
			p->use_custom_bezel = false;
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("use_custom_bezel"), &p->use_custom_bezel)) {
		if (p->use_custom_bezel)
			p->use_bezel = false;
		return 1;
	}

	if (cfgfile_string(option, value, _T("custom_bezel"), p->custom_bezel, sizeof p->custom_bezel)) {
		if (!p->custom_bezel[0] || _tcsicmp(p->custom_bezel, _T("none")) == 0) {
			_tcscpy(p->custom_bezel, _T("none"));
			p->use_custom_bezel = false;
		}
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("onscreen_joystick"), &p->onscreen_joystick))
		return 1;

	if (cfgfile_yesno(option, value, _T("vkbd_enabled"), &p->vkbd_enabled)
		|| cfgfile_yesno(option, value, _T("vkbd_touch_button"), &p->vkbd_touch_button)
		|| cfgfile_yesno(option, value, _T("vkbd_numpad"), &p->vkbd_numpad)
		|| cfgfile_yesno(option, value, _T("vkbd_hires"), &p->vkbd_hires)
		|| cfgfile_yesno(option, value, _T("vkbd_exit"), &p->vkbd_exit)
		|| cfgfile_intval(option, value, _T("vkbd_transparency"), &p->vkbd_transparency, 1)
		|| cfgfile_string(option, value, _T("vkbd_language"), p->vkbd_language, sizeof p->vkbd_language)
		|| cfgfile_string(option, value, _T("vkbd_style"), p->vkbd_style, sizeof p->vkbd_style)
		|| cfgfile_string(option, value, _T("vkbd_toggle"), p->vkbd_toggle, sizeof p->vkbd_toggle))
	{
		// "default" resolves to the live emulator default, letting a launcher
		// override reset a value explicitly set in a backing configuration.
		if (_tcscmp(p->vkbd_toggle, _T("default")) == 0)
			_tcscpy(p->vkbd_toggle, amiberry_options.default_vkbd_toggle);
		return 1;
	}

	if (cfgfile_string(option, value, _T("expansion_gui_page"), tmpbuf, sizeof tmpbuf / sizeof(TCHAR))) {
		TCHAR* p = _tcschr(tmpbuf, ',');
		if (p != nullptr)
			*p = 0;
		for (int i = 0; expansionroms[i].name; i++) {
			if (!_tcsicmp(tmpbuf, expansionroms[i].name)) {
				scsiromselected = i;
				break;
			}
		}
		return 1;
	}
	
	if (cfgfile_yesno(option, value, _T("rtg_match_depth"), &tbool))
		return 1;
	if (cfgfile_yesno(option, value, _T("rtg_scale_allow"), &p->rtgallowscaling))
		return 1;

	if (cfgfile_yesno(option, value, _T("soundcard_default"), &p->soundcard_default))
		return 1;
	if (cfgfile_intval(option, value, _T("soundcard"), &p->soundcard, 1)) {
		if (p->soundcard < 0 || p->soundcard >= MAX_SOUND_DEVICES || sound_devices[p->soundcard] == nullptr)
			p->soundcard = 0;
		return 1;
	}

	if (cfgfile_string(option, value, _T("soundcardname"), tmpbuf, sizeof tmpbuf / sizeof(TCHAR))) {
		const int num = p->soundcard;
		p->soundcard = -1;
		for (int i = 0; i < MAX_SOUND_DEVICES && sound_devices[i]; i++) {
			if (i < num)
				continue;
			if (!_tcscmp(sound_devices[i]->cfgname, tmpbuf)) {
				p->soundcard = i;
				break;
			}
		}
		if (p->soundcard < 0) {
			for (int i = 0; i < MAX_SOUND_DEVICES && sound_devices[i]; i++) {
				if (!_tcscmp(sound_devices[i]->cfgname, tmpbuf)) {
					p->soundcard = i;
					break;
				}
			}
		}
		if (p->soundcard < 0) {
			for (int i = 0; i < MAX_SOUND_DEVICES && sound_devices[i]; i++) {
				if (!sound_devices[i]->prefix)
					continue;
				const int prefixlen = _tcslen(sound_devices[i]->prefix);
				const int tmplen = _tcslen(tmpbuf);
				if (prefixlen > 0 && tmplen >= prefixlen &&
					!_tcsncmp(sound_devices[i]->prefix, tmpbuf, prefixlen) &&
					((tmplen > prefixlen && tmpbuf[prefixlen] == ':')
						|| tmplen == prefixlen)) {
					p->soundcard = i;
					break;
				}
			}

		}
		if (p->soundcard < 0)
			p->soundcard = num;
		return 1;
	}
	if (cfgfile_string(option, value, _T("samplersoundcardname"), tmpbuf, sizeof tmpbuf / sizeof(TCHAR))) {
		const int num = p->samplersoundcard;
		p->samplersoundcard = -1;
		for (int i = 0; i < MAX_SOUND_DEVICES && record_devices[i]; i++) {
			if (i < num)
				continue;
			if (!_tcscmp(record_devices[i]->cfgname, tmpbuf)) {
				p->samplersoundcard = i;
				break;
			}
		}
		if (p->samplersoundcard < 0) {
			for (int i = 0; i < MAX_SOUND_DEVICES && record_devices[i]; i++) {
				if (!_tcscmp(record_devices[i]->cfgname, tmpbuf)) {
					p->samplersoundcard = i;
					break;
				}
			}
		}
		return 1;
	}

	if (cfgfile_string(option, value, _T("rtg_scale_aspect_ratio"), tmpbuf, sizeof tmpbuf / sizeof (TCHAR))) {
		p->rtgscaleaspectratio = -1;
		const int v1 = _tstol(tmpbuf);
		TCHAR* s = _tcschr(tmpbuf, ':');
		if (s) {
			const int v2 = _tstol(s + 1);
			if (v1 < 0 || v2 < 0)
				p->rtgscaleaspectratio = -1;
			else if (v1 == 0 || v2 == 0)
				p->rtgscaleaspectratio = 0;
			else
				p->rtgscaleaspectratio = v1 * ASPECTMULT + v2;
		}
		return 1;
	}

	if (cfgfile_strval(option, value, _T("uaescsimode"), &p->uaescsimode, scsimode, 0)) {
		// force SCSIEMU if pre 2.3 configuration
		if (p->config_version < ((2 << 16) | (3 << 8)))
			p->uaescsimode = UAESCSI_CDEMU;
		return 1;
	}

	if (cfgfile_intval(option, value, _T("active_priority"), &p->active_capture_priority, 1))
	{
		p->active_nocapture_pause = false;
		p->active_nocapture_nosound = false;
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("active_capture_automatically"), &p->capture_always))
		return 1;

	if (cfgfile_intval(option, value, _T("inactive_priority"), &p->inactive_priority, 1)) {
		return 1;
	}
	if (cfgfile_intval(option, value, _T("minimized_priority"), &p->minimized_priority, 1)) {
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("minimize_inactive"), &p->minimize_inactive))
		return 1;

	if (cfgfile_yesno(option, value, _T("start_minimized"), &p->start_minimized))
		return 1;

	if (cfgfile_yesno(option, value, _T("start_not_captured"), &p->start_uncaptured))
		return 1;
	if (cfgfile_string(option, value, _T("serial_port"), &p->sername[0], sizeof p->sername / sizeof(TCHAR))) {
		// "none" is no port, as the settings layer and the GUI spell it.
		if (!_tcsicmp(p->sername, _T("none")))
			p->sername[0] = 0;
		if (p->sername[0])
			p->use_serial = true;
		else
			p->use_serial = false;
		return 1;
	}

	if (cfgfile_string_escape(option, value, _T("parallel_port"), &p->prtname[0], sizeof p->prtname / sizeof(TCHAR))) {
		if (!_tcscmp(p->prtname, _T("none")))
			p->prtname[0] = 0;
		if (!_tcscmp(p->prtname, _T("default"))) {
			p->prtname[0] = 0;
			//unsigned long size = sizeof p->prtname / sizeof(TCHAR);
			//GetDefaultPrinter(p->prtname, &size);
		}
		return 1;
	}

	if (cfgfile_yesno(option, value, _T("ipc_disable_logging"), &p->ipc_disable_logging))
		return 1;

	return 0;
}

int target_parse_option(uae_prefs *p, const TCHAR *option, const TCHAR *value, const int type)
{
	int v = 0;
	if (type & CONFIG_TYPE_HARDWARE) {
		v = target_parse_option_hardware(p, option, value);
	} else if (type & CONFIG_TYPE_HOST) {
		v = target_parse_option_host(p, option, value);
	}
	if (v) {
		return v;
	}
	
	int i = 0;
	while (obsolete[i]) {
		if (!strcasecmp(obsolete[i], option)) {
			write_log(_T("obsolete config entry '%s'\n"), option);
			return 1;
		}
		i++;
	}
	return 0;
}
// win32.* settings that mean the same in Amiberry. Paths and host device
// names or indexes (sound cards, MIDI, serial and parallel ports) are
// left out because a Windows value would select the wrong device here.
static const TCHAR *compat_options[] = {
	_T("active_not_captured_nosound"), _T("active_not_captured_pause"), _T("active_priority"),
	_T("inactive_input"), _T("inactive_nosound"), _T("inactive_pause"), _T("inactive_priority"),
	_T("iconified_input"), _T("iconified_nosound"), _T("iconified_pause"), _T("iconified_priority"),
	_T("middle_mouse"),
	_T("rtg_vblank"),
	_T("uaescsimode"),
	nullptr
};

bool amiberry_config_is_compat_option(const TCHAR *option)
{
	for (int i = 0; compat_options[i]; i++) {
		if (!_tcsicmp(option, compat_options[i])) {
			return true;
		}
	}
	return false;
}

int target_parse_compat_option(struct uae_prefs *p, const TCHAR *option, const TCHAR *value, int type)
{
	if (!amiberry_config_is_compat_option(option)) {
		return 0;
	}
	/* win32.iconified_* maps to Amiberry's minimized_* host settings. */
	if ((type & CONFIG_TYPE_HOST)
		&& (cfgfile_yesno(option, value, _T("iconified_pause"), &p->minimized_pause)
			|| cfgfile_yesno(option, value, _T("iconified_nosound"), &p->minimized_nosound)
			|| cfgfile_intval(option, value, _T("iconified_input"), &p->minimized_input, 1)
			|| cfgfile_intval(option, value, _T("iconified_priority"), &p->minimized_priority, 1)))
		return 1;
	/* Keep the caller's type: a hardware-only linked load applies only the
	 * hardware settings, a host-only one only the host settings, exactly
	 * like the native amiberry.* options. */
	return target_parse_option(p, option, value, type);
}


std::string get_data_path()
{
	return fix_trailing(data_dir);
}

void get_saveimage_path(char* out, const int size, int dir)
{
	_tcsncpy(out, fix_trailing(saveimage_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

std::string get_configuration_path()
{
	return fix_trailing(config_path);
}

std::string get_base_content_path()
{
	return base_content_path;
}

std::vector<std::string> get_base_content_missing_directories(const std::string& newpath)
{
	const auto preview_paths = preview_base_content_path_set(newpath);
	std::vector<std::string> missing_directories;
	for (const auto& directory : get_base_content_directories(preview_paths))
	{
		if (!my_existsdir(directory.c_str()))
			missing_directories.emplace_back(directory);
	}
	return missing_directories;
}

void get_configuration_path(char* out, const int size)
{
	_tcsncpy(out, fix_trailing(config_path).c_str(), size - 1);
	out[size - 1] = 0;
}

void set_base_content_path(const std::string& newpath)
{
	const auto previous_logfile_path = logfile_path;

	if (newpath.empty())
	{
		clear_base_content_path_preserving_overrides();
	}
	else
	{
		apply_base_content_path_preserving_overrides(newpath);
		if (!suppress_runtime_path_side_effects)
			macos_bookmark_store(base_content_path);
	}

	if (!suppress_runtime_path_side_effects && !path_strings_match(previous_logfile_path, logfile_path))
		reopen_active_logfile_if_needed();
}

void create_missing_directories_for_base_content_path(const std::string& newpath)
{
	if (!newpath.empty())
		create_base_content_root_directory(newpath);
	create_missing_amiberry_folders();
}

void set_configuration_path(const std::string& newpath)
{
	config_path = newpath;
	macos_bookmark_store(newpath);
}

void set_nvram_path(const std::string& newpath)
{
	nvram_dir = newpath;
	macos_bookmark_store(newpath);
}

void set_plugins_path(const std::string& newpath)
{
	if (is_valid_plugins_override(newpath)) {
		plugins_dir = normalize_path_string(newpath);
		macos_bookmark_store(plugins_dir);
	} else {
		plugins_dir.clear();
	}
}

void set_video_path(const std::string& newpath)
{
	video_dir = newpath;
	macos_bookmark_store(newpath);
}

void set_themes_path(const std::string& newpath)
{
	themes_path = newpath;
	macos_bookmark_store(newpath);
}

void set_shaders_path(const std::string& newpath)
{
	shaders_path = newpath;
	macos_bookmark_store(newpath);
}

void set_bezels_path(const std::string& newpath)
{
	bezels_path = newpath;
	macos_bookmark_store(newpath);
}

void set_screenshot_path(const std::string& newpath)
{
	screenshot_dir = newpath;
	macos_bookmark_store(newpath);
}

void set_savestate_path(const std::string& newpath)
{
	savestate_dir = newpath;
	macos_bookmark_store(newpath);
}

std::string get_controllers_path()
{
	return fix_trailing(controllers_path);
}

void set_controllers_path(const std::string& newpath)
{
	controllers_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_retroarch_file()
{
	return retroarch_file;
}

void set_retroarch_file(const std::string& newpath)
{
	retroarch_file = newpath;
	macos_bookmark_store(newpath);
}

bool get_logfile_enabled()
{
	return amiberry_options.write_logfile;
}

void set_logfile_enabled(const bool enabled)
{
	amiberry_options.write_logfile = enabled;
}

// if force_internal == true, the non-overridden whdbootpath based save-data path will be returned
std::string get_savedatapath(const bool force_internal)
{
	std::string result;
	bool isOverridden = false;

	if (!force_internal && std::getenv("WHDBOOT_SAVE_DATA")) {
		result = std::getenv("WHDBOOT_SAVE_DATA");
		isOverridden = true;
	}
	else {
		result = get_whdbootpath();
		result.append("save-data");
	}
	write_log("%s savedatapath [%s]\n", isOverridden ? "external" : "internal", result.c_str());
	return result;
}

std::string get_whdbootpath()
{
	return fix_trailing(whdboot_path);
}

void set_whdbootpath(const std::string& newpath)
{
	whdboot_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_whdload_arch_path()
{
	return fix_trailing(whdload_arch_path);
}

void set_whdload_arch_path(const std::string& newpath)
{
	whdload_arch_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_floppy_path()
{
	return fix_trailing(floppy_path);
}

void set_floppy_path(const std::string& newpath)
{
	floppy_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_harddrive_path()
{
	return fix_trailing(harddrive_path);
}

void set_harddrive_path(const std::string& newpath)
{
	harddrive_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_cdrom_path()
{
	return fix_trailing(cdrom_path);
}

static std::string get_first_valid_multipath_entry(const multipath& paths)
{
	for (const auto& path : paths.path)
	{
		if (path[0] != '\0' && _tcscmp(path, _T("./")) != 0 && _tcscmp(path, _T(".\\")) != 0)
			return path;
	}

	return {};
}

std::string get_cdrom_browse_path()
{
	auto path = get_first_valid_multipath_entry(changed_prefs.path_cd);
	if (path.empty())
		path = get_first_valid_multipath_entry(currprefs.path_cd);
	if (!path.empty())
		return path;

	return get_cdrom_path();
}

static std::string resolve_cdrom_relative_path(const multipath& paths, const std::filesystem::path& relativePath)
{
	for (const auto& basePath : paths.path)
	{
		if (basePath[0] == '\0' || _tcscmp(basePath, _T("./")) == 0 || _tcscmp(basePath, _T(".\\")) == 0)
			continue;

		std::error_code ec;
		const auto candidate = std::filesystem::path(basePath) / relativePath;
		if (std::filesystem::exists(candidate, ec))
			return candidate.string();

		const auto parent = candidate.parent_path();
		ec.clear();
		if (!parent.empty() && std::filesystem::is_directory(parent, ec))
			return candidate.string();
	}

	return {};
}

std::string get_cdrom_browse_path(const std::string& currentPath)
{
	if (currentPath.empty())
		return get_cdrom_browse_path();

	const std::filesystem::path path(currentPath);
	if (path.is_absolute())
		return currentPath;

	auto resolved = resolve_cdrom_relative_path(changed_prefs.path_cd, path);
	if (resolved.empty())
		resolved = resolve_cdrom_relative_path(currprefs.path_cd, path);
	if (!resolved.empty())
		return resolved;

	return get_cdrom_browse_path();
}

void set_cdrom_path(const std::string& newpath)
{
	cdrom_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_logfile_path()
{
	return logfile_path;
}

void set_logfile_path(const std::string& newpath)
{
	logfile_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_rom_path()
{
	return fix_trailing(rom_path);
}

void get_rom_path(char* out, const int size)
{
	_tcsncpy(out, fix_trailing(rom_path).c_str(), size - 1);
	out[size - 1] = 0;
}

void set_rom_path(const std::string& newpath)
{
	rom_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_rp9_path()
{
	return fix_trailing(rp9_path);
}

void get_rp9_path(char* out, const int size)
{
	_tcsncpy(out, fix_trailing(rp9_path).c_str(), size - 1);
	out[size - 1] = 0;
}

void set_rp9_path(const std::string& newpath)
{
	rp9_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_saveimage_path()
{
	return fix_trailing(saveimage_dir);
}

void set_saveimage_path(const std::string& newpath)
{
	saveimage_dir = newpath;
	macos_bookmark_store(newpath);
}

void get_savestate_path(char* out, const int size)
{
	if (path_statefile[0]) {
		_tcsncpy(out, path_statefile, size - 1);
		out[size - 1] = 0;
		return;
	}
	_tcsncpy(out, fix_trailing(savestate_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

std::string get_savestate_path()
{
	if (path_statefile[0])
		return path_statefile;
	return fix_trailing(savestate_dir);
}

// The save states folder itself, without the configuration's
// statefile_path override get_savestate_path() applies.
std::string get_savestate_folder()
{
	return fix_trailing(savestate_dir);
}

std::string get_ripper_path()
{
	return fix_trailing(ripper_path);
}

void fetch_ripperpath(TCHAR* out, const int size)
{
	_tcsncpy(out, fix_trailing(ripper_path).c_str(), size - 1);
	out[size - 1] = 0;
}

void set_ripper_path(const std::string& newpath)
{
	ripper_path = newpath;
	macos_bookmark_store(newpath);
}

std::string get_inputrecordings_path()
{
	return fix_trailing(input_dir);
}

void fetch_inputfilepath(TCHAR* out, const int size)
{
	_tcsncpy(out, fix_trailing(input_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

void set_inputrecordings_path(const std::string& newpath)
{
	input_dir = newpath;
	macos_bookmark_store(newpath);
}

void get_nvram_path(TCHAR* out, const int size)
{
	_tcsncpy(out, fix_trailing(nvram_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

std::string get_nvram_path()
{
	return fix_trailing(nvram_dir);
}

std::string get_plugins_override_path()
{
	return plugins_dir;
}

std::string get_screenshot_path()
{
	return fix_trailing(screenshot_dir);
}

std::string get_ini_file_path()
{
	return amiberry_ini_file;
}

void get_video_path(char* out, const int size)
{
	_tcsncpy(out, fix_trailing(video_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

std::string get_video_path()
{
	return fix_trailing(video_dir);
}

std::string get_themes_path()
{
	return fix_trailing(themes_path);
}

std::string get_shaders_path()
{
	return fix_trailing(shaders_path);
}

std::string get_bezels_path()
{
	return fix_trailing(bezels_path);
}

void get_floppy_sounds_path(char* out, const int size)
{
	_tcsncpy(out, fix_trailing(floppy_sounds_dir).c_str(), size - 1);
	out[size - 1] = 0;
}

std::string get_floppy_sounds_path()
{
	return fix_trailing(floppy_sounds_dir);
}

void set_floppy_sounds_path(const std::string& newpath)
{
	floppy_sounds_dir = newpath;
	floppy_sounds_dir_is_default = false;
	macos_bookmark_store(newpath);
}

static void register_rp9_rom_sources_from_prefs(const uae_prefs* prefs)
{
	if (!prefs)
		return;

	for (const auto& path : prefs->path_rom.path) {
		if (!path[0])
			continue;
		const auto registered = rp9_register_rom_directory(path);
		if (registered > 0) {
			write_log(_T("RP9: registered %d ROM(s) from configured ROM path '%s'\n"), registered, path);
		}
	}

	for (const auto* path : { prefs->romfile, prefs->romextfile, prefs->romextfile2 }) {
		if (!path[0] || path[0] == ':')
			continue;
		if (!rp9_register_rom_override(path)) {
			write_log(_T("RP9: configured ROM override could not be registered: %s\n"), path);
		}
	}
}

int target_cfgfile_load(uae_prefs* p, const char* filename, int type, const int isdefault)
{
	int type2;
	auto result = 0;
	auto extension = std::filesystem::path(filename).extension().string();
	std::transform(extension.begin(), extension.end(), extension.begin(), [](const unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});
	const bool is_rp9 = extension == ".rp9";
	amiberry_whd_splash_end("a configuration is being loaded");
	// An RP9 manifest describes the complete machine. Partial host/hardware loading
	// would produce a configuration that does not match the package requirements.
	if (is_rp9)
		type = CONFIG_TYPE_DEFAULT;

	if (isdefault && !is_rp9) {
		path_statefile[0] = 0;
	}

	type = std::max(type, 0);

	if (!is_rp9 && (type == 0 || type == 1)) {
		discard_prefs(p, 0);
	}
	type2 = type;
	if (!is_rp9 && (type == 0 || type == 3)) {
		default_prefs(p, true, type);
		write_log(_T("config reset\n"));
	}

	if (extension == ".uae")
	{
		write_log(_T("target_cfgfile_load: loading file %s\n"), filename);
		result = cfgfile_load(p, filename, &type2, 0, isdefault ? 0 : 1);
	}
	else if (extension == ".rp9")
	{
		write_log(_T("target_cfgfile_load: loading RP9 package %s\n"), filename);
		// A preceding config or -s option may have supplied ROM sources that the
		// RP9 machine builder needs before it replaces the current preferences.
		register_rp9_rom_sources_from_prefs(p);
		result = rp9_parse_file(p, filename) ? 1 : 0;
	}
	if (!result)
	{
		write_log(_T("target_cfgfile_load: loading file %s failed\n"), filename);
		return result;
	}
	if (is_rp9 && isdefault)
		path_statefile[0] = 0;
	if (extension != ".rp9")
		rp9_clear_loaded_path();
	if (type > 0)
		return result;

	for (auto i = 0; i < p->nr_floppies; ++i)
	{
		if (!DISK_validate_filename(p, p->floppyslots[i].df, i, nullptr, 0, nullptr, nullptr, nullptr))
			p->floppyslots[i].df[0] = 0;
		disk_insert(i, p->floppyslots[i].df);
		if (strlen(p->floppyslots[i].df) > 0)
			add_file_to_mru_list(lstMRUDiskList, std::string(p->floppyslots[i].df));
	}
	if (p->cdslots[0].inuse && p->cdslots[0].name[0])
		add_file_to_mru_list(lstMRUCDList, p->cdslots[0].name);
	if (is_rp9) {
		last_loaded_config[0] = 0;
		last_loaded_config_is_automatic_default = false;
		set_current_config_path(nullptr);
	} else {
		set_last_loaded_config(filename, isdefault != 0);
	}
	set_last_active_config(filename);
	return result;
}

int check_configfile(const char* file)
{
	char tmp[MAX_DPATH];

	auto* f = uae_fopen(file, "rte");
	if (f)
	{
		fclose(f);
		return 1;
	}

	strncpy(tmp, file, MAX_DPATH - 1);
	auto* const ptr = strstr(tmp, ".uae");
	if (ptr)
	{
		*(ptr + 1) = '\0';
		strncat(tmp, "conf", MAX_DPATH - 1);
		f = uae_fopen(tmp, "rte");
		if (f)
		{
			fclose(f);
			return 2;
		}
	}
	return 0;
}

void extract_filename(const char* str, char* buffer)
{
	if (!buffer)
		return;
	if (!str)
	{
		buffer[0] = '\0';
		return;
	}

	const char* filename = str;
	for (const char* p = str; *p; ++p)
	{
		if (*p == '/' || *p == '\\')
			filename = p + 1;
	}
	strncpy(buffer, filename, MAX_DPATH - 1);
	buffer[MAX_DPATH - 1] = '\0';
}

std::string extract_filename(const std::string& path)
{
	const std::filesystem::path file_path(path);
	return file_path.filename().string();
}

void extract_path(const char* str, char* buffer)
{
	strncpy(buffer, str, MAX_DPATH - 1);
	auto* p = buffer + strlen(buffer) - 1;
	while (*p != '/' && p >= buffer)
		p--;
	p[1] = '\0';
}

std::string extract_path(const std::string& filename)
{
	const std::filesystem::path file_path(filename);
	return file_path.parent_path().string();
}

void remove_file_extension(char* filename)
{
	if (!filename)
		return;
	if (auto* const extension = strrchr(filename, '.'))
		*extension = '\0';
}

std::string remove_file_extension(const std::string& filename)
{
	const size_t last_dot = filename.find_last_of('.');
	if (last_dot == std::string::npos) {
		// No extension found, return the original filename
		return filename;
	}
	return filename.substr(0, last_dot);
}

// The name screenshots and save states take after the running content:
// DF0's disk, the CD, the WHDLoad game, else the configuration. Empty when
// nothing names it.
std::string current_content_name()
{
	if (currprefs.floppyslots[0].df[0])
		return remove_file_extension(extract_filename(currprefs.floppyslots[0].df));
	if (currprefs.cdslots[0].inuse && currprefs.cdslots[0].name[0])
		return remove_file_extension(extract_filename(currprefs.cdslots[0].name));
	if (!whdload_prefs.whdload_filename.empty())
		return remove_file_extension(extract_filename(whdload_prefs.whdload_filename));
	return last_active_config;
}

void read_directory(const std::string& path, std::vector<std::string>* dirs, std::vector<std::string>* files)
{
	if (dirs != nullptr)
		dirs->clear();
	if (files != nullptr)
		files->clear();

	// check if the path exists first
	if (!std::filesystem::exists(path))
		return;

	try {
		for (const auto& entry : std::filesystem::directory_iterator(path))
		{
			if (entry.is_directory())
			{
				if (dirs != nullptr && (entry.path().filename().string()[0] != '.' || (entry.path().filename().string()[0] == '.' && entry.path().filename().string()[1] == '.')))
					dirs->emplace_back(entry.path().filename().string());
			}
			else if (entry.is_symlink())
			{
				if (std::filesystem::is_directory(entry))
				{
					if (dirs != nullptr && (entry.path().filename().string()[0] != '.' || (entry.path().filename().string()[0] == '.' && entry.path().filename().string()[1] == '.')))
						dirs->emplace_back(entry.path().filename().string());
				}
				else
				{
					if (files != nullptr && entry.path().filename().string()[0] != '.')
						files->emplace_back(entry.path().filename().string());
				}
			}
			else if (files != nullptr && entry.path().filename().string()[0] != '.')
				files->emplace_back(entry.path().filename().string());
		}
	}
	catch (const std::filesystem::filesystem_error& e) {
		write_log("read_directory error: %s\n", e.what());
	}

	if (dirs != nullptr && !dirs->empty() && (*dirs)[0] == ".")
		dirs->erase(dirs->begin());

	if (dirs != nullptr)
		sort(dirs->begin(), dirs->end());
	if (files != nullptr)
		sort(files->begin(), files->end());
}

// Portable installs store amiberry.conf paths relative to the executable directory when
// relative paths are enabled, so the whole folder can move to another drive or mount point.
// The iOS app does so always: its container moves.
static std::string get_settings_path_for_save(const std::string& value)
{
#ifdef AMIBERRY_IOS
	const bool relative_settings = true;
#else
	const bool relative_settings = g_portable_mode && relativepaths;
#endif
	if (!relative_settings || value.empty() || value.size() >= MAX_DPATH)
		return value;
	TCHAR path[MAX_DPATH];
	_tcscpy(path, value.c_str());
	target_make_relative_path(path, MAX_DPATH);
	return path;
}

// Rewrites path with content in place, as the settings file was always
// written (fopen "w"), so the file keeps its identity: symbolic and hard
// links, owner, permissions, ACLs and extended attributes, and a special
// file stays one. A regular file's old content is read first and written
// back when the new content cannot be written, so a failed save reports
// the failure with the file as it was. A file that cannot be read (write
// permission only) is written without that backup, as before.
static bool replace_file_contents(const std::string& path, const std::string& content)
{
	std::string old_content;
	bool have_old = false;
	std::error_code ec;
	if (std::filesystem::is_regular_file(path, ec)) {
		if (FILE* in = uae_fopen(path.c_str(), "rbe")) {
			char block[16384];
			size_t n;
			while ((n = fread(block, 1, sizeof block, in)) > 0)
				old_content.append(block, n);
			const bool read_ok = ferror(in) == 0;
			fclose(in);
			// A file that cannot be read back whole is not risked.
			if (!read_ok)
				return false;
			have_old = true;
		}
	}
	auto write_all = [&path](const std::string& text, const char* mode) {
		FILE* out = uae_fopen(path.c_str(), mode);
		if (!out)
			return false;
		const bool written = fwrite(text.data(), 1, text.size(), out) == text.size() && fflush(out) == 0;
		const bool closed = fclose(out) == 0;
		return written && closed;
	};
	// Text mode, as before (line ends on Windows); the backup goes back
	// byte for byte.
	if (write_all(content, "we"))
		return true;
	if (have_old && !write_all(old_content, "wbe"))
		write_log("Settings file '%s' could not be written, nor its previous content restored\n", path.c_str());
	return false;
}

static bool write_amiberry_settings()
{
	ensure_parent_directory_exists(amiberry_conf_file);
	// Built in memory first, so the file is only opened for writing once
	// the whole content exists (replace_file_contents).
	std::string content;

	char buffer[MAX_DPATH];

	auto write_bool_option = [&](const char* name, const bool value) {
		_sntprintf(buffer, MAX_DPATH, "%s=%s\n", name, value ? "yes" : "no");
		content += buffer;
		};

	auto write_int_option = [&](const char* name, const int value) {
		_sntprintf(buffer, MAX_DPATH, "%s=%d\n", name, value);
		content += buffer;
		};

	// Written whole: a value cut at the buffer lost its newline, and the
	// next setting was read as part of it.
	auto write_string_option = [&](const char* name, const std::string& value) {
		content += name;
		content += '=';
		content += value;
		content += '\n';
		};

	auto write_path_option = [&](const char* name, const std::string& value) {
		write_string_option(name, get_settings_path_for_save(value));
		};

	auto write_float_option = [&](const char* name, const float value) {
		_sntprintf(buffer, MAX_DPATH, "%s=%f\n", name, value);
		content += buffer;
		};

	// Should the Quickstart Panel be the default when opening the GUI?
	write_int_option("Quickstart", amiberry_options.quickstart_start);

	// Open each config file and read the Description field? 
	// This will slow down scanning the config list if it's very large
	write_bool_option("read_config_descriptions", amiberry_options.read_config_descriptions);
	for (const auto& group : amiberry_options.expanded_config_groups)
		write_string_option("config_group_expanded", group);

	// Write to logfile? 
	// If enabled, a file named "amiberry_log.txt" will be generated in the startup folder
	write_bool_option("write_logfile", amiberry_options.write_logfile);

	// Scanlines ON by default?
	// This will only be enabled if the vertical height is enough, as we need Line Doubling set to ON also
	// Beware this comes with a performance hit, as double the amount of lines need to be drawn on-screen
	write_int_option("default_line_mode", amiberry_options.default_line_mode);

	// Map RCtrl key to RAmiga key?
	// This helps with keyboards that may not have 2 Win keys and no Menu key either
	write_bool_option("rctrl_as_ramiga", amiberry_options.rctrl_as_ramiga);

	// macOS native UI: Left Command-Q goes to the Amiga (0), asks to quit
	// (1) or quits (2). Right Command-Q always goes to the Amiga.
	write_int_option("macos_left_command_q", amiberry_options.macos_left_command_q);

	// Disable controller in the GUI?
	// If you want to disable the default behavior for some reason
	write_bool_option("gui_joystick_control", amiberry_options.gui_joystick_control);

	// Default mouse input speed
	write_int_option("input_default_mouse_speed", amiberry_options.input_default_mouse_speed);

	// GUI scale as a percentage of automatic DPI scaling (100 = stock)
	write_float_option("gui_layout_scale", amiberry_options.gui_layout_scale_percent);

	// When using Keyboard as Joystick, stop any double keypresses
	write_bool_option("input_keyboard_as_joystick_stop_keypresses", amiberry_options.input_keyboard_as_joystick_stop_keypresses);
	
	// Default key for opening the GUI (e.g. "F12")
	write_string_option("default_open_gui_key", amiberry_options.default_open_gui_key);

	// Default key for Quitting the emulator
	write_string_option("default_quit_key", amiberry_options.default_quit_key);

	// Default key for opening Action Replay
	write_string_option("default_ar_key", amiberry_options.default_ar_key);

	// Default key for Fullscreen Toggle
	write_string_option("default_fullscreen_toggle_key", amiberry_options.default_fullscreen_toggle_key);

	// Default key for saving a screenshot
	write_string_option("default_screenshot_key", amiberry_options.default_screenshot_key);

	// Enable Horizontal Centering by default?
	write_bool_option("default_horizontal_centering", amiberry_options.default_horizontal_centering);

	// Enable Vertical Centering by default?
	write_bool_option("default_vertical_centering", amiberry_options.default_vertical_centering);

	// Scaling method to use by default?
	// Valid options are: -1 Auto, 0 Nearest Neighbor, 1 Linear
	write_int_option("default_scaling_method", amiberry_options.default_scaling_method);

	// Enable Auto Resolution Switching by default?
	write_int_option("default_gfx_autoresolution", amiberry_options.default_gfx_autoresolution);

	write_bool_option("perf_log", amiberry_options.perf_log);
	write_bool_option("slow_host_warning", amiberry_options.slow_host_warning);
	write_bool_option("use_adpf", amiberry_options.use_adpf);
	write_bool_option("default_disable_cycle_exact", amiberry_options.default_disable_cycle_exact);
	write_int_option("default_quickstart_compatibility", amiberry_options.default_quickstart_compatibility);

	// Correct Aspect Ratio by default?
	write_bool_option("default_correct_aspect_ratio", amiberry_options.default_correct_aspect_ratio);

	// Enable Auto-Crop by default?
	write_bool_option("default_auto_crop", amiberry_options.default_auto_crop);
	write_bool_option("default_multithreaded_denise", amiberry_options.default_multithreaded_denise);

	// Default Screen Width
	write_int_option("default_width", amiberry_options.default_width);
	
	// Default Screen Height
	write_int_option("default_height", amiberry_options.default_height);

	// Full screen mode (0, 1, 2)
	write_int_option("default_fullscreen_mode",
		amiberry_normalize_gfx_fullscreen_mode(amiberry_options.default_fullscreen_mode));
	
	// Default Stereo Separation
	write_int_option("default_stereo_separation", amiberry_options.default_stereo_separation);

	// Default master volume, as attenuation (0 = full volume, 100 = silent)
	write_int_option("default_sound_volume", amiberry_options.default_sound_volume);

	// Default Sound Frequency
	write_int_option("default_sound_frequency", amiberry_options.default_sound_frequency);

	// Default Sound buffer size
	write_int_option("default_sound_buffer", amiberry_options.default_sound_buffer);

	// Default Joystick Deadzone
	write_int_option("default_joystick_deadzone", amiberry_options.default_joystick_deadzone);

	// Enable RetroArch Quit by default?
	write_bool_option("default_retroarch_quit", amiberry_options.default_retroarch_quit);

	// Enable RetroArch Menu by default?
	write_bool_option("default_retroarch_menu", amiberry_options.default_retroarch_menu);

	// Enable RetroArch Reset by default?
	write_bool_option("default_retroarch_reset", amiberry_options.default_retroarch_reset);

	// Enable RetroArch VKBD by default?
	write_bool_option("default_retroarch_vkbd", amiberry_options.default_retroarch_vkbd);

	// Controller1
	write_string_option("default_controller1", amiberry_options.default_controller1);

	// Controller2
	write_string_option("default_controller2", amiberry_options.default_controller2);

	// Controller3
	write_string_option("default_controller3", amiberry_options.default_controller3);

	// Controller4
	write_string_option("default_controller4", amiberry_options.default_controller4);

	// Mouse1
	write_string_option("default_mouse1", amiberry_options.default_mouse1);

	// Mouse2
	write_string_option("default_mouse2", amiberry_options.default_mouse2);

	// WHDLoad ButtonWait
	write_bool_option("default_whd_buttonwait", amiberry_options.default_whd_buttonwait);

	// WHDLoad Show Splash screen
	write_bool_option("default_whd_showsplash", amiberry_options.default_whd_showsplash);

	// WHDLoad Config Delay
	write_int_option("default_whd_configdelay", amiberry_options.default_whd_configdelay);

	// WHDLoad WriteCache
	write_bool_option("default_whd_writecache", amiberry_options.default_whd_writecache);

	// WHDLoad Quit emulator after game exits
	write_bool_option("default_whd_quit_on_exit", amiberry_options.default_whd_quit_on_exit);

	// Use JST instead of WHDLoad
	write_bool_option("use_jst_instead_of_whd", amiberry_options.use_jst_instead_of_whd);

	// Disable Shutdown button in GUI
	write_bool_option("disable_shutdown_button", amiberry_options.disable_shutdown_button);

	// Allow Display settings to be used from the WHDLoad JSON booter database (override amiberry.conf defaults)
	write_bool_option("allow_display_settings_from_json", amiberry_options.allow_display_settings_from_json);

	// Default Sound Card (0=default, first one available in the system)
	write_int_option("default_soundcard", amiberry_options.default_soundcard);

	// Enable On-screen Joystick by default (for touchscreen devices)
	write_bool_option("default_onscreen_joystick", amiberry_options.default_onscreen_joystick);

	// Enable Virtual Keyboard by default
	write_bool_option("default_vkbd_enabled", amiberry_options.default_vkbd_enabled);

	// Default layout for the On-screen Keyboard
	write_string_option("default_vkbd_language", amiberry_options.default_vkbd_language);

	// Default transparency for the On-screen Keyboard
	write_int_option("default_vkbd_transparency", amiberry_options.default_vkbd_transparency);

	// Default controller button for toggling the On-screen Keyboard
	write_string_option("default_vkbd_toggle", amiberry_options.default_vkbd_toggle);
	write_bool_option("default_vkbd_toggle_migrated", amiberry_options.default_vkbd_toggle_migrated);

	// GUI Theme
	write_string_option("gui_theme", amiberry_options.gui_theme);

	// Shader to use for Native modes (if any)
	write_string_option("shader", amiberry_options.shader);

	// Shader to use for RTG modes (if any)
	write_string_option("shader_rtg", amiberry_options.shader_rtg);
	for (const auto& parameter : amiberry_options.shader_parameters)
	{
		_sntprintf(buffer, MAX_DPATH, "shader_parameter=%s|%s|%s|%.9g\n",
			parameter.rtg ? "rtg" : "native", parameter.shader.c_str(),
			parameter.name.c_str(), parameter.value);
		content += buffer;
	}

	// Show CRT bezel frame overlay
	write_bool_option("use_bezel", amiberry_options.use_bezel);
	write_bool_option("use_custom_bezel", amiberry_options.use_custom_bezel);
	write_string_option("custom_bezel", amiberry_options.custom_bezel);

	// Auto-update settings
	write_int_option("update_check", amiberry_options.update_check);
	write_int_option("update_channel", amiberry_options.update_channel);
	write_string_option("skipped_version", amiberry_options.skipped_version);
	write_string_option("last_update_check", amiberry_options.last_update_check);

	// Paths
	const auto derived_base_paths = base_content_path.empty()
		? base_content_path_set{}
		: get_base_content_path_set(base_content_path);
	auto write_managed_path_option = [&](const managed_path_option_descriptor& descriptor, const std::string& value) {
		if (base_content_path.empty() || !path_strings_match(value, derived_base_paths.*(descriptor.member)))
			write_path_option(descriptor.name, value);
	};

	write_bool_option("relative_paths", relativepaths != 0);
	write_path_option("base_content_path", base_content_path);
	write_path_option("retroarch_config", retroarch_file);
	if (!floppy_sounds_dir_is_default)
		write_path_option("floppy_sounds_dir", floppy_sounds_dir);
	if (!plugins_dir.empty())
		write_path_option("plugins_dir", plugins_dir);
	write_managed_path_option(base_content_managed_path_options[0], config_path);
	write_managed_path_option(base_content_managed_path_options[1], controllers_path);
	write_managed_path_option(base_content_managed_path_options[2], whdboot_path);
	write_managed_path_option(base_content_managed_path_options[3], whdload_arch_path);
	write_managed_path_option(base_content_managed_path_options[4], floppy_path);
	write_managed_path_option(base_content_managed_path_options[5], harddrive_path);
	write_managed_path_option(base_content_managed_path_options[6], cdrom_path);
	write_managed_path_option(base_content_managed_path_options[7], logfile_path);
	write_managed_path_option(base_content_managed_path_options[8], rom_path);
	write_managed_path_option(base_content_managed_path_options[9], rp9_path);
	write_managed_path_option(base_content_managed_path_options[10], saveimage_dir);
	write_managed_path_option(base_content_managed_path_options[11], savestate_dir);
	write_managed_path_option(base_content_managed_path_options[12], ripper_path);
	write_managed_path_option(base_content_managed_path_options[13], input_dir);
	write_managed_path_option(base_content_managed_path_options[14], screenshot_dir);
	write_managed_path_option(base_content_managed_path_options[15], nvram_dir);
	write_managed_path_option(base_content_managed_path_options[16], video_dir);
	write_managed_path_option(base_content_managed_path_options[17], themes_path);
	write_managed_path_option(base_content_managed_path_options[18], shaders_path);
	write_managed_path_option(base_content_managed_path_options[19], bezels_path);

	// Recent disk entries (these are used in the dropdown controls)
	_sntprintf(buffer, MAX_DPATH, "MRUDiskList=%zu\n", lstMRUDiskList.size());
	content += buffer;
	for (auto& i : lstMRUDiskList)
	{
		write_path_option("Diskfile", i);
	}

	// Recent CD entries (these are used in the dropdown controls)
	_sntprintf(buffer, MAX_DPATH, "MRUCDList=%zu\n", lstMRUCDList.size());
	content += buffer;
	for (auto& i : lstMRUCDList)
	{
		write_path_option("CDfile", i);
	}

	// Recent WHDLoad entries (these are used in the dropdown controls)
	// lstMRUWhdloadList
	_sntprintf(buffer, MAX_DPATH, "MRUWHDLoadList=%zu\n", lstMRUWhdloadList.size());
	content += buffer;
	for (auto& i : lstMRUWhdloadList)
	{
		write_path_option("WHDLoadfile", i);
	}
	
	return replace_file_contents(amiberry_conf_file, content);
}

// Never throws: a save that cannot build the file (out of memory) fails
// like one that cannot write it, for the GUI's event handlers and the
// native API alike.
bool save_amiberry_settings_with_result()
{
	try {
		return write_amiberry_settings();
	} catch (...) {
		write_log("Could not build the settings file '%s'\n", amiberry_conf_file.c_str());
		return false;
	}
}

void save_amiberry_settings()
{
	(void)save_amiberry_settings_with_result();
}

void get_string(FILE* f, char* dst, const int size)
{
	char buffer[MAX_DPATH];
	fgets(buffer, MAX_DPATH, f);
	auto i = strlen(buffer);
	while (i > 0 && (buffer[i - 1] == '\t' || buffer[i - 1] == ' '
		|| buffer[i - 1] == '\r' || buffer[i - 1] == '\n'))
		buffer[--i] = '\0';
	strncpy(dst, buffer, size);
}

static void trim_wsa(char* s)
{
	/* Delete trailing whitespace.  */
	auto len = strlen(s);
	while (len > 0 && strcspn(s + len - 1, "\t \r\n") == 0)
		s[--len] = '\0';
}

static bool parse_shader_parameter_setting(const char* value)
{
	const std::string serialized(value);
	const auto target_end = serialized.find('|');
	const auto shader_end = target_end == std::string::npos
		? std::string::npos
		: serialized.find('|', target_end + 1);
	const auto name_end = shader_end == std::string::npos
		? std::string::npos
		: serialized.find('|', shader_end + 1);
	if (target_end == std::string::npos || target_end == 0
		|| shader_end == std::string::npos || shader_end == target_end + 1
		|| name_end == std::string::npos || name_end == shader_end + 1
		|| name_end + 1 >= serialized.size())
	{
		return false;
	}

	const auto target = serialized.substr(0, target_end);
	if (target != "native" && target != "rtg")
		return false;

	const bool rtg = target == "rtg";
	const auto shader = serialized.substr(target_end + 1, shader_end - target_end - 1);
	const auto name = serialized.substr(shader_end + 1, name_end - shader_end - 1);
	const auto value_string = serialized.substr(name_end + 1);
	try
	{
		size_t consumed = 0;
		const float parameter_value = std::stof(value_string, &consumed);
		if (consumed != value_string.size() || !std::isfinite(parameter_value))
			return false;

		auto& parameters = amiberry_options.shader_parameters;
		const auto existing = std::find_if(parameters.begin(), parameters.end(),
			[&](const amiberry_shader_parameter& parameter) {
				return parameter.rtg == rtg && parameter.shader == shader && parameter.name == name;
			});
		if (existing != parameters.end())
			existing->value = parameter_value;
		else
			parameters.push_back({rtg, shader, name, parameter_value});
		return true;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

static bool parse_base_content_path_line(const char* path, char* linea, std::string& value_out)
{
	char line_copy[CONFIG_BLEN];
	TCHAR option[CONFIG_BLEN], value[CONFIG_BLEN];
	char configured_base_path[MAX_DPATH];

	strncpy(line_copy, linea, CONFIG_BLEN - 1);
	line_copy[CONFIG_BLEN - 1] = '\0';

	if (!cfgfile_separate_linea(path, line_copy, option, value))
		return false;

	configured_base_path[0] = '\0';
	if (!cfgfile_string(option, value, "base_content_path", configured_base_path, sizeof configured_base_path))
		return false;

	target_resolve_relative_path(configured_base_path, sizeof configured_base_path);
	value_out = normalize_path_string(configured_base_path);
	return true;
}

static bool parse_managed_path_option_line(const char* path, char* linea, managed_path_option_line& line_out)
{
	char line_copy[CONFIG_BLEN];
	TCHAR option[CONFIG_BLEN], value[CONFIG_BLEN];
	char configured_path[MAX_DPATH];

	strncpy(line_copy, linea, CONFIG_BLEN - 1);
	line_copy[CONFIG_BLEN - 1] = '\0';

	if (!cfgfile_separate_linea(path, line_copy, option, value))
		return false;

	const auto* descriptor = find_base_content_managed_path_option(option);
	if (descriptor == nullptr)
		return false;

	configured_path[0] = '\0';
	if (!cfgfile_string(option, value, descriptor->name, configured_path, sizeof configured_path))
		return false;

	line_out.descriptor = descriptor;
	target_resolve_relative_path(configured_path, sizeof configured_path);
	line_out.value = normalize_path_string(configured_path);
	return true;
}

static bool is_settings_path_option(const TCHAR* option)
{
	static const TCHAR* const path_options[] = {
		_T("retroarch_config"), _T("floppy_sounds_dir"), _T("plugins_dir"), _T("cd_path"),
		_T("Diskfile"), _T("CDfile"), _T("WHDLoadfile"),
	};
	for (const auto* path_option : path_options)
	{
		if (_tcscmp(option, path_option) == 0)
			return true;
	}
	return find_base_content_managed_path_option(option) != nullptr;
}

static int parse_amiberry_settings_line(const char *path, char *linea)
{
	TCHAR option[CONFIG_BLEN], value[CONFIG_BLEN];
	int numROMs, numDisks, numCDs;
	char tmpFile[MAX_DPATH];
	TCHAR legacy_cd_path[MAX_DPATH];
	TCHAR legacy_cd_path_option[CONFIG_BLEN];
	int ret = 0;
	std::string configured_base_path;

#ifdef LIBRETRO
	// libretro: ignore base_content_path entries from amiberry.conf — see the
	// per-option skip block below for full rationale. base_content_path is handled
	// before the option/value split so it gets its own early skip here.
	if (parse_base_content_path_line(path, linea, configured_base_path))
		return 1;
#else
	if (parse_base_content_path_line(path, linea, configured_base_path))
	{
		set_base_content_path(configured_base_path);
		return 1;
	}
#endif

	if (!cfgfile_separate_linea(path, linea, option, value))
		return 0;
	if (is_settings_path_option(option))
		target_resolve_relative_path(value, CONFIG_BLEN);

	if (cfgfile_string(option, value, "Diskfile", tmpFile, sizeof tmpFile))
	{
		auto* const f = uae_fopen(tmpFile, "rbe");
		if (f != nullptr)
		{
			fclose(f);
			lstMRUDiskList.emplace_back(tmpFile);
			ret = 1;
		}
	}
	else if (cfgfile_string(option, value, "CDfile", tmpFile, sizeof tmpFile))
	{
		auto* const f = uae_fopen(tmpFile, "rbe");
		if (f != nullptr)
		{
			fclose(f);
			lstMRUCDList.emplace_back(tmpFile);
			ret = 1;
		}
	}
	else if (cfgfile_string(option, value, "WHDLoadfile", tmpFile, sizeof tmpFile))
	{
		auto* const f = uae_fopen(tmpFile, "rbe");
		if (f != nullptr)
		{
			fclose(f);
			lstMRUWhdloadList.emplace_back(tmpFile);
			ret = 1;
		}
	}
	else
	{
		_sntprintf(legacy_cd_path_option, sizeof legacy_cd_path_option / sizeof(TCHAR), _T("%s.cd_path"), TARGET_NAME);
#ifdef LIBRETRO
		// libretro: ignore path-override entries from amiberry.conf. All host paths
		// in libretro builds are derived from AMIBERRY_HOME_DIR (frontend save_dir),
		// so saved standalone path overrides — typically pointing at $HOME/Amiberry —
		// must not be allowed to leak in via load_amiberry_settings(). The next save
		// rewrites the file without these lines. See get_home_directory() in this
		// file and libretro/libretro.cpp::sync_amiberry_home_dir_from_frontend.
		static const TCHAR* const libretro_skipped_path_options[] = {
			_T("config_path"), _T("controllers_path"), _T("retroarch_config"),
			_T("whdboot_path"), _T("whdload_arch_path"), _T("floppy_path"),
			_T("harddrive_path"), _T("cdrom_path"), _T("cd_path"),
			_T("logfile_path"), _T("rom_path"), _T("rp9_path"),
			_T("floppy_sounds_dir"), _T("saveimage_dir"), _T("savestate_dir"),
			_T("ripper_path"), _T("inputrecordings_dir"), _T("screenshot_dir"),
			_T("nvram_dir"), _T("plugins_dir"), _T("video_dir"),
			_T("themes_path"), _T("shaders_path"), _T("bezels_path"),
		};
		for (const auto* skipped : libretro_skipped_path_options) {
			if (_tcscmp(option, skipped) == 0)
				return 1;
		}
		if (_tcscmp(option, legacy_cd_path_option) == 0)
			return 1;
#endif
		ret |= cfgfile_string(option, value, "config_path", config_path);
		ret |= cfgfile_string(option, value, "controllers_path", controllers_path);
		ret |= cfgfile_string(option, value, "retroarch_config", retroarch_file);
		ret |= cfgfile_string(option, value, "whdboot_path", whdboot_path);
		ret |= cfgfile_string(option, value, "whdload_arch_path", whdload_arch_path);
		ret |= cfgfile_string(option, value, "floppy_path", floppy_path);
		ret |= cfgfile_string(option, value, "harddrive_path", harddrive_path);
		ret |= cfgfile_string(option, value, "cdrom_path", cdrom_path);
		if (cfgfile_string(option, value, _T("cd_path"), legacy_cd_path, sizeof legacy_cd_path)
			|| cfgfile_string(option, value, legacy_cd_path_option, legacy_cd_path, sizeof legacy_cd_path))
		{
			cdrom_path = legacy_cd_path;
			ret = 1;
		}
		ret |= cfgfile_string(option, value, "logfile_path", logfile_path);
		ret |= cfgfile_string(option, value, "rom_path", rom_path);
		ret |= cfgfile_string(option, value, "rp9_path", rp9_path);
		std::string configured_floppy_sounds_dir;
		if (cfgfile_string(option, value, "floppy_sounds_dir", configured_floppy_sounds_dir))
		{
			if (is_computed_floppy_sounds_dir(configured_floppy_sounds_dir))
			{
				legacy_migration_state.settings_rewrite_needed = true;
			}
			else
			{
				floppy_sounds_dir = configured_floppy_sounds_dir;
				floppy_sounds_dir_is_default = false;
			}
			ret = 1;
		}
		ret |= cfgfile_string(option, value, "saveimage_dir", saveimage_dir);
		ret |= cfgfile_string(option, value, "savestate_dir", savestate_dir);
		ret |= cfgfile_string(option, value, "ripper_path", ripper_path);
		ret |= cfgfile_string(option, value, "inputrecordings_dir", input_dir);
		ret |= cfgfile_string(option, value, "screenshot_dir", screenshot_dir);
		ret |= cfgfile_string(option, value, "nvram_dir", nvram_dir);
	{
		std::string loaded_plugins_dir;
		if (cfgfile_string(option, value, "plugins_dir", loaded_plugins_dir)) {
			plugins_dir = is_valid_plugins_override(loaded_plugins_dir)
				? normalize_path_string(loaded_plugins_dir) : std::string{};
			ret = 1;
		}
	}
		ret |= cfgfile_string(option, value, "video_dir", video_dir);
		ret |= cfgfile_string(option, value, "themes_path", themes_path);
		ret |= cfgfile_string(option, value, "shaders_path", shaders_path);
		ret |= cfgfile_string(option, value, "bezels_path", bezels_path);
		// NOTE: amiberry_config is a "read only", i.e. it's not written in
		// save_amiberry_settings(). It's purpose is to provide -o amiberry_config=path
		// command line option.
		ret |= cfgfile_string(option, value, "amiberry_config", amiberry_conf_file);
		bool relative_paths_enabled = relativepaths != 0;
		if (cfgfile_yesno(option, value, "relative_paths", &relative_paths_enabled))
		{
#ifndef AMIBERRY_IOS
			relativepaths = relative_paths_enabled ? 1 : 0;
#endif
			ret = 1;
		}
		ret |= cfgfile_intval(option, value, "ROMs", &numROMs, 1);
		ret |= cfgfile_intval(option, value, "MRUDiskList", &numDisks, 1);
		ret |= cfgfile_intval(option, value, "MRUCDList", &numCDs, 1);
		ret |= cfgfile_yesno(option, value, "Quickstart", &amiberry_options.quickstart_start);
		ret |= cfgfile_yesno(option, value, "read_config_descriptions", &amiberry_options.read_config_descriptions);
		if (_tcscmp(option, _T("config_group_expanded")) == 0 && value[0])
		{
			auto& groups = amiberry_options.expanded_config_groups;
			if (std::find(groups.begin(), groups.end(), value) == groups.end())
				groups.emplace_back(value);
			ret = 1;
		}
		ret |= cfgfile_yesno(option, value, "write_logfile", &amiberry_options.write_logfile);
		ret |= cfgfile_intval(option, value, "default_line_mode", &amiberry_options.default_line_mode, 1);
		// Sanitize at the parse boundary: cfgfile_floatval stores the raw
		// _tcstod result, so a hand-edited "nan" would otherwise reach (and be
		// re-persisted from) the option verbatim. Seeding the local with the
		// current value keeps the option untouched on non-matching lines; the
		// clamp maps non-finite input to the stock 100%.
		float parsed_gui_layout_scale = amiberry_options.gui_layout_scale_percent;
		ret |= cfgfile_floatval(option, value, "gui_layout_scale", &parsed_gui_layout_scale);
		amiberry_options.gui_layout_scale_percent = clamp_gui_layout_scale_percent(parsed_gui_layout_scale);
		ret |= cfgfile_yesno(option, value, "rctrl_as_ramiga", &amiberry_options.rctrl_as_ramiga);
		ret |= cfgfile_intval(option, value, "macos_left_command_q", &amiberry_options.macos_left_command_q, 1);
		ret |= cfgfile_yesno(option, value, "gui_joystick_control", &amiberry_options.gui_joystick_control);
		ret |= cfgfile_intval(option, value, "input_default_mouse_speed", &amiberry_options.input_default_mouse_speed, 1);
		ret |= cfgfile_yesno(option, value, "input_keyboard_as_joystick_stop_keypresses", &amiberry_options.input_keyboard_as_joystick_stop_keypresses);
		ret |= cfgfile_string(option, value, "default_open_gui_key", amiberry_options.default_open_gui_key, sizeof amiberry_options.default_open_gui_key);
		ret |= cfgfile_string(option, value, "default_quit_key", amiberry_options.default_quit_key, sizeof amiberry_options.default_quit_key);
		ret |= cfgfile_string(option, value, "default_ar_key", amiberry_options.default_ar_key, sizeof amiberry_options.default_ar_key);
		ret |= cfgfile_string(option, value, "default_fullscreen_toggle_key", amiberry_options.default_fullscreen_toggle_key, sizeof amiberry_options.default_fullscreen_toggle_key);
		ret |= cfgfile_string(option, value, "default_screenshot_key", amiberry_options.default_screenshot_key, sizeof amiberry_options.default_screenshot_key);
		ret |= cfgfile_yesno(option, value, "default_horizontal_centering", &amiberry_options.default_horizontal_centering);
		ret |= cfgfile_yesno(option, value, "default_vertical_centering", &amiberry_options.default_vertical_centering);
		ret |= cfgfile_intval(option, value, "default_scaling_method", &amiberry_options.default_scaling_method, 1);
		ret |= cfgfile_intval(option, value, "default_gfx_autoresolution", &amiberry_options.default_gfx_autoresolution, 1);
		ret |= cfgfile_yesno(option, value, "perf_log", &amiberry_options.perf_log);
		ret |= cfgfile_yesno(option, value, "slow_host_warning", &amiberry_options.slow_host_warning);
		ret |= cfgfile_yesno(option, value, "use_adpf", &amiberry_options.use_adpf);
		ret |= cfgfile_yesno(option, value, "default_disable_cycle_exact", &amiberry_options.default_disable_cycle_exact);
		ret |= cfgfile_intval(option, value, "default_quickstart_compatibility", &amiberry_options.default_quickstart_compatibility, 1);
		ret |= cfgfile_yesno(option, value, "default_correct_aspect_ratio", &amiberry_options.default_correct_aspect_ratio);
		ret |= cfgfile_yesno(option, value, "default_auto_height", &amiberry_options.default_auto_crop);
		ret |= cfgfile_yesno(option, value, "default_auto_crop", &amiberry_options.default_auto_crop);
		ret |= cfgfile_yesno(option, value, "default_multithreaded_denise", &amiberry_options.default_multithreaded_denise);
		ret |= cfgfile_intval(option, value, "default_width", &amiberry_options.default_width, 1);
		ret |= cfgfile_intval(option, value, "default_height", &amiberry_options.default_height, 1);
		ret |= cfgfile_intval(option, value, "default_fullscreen_mode", &amiberry_options.default_fullscreen_mode, 1);
		amiberry_options.default_fullscreen_mode = amiberry_normalize_gfx_fullscreen_mode(
			amiberry_options.default_fullscreen_mode);
		ret |= cfgfile_intval(option, value, "default_stereo_separation", &amiberry_options.default_stereo_separation, 1);
		ret |= cfgfile_intval(option, value, "default_sound_volume", &amiberry_options.default_sound_volume, 1);
		ret |= cfgfile_intval(option, value, "default_sound_buffer", &amiberry_options.default_sound_buffer, 1);
		ret |= cfgfile_intval(option, value, "default_sound_frequency", &amiberry_options.default_sound_frequency, 1);
		ret |= cfgfile_intval(option, value, "default_joystick_deadzone", &amiberry_options.default_joystick_deadzone, 1);
		ret |= cfgfile_yesno(option, value, "default_retroarch_quit", &amiberry_options.default_retroarch_quit);
		ret |= cfgfile_yesno(option, value, "default_retroarch_menu", &amiberry_options.default_retroarch_menu);
		ret |= cfgfile_yesno(option, value, "default_retroarch_reset", &amiberry_options.default_retroarch_reset);
		ret |= cfgfile_yesno(option, value, "default_retroarch_vkbd", &amiberry_options.default_retroarch_vkbd);
		ret |= cfgfile_string(option, value, "default_controller1", amiberry_options.default_controller1, sizeof amiberry_options.default_controller1);
		ret |= cfgfile_string(option, value, "default_controller2", amiberry_options.default_controller2, sizeof amiberry_options.default_controller2);
		ret |= cfgfile_string(option, value, "default_controller3", amiberry_options.default_controller3, sizeof amiberry_options.default_controller3);
		ret |= cfgfile_string(option, value, "default_controller4", amiberry_options.default_controller4, sizeof amiberry_options.default_controller4);
		ret |= cfgfile_string(option, value, "default_mouse1", amiberry_options.default_mouse1, sizeof amiberry_options.default_mouse1);
		ret |= cfgfile_string(option, value, "default_mouse2", amiberry_options.default_mouse2, sizeof amiberry_options.default_mouse2);
		ret |= cfgfile_yesno(option, value, "default_whd_buttonwait", &amiberry_options.default_whd_buttonwait);
		ret |= cfgfile_yesno(option, value, "default_whd_showsplash", &amiberry_options.default_whd_showsplash);
		ret |= cfgfile_intval(option, value, "default_whd_configdelay", &amiberry_options.default_whd_configdelay, 1);
		ret |= cfgfile_yesno(option, value, "default_whd_writecache", &amiberry_options.default_whd_writecache);
		ret |= cfgfile_yesno(option, value, "default_whd_quit_on_exit", &amiberry_options.default_whd_quit_on_exit);
		ret |= cfgfile_yesno(option, value, "use_jst_instead_of_whd", &amiberry_options.use_jst_instead_of_whd);
		ret |= cfgfile_yesno(option, value, "disable_shutdown_button", &amiberry_options.disable_shutdown_button);
		ret |= cfgfile_yesno(option, value, "allow_display_settings_from_json", &amiberry_options.allow_display_settings_from_json);
		// Legacy key from when the WHDLoad booter database was XML-based. Accept old amiberry.conf files, but do not re-save under this name.
		ret |= cfgfile_yesno(option, value, "allow_display_settings_from_xml", &amiberry_options.allow_display_settings_from_json);
		ret |= cfgfile_intval(option, value, "default_soundcard", &amiberry_options.default_soundcard, 1);
		ret |= cfgfile_yesno(option, value, "default_onscreen_joystick", &amiberry_options.default_onscreen_joystick);
		ret |= cfgfile_yesno(option, value, "default_vkbd_enabled", &amiberry_options.default_vkbd_enabled);
		ret |= cfgfile_string(option, value, "default_vkbd_language", amiberry_options.default_vkbd_language, sizeof amiberry_options.default_vkbd_language);
		ret |= cfgfile_intval(option, value, "default_vkbd_transparency", &amiberry_options.default_vkbd_transparency, 1);
		ret |= cfgfile_string(option, value, _T("default_vkbd_toggle"), amiberry_options.default_vkbd_toggle, sizeof amiberry_options.default_vkbd_toggle);
		ret |= cfgfile_yesno(option, value, "default_vkbd_toggle_migrated", &amiberry_options.default_vkbd_toggle_migrated);
		// Legacy bitmap vkbd defaults. Accept old amiberry.conf files, but do not apply or re-save these.
		bool legacy_vkbd_bool;
		char legacy_vkbd_string[128];
		ret |= cfgfile_yesno(option, value, "default_vkbd_hires", &legacy_vkbd_bool);
		ret |= cfgfile_yesno(option, value, "default_vkbd_exit", &legacy_vkbd_bool);
		ret |= cfgfile_string(option, value, "default_vkbd_style", legacy_vkbd_string, sizeof legacy_vkbd_string);
		ret |= cfgfile_string(option, value, "gui_theme", amiberry_options.gui_theme, sizeof amiberry_options.gui_theme);
		ret |= cfgfile_string(option, value, "shader", amiberry_options.shader, sizeof amiberry_options.shader);
		ret |= cfgfile_string(option, value, "shader_rtg", amiberry_options.shader_rtg, sizeof amiberry_options.shader_rtg);
		if (_tcscmp(option, _T("shader_parameter")) == 0)
			ret |= parse_shader_parameter_setting(value) ? 1 : 0;
		ret |= cfgfile_yesno(option, value, "use_bezel", &amiberry_options.use_bezel);
		ret |= cfgfile_yesno(option, value, "use_custom_bezel", &amiberry_options.use_custom_bezel);
		ret |= cfgfile_string(option, value, "custom_bezel", amiberry_options.custom_bezel, sizeof amiberry_options.custom_bezel);
		ret |= cfgfile_intval(option, value, "update_check", &amiberry_options.update_check, 1);
		ret |= cfgfile_intval(option, value, "update_channel", &amiberry_options.update_channel, 1);
		ret |= cfgfile_string(option, value, "skipped_version", amiberry_options.skipped_version, sizeof amiberry_options.skipped_version);
		ret |= cfgfile_string(option, value, "last_update_check", amiberry_options.last_update_check, sizeof amiberry_options.last_update_check);
	}
	return ret;
}

static int parse_amiberry_cmd_line(int *argc, char* argv[], const bool remove_used_args)
{
	char arg_copy[CONFIG_BLEN];

	for (int i = 0; i < *argc; i++)
	{
		if (strncmp(argv[i], "-o", 3) == 0)
		{
			if (i >= *argc - 1)
			{
				// fail because option arg is missing
				return 0;
			}
			// Keep a copy to restore after parsing because settings parsing is destructive.
			strncpy(arg_copy, argv[i + 1], CONFIG_BLEN);
			arg_copy[CONFIG_BLEN - 1] = '\0';
			const bool is_amiberry_config_override = strncmp(arg_copy, "amiberry_config=", 16) == 0;
			if (!parse_amiberry_settings_line("<command line>", argv[i + 1]))
			{
				// fail because on cmd line we require correctly formatted setting in option arg
				return 0;
			}
			if (is_amiberry_config_override)
				amiberry_conf_file_overridden_from_cli = true;
			strcpy(argv[i + 1], arg_copy);
			if (!remove_used_args)
				continue;
			// shift all args after the found one by 2
			for (int j = i + 2; j < *argc; j++)
			{
				argv[j - 2] = argv[j];
			}
			// argc is now 2 items shorter ...
			*argc -= 2;
			// ... and we must read this index again because of the shifting we did
			i--;
		}
	}

	return 1;
}

static int get_env_dir( char * path, const char *path_template, const char *envname )
{
	int ret = 0;
	char *ep = getenv(envname);
	if( ep != nullptr) {
		_sntprintf(path, MAX_DPATH, path_template, ep );
		DIR* tdir = opendir(path);
		if (tdir) {
			closedir(tdir);
			ret = 1;
		}
	}
	return ret;
}

// Get the value of one of the XDG_*_HOME variables, as per the spec:
// https://specifications.freedesktop.org/basedir-spec/latest/
static std::string get_xdg_home(const char *var, const std::string& suffix)
{
	// If the variable is set explicitly, return its value
	const auto env_value = getenv(var);
	if (env_value != nullptr)
	{
		return { env_value };
	}

	// If HOME is set, construct the default value relative to it
	const auto home = getenv("HOME");
	if (home != nullptr)
	{
		return std::string(home) + suffix;
	}

	// Return "" so directory_exists will fail
	return { "" };
}

static std::string get_xdg_data_home()
{
	return get_xdg_home("XDG_DATA_HOME", "/.local/share");
}

static std::string get_xdg_config_home()
{
	return get_xdg_home("XDG_CONFIG_HOME", "/.config");
}

bool directory_exists(std::string directory, const std::string& sub_dir)
{
	if (directory.empty() || sub_dir.empty()) return false;
	directory += sub_dir;
	return my_existsdir(directory.c_str());
}

bool file_exists(const std::string& file)
{
	namespace fs = std::filesystem;
	std::error_code error;
	return fs::exists(host_path(file), error) && !error;
}

#ifdef _WIN32
static std::string get_windows_executable_directory()
{
	char exepath[MAX_DPATH];
	GetModuleFileNameA(NULL, exepath, MAX_DPATH);
	std::string dir(exepath);
	const auto last_sep = dir.find_last_of("\\/");
	if (last_sep != std::string::npos)
		dir = dir.substr(0, last_sep);
	return dir;
}
#endif

static std::string strip_filename_from_path(const std::string& path)
{
	const auto last_sep = path.find_last_of("\\/");
	if (last_sep == std::string::npos)
		return {};
	return normalize_path_string(path.substr(0, last_sep));
}

static std::string get_desktop_executable_directory()
{
#ifdef _WIN32
	return get_windows_executable_directory();
#elif defined(__MACH__)
	char exepath[MAX_DPATH];
	uint32_t size = sizeof exepath;
	if (_NSGetExecutablePath(exepath, &size) == 0)
		return strip_filename_from_path(exepath);
	return {};
#else
	if (const char* base_path = SDL_GetBasePath())
	{
		const auto executable_directory = normalize_path_string(base_path);
		if (!executable_directory.empty())
			return executable_directory;
	}

	char exepath[MAX_DPATH];
	const auto len = readlink("/proc/self/exe", exepath, sizeof exepath - 1);
	if (len > 0)
	{
		exepath[len] = '\0';
		return strip_filename_from_path(exepath);
	}

	return {};
#endif
}

struct installed_resource_roots
{
	std::string prefix;
	std::string data;
	std::string plugins;
};

static const char* get_configured_install_bindir()
{
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	return AMIBERRY_INSTALL_BINDIR;
#else
	return "";
#endif
}

static const char* get_configured_install_datadir()
{
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	return AMIBERRY_INSTALL_DATADIR;
#else
	return "";
#endif
}

static const char* get_configured_install_libdir()
{
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	return AMIBERRY_INSTALL_LIBDIR;
#else
	return "";
#endif
}

static const installed_resource_roots& get_relocated_installed_resource_roots()
{
	static const installed_resource_roots roots = []
	{
		installed_resource_roots result;
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
		auto executable_directory = std::filesystem::path(get_desktop_executable_directory()).lexically_normal();
		if (executable_directory.filename().empty())
			executable_directory = executable_directory.parent_path();
		const auto configured_bindir = std::filesystem::path(AMIBERRY_INSTALL_BINDIR).lexically_normal();
		if (executable_directory.empty() || configured_bindir.empty() || configured_bindir.is_absolute())
			return result;

		for (auto component = configured_bindir.end(); component != configured_bindir.begin();)
		{
			--component;
			if (*component == "." || component->empty())
				continue;
			if (*component == ".." || executable_directory.empty()
				|| executable_directory.filename() != *component)
				return result;
			executable_directory = executable_directory.parent_path();
		}
		if (executable_directory.empty())
			return result;

		result.prefix = normalize_path_string(executable_directory.string());
		const auto data_root = (executable_directory / AMIBERRY_INSTALL_DATADIR / "amiberry").lexically_normal();
		if (my_existsdir(data_root.string().c_str()))
			result.data = normalize_path_string(data_root.string());
		const auto plugins_root = (executable_directory / AMIBERRY_INSTALL_LIBDIR / "amiberry").lexically_normal();
		if (my_existsdir(plugins_root.string().c_str()))
			result.plugins = normalize_path_string(plugins_root.string());
#endif
		return result;
	}();
	return roots;
}

#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
static std::string get_relocated_installed_data_root()
{
	return get_relocated_installed_resource_roots().data;
}
#endif

static std::string get_portable_root_directory()
{
	const auto executable_directory = get_desktop_executable_directory();
	if (!executable_directory.empty())
		return executable_directory;

	return {};
}

static std::string get_portable_mode_marker_path()
{
#if defined(__MACH__) || defined(__ANDROID__)
	return {};
#else
	return join_path(get_portable_root_directory(), "amiberry.portable");
#endif
}

static bool is_portable_mode_enabled()
{
#if defined(__linux__) && !defined(LIBRETRO)
	if (get_linux_installation_kind() == linux_installation_kind::appimage)
		return false;
#endif
	const auto portable_marker = get_portable_mode_marker_path();
	if (portable_marker.empty())
		return false;

	return my_existsfile2(portable_marker.c_str());
}

bool get_portable_mode()
{
	return g_portable_mode;
}

#if !defined(__MACH__) && !defined(__ANDROID__)
bool can_toggle_portable_mode(std::string* reason_out)
{
#if defined(__linux__) && !defined(LIBRETRO)
	if (get_linux_installation_kind() == linux_installation_kind::appimage)
	{
		if (reason_out != nullptr)
			*reason_out = "AppImage mounts are read-only. Create a sibling '<AppImage>.home' directory before launch to keep Amiberry data beside the image.";
		return false;
	}
#endif
	const auto portable_root = get_portable_root_directory();
	if (portable_root.empty())
	{
		if (reason_out != nullptr)
			*reason_out = "Amiberry could not resolve the executable directory.";
		return false;
	}

	const auto marker = get_portable_mode_marker_path();
	if (marker.empty())
	{
		if (reason_out != nullptr)
			*reason_out = "Amiberry could not resolve the portable marker path.";
		return false;
	}

#ifdef _WIN32
	const bool can_write_portable_root = _access(portable_root.c_str(), 2) == 0;
#else
	const bool can_write_portable_root = access(portable_root.c_str(), W_OK) == 0;
#endif
	if (!can_write_portable_root)
	{
		if (reason_out != nullptr)
			*reason_out = "Amiberry cannot write to the application directory:\n\n" + portable_root;
		return false;
	}

	return true;
}

bool set_portable_mode(bool enable)
{
	if (!can_toggle_portable_mode(nullptr))
		return false;

	const auto marker = get_portable_mode_marker_path();
	if (marker.empty())
		return false;

	if (enable)
	{
		FILE* f = fopen(marker.c_str(), "w");
		if (!f)
			return false;
		fclose(f);
	}
	else
	{
		std::remove(marker.c_str());
	}
	g_portable_mode = enable;
	return true;
}
#endif

static std::string backup_path_for(const std::string& destination)
{
	const auto dot_pos = destination.find_last_of('.');
	return (dot_pos != std::string::npos)
		? destination.substr(0, dot_pos).append(".bak")
		: destination + ".bak";
}

static bool backup_file(const std::string& destination)
{
	if (!file_exists(destination))
		return false;

	write_log("Backup requested, renaming destination file %s to .bak\n", destination.c_str());
	const std::string new_filename = backup_path_for(destination);

	if (file_exists(new_filename))
		host_remove(new_filename.c_str());

	if (host_rename(destination.c_str(), new_filename.c_str()) < 0)
	{
		write_log("%s\n", strerror(errno));
		return false;
	}
	return true;
}

#ifndef LIBRETRO
#ifdef AMIBERRY_HAS_CURL
static size_t curl_write_file_cb(void* ptr, size_t size, size_t nmemb, void* userdata)
{
	auto* fp = static_cast<FILE*>(userdata);
	return fwrite(ptr, size, nmemb, fp);
}

static void ensure_curl_initialized()
{
	static std::once_flag s_curl_once;
	std::call_once(s_curl_once, []() {
		curl_global_init(CURL_GLOBAL_DEFAULT);
	});
}

// Installs a finished download over destination. std::filesystem::rename replaces an existing file in one step
// (also on Windows, where rename() refuses), so a good destination is never removed before its replacement is in
// place. When that fails the temporary file, which only this download owns, is removed, a backup taken first is put
// back, and the failure is reported instead of a success that left the old file behind.
static bool install_downloaded_file(const std::string& tmp, const std::string& destination, const bool keep_backup)
{
	if (!file_exists(tmp))
		return false;

	const bool backed_up = keep_backup && backup_file(destination);

	write_log("Renaming downloaded temporary file %s to final destination\n", tmp.c_str());
	std::error_code error;
	std::filesystem::rename(host_path(tmp), host_path(destination), error);
	if (!error)
		return true;

	write_log("Could not install %s as %s: %s\n", tmp.c_str(), destination.c_str(), error.message().c_str());
	host_remove(tmp.c_str());
	if (backed_up)
	{
		std::error_code restore_error;
		std::filesystem::rename(host_path(backup_path_for(destination)), host_path(destination), restore_error);
		if (restore_error)
			write_log("Could not restore %s: %s\n", destination.c_str(), restore_error.message().c_str());
	}
	return false;
}

bool download_file(const std::string& source, const std::string& destination, bool keep_backup)
{
	ensure_curl_initialized();

	auto tmp = destination;
	tmp = tmp.append(".tmp");

	if (file_exists(tmp))
	{
		write_log("Existing file found, removing %s\n", tmp.c_str());
		if (host_remove(tmp.c_str()) < 0)
		{
			write_log(strerror(errno));
			write_log("\n");
		}
	}

	FILE* fp = host_fopen(tmp.c_str(), "wb");
	if (!fp)
	{
		write_log("Failed to open temporary file for writing: %s\n", tmp.c_str());
		return false;
	}

	CURL* curl = curl_easy_init();
	if (!curl)
	{
		write_log("Failed to initialize libcurl\n");
		fclose(fp);
		return false;
	}

	std::string ca_error;
	if (!apply_effective_ca_bundle_to_curl(curl, &ca_error))
	{
		write_log("Failed to configure libcurl CA bundle: %s\n", ca_error.c_str());
		curl_easy_cleanup(curl);
		fclose(fp);
		host_remove(tmp.c_str());
		return false;
	}

	curl_easy_setopt(curl, CURLOPT_URL, source.c_str());
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "Amiberry");
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);

	const CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);
	fclose(fp);

	if (res != CURLE_OK)
	{
		write_log("Download failed: %s (URL: %s)\n", curl_easy_strerror(res), source.c_str());
		host_remove(tmp.c_str());
		return false;
	}

	return install_downloaded_file(tmp, destination, keep_backup);
}

struct download_progress_ctx
{
	std::function<bool(int64_t, int64_t)> progress_cb;
	std::atomic<bool>* cancel_flag = nullptr;
};

static int download_progress_callback(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t)
{
	auto* ctx = static_cast<download_progress_ctx*>(clientp);
	if (!ctx)
		return 0;
	if (ctx->cancel_flag && ctx->cancel_flag->load())
		return 1;
	if (ctx->progress_cb)
	{
		const bool should_cancel = ctx->progress_cb(static_cast<int64_t>(dlnow), static_cast<int64_t>(dltotal));
		if (should_cancel)
			return 1;
	}
	return 0;
}

bool download_file(const std::string& source, const std::string& destination, bool keep_backup,
	const std::function<bool(int64_t, int64_t)>& progress_cb, std::atomic<bool>* cancel_flag)
{
	ensure_curl_initialized();

	auto tmp = destination;
	tmp = tmp.append(".tmp");

	if (file_exists(tmp))
	{
		write_log("Existing file found, removing %s\n", tmp.c_str());
		if (host_remove(tmp.c_str()) < 0)
		{
			write_log(strerror(errno));
			write_log("\n");
		}
	}

	FILE* fp = host_fopen(tmp.c_str(), "wb");
	if (!fp)
	{
		write_log("Failed to open temporary file for writing: %s\n", tmp.c_str());
		return false;
	}

	CURL* curl = curl_easy_init();
	if (!curl)
	{
		write_log("Failed to initialize libcurl\n");
		fclose(fp);
		return false;
	}

	std::string ca_error;
	if (!apply_effective_ca_bundle_to_curl(curl, &ca_error))
	{
		write_log("Failed to configure libcurl CA bundle: %s\n", ca_error.c_str());
		curl_easy_cleanup(curl);
		fclose(fp);
		host_remove(tmp.c_str());
		return false;
	}

	download_progress_ctx pctx;
	pctx.progress_cb = progress_cb;
	pctx.cancel_flag = cancel_flag;

	curl_easy_setopt(curl, CURLOPT_URL, source.c_str());
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "Amiberry");
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, download_progress_callback);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

	const CURLcode res = curl_easy_perform(curl);
	curl_easy_cleanup(curl);
	fclose(fp);

	if (res != CURLE_OK)
	{
		write_log("Download failed: %s (URL: %s)\n", curl_easy_strerror(res), source.c_str());
		host_remove(tmp.c_str());
		return false;
	}

	return install_downloaded_file(tmp, destination, keep_backup);
}

// The skick346 helpers below download the RTB files from Aminet.
#else // !AMIBERRY_HAS_CURL (no curl on this platform)
#ifndef AMIBERRY_IOS
bool download_file(const std::string& source, const std::string& destination, bool keep_backup)
{
	write_log("download_file: not available (no CURL)\n");
	return false;
}

bool download_file(const std::string& source, const std::string& destination, bool keep_backup,
	const std::function<bool(int64_t, int64_t)>& progress_cb, std::atomic<bool>* cancel_flag)
{
	write_log("download_file: not available (no CURL)\n");
	return false;
}
#else
// iOS implements download_file() with NSURLSession in amiberry_download_ios.mm.
#endif // AMIBERRY_IOS
#endif // AMIBERRY_HAS_CURL
#else // LIBRETRO
bool download_file(const std::string& source, const std::string& destination, bool keep_backup)
{
	write_log("download_file: not available in libretro build\n");
	return false;
}

bool download_file(const std::string& source, const std::string& destination, bool keep_backup,
	const std::function<bool(int64_t, int64_t)>& progress_cb, std::atomic<bool>* cancel_flag)
{
	write_log("download_file: not available in libretro build\n");
	return false;
}

// The skick346 helpers above download the RTB files from Aminet.
#endif // LIBRETRO

#ifdef AMIBERRY_IOS
// iOS .app bundles are flat: the executable sits at the bundle root.
// Returns the bundle root directory (e.g. /path/to/MyApp.app).
static std::string get_ios_app_bundle_directory()
{
	char exepath[MAX_DPATH];
	uint32_t size = sizeof exepath;
	if (_NSGetExecutablePath(exepath, &size) == 0)
	{
		const std::string path(exepath);
		const size_t last_slash = path.rfind('/');
		if (last_slash != std::string::npos)
			return path.substr(0, last_slash);
	}
	return {};
}
#endif

// this is where the required assets are stored, like fonts, icons, etc.
std::string get_data_directory(bool portable_mode)
{
#ifdef AMIBERRY_IOS
	return get_ios_app_bundle_directory() + "/data/";
#elif defined(AMIBERRY_MACOS)
	char exepath[MAX_DPATH];
	uint32_t size = sizeof exepath;
	std::string directory;
	if (_NSGetExecutablePath(exepath, &size) == 0)
	{
		size_t last_slash_idx = string(exepath).rfind('/');
		if (std::string::npos != last_slash_idx)
		{
			directory = string(exepath).substr(0, last_slash_idx);
		}
		last_slash_idx = directory.rfind('/');
		if (std::string::npos != last_slash_idx)
		{
			directory = directory.substr(0, last_slash_idx);
		}
	}
	return directory + "/Resources/data/";
#elif defined(__ANDROID__)
    return prefix_with_application_directory_path("data/");
#elif defined(_WIN32)
	{
		// Use the executable's directory, not getcwd(), because file associations
		// and shortcuts can launch the app with an arbitrary working directory.
		return get_windows_executable_directory() + "\\data\\";
	}
#else
	if (portable_mode)
	{
		const auto portable_root = get_portable_root_directory();
		write_log("Portable mode: Setting data directory relative to executable path: %s\n", portable_root.c_str());
		return join_path(portable_root, "data");
	}

	const auto env_data_dir = getenv("AMIBERRY_DATA_DIR");

	if (env_data_dir != nullptr && my_existsdir(env_data_dir))
	{
		write_log("Using data directory from AMIBERRY_DATA_DIR: %s\n", env_data_dir);
		return {env_data_dir};
	}

	const auto& installed_roots = get_relocated_installed_resource_roots();
	if (!installed_roots.data.empty() && directory_exists(installed_roots.data, "/data"))
	{
		write_log("Using relocated data directory from %s\n", installed_roots.data.c_str());
		return join_path(installed_roots.data, "data");
	}

	if (directory_exists(AMIBERRY_DATADIR, "/data"))
	{
		write_log("Using data directory from " AMIBERRY_DATADIR "\n");
		return std::string(AMIBERRY_DATADIR) + "/data/";
	}

	const auto executable_directory = get_desktop_executable_directory();
	if (directory_exists(executable_directory, "/data"))
	{
		write_log("Using data directory from executable path: %s\n", executable_directory.c_str());
		return join_path(executable_directory, "data");
	}

	write_log("Unable to resolve a usable data directory.\n");
	return {};
#endif
}

// This path wil be used to create most of the user-specific files and directories
// Kickstart ROMs, HDD images, Floppy images will live under this directory
#ifdef AMIBERRY_MACOS
static std::string get_default_macos_content_root()
{
	const auto user_home_dir = getenv("HOME");
	if (user_home_dir == nullptr || user_home_dir[0] == '\0')
		return {};

	return normalize_path_string(std::string(user_home_dir) + "/Documents/Amiberry");
}
#endif

#ifdef _WIN32
static std::string get_default_windows_content_root()
{
	const auto user_home_dir = getenv("USERPROFILE");
	if (user_home_dir == nullptr || user_home_dir[0] == '\0')
		return {};

	return normalize_path_string(std::string(user_home_dir) + "\\Amiberry");
}
#endif

static std::string get_default_posix_content_root()
{
	const auto user_home_dir = getenv("HOME");
	if (user_home_dir == nullptr || user_home_dir[0] == '\0')
		return {};

	return normalize_path_string(std::string(user_home_dir) + "/Amiberry");
}

std::string get_home_directory(const bool portable_mode)
{
#ifdef LIBRETRO
	// libretro: never fall back to a host home dir on any platform. The libretro shim
	// must always provide AMIBERRY_HOME_DIR (see libretro/libretro.cpp::
	// sync_amiberry_home_dir_from_frontend). If it's unset, the frontend has not
	// configured a system/save directory and we must not create files in the user's
	// home tree. Returning empty causes init_amiberry_dirs() to leave host paths
	// empty and create_missing_amiberry_folders() to skip directory creation.
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
		{
			write_log("libretro: Using home directory from AMIBERRY_HOME_DIR: %s\n", env_home_dir);
			return { env_home_dir };
		}
		write_log("libretro: AMIBERRY_HOME_DIR not set — refusing to fall back to host home dir\n");
		return {};
	}
#endif
#if defined(AMIBERRY_IOS)
	// iOS: sandboxed Documents directory, similar to Android
	const auto user_home_dir = getenv("HOME");
	if (user_home_dir != nullptr && user_home_dir[0] != '\0')
	{
		write_log("iOS: Using home directory %s/Documents/Amiberry\n", user_home_dir);
		return normalize_path_string(std::string(user_home_dir) + "/Documents/Amiberry");
	}
	return {};
#elif defined(__ANDROID__)
	const char* path = SDL_GetAndroidExternalStoragePath();
	if (path) {
		std::string home(path);
		home += "/";
		return home;
	}
	return prefix_with_application_directory_path("");
#elif defined(_WIN32)
	if (portable_mode)
	{
		write_log("Portable mode: Setting home directory to executable path\n");
		return get_windows_executable_directory();
	}
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
		{
			write_log("Using home directory from AMIBERRY_HOME_DIR: %s\n", env_home_dir);
			return { env_home_dir };
		}
		const auto default_home_dir = get_default_windows_content_root();
		if (!default_home_dir.empty())
		{
			// Keep path discovery side-effect free so migrated/customized setups do not recreate default folders.
			write_log("Using home directory from %%USERPROFILE%%\\Amiberry\n");
			return default_home_dir;
		}
		write_log("Fallback: Setting home directory to executable path\n");
		return get_windows_executable_directory();
	}
#endif
#ifdef AMIBERRY_MACOS
	// macOS: check AMIBERRY_HOME_DIR first, then default to ~/Documents/Amiberry.
	// Keep path discovery side-effect free so migrated setups do not recreate legacy folders.
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
		{
			write_log("macOS: Using home directory from AMIBERRY_HOME_DIR: %s\n", env_home_dir);
			return { env_home_dir };
		}
		const auto default_home_dir = get_default_macos_content_root();
		if (!default_home_dir.empty())
		{
			write_log("macOS: Using home directory %s\n", default_home_dir.c_str());
			return default_home_dir;
		}
	}
#endif
	if (portable_mode)
	{
		write_log("Portable mode: Setting home directory to executable path\n");
		return get_portable_root_directory();
	}

	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");

	// 1: Check if the $AMIBERRY_HOME_DIR ENV variable is set
	if (env_home_dir != nullptr && env_home_dir[0] != '\0')
	{
		// If the ENV variable is set, use it
		write_log("Using home directory from AMIBERRY_HOME_DIR: %s\n", env_home_dir);
		return { env_home_dir };
	}
	// 2: Check $HOME/Amiberry
	const auto default_home_dir = get_default_posix_content_root();
	if (!default_home_dir.empty())
	{
		// Keep path discovery side-effect free so migrated/customized setups do not recreate default folders.
		write_log("Using home directory from $HOME/Amiberry\n");
		return default_home_dir;
	}

	// 3: Fallback to the executable directory when no user home is available.
	const auto portable_root = get_portable_root_directory();
	write_log("Fallback: Setting home directory to executable path\n");
	return portable_root;
}

// The location of .uae configurations
std::string get_config_directory(bool portable_mode)
{
#ifdef LIBRETRO
	// libretro: never fall back to host home dir on any platform. See get_home_directory().
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
			return join_path(env_home_dir, get_configurations_directory_name());
		return {};
	}
#endif
#ifdef AMIBERRY_IOS
	return join_path(get_home_directory(false), "Configurations");
#elif defined(AMIBERRY_MACOS)
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
			return normalize_path_string(std::string(env_home_dir) + "/Configurations");

		const auto default_home_dir = get_default_macos_content_root();
		if (!default_home_dir.empty())
			return join_path(default_home_dir, "Configurations");

		return {};
	}
#elif defined(_WIN32)
	if (portable_mode)
	{
		write_log("Portable mode: Setting config directory to executable path\n");
		return normalize_path_string(get_windows_executable_directory() + "\\" + get_configurations_directory_name());
	}
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
			return normalize_path_string(std::string(env_home_dir) + "\\Configurations");

		const auto default_home_dir = get_default_windows_content_root();
		if (!default_home_dir.empty())
			return normalize_path_string(default_home_dir + "\\Configurations");
		return normalize_path_string(get_windows_executable_directory() + "\\" + get_configurations_directory_name());
	}
#elif defined(__ANDROID__)
	const char* path = SDL_GetAndroidExternalStoragePath();
	if (path) {
		auto config_dir = join_path(path, get_configurations_directory_name());
		return fix_trailing(config_dir);
	}
	return prefix_with_application_directory_path(std::string(get_configurations_directory_name()) + "/");
#else
	if (portable_mode)
	{
		write_log("Portable mode: Setting config directory to executable path\n");
		return join_path(get_portable_root_directory(), get_configurations_directory_name());
	}

	const auto env_conf_dir = getenv("AMIBERRY_CONFIG_DIR");
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");

	// 1: Check if the $AMIBERRY_CONFIG_DIR ENV variable is set
	if (env_conf_dir != nullptr && env_conf_dir[0] != '\0')
	{
		// If the ENV variable is set, use it
		write_log("Using config directory from AMIBERRY_CONFIG_DIR: %s\n", env_conf_dir);
		return { env_conf_dir };
	}
	// 2: Check if the $AMIBERRY_HOME_DIR ENV variable is set
	if (env_home_dir != nullptr && env_home_dir[0] != '\0')
		return join_path(env_home_dir, get_configurations_directory_name());

	// 2: Check $HOME/Amiberry/Configurations
	const auto default_home_dir = get_default_posix_content_root();
	if (!default_home_dir.empty())
		return join_path(default_home_dir, get_configurations_directory_name());

	// 3: Fallback to the executable directory when $HOME is unavailable.
	write_log("Using config directory from executable path\n");
	return join_path(get_portable_root_directory(), get_configurations_directory_name());
#endif
}

// Plugin locations are searched in get_plugin_search_paths(). The bundled or
// system directory remains separate from the writable per-user directory.
static std::string get_compiled_system_plugins_directory()
{
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	return my_existsdir(AMIBERRY_LIBDIR) ? AMIBERRY_LIBDIR : std::string{};
#else
	return {};
#endif
}

#if defined(LIBRETRO) || defined(AMIBERRY_IOS) || defined(AMIBERRY_MACOS) || defined(__ANDROID__) || defined(_WIN32)
static std::string get_system_plugins_directory()
{
#ifdef LIBRETRO
	const auto env_plugins_dir = getenv("AMIBERRY_PLUGINS_DIR");
	if (env_plugins_dir != nullptr && env_plugins_dir[0] != '\0')
		return { env_plugins_dir };
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	return env_home_dir != nullptr && env_home_dir[0] != '\0'
		? join_path(env_home_dir, "plugins") : std::string{};
#elif defined(AMIBERRY_IOS)
	return {};
#elif defined(AMIBERRY_MACOS)
	char exepath[MAX_DPATH];
	uint32_t size = sizeof exepath;
	if (_NSGetExecutablePath(exepath, &size) != 0)
		return {};
	return join_path(std::filesystem::path(exepath).parent_path().parent_path().string(), "Resources/plugins");
#elif defined(__ANDROID__)
	return prefix_with_application_directory_path("plugins/");
#elif defined(_WIN32)
	return get_windows_executable_directory() + "\\plugins";
#endif
}
#endif

static std::string get_legacy_system_plugins_directory()
{
	if (g_portable_mode)
		return {};

#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
	return AMIBERRY_LIBDIR;
#else
	return get_system_plugins_directory();
#endif
}

bool user_plugins_supported()
{
#if defined(MACOS_APP_STORE) || defined(AMIBERRY_IOS) || defined(__ANDROID__)
	return false;
#else
	return true;
#endif
}

std::string get_user_plugins_path()
{
	if (!user_plugins_supported())
		return {};

	if (g_portable_mode)
		return join_path(get_portable_root_directory(), "plugins");
#ifdef LIBRETRO
	return get_system_plugins_directory();
#elif defined(AMIBERRY_MACOS)
	const auto user_home_dir = getenv("HOME");
	return user_home_dir != nullptr && user_home_dir[0] != '\0'
		? normalize_path_string(std::string(user_home_dir) + "/Library/Application Support/Amiberry/Plugins") : std::string{};
#elif defined(_WIN32)
	const auto local_app_data = getenv("LOCALAPPDATA");
	return local_app_data != nullptr && local_app_data[0] != '\0'
		? normalize_path_string(std::string(local_app_data) + "\\Amiberry\\plugins") : std::string{};
#else
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	if (env_home_dir != nullptr && env_home_dir[0] != '\0')
		return join_path(env_home_dir, "plugins");
	return join_path(get_default_posix_content_root(), "plugins");
#endif
}

static bool is_macos_bundled_plugins_path(const std::string& path)
{
#ifdef AMIBERRY_MACOS
	const auto normalized = lowercase_path_for_compare(path);
	const auto marker = std::string(".app/contents/resources/plugins");
	return normalized.size() >= marker.size()
		&& normalized.compare(normalized.size() - marker.size(), marker.size(), marker) == 0;
#else
	return false;
#endif
}

static bool is_valid_plugins_override(const std::string& path)
{
	if (path.empty() || g_portable_mode
		|| path_strings_match(path, get_user_plugins_path())
		|| path_strings_match(path, get_relocated_installed_resource_roots().plugins)
		|| is_macos_bundled_plugins_path(path))
		return false;

	const auto legacy_system_plugins = get_legacy_system_plugins_directory();
#ifdef _WIN32
	// Windows paths are case-insensitive; match only the old computed default,
	// the executable's sibling plugins folder.
	if (path_strings_match_case_insensitive(path, legacy_system_plugins))
		return false;
#else
	if (path_strings_match(path, legacy_system_plugins))
		return false;
#endif
	return true;
}

static void append_unique_path_candidate(std::vector<std::string>& candidates, const std::string& candidate);

#ifdef _WIN32
// "Install plugin…" moves a loaded DLL aside as <name>.dll.old (a DLL in use
// cannot be replaced, but it can be renamed). Remove those at the next start,
// when no process of ours holds them any more.
static void remove_stale_user_plugin_backups()
{
	const auto user_plugins_path = get_user_plugins_path();
	if (user_plugins_path.empty())
		return;

	std::error_code ec;
	for (std::filesystem::directory_iterator it(user_plugins_path, ec), end; !ec && it != end; it.increment(ec))
	{
		const auto filename = it->path().filename().string();
		if (filename.size() > 8 && filename.compare(filename.size() - 8, 8, ".dll.old") == 0)
		{
			std::error_code remove_ec;
			std::filesystem::remove(it->path(), remove_ec);
		}
	}
}
#endif

std::vector<std::string> get_plugin_search_paths()
{
	std::vector<std::string> candidates;
	if (g_portable_mode) {
		append_unique_path_candidate(candidates, get_user_plugins_path());
	} else {
		const auto env_plugins_dir = getenv("AMIBERRY_PLUGINS_DIR");
		if (env_plugins_dir != nullptr && env_plugins_dir[0] != '\0')
			append_unique_path_candidate(candidates, env_plugins_dir);
		append_unique_path_candidate(candidates, plugins_dir);
		append_unique_path_candidate(candidates, get_user_plugins_path());
#if !defined(LIBRETRO) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS) && !defined(__ANDROID__) && !defined(_WIN32)
		append_unique_path_candidate(candidates, get_relocated_installed_resource_roots().plugins);
		append_unique_path_candidate(candidates, get_compiled_system_plugins_directory());
#else
		append_unique_path_candidate(candidates, get_system_plugins_directory());
#endif
#if (defined(__linux__) || defined(__FreeBSD__)) && !defined(LIBRETRO)
		append_unique_path_candidate(candidates, join_path(get_portable_root_directory(), "plugins"));
#endif
	}
	for (auto& candidate : candidates)
		candidate = fix_trailing(candidate);
	return candidates;
}

static void append_unique_path_candidate(std::vector<std::string>& candidates, const std::string& candidate)
{
	if (candidate.empty())
		return;

	const auto normalized_candidate = normalize_path_string(candidate);
	for (const auto& existing : candidates)
	{
		if (path_strings_match(existing, normalized_candidate))
			return;
	}
	candidates.emplace_back(normalized_candidate);
}

static void append_settings_candidate(std::vector<std::string>& candidates, const std::string& candidate)
{
	append_unique_path_candidate(candidates, candidate);
}

static std::string get_settings_directory(const bool portable_mode)
{
	if (portable_mode)
		return join_path(get_portable_root_directory(), "Settings");

#ifdef LIBRETRO
	// libretro: settings live alongside frontend-provided save data, not in the
	// user's standalone config dir. This isolates libretro state from standalone use,
	// so the libretro core neither inherits the user's saved $HOME/Amiberry path
	// overrides nor overwrites the standalone amiberry.conf when it saves its own.
	// Returning empty (when AMIBERRY_HOME_DIR is unset) causes resolve_bootstrap_settings_paths
	// to skip directory creation and amiberry_conf_file to be empty (no load, no save).
	{
		const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
		if (env_home_dir != nullptr && env_home_dir[0] != '\0')
			return { env_home_dir };
		return {};
	}
#endif

#ifdef AMIBERRY_IOS
	// iOS: settings in the Documents sandbox
	return join_path(get_home_directory(false), "Settings");
#elif defined(AMIBERRY_MACOS)
	const auto user_home_dir = getenv("HOME");
	if (user_home_dir != nullptr)
		return normalize_path_string(std::string(user_home_dir) + "/Library/Application Support/Amiberry");
	return join_path(get_portable_root_directory(), "Settings");
#elif defined(__ANDROID__)
	if (char* pref_path = SDL_GetPrefPath("BlitterStudio", "Amiberry"))
	{
		const auto pref_dir = normalize_path_string(pref_path);
		SDL_free(pref_path);
		if (!pref_dir.empty())
			return pref_dir;
	}
	return normalize_path_string(get_home_directory(false));
#elif defined(_WIN32)
	const auto local_app_data = getenv("LOCALAPPDATA");
	if (local_app_data != nullptr && local_app_data[0] != '\0')
		return normalize_path_string(std::string(local_app_data) + "\\Amiberry");
	const auto roaming_app_data = getenv("APPDATA");
	if (roaming_app_data != nullptr && roaming_app_data[0] != '\0')
		return normalize_path_string(std::string(roaming_app_data) + "\\Amiberry");
	const auto user_home_dir = getenv("USERPROFILE");
	if (user_home_dir != nullptr && user_home_dir[0] != '\0')
		return normalize_path_string(std::string(user_home_dir) + "\\AppData\\Local\\Amiberry");
	return join_path(get_portable_root_directory(), "Settings");
#else
	return normalize_path_string(get_xdg_config_home() + "/amiberry");
#endif
}

static std::vector<std::string> get_legacy_settings_candidate_directories(const bool portable_mode)
{
	std::vector<std::string> candidates;

	if (portable_mode)
	{
		const auto portable_root = get_portable_root_directory();
		append_settings_candidate(candidates, join_path(portable_root, "conf"));
		append_settings_candidate(candidates, join_path(portable_root, "Configurations"));
		return candidates;
	}

#ifdef AMIBERRY_IOS
	append_settings_candidate(candidates, join_path(get_home_directory(false), "Configurations"));
#elif defined(AMIBERRY_MACOS)
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	if (env_home_dir != nullptr && my_existsdir(env_home_dir))
		append_settings_candidate(candidates, join_path(env_home_dir, "Configurations"));

	const auto user_home_dir = getenv("HOME");
	if (user_home_dir != nullptr)
	{
		append_settings_candidate(candidates,
			join_path(std::string(user_home_dir) + "/Documents/Amiberry", "Configurations"));
		append_settings_candidate(candidates,
			join_path(std::string(user_home_dir) + "/Library/Application Support/Amiberry", "Configurations"));
	}
#elif defined(_WIN32)
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	if (env_home_dir != nullptr && env_home_dir[0] != '\0' && my_existsdir(env_home_dir))
		append_settings_candidate(candidates, join_path(env_home_dir, "Configurations"));

	const auto user_home_dir = getenv("USERPROFILE");
	if (user_home_dir != nullptr && user_home_dir[0] != '\0')
		append_settings_candidate(candidates, std::string(user_home_dir) + "\\Amiberry\\Configurations");
#elif defined(__ANDROID__)
	const auto legacy_content_root = get_home_directory(false);
	append_settings_candidate(candidates, legacy_content_root);
	append_settings_candidate(candidates, join_path(legacy_content_root, "conf"));
#else
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	if (env_home_dir != nullptr && my_existsdir(env_home_dir))
		append_settings_candidate(candidates, join_path(env_home_dir, "conf"));

	const auto default_home_dir = get_default_posix_content_root();
	if (!default_home_dir.empty())
		append_settings_candidate(candidates, join_path(default_home_dir, "conf"));
#endif

	return candidates;
}

static std::vector<std::string> get_legacy_configuration_candidate_directories(const bool portable_mode)
{
	std::vector<std::string> candidates;

	if (portable_mode)
	{
		append_settings_candidate(candidates, join_path(get_portable_root_directory(), "conf"));
		return candidates;
	}

#if defined(_WIN32)
	append_settings_candidate(candidates, get_windows_executable_directory() + "\\conf");
#elif defined(__ANDROID__)
	append_settings_candidate(candidates, join_path(get_home_directory(false), "conf"));
#elif !defined(__ANDROID__) && !defined(AMIBERRY_IOS) && !defined(AMIBERRY_MACOS)
	const auto env_home_dir = getenv("AMIBERRY_HOME_DIR");
	if (env_home_dir != nullptr && env_home_dir[0] != '\0' && my_existsdir(env_home_dir))
		append_settings_candidate(candidates, join_path(env_home_dir, "conf"));

	const auto default_home_dir = get_default_posix_content_root();
	if (!default_home_dir.empty())
		append_settings_candidate(candidates, join_path(default_home_dir, "conf"));
#endif

	return candidates;
}

static std::vector<std::string> get_legacy_bookmark_candidate_directories(const bool portable_mode)
{
	std::vector<std::string> candidates;

#if defined(MACOS_APP_STORE)
	append_settings_candidate(candidates, home_dir);
	append_settings_candidate(candidates, get_home_directory(portable_mode));
#endif

	return candidates;
}

static std::string get_existing_settings_file_for_resolution(const bool portable_mode)
{
	if (!amiberry_conf_file.empty() && my_existsfile2(amiberry_conf_file.c_str()))
		return amiberry_conf_file;

	if (amiberry_conf_file_overridden_from_cli)
		return {};

	for (const auto& candidate_directory : get_legacy_settings_candidate_directories(portable_mode))
	{
		if (candidate_directory.empty())
			continue;

		const auto candidate_file = join_path(candidate_directory, "amiberry.conf");
		if (my_existsfile2(candidate_file.c_str()))
			return candidate_file;
	}

	return {};
}

static std::filesystem::path get_unique_destination_path(const std::string& destination_root,
	const std::filesystem::path& source_path)
{
	std::filesystem::path candidate = std::filesystem::path(destination_root) / source_path.filename();
	std::error_code ec;
	if (!std::filesystem::exists(candidate, ec) && !ec)
		return candidate;

	const auto stem = source_path.stem().string();
	const auto extension = source_path.extension().string();
	for (int suffix = 1; suffix < 1000; ++suffix)
	{
		std::filesystem::path unique_name;
		if (source_path.has_extension())
			unique_name = stem + " (" + std::to_string(suffix) + ")" + extension;
		else
			unique_name = source_path.filename().string() + " (" + std::to_string(suffix) + ")";

		candidate = std::filesystem::path(destination_root) / unique_name;
		ec.clear();
		if (!std::filesystem::exists(candidate, ec) && !ec)
			return candidate;
	}

	return std::filesystem::path(destination_root) / (source_path.filename().string() + ".migrated");
}

static bool move_path_with_fallback(const std::string& source_path,
	const std::string& destination_path, std::string& error_message)
{
	ensure_parent_directory_exists(destination_path);

	std::error_code ec;
	std::filesystem::rename(source_path, destination_path, ec);
	if (!ec)
		return true;

	error_message = ec.message();
	ec.clear();
	const bool source_is_directory = std::filesystem::is_directory(source_path, ec);
	if (ec)
	{
		error_message += "; failed to inspect source: " + ec.message();
		return false;
	}

	ec.clear();
	if (source_is_directory)
	{
		std::filesystem::copy(source_path, destination_path, std::filesystem::copy_options::recursive, ec);
		if (ec)
		{
			error_message += "; fallback copy failed: " + ec.message();
			return false;
		}
		std::filesystem::remove_all(source_path, ec);
	}
	else
	{
		std::filesystem::copy_file(source_path, destination_path, std::filesystem::copy_options::none, ec);
		if (ec)
		{
			error_message += "; fallback copy failed: " + ec.message();
			return false;
		}
		std::filesystem::remove(source_path, ec);
	}

	if (ec)
	{
		error_message += "; fallback source removal failed: " + ec.message();
		return false;
	}
	return true;
}

static std::string get_legacy_migration_backup_root()
{
	return join_path(settings_dir, "Legacy Migration Backups");
}

// A successful migration must retire its source. Otherwise files deleted from the
// canonical layout can be copied back from the legacy location on the next startup.
static bool archive_legacy_path(const std::string& source_path, const char* migration_label)
{
	if (source_path.empty())
		return true;
	std::error_code ec;
	if (!std::filesystem::exists(source_path, ec))
	{
		if (ec)
		{
			write_log("%s migration: failed to inspect %s: %s\n",
				migration_label, source_path.c_str(), ec.message().c_str());
			return false;
		}
		return true;
	}

	const auto backup_root = get_legacy_migration_backup_root();
	if (backup_root.empty())
	{
		write_log("%s migration: cannot archive %s because the settings directory is unavailable\n",
			migration_label, source_path.c_str());
		return false;
	}

	ensure_directory_exists(backup_root);
	const auto destination_path = get_unique_destination_path(backup_root, std::filesystem::path(source_path));
	std::string error_message;
	if (!move_path_with_fallback(source_path, destination_path.string(), error_message))
	{
		write_log("%s migration: failed to archive %s as %s: %s\n",
			migration_label, source_path.c_str(), destination_path.string().c_str(), error_message.c_str());
		return false;
	}

	write_log("%s migration: archived %s as %s\n",
		migration_label, source_path.c_str(), destination_path.string().c_str());
	return true;
}

static void finalize_legacy_bookmarks_migration(
	const std::vector<std::string>& candidate_directories,
	const macos_bookmarks_migration_result result)
{
	if (result == macos_bookmarks_migration_result::migrated)
		legacy_migration_state.bookmarks_migrated = true;
	if (result == macos_bookmarks_migration_result::failed)
	{
		legacy_migration_state.bookmarks_failed = true;
		return;
	}
	if (result != macos_bookmarks_migration_result::migrated)
		return;

	const auto current_bookmarks_file = join_path(settings_dir, "bookmarks.plist");
	if (!my_existsfile2(current_bookmarks_file.c_str()))
		return;

	for (const auto& candidate_directory : candidate_directories)
	{
		const auto legacy_bookmarks_file = join_path(candidate_directory, "bookmarks.plist");
		if (!my_existsfile2(legacy_bookmarks_file.c_str())
			|| path_strings_match(legacy_bookmarks_file, current_bookmarks_file))
		{
			continue;
		}
		if (!archive_legacy_path(legacy_bookmarks_file, "Security bookmarks"))
			legacy_migration_state.bookmarks_failed = true;
		else
			legacy_migration_state.bookmarks_migrated = true;
	}
}

static bool copy_file_if_missing(const std::string& source_file, const std::string& destination_file,
	bool& failed, const char* migration_label)
{
	failed = false;
	if (source_file.empty() || destination_file.empty())
		return false;
	if (!my_existsfile2(source_file.c_str()))
		return false;
	if (path_strings_match(source_file, destination_file))
		return false;
	if (my_existsfile2(destination_file.c_str()))
		return false;

	ensure_parent_directory_exists(destination_file);

	std::error_code ec;
	std::filesystem::copy_file(source_file, destination_file, std::filesystem::copy_options::none, ec);
	if (ec)
	{
		write_log("%s migration: failed to copy %s to %s: %s\n",
			migration_label, source_file.c_str(), destination_file.c_str(), ec.message().c_str());
		failed = true;
		return false;
	}

	write_log("%s migration: imported %s from %s\n",
		migration_label, destination_file.c_str(), source_file.c_str());
	return true;
}

static bool import_legacy_settings_file_if_needed(const std::vector<std::string>& candidate_directories,
	const char* filename, const bool retire_sources, bool& failed)
{
	const auto destination_file = join_path(settings_dir, filename);
	failed = false;
	if (destination_file.empty())
		return false;

	bool destination_exists = my_existsfile2(destination_file.c_str());
	bool migrated = false;

	for (const auto& candidate_directory : candidate_directories)
	{
		if (candidate_directory.empty())
			continue;

		const auto source_file = join_path(candidate_directory, filename);
		if (!my_existsfile2(source_file.c_str()) || path_strings_match(source_file, destination_file))
			continue;

		if (!destination_exists)
		{
			if (retire_sources)
			{
				std::string error_message;
				if (!move_path_with_fallback(source_file, destination_file, error_message))
				{
					write_log("Settings migration: failed to move %s to %s: %s\n",
						source_file.c_str(), destination_file.c_str(), error_message.c_str());
					failed = true;
					return migrated;
				}
				write_log("Settings migration: moved %s to %s\n",
					source_file.c_str(), destination_file.c_str());
			}
			else
			{
				bool copy_failed = false;
				if (!copy_file_if_missing(source_file, destination_file, copy_failed, "Settings"))
				{
					failed = copy_failed;
					return migrated;
				}
			}

			destination_exists = true;
			migrated = true;
			if (!retire_sources)
				return true;
			continue;
		}

		if (retire_sources && !archive_legacy_path(source_file, "Settings"))
		{
			failed = true;
			return migrated;
		}
		if (retire_sources)
			migrated = true;
	}

	return migrated;
}

#ifdef LIBRETRO
// libretro relocated its settings_dir from the standalone settings_dir
// (~/.config/amiberry on Linux, ~/Library/Application Support/Amiberry on macOS,
// %LOCALAPPDATA%\Amiberry on Windows) to AMIBERRY_HOME_DIR (= frontend save_dir).
// On first run after the relocation, import the user's previous amiberry.conf
// and amiberry.ini into the new settings_dir.
//
// These paths are deliberately NOT added to get_legacy_settings_candidate_directories
// to avoid side effects on the legacy-cleanup prompt (which would otherwise propose
// deleting the user's standalone config) and on --dump-paths resolution.
//
// Path-override lines from the imported file are skipped in parse_amiberry_settings_line()
// when LIBRETRO is defined, so the user's preferences come over but content paths
// stay derived from AMIBERRY_HOME_DIR.
static std::vector<std::string> get_libretro_pre_relocation_candidate_directories()
{
	std::vector<std::string> candidates;
#if defined(AMIBERRY_MACOS)
	const auto user_home_dir = getenv("HOME");
	if (user_home_dir != nullptr && user_home_dir[0] != '\0')
		append_settings_candidate(candidates,
			normalize_path_string(std::string(user_home_dir) + "/Library/Application Support/Amiberry"));
#elif defined(_WIN32)
	const auto local_app_data = getenv("LOCALAPPDATA");
	if (local_app_data != nullptr && local_app_data[0] != '\0')
		append_settings_candidate(candidates,
			normalize_path_string(std::string(local_app_data) + "\\Amiberry"));
	const auto roaming_app_data = getenv("APPDATA");
	if (roaming_app_data != nullptr && roaming_app_data[0] != '\0')
		append_settings_candidate(candidates,
			normalize_path_string(std::string(roaming_app_data) + "\\Amiberry"));
#elif !defined(__ANDROID__) && !defined(AMIBERRY_IOS)
	append_settings_candidate(candidates, normalize_path_string(get_xdg_config_home() + "/amiberry"));
#endif
	return candidates;
}
#endif // LIBRETRO

static void migrate_legacy_settings_files(const bool portable_mode)
{
	const auto candidate_directories = get_legacy_settings_candidate_directories(portable_mode);
	bool conf_migration_failed = false;
	bool ini_migration_failed = false;
	bool conf_migrated = import_legacy_settings_file_if_needed(
		candidate_directories, "amiberry.conf", true, conf_migration_failed);
	bool ini_migrated = import_legacy_settings_file_if_needed(
		candidate_directories, "amiberry.ini", true, ini_migration_failed);
#ifdef LIBRETRO
	// Import, but never retire, standalone settings when the libretro core relocates
	// its private settings directory into the frontend-provided save directory.
	const auto libretro_candidates = get_libretro_pre_relocation_candidate_directories();
	if (!conf_migration_failed && !my_existsfile2(amiberry_conf_file.c_str()))
		conf_migrated = import_legacy_settings_file_if_needed(
			libretro_candidates, "amiberry.conf", false, conf_migration_failed) || conf_migrated;
	if (!ini_migration_failed && !my_existsfile2(amiberry_ini_file.c_str()))
		ini_migrated = import_legacy_settings_file_if_needed(
			libretro_candidates, "amiberry.ini", false, ini_migration_failed) || ini_migrated;
#endif
	if (conf_migrated)
		legacy_migration_state.config_migrated = true;
	if (conf_migration_failed)
		legacy_migration_state.config_failed = true;
	if (ini_migrated)
		legacy_migration_state.state_migrated = true;
	if (ini_migration_failed)
		legacy_migration_state.state_failed = true;
}

static void append_visual_asset_candidate(std::vector<visual_asset_path_set>& candidates,
	const visual_asset_path_set& candidate)
{
	if (candidate.themes_path.empty() && candidate.shaders_path.empty() && candidate.bezels_path.empty())
		return;

	for (const auto& existing : candidates)
	{
		if (path_strings_match(existing.themes_path, candidate.themes_path)
			&& path_strings_match(existing.shaders_path, candidate.shaders_path)
			&& path_strings_match(existing.bezels_path, candidate.bezels_path))
		{
			return;
		}
	}

	candidates.emplace_back(candidate);
}

using legacy_migration_skip_predicate = bool (*)(const std::filesystem::path& relative_path);

static bool files_have_equal_contents(const std::filesystem::path& lhs, const std::filesystem::path& rhs)
{
	std::error_code ec;
	const auto lhs_size = std::filesystem::file_size(lhs, ec);
	if (ec)
		return false;
	const auto rhs_size = std::filesystem::file_size(rhs, ec);
	if (ec || lhs_size != rhs_size)
		return false;

	std::ifstream lhs_stream(lhs, std::ios::binary);
	std::ifstream rhs_stream(rhs, std::ios::binary);
	if (!lhs_stream || !rhs_stream)
		return false;

	char lhs_buffer[8192];
	char rhs_buffer[8192];
	do
	{
		lhs_stream.read(lhs_buffer, sizeof lhs_buffer);
		rhs_stream.read(rhs_buffer, sizeof rhs_buffer);
		const auto lhs_count = lhs_stream.gcount();
		const auto rhs_count = rhs_stream.gcount();
		if (lhs_count != rhs_count || std::memcmp(lhs_buffer, rhs_buffer, static_cast<std::size_t>(lhs_count)) != 0)
			return false;
	}
	while (lhs_stream || rhs_stream);

	return lhs_stream.eof() && rhs_stream.eof();
}

static bool merge_directory_contents_if_needed(const std::string& source_dir, const std::string& destination_dir,
	bool& failed, bool& conflicts, const char* migration_label,
	const legacy_migration_skip_predicate should_skip = nullptr, bool* skipped_any = nullptr)
{
	failed = false;
	conflicts = false;
	if (skipped_any != nullptr)
		*skipped_any = false;
	if (source_dir.empty() || destination_dir.empty())
		return false;
	if (!my_existsdir(source_dir.c_str()))
		return false;
	if (path_strings_match(source_dir, destination_dir))
		return false;

	ensure_directory_exists(destination_dir);

	bool copied_any = false;
	std::error_code ec;
	std::filesystem::recursive_directory_iterator iterator(source_dir, std::filesystem::directory_options::none, ec);
	if (ec)
	{
		write_log("%s migration: failed to scan %s: %s\n",
			migration_label, source_dir.c_str(), ec.message().c_str());
		failed = true;
		return false;
	}

	const std::filesystem::recursive_directory_iterator end;
	for (; iterator != end; iterator.increment(ec))
	{
		if (ec)
		{
			write_log("%s migration: failed while reading %s: %s\n",
				migration_label, source_dir.c_str(), ec.message().c_str());
			failed = true;
			return copied_any;
		}

		const auto relative_path = std::filesystem::relative(iterator->path(), source_dir, ec);
		if (ec)
		{
			write_log("%s migration: failed to relativize %s against %s: %s\n",
				migration_label, iterator->path().string().c_str(), source_dir.c_str(), ec.message().c_str());
			failed = true;
			return copied_any;
		}

		if (should_skip != nullptr && should_skip(relative_path))
		{
			if (skipped_any != nullptr)
				*skipped_any = true;
			continue;
		}

		const auto destination_path = std::filesystem::path(destination_dir) / relative_path;
		std::error_code entry_ec;
		const bool is_directory = iterator->is_directory(entry_ec);
		if (entry_ec)
		{
			write_log("%s migration: failed to inspect %s: %s\n",
				migration_label, iterator->path().string().c_str(), entry_ec.message().c_str());
			failed = true;
			return copied_any;
		}
		if (is_directory)
		{
			std::filesystem::create_directories(destination_path, ec);
			if (ec)
			{
				write_log("%s migration: failed to create %s: %s\n",
					migration_label, destination_path.string().c_str(), ec.message().c_str());
				failed = true;
				return copied_any;
			}
			continue;
		}

		const bool is_regular_file = iterator->is_regular_file(entry_ec);
		if (entry_ec)
		{
			write_log("%s migration: failed to inspect %s: %s\n",
				migration_label, iterator->path().string().c_str(), entry_ec.message().c_str());
			failed = true;
			return copied_any;
		}
		if (!is_regular_file)
			continue;

		std::filesystem::create_directories(destination_path.parent_path(), ec);
		if (ec)
		{
			write_log("%s migration: failed to create %s: %s\n",
				migration_label, destination_path.parent_path().string().c_str(), ec.message().c_str());
			failed = true;
			return copied_any;
		}

		ec.clear();
		const bool destination_exists = std::filesystem::exists(destination_path, ec);
		if (ec)
		{
			write_log("%s migration: failed to inspect %s: %s\n",
				migration_label, destination_path.string().c_str(), ec.message().c_str());
			failed = true;
			return copied_any;
		}
		if (destination_exists)
		{
			if (files_have_equal_contents(iterator->path(), destination_path))
			{
				write_log("%s migration: identical file already exists at %s\n",
					migration_label, destination_path.string().c_str());
				continue;
			}
			conflicts = true;
			write_log("%s migration: keeping existing %s, skipping %s\n",
				migration_label, destination_path.string().c_str(), iterator->path().string().c_str());
			continue;
		}

		std::filesystem::copy_file(iterator->path(), destination_path, std::filesystem::copy_options::none, ec);
		if (ec)
		{
			write_log("%s migration: failed to copy %s to %s: %s\n",
				migration_label, iterator->path().string().c_str(), destination_path.string().c_str(), ec.message().c_str());
			failed = true;
			return copied_any;
		}

		write_log("%s migration: imported %s from %s\n",
			migration_label, destination_path.string().c_str(), iterator->path().string().c_str());
		copied_any = true;
	}

	return copied_any;
}

static bool is_legacy_bootstrap_settings_file(const std::filesystem::path& relative_path)
{
	if (relative_path.has_parent_path())
		return false;

	auto filename = relative_path.filename().string();
	std::transform(filename.begin(), filename.end(), filename.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return filename == "amiberry.conf" || filename == "amiberry.ini";
}

static bool legacy_directory_contains_skipped_files(const std::string& source_dir,
	const legacy_migration_skip_predicate should_skip, bool& failed, const char* migration_label)
{
	failed = false;
	if (should_skip == nullptr)
		return false;

	std::error_code ec;
	std::filesystem::recursive_directory_iterator iterator(source_dir, std::filesystem::directory_options::none, ec);
	if (ec)
	{
		write_log("%s migration: failed to scan %s: %s\n",
			migration_label, source_dir.c_str(), ec.message().c_str());
		failed = true;
		return false;
	}

	const std::filesystem::recursive_directory_iterator end;
	for (; iterator != end; iterator.increment(ec))
	{
		if (ec)
		{
			write_log("%s migration: failed while reading %s: %s\n",
				migration_label, source_dir.c_str(), ec.message().c_str());
			failed = true;
			return false;
		}

		const auto relative_path = std::filesystem::relative(iterator->path(), source_dir, ec);
		if (ec)
		{
			write_log("%s migration: failed to relativize %s against %s: %s\n",
				migration_label, iterator->path().string().c_str(), source_dir.c_str(), ec.message().c_str());
			failed = true;
			return false;
		}

		if (should_skip(relative_path))
			return true;
	}

	return false;
}

static bool migrate_legacy_directory_if_needed(const std::string& source_dir,
	const std::string& destination_dir, bool& failed, bool& conflicts, const char* migration_label,
	const legacy_migration_skip_predicate should_skip = nullptr)
{
	failed = false;
	conflicts = false;
	if (source_dir.empty() || destination_dir.empty())
		return false;
	if (!my_existsdir(source_dir.c_str()))
		return false;
	if (path_strings_match(source_dir, destination_dir))
		return false;

	std::error_code ec;
	const bool destination_exists = std::filesystem::exists(destination_dir, ec);
	if (ec)
	{
		write_log("%s migration: failed to inspect %s: %s\n",
			migration_label, destination_dir.c_str(), ec.message().c_str());
		failed = true;
		return false;
	}

	bool skipped_files_found = legacy_directory_contains_skipped_files(
		source_dir, should_skip, failed, migration_label);
	if (failed)
		return false;

	if (!destination_exists && !skipped_files_found)
	{
		ensure_parent_directory_exists(destination_dir);
		std::filesystem::rename(source_dir, destination_dir, ec);
		if (!ec)
		{
			write_log("%s migration: renamed %s to %s\n",
				migration_label, source_dir.c_str(), destination_dir.c_str());
			return true;
		}

		write_log("%s migration: failed to rename %s to %s: %s; falling back to a merge\n",
			migration_label, source_dir.c_str(), destination_dir.c_str(), ec.message().c_str());
		ec.clear();
	}

	bool skipped_during_merge = false;
	const bool copied_any = merge_directory_contents_if_needed(source_dir, destination_dir,
		failed, conflicts, migration_label, should_skip, &skipped_during_merge);
	if (failed)
		return copied_any;

	skipped_files_found = skipped_files_found || skipped_during_merge;
	if (skipped_files_found)
	{
		write_log("%s migration: leaving %s in place because it still contains files owned by another migration\n",
			migration_label, source_dir.c_str());
		failed = true;
		return copied_any;
	}

	if (!archive_legacy_path(source_dir, migration_label))
	{
		failed = true;
		return copied_any;
	}
	return true;
}

static void migrate_legacy_configuration_directories(const bool portable_mode)
{
	const auto baseline_config_path = get_base_content_override_baseline().config_path;
	if (baseline_config_path.empty())
		return;

	const auto legacy_candidates = get_legacy_configuration_candidate_directories(portable_mode);
	bool config_path_is_legacy_default = path_strings_match(config_path, baseline_config_path);
	for (const auto& candidate : legacy_candidates)
	{
		if (path_strings_match(config_path, candidate))
			config_path_is_legacy_default = true;
	}
	if (!config_path_is_legacy_default)
		return;

	bool failed = false;
	bool conflicts = false;
	bool migrated_any = false;
	bool source_exists = false;
	for (const auto& candidate : legacy_candidates)
	{
		if (candidate.empty() || path_strings_match(candidate, baseline_config_path))
			continue;
		if (my_existsdir(candidate.c_str()))
			source_exists = true;

		bool migration_failed = false;
		bool migration_conflicts = false;
		if (migrate_legacy_directory_if_needed(candidate, baseline_config_path,
			migration_failed, migration_conflicts, "Configuration", is_legacy_bootstrap_settings_file))
			migrated_any = true;
		if (migration_failed)
			failed = true;
		if (migration_conflicts)
			conflicts = true;
	}

	if (!failed && !path_strings_match(config_path, baseline_config_path))
	{
		config_path = baseline_config_path;
		legacy_migration_state.settings_rewrite_needed = true;
	}
	if (migrated_any)
		legacy_migration_state.configurations_migrated = true;
	if (failed)
		legacy_migration_state.configurations_failed = true;
	if (conflicts)
		legacy_migration_state.configurations_conflicts = true;

	if (failed)
		write_log("Configuration migration: completed with errors (see log above)\n");
	else if (migrated_any)
		write_log("Configuration migration: moved legacy files into %s\n", baseline_config_path.c_str());
	else if (conflicts || source_exists)
		write_log("Configuration migration: legacy directory already reconciled with %s\n", baseline_config_path.c_str());
}

static void migrate_legacy_visual_asset_directories()
{
	const auto baseline_visual_paths = get_visual_asset_path_set(get_base_content_override_baseline());
	const auto current_visual_paths = get_current_visual_asset_path_set();
	std::vector<visual_asset_path_set> legacy_candidates;
	append_visual_asset_candidate(legacy_candidates, get_legacy_default_visual_asset_paths(g_portable_mode));

	if (!base_content_path.empty())
		append_visual_asset_candidate(legacy_candidates,
			get_visual_asset_path_set(get_legacy_base_content_path_set(base_content_path)));
	else
	{
		const auto inferred_content_root = infer_content_root_from_configuration_path(config_path);
		if (!inferred_content_root.empty())
			append_visual_asset_candidate(legacy_candidates,
				get_visual_asset_path_set(get_legacy_base_content_path_set(inferred_content_root)));
	}

	bool migrated_any = false;
	bool migration_failed = false;
	bool migration_conflicts = false;

	const auto migrate_visual_directory = [&](const managed_path_option_descriptor* descriptor,
		const std::string& current_path, const std::string& baseline_path)
	{
		if (!path_strings_match(current_path, baseline_path))
			return;

		for (const auto& legacy_paths : legacy_candidates)
		{
			bool directory_failed = false;
			bool directory_conflicts = false;
			const auto source_dir = get_visual_asset_path_for_descriptor(legacy_paths, descriptor);
			if (migrate_legacy_directory_if_needed(
				source_dir, current_path, directory_failed, directory_conflicts, "Visuals"))
				migrated_any = true;
			if (directory_failed)
				migration_failed = true;
			if (directory_conflicts)
				migration_conflicts = true;
		}
	};

	migrate_visual_directory(themes_path_descriptor, current_visual_paths.themes_path, baseline_visual_paths.themes_path);
	migrate_visual_directory(shaders_path_descriptor, current_visual_paths.shaders_path, baseline_visual_paths.shaders_path);
	migrate_visual_directory(bezels_path_descriptor, current_visual_paths.bezels_path, baseline_visual_paths.bezels_path);
	if (migrated_any)
		legacy_migration_state.visuals_migrated = true;
	if (migration_failed)
		legacy_migration_state.visuals_failed = true;
	// Duplicate filenames in an already-migrated layout should not suppress the later cleanup prompt.
	// We only keep the "needs manual review" state when this run also imported new files.
	if (migration_conflicts && migrated_any)
		legacy_migration_state.visuals_conflicts = true;
}

static bool path_entry_exists_with_exact_name(const std::string& path);

static bool rollback_canonical_case_rename(const std::filesystem::path& source,
	const std::filesystem::path& target, const std::filesystem::path& temporary,
	std::string& error_message)
{
	if (path_entry_exists_with_exact_name(source.string()))
		return true;

	std::error_code ec;
	if (!path_entry_exists_with_exact_name(temporary.string()))
	{
		if (!path_entry_exists_with_exact_name(target.string()))
		{
			error_message += "; rollback could not locate the renamed path";
			return false;
		}
		std::filesystem::rename(target, temporary, ec);
		if (ec)
		{
			error_message += "; rollback could not recover renamed path: " + ec.message();
			return false;
		}
	}

	std::filesystem::rename(temporary, source, ec);
	if (ec)
	{
		error_message += "; rollback failed: " + ec.message();
		std::error_code restore_ec;
		std::filesystem::rename(temporary, target, restore_ec);
		if (restore_ec)
			error_message += "; failed to restore post-rename path: " + restore_ec.message();
		return false;
	}
	if (!path_entry_exists_with_exact_name(source.string()))
	{
		error_message += "; rollback reported success but did not restore the original name";
		return false;
	}
	return true;
}

using exact_path_name_verifier = bool (*)(const std::string&);

static bool rename_path_to_canonical_case_impl(const std::filesystem::path& source,
	const std::filesystem::path& target, std::string& error_message,
	const exact_path_name_verifier verify_exact_name)
{
	const auto parent = target.parent_path();
	const auto filename = target.filename().string();
	for (int suffix = 0; suffix < 1000; ++suffix)
	{
		std::filesystem::path temporary = parent / (filename + ".amiberry-case-migration-" + std::to_string(suffix));
		std::error_code ec;
		const bool temporary_exists = std::filesystem::exists(temporary, ec);
		if (ec)
		{
			error_message = "failed to inspect temporary path: " + ec.message();
			return false;
		}
		if (temporary_exists)
			continue;

		std::filesystem::rename(source, temporary, ec);
		if (ec)
		{
			error_message = "temporary rename failed: " + ec.message();
			return false;
		}

		ec.clear();
		std::filesystem::rename(temporary, target, ec);
		if (!ec)
		{
			if (verify_exact_name(target.string()))
				return true;
			error_message = "final rename reported success but did not create the canonical name";
			if (rollback_canonical_case_rename(source, target, temporary, error_message))
				error_message += "; rolled back to the original name";
			return false;
		}

		error_message = "final rename failed: " + ec.message();
		rollback_canonical_case_rename(source, target, temporary, error_message);
		return false;
	}

	error_message = "no temporary migration name available";
	return false;
}

static bool rename_path_to_canonical_case(const std::filesystem::path& source,
	const std::filesystem::path& target, std::string& error_message)
{
	return rename_path_to_canonical_case_impl(source, target, error_message,
		path_entry_exists_with_exact_name);
}

enum class path_case_migration_result
{
	no_change,
	migrated,
	failed,
};

static bool reconcile_case_variant_with_target(const std::filesystem::path& source,
	const std::filesystem::path& target, bool& conflicts)
{
	std::error_code type_ec;
	const bool source_is_directory = std::filesystem::is_directory(source, type_ec);
	if (type_ec)
	{
		write_log("Directory case migration: failed to inspect %s: %s\n",
			source.string().c_str(), type_ec.message().c_str());
		return false;
	}
	const bool target_is_directory = std::filesystem::is_directory(target, type_ec);
	if (type_ec)
	{
		write_log("Directory case migration: failed to inspect %s: %s\n",
			target.string().c_str(), type_ec.message().c_str());
		return false;
	}

	if (source_is_directory && target_is_directory)
	{
		bool directory_failed = false;
		bool directory_conflicts = false;
		const bool migrated = migrate_legacy_directory_if_needed(source.string(), target.string(),
			directory_failed, directory_conflicts, "Directory case");
		if (directory_conflicts)
			conflicts = true;
		return migrated && !directory_failed;
	}

	if (source_is_directory != target_is_directory || !files_have_equal_contents(source, target))
	{
		conflicts = true;
		write_log("Directory case migration: keeping existing %s, archiving conflicting %s\n",
			target.string().c_str(), source.string().c_str());
	}
	return archive_legacy_path(source.string(), "Directory case");
}

// Legacy content layouts used a mix of lowercase and partially capitalized names.
// Rename case-only variants to the current canonical names so existing installs and
// cross-platform content packs resolve to the same paths on case-sensitive filesystems.
static path_case_migration_result migrate_path_case_if_needed(const std::string& target_path,
	bool& migrated_any, bool& failed, bool& conflicts)
{
	if (target_path.empty())
		return path_case_migration_result::no_change;

	std::filesystem::path target(target_path);
	while (!target.empty() && target.filename().empty())
		target = target.parent_path();
	if (target.empty())
		return path_case_migration_result::no_change;

	const auto parent = target.parent_path();
	const auto basename = target.filename().string();
	if (parent.empty() || basename.empty())
		return path_case_migration_result::no_change;
	if (!my_existsdir(parent.string().c_str()))
		return path_case_migration_result::no_change;

	std::string basename_lower = basename;
	std::transform(basename_lower.begin(), basename_lower.end(), basename_lower.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

	std::error_code ec;
	std::filesystem::directory_iterator it(parent, ec);
	if (ec)
	{
		write_log("Directory case migration: failed to scan %s: %s\n",
			parent.string().c_str(), ec.message().c_str());
		failed = true;
		return path_case_migration_result::failed;
	}

	const std::filesystem::directory_iterator end;
	std::filesystem::path matched_source;
	std::vector<std::filesystem::path> all_matches;
	bool exact_match_exists = false;
	for (; it != end; it.increment(ec))
	{
		if (ec)
		{
			write_log("Directory case migration: failed while reading %s: %s\n",
				parent.string().c_str(), ec.message().c_str());
			failed = true;
			return path_case_migration_result::failed;
		}

		auto entry_name = host_path_utf8(it->path().filename());
		if (entry_name == basename)
		{
			exact_match_exists = true;
			continue;
		}

		std::string entry_lower = entry_name;
		std::transform(entry_lower.begin(), entry_lower.end(), entry_lower.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (entry_lower != basename_lower)
			continue;

		all_matches.push_back(it->path());
		if (matched_source.empty())
			matched_source = it->path();
	}

	if (matched_source.empty())
		return path_case_migration_result::no_change;

	if (exact_match_exists)
	{
		bool reconciled_any = false;
		for (const auto& source : all_matches)
		{
			if (!reconcile_case_variant_with_target(source, target, conflicts))
			{
				failed = true;
				return path_case_migration_result::failed;
			}
			reconciled_any = true;
		}
		if (reconciled_any)
		{
			migrated_any = true;
			return path_case_migration_result::migrated;
		}
		return path_case_migration_result::no_change;
	}

	if (all_matches.size() > 1)
	{
		std::string others;
		for (std::size_t i = 0; i < all_matches.size(); ++i) {
			if (i > 0) others += ", ";
			others += all_matches[i].filename().string();
		}
		write_log("Directory case migration: multiple case-variant matches for %s in %s [%s]; using %s as the canonical source and reconciling the rest\n",
			basename.c_str(), parent.string().c_str(), others.c_str(),
			matched_source.filename().string().c_str());
	}

	std::string error_message;
	if (!rename_path_to_canonical_case(matched_source, target, error_message))
	{
		write_log("Directory case migration: failed to rename %s -> %s: %s\n",
			matched_source.string().c_str(), target.string().c_str(), error_message.c_str());
		failed = true;
		return path_case_migration_result::failed;
	}

	write_log("Directory case migration: renamed %s -> %s\n",
		matched_source.string().c_str(), target.string().c_str());
	migrated_any = true;

	for (const auto& source : all_matches)
	{
		if (source == matched_source)
			continue;
		if (!reconcile_case_variant_with_target(source, target, conflicts))
		{
			failed = true;
			return path_case_migration_result::failed;
		}
	}
	return path_case_migration_result::migrated;
}

static void migrate_legacy_lowercase_content_directories()
{
	const auto baseline = get_base_content_override_baseline();
	auto current = get_current_base_content_path_set();

	bool migrated_any = false;
	bool failed = false;
	bool conflicts = false;

	const auto migrate_if_default = [&](std::string& current_path,
		const std::string& baseline_path)
	{
		if (current_path.empty() || baseline_path.empty())
			return;
		if (!path_strings_match_case_insensitive(current_path, baseline_path))
			return;
		const auto migration_result = migrate_path_case_if_needed(baseline_path, migrated_any, failed, conflicts);
		if (migration_result != path_case_migration_result::failed)
		{
			if (!path_strings_match(current_path, baseline_path))
				legacy_migration_state.settings_rewrite_needed = true;
			current_path = baseline_path;
		}
	};

	// Visual assets live one level deeper (Visuals/Themes etc.). Rename the parent
	// "visuals" -> "Visuals" first so the child renames find the new parent.
	if (path_strings_match_case_insensitive(current.themes_path, baseline.themes_path)
		&& !current.themes_path.empty())
	{
		std::filesystem::path themes(baseline.themes_path);
		while (!themes.empty() && themes.filename().empty())
			themes = themes.parent_path();
		const auto visuals_dir = themes.parent_path();
		if (!visuals_dir.empty())
			migrate_path_case_if_needed(visuals_dir.string(), migrated_any, failed, conflicts);
	}

	migrate_if_default(current.config_path,       baseline.config_path);
	migrate_if_default(current.controllers_path,  baseline.controllers_path);
	migrate_if_default(current.whdboot_path,      baseline.whdboot_path);
	migrate_if_default(current.whdload_arch_path, baseline.whdload_arch_path);
	migrate_if_default(current.floppy_path,       baseline.floppy_path);
	migrate_if_default(current.harddrive_path,    baseline.harddrive_path);
	migrate_if_default(current.cdrom_path,        baseline.cdrom_path);
	migrate_if_default(current.rom_path,          baseline.rom_path);
	migrate_if_default(current.rp9_path,          baseline.rp9_path);
	migrate_if_default(current.savestate_dir,     baseline.savestate_dir);
	migrate_if_default(current.ripper_path,       baseline.ripper_path);
	migrate_if_default(current.input_dir,         baseline.input_dir);
	migrate_if_default(current.screenshot_dir,    baseline.screenshot_dir);
	migrate_if_default(current.nvram_dir,         baseline.nvram_dir);
	migrate_if_default(current.video_dir,         baseline.video_dir);
	migrate_if_default(current.themes_path,       baseline.themes_path);
	migrate_if_default(current.shaders_path,      baseline.shaders_path);
	migrate_if_default(current.bezels_path,       baseline.bezels_path);
	// Logfile is a regular file, but the same rename logic applies.
	migrate_if_default(current.logfile_path,      baseline.logfile_path);

	apply_base_content_path_set(current);

	if (migrated_any)
		legacy_migration_state.directory_case_migrated = true;
	if (failed)
		legacy_migration_state.directory_case_failed = true;
	if (conflicts)
		legacy_migration_state.directory_case_conflicts = true;

	if (failed)
		write_log("Directory case migration: completed with errors (see log above)\n");
	else if (conflicts)
		write_log("Directory case migration: completed with conflicts preserved in the migration backup\n");
	else if (migrated_any)
		write_log("Directory case migration: completed (legacy names renamed to canonical names)\n");
}

static std::vector<visual_asset_path_set> get_legacy_visual_asset_candidates_for_current_state();

struct legacy_configuration_path_rewrite_pair
{
	std::string legacy_path;
	std::string canonical_path;
};

struct legacy_configuration_text_rewrite_rule
{
	std::string legacy_prefix;
	std::string canonical_prefix;
};

static bool path_exists_quietly(const std::string& path)
{
	if (path.empty())
		return false;

	std::error_code ec;
	return std::filesystem::exists(path, ec) && !ec;
}

static bool path_entry_exists_with_exact_name(const std::string& path)
{
	if (path.empty())
		return false;

	std::filesystem::path candidate(path);
	while (!candidate.empty() && candidate.filename().empty())
		candidate = candidate.parent_path();
	if (candidate.empty())
		return false;

	const auto parent = candidate.parent_path();
	const auto filename = candidate.filename().string();
	if (parent.empty() || filename.empty())
		return path_exists_quietly(candidate.string());
	if (!path_exists_quietly(parent.string()))
		return false;

	std::error_code ec;
	std::filesystem::directory_iterator iterator(parent, ec);
	if (ec)
		return false;

	const std::filesystem::directory_iterator end;
	for (; iterator != end; iterator.increment(ec))
	{
		if (ec)
			return false;
		if (host_path_utf8(iterator->path().filename()) == filename)
			return true;
	}

	return false;
}

static void append_unique_legacy_configuration_path_pair(
	std::vector<legacy_configuration_path_rewrite_pair>& pairs,
	const std::string& legacy_path,
	const std::string& canonical_path)
{
	if (legacy_path.empty() || canonical_path.empty())
		return;

	const auto normalized_legacy = normalize_path_string(legacy_path);
	const auto normalized_canonical = normalize_path_string(canonical_path);
	if (normalized_legacy.empty() || normalized_canonical.empty())
		return;
	if (path_strings_match(normalized_legacy, normalized_canonical))
		return;
	if (!path_entry_exists_with_exact_name(normalized_canonical))
		return;
	if (path_entry_exists_with_exact_name(normalized_legacy))
		return;

	for (const auto& pair : pairs)
	{
		if (path_strings_match(pair.legacy_path, normalized_legacy)
			&& path_strings_match(pair.canonical_path, normalized_canonical))
		{
			return;
		}
	}

	pairs.push_back({normalized_legacy, normalized_canonical});
}

static void append_legacy_configuration_path_pairs_for_names(
	std::vector<legacy_configuration_path_rewrite_pair>& pairs,
	const std::string& canonical_path,
	std::initializer_list<const char*> legacy_names)
{
	if (canonical_path.empty())
		return;

	std::filesystem::path canonical(canonical_path);
	while (!canonical.empty() && canonical.filename().empty())
		canonical = canonical.parent_path();
	if (canonical.empty())
		return;

	const auto parent = canonical.parent_path();
	if (parent.empty())
		return;

	for (const auto* legacy_name : legacy_names)
	{
		if (legacy_name == nullptr || legacy_name[0] == '\0')
			continue;
		append_unique_legacy_configuration_path_pair(pairs,
			(parent / legacy_name).string(), canonical.string());
	}
}

static void append_legacy_visual_configuration_path_pairs(
	std::vector<legacy_configuration_path_rewrite_pair>& pairs,
	const std::string& canonical_path,
	std::initializer_list<const char*> legacy_visual_names,
	std::initializer_list<const char*> legacy_asset_names)
{
	if (canonical_path.empty())
		return;

	std::filesystem::path canonical(canonical_path);
	while (!canonical.empty() && canonical.filename().empty())
		canonical = canonical.parent_path();
	if (canonical.empty())
		return;

	const auto asset_parent = canonical.parent_path();
	const auto visuals_parent = asset_parent.parent_path();
	if (asset_parent.empty() || visuals_parent.empty())
		return;

	for (const auto* visual_name : legacy_visual_names)
	{
		for (const auto* asset_name : legacy_asset_names)
		{
			if (visual_name == nullptr || asset_name == nullptr
				|| visual_name[0] == '\0' || asset_name[0] == '\0')
			{
				continue;
			}
			append_unique_legacy_configuration_path_pair(pairs,
				(visuals_parent / visual_name / asset_name).string(), canonical.string());
		}
	}
}

static std::vector<legacy_configuration_path_rewrite_pair>
build_legacy_configuration_path_rewrite_pairs(const base_content_path_set& paths)
{
	std::vector<legacy_configuration_path_rewrite_pair> pairs;

	append_legacy_configuration_path_pairs_for_names(pairs, paths.config_path,
		{"conf", "configurations"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.controllers_path,
		{"controllers"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.whdboot_path,
		{"Whdboot", "whdboot"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.whdload_arch_path,
		{"Lha", "lha"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.floppy_path,
		{"floppies"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.harddrive_path,
		{"Harddrives", "harddrives"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.cdrom_path,
		{"cdroms"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.logfile_path,
		{"amiberry.log"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.rom_path,
		{"Roms", "roms"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.rp9_path,
		{"rp9"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.savestate_dir,
		{"Savestates", "savestates"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.ripper_path,
		{"ripper"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.input_dir,
		{"Inputrecordings", "inputrecordings"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.screenshot_dir,
		{"screenshots"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.nvram_dir,
		{"Nvram", "nvram"});
	append_legacy_configuration_path_pairs_for_names(pairs, paths.video_dir,
		{"videos"});

	append_legacy_visual_configuration_path_pairs(pairs, paths.themes_path,
		{"visuals", "Visuals"}, {"themes", "Themes"});
	append_legacy_visual_configuration_path_pairs(pairs, paths.shaders_path,
		{"visuals", "Visuals"}, {"shaders", "Shaders"});
	append_legacy_visual_configuration_path_pairs(pairs, paths.bezels_path,
		{"visuals", "Visuals"}, {"bezels", "Bezels"});

	for (const auto& legacy_visual_paths : get_legacy_visual_asset_candidates_for_current_state())
	{
		append_unique_legacy_configuration_path_pair(pairs, legacy_visual_paths.themes_path, paths.themes_path);
		append_unique_legacy_configuration_path_pair(pairs, legacy_visual_paths.shaders_path, paths.shaders_path);
		append_unique_legacy_configuration_path_pair(pairs, legacy_visual_paths.bezels_path, paths.bezels_path);
	}

	return pairs;
}

static void append_unique_legacy_configuration_text_rule(
	std::vector<legacy_configuration_text_rewrite_rule>& rules,
	const std::string& legacy_prefix,
	const std::string& canonical_prefix)
{
	if (legacy_prefix.empty() || canonical_prefix.empty() || legacy_prefix == canonical_prefix)
		return;

	for (const auto& rule : rules)
	{
		if (rule.legacy_prefix == legacy_prefix && rule.canonical_prefix == canonical_prefix)
			return;
	}

	rules.push_back({legacy_prefix, canonical_prefix});
}

static void append_legacy_configuration_text_path_rule(
	std::vector<legacy_configuration_text_rewrite_rule>& rules,
	const std::filesystem::path& legacy_path,
	const std::filesystem::path& canonical_path)
{
	const auto legacy_normalized = legacy_path.lexically_normal();
	const auto canonical_normalized = canonical_path.lexically_normal();

	append_unique_legacy_configuration_text_rule(rules,
		legacy_normalized.string(), canonical_normalized.string());
	append_unique_legacy_configuration_text_rule(rules,
		legacy_normalized.generic_string(), canonical_normalized.generic_string());
}

static void append_legacy_configuration_relative_text_rules(
	std::vector<legacy_configuration_text_rewrite_rule>& rules,
	const legacy_configuration_path_rewrite_pair& pair,
	const std::filesystem::path& config_file_parent)
{
	const std::filesystem::path legacy_path(pair.legacy_path);
	const std::filesystem::path canonical_path(pair.canonical_path);

	append_legacy_configuration_text_path_rule(rules, legacy_path, canonical_path);

	if (!config_file_parent.empty())
	{
		const auto legacy_relative = legacy_path.lexically_relative(config_file_parent);
		const auto canonical_relative = canonical_path.lexically_relative(config_file_parent);
		if (!legacy_relative.empty() && !canonical_relative.empty()
			&& legacy_relative != "." && canonical_relative != ".")
		{
			append_legacy_configuration_text_path_rule(rules, legacy_relative, canonical_relative);
		}
	}

	if (path_strings_match(legacy_path.parent_path().string(), canonical_path.parent_path().string()))
	{
		append_legacy_configuration_text_path_rule(rules,
			std::filesystem::path(".") / legacy_path.filename(),
			std::filesystem::path(".") / canonical_path.filename());
	}
}

static bool is_configuration_path_prefix_start_boundary(const std::string& text, const std::size_t offset)
{
	if (offset == 0)
		return true;

	const auto previous = static_cast<unsigned char>(text[offset - 1]);
	return previous == '=' || previous == ':' || previous == ',' || previous == '"'
		|| previous == '\'' || previous == '(' || previous == '[' || std::isspace(previous);
}

static bool is_configuration_path_prefix_end_boundary(const std::string& text, const std::size_t offset)
{
	if (offset >= text.size())
		return true;

	const auto next = static_cast<unsigned char>(text[offset]);
	return next == '/' || next == '\\' || next == ',' || next == '"' || next == '\''
		|| next == ')' || next == ']' || next == ';' || std::isspace(next);
}

static bool rewrite_legacy_configuration_path_text(std::string& text,
	std::vector<legacy_configuration_text_rewrite_rule> rules)
{
	std::sort(rules.begin(), rules.end(),
		[](const auto& lhs, const auto& rhs) {
			return lhs.legacy_prefix.size() > rhs.legacy_prefix.size();
		});

	bool changed = false;
	for (const auto& rule : rules)
	{
		std::size_t offset = 0;
		while ((offset = text.find(rule.legacy_prefix, offset)) != std::string::npos)
		{
			const auto end_offset = offset + rule.legacy_prefix.size();
			if (!is_configuration_path_prefix_start_boundary(text, offset)
				|| !is_configuration_path_prefix_end_boundary(text, end_offset))
			{
				offset = end_offset;
				continue;
			}

			text.replace(offset, rule.legacy_prefix.size(), rule.canonical_prefix);
			offset += rule.canonical_prefix.size();
			changed = true;
		}
	}
	return changed;
}

static constexpr const char* configuration_migration_backup_tag = ".amiberry-case-migration";

static std::filesystem::path get_unique_configuration_migration_backup_path(
	const std::filesystem::path& config_file)
{
	auto candidate = config_file;
	candidate += std::string(configuration_migration_backup_tag) + ".bak";
	if (!path_exists_quietly(candidate.string()))
		return candidate;

	for (int suffix = 1; suffix < 1000; ++suffix)
	{
		candidate = config_file;
		candidate += std::string(configuration_migration_backup_tag) + "-" + std::to_string(suffix) + ".bak";
		if (!path_exists_quietly(candidate.string()))
			return candidate;
	}

	candidate = config_file;
	candidate += std::string(configuration_migration_backup_tag) + "-last.bak";
	return candidate;
}

// Matches the names get_unique_configuration_migration_backup_path() produces for config_name.
static bool is_configuration_migration_backup_of(const std::string& file_name, const std::string& config_name)
{
	const auto prefix = config_name + configuration_migration_backup_tag;
	const std::string extension = ".bak";
	if (file_name.size() < prefix.size() + extension.size()
		|| file_name.compare(0, prefix.size(), prefix) != 0
		|| file_name.compare(file_name.size() - extension.size(), extension.size(), extension) != 0)
		return false;

	const auto suffix = file_name.substr(prefix.size(), file_name.size() - prefix.size() - extension.size());
	if (suffix.empty() || suffix == "-last")
		return true;
	// Numbered backups run from 1 to 999 without leading zeros.
	if (suffix.size() < 2 || suffix.size() > 4 || suffix[0] != '-' || suffix[1] == '0')
		return false;
	return std::all_of(suffix.begin() + 1, suffix.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool remove_configuration_file(const std::string& config_file)
{
	const std::filesystem::path config_path_entry(config_file);
	std::error_code ec;
	if (!std::filesystem::remove(config_path_entry, ec) || ec)
	{
		write_log("Failed to delete configuration %s: %s\n", config_file.c_str(),
			ec ? ec.message().c_str() : "file not found");
		return false;
	}

	// The path migration backups belong to this configuration; nothing else reads them.
	const auto config_name = config_path_entry.filename().string();
	std::filesystem::directory_iterator iterator(config_path_entry.parent_path(), ec);
	if (ec)
		return true;
	for (const std::filesystem::directory_iterator end; iterator != end; iterator.increment(ec))
	{
		if (ec)
			break;
		std::error_code entry_ec;
		if (!iterator->is_regular_file(entry_ec) || entry_ec
			|| !is_configuration_migration_backup_of(iterator->path().filename().string(), config_name))
			continue;
		if (!std::filesystem::remove(iterator->path(), entry_ec) || entry_ec)
			write_log("Failed to delete configuration backup %s: %s\n", iterator->path().string().c_str(),
				entry_ec ? entry_ec.message().c_str() : "file not found");
	}
	return true;
}

static bool backup_configuration_file_for_path_migration(const std::filesystem::path& config_file)
{
	const auto backup_file = get_unique_configuration_migration_backup_path(config_file);
	std::error_code ec;
	std::filesystem::copy_file(config_file, backup_file, std::filesystem::copy_options::none, ec);
	if (ec)
	{
		write_log("Configuration file path migration: failed to back up %s to %s: %s\n",
			config_file.string().c_str(), backup_file.string().c_str(), ec.message().c_str());
		return false;
	}
	return true;
}

static bool read_configuration_file_text(const std::filesystem::path& config_file, std::string& text)
{
	std::ifstream input(config_file, std::ios::binary);
	if (!input)
		return false;

	std::ostringstream buffer;
	buffer << input.rdbuf();
	text = buffer.str();
	return input.good() || input.eof();
}

static bool is_uae_configuration_file(const std::filesystem::path& path)
{
	auto extension = path.extension().string();
	std::transform(extension.begin(), extension.end(), extension.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return extension == ".uae";
}

enum class configuration_file_path_migration_result
{
	no_change,
	migrated,
	failed,
};

static configuration_file_path_migration_result migrate_legacy_configuration_file_paths(
	const std::filesystem::path& config_file,
	const std::vector<legacy_configuration_path_rewrite_pair>& path_pairs)
{
	std::string original_text;
	if (!read_configuration_file_text(config_file, original_text))
	{
		write_log("Configuration file path migration: failed to read %s\n",
			config_file.string().c_str());
		return configuration_file_path_migration_result::failed;
	}

	std::vector<legacy_configuration_text_rewrite_rule> rules;
	const auto config_file_parent = config_file.parent_path();
	for (const auto& pair : path_pairs)
		append_legacy_configuration_relative_text_rules(rules, pair, config_file_parent);

	auto migrated_text = original_text;
	if (!rewrite_legacy_configuration_path_text(migrated_text, rules))
		return configuration_file_path_migration_result::no_change;

	if (!backup_configuration_file_for_path_migration(config_file))
		return configuration_file_path_migration_result::failed;

	if (!my_save_file_atomic(host_path_utf8(config_file).c_str(), migrated_text.data(), migrated_text.size()))
	{
		write_log("Configuration file path migration: failed to save %s\n",
			config_file.string().c_str());
		return configuration_file_path_migration_result::failed;
	}

	write_log("Configuration file path migration: rewrote legacy paths in %s\n",
		config_file.string().c_str());
	return configuration_file_path_migration_result::migrated;
}

static int migrate_legacy_configuration_file_paths_in_directory(const std::string& configuration_directory,
	const std::vector<legacy_configuration_path_rewrite_pair>& path_pairs, bool& failed)
{
	failed = false;
	if (configuration_directory.empty() || path_pairs.empty())
		return 0;
	// A host directory: UTF-8 from the native UI or ANSI from older
	// configurations, read by host_path() either way.
	const auto directory = host_path(configuration_directory);
	std::error_code ec;
	if (!std::filesystem::is_directory(directory, ec))
		return 0;

	int migrated_files = 0;
	std::filesystem::recursive_directory_iterator iterator(directory,
		std::filesystem::directory_options::none, ec);
	if (ec)
	{
		write_log("Configuration file path migration: failed to scan %s: %s\n",
			configuration_directory.c_str(), ec.message().c_str());
		failed = true;
		return 0;
	}

	const std::filesystem::recursive_directory_iterator end;
	for (; iterator != end; iterator.increment(ec))
	{
		if (ec)
		{
			write_log("Configuration file path migration: failed while reading %s: %s\n",
				configuration_directory.c_str(), ec.message().c_str());
			failed = true;
			return migrated_files;
		}

		std::error_code entry_ec;
		if (!iterator->is_regular_file(entry_ec) || entry_ec || !is_uae_configuration_file(iterator->path()))
			continue;

		const auto result = migrate_legacy_configuration_file_paths(iterator->path(), path_pairs);
		if (result == configuration_file_path_migration_result::migrated)
			++migrated_files;
		else if (result == configuration_file_path_migration_result::failed)
			failed = true;
	}

	if (migrated_files > 0)
	{
		write_log("Configuration file path migration: updated %d .uae file%s\n",
			migrated_files, migrated_files == 1 ? "" : "s");
	}
	return migrated_files;
}

static void migrate_legacy_configuration_file_paths()
{
	const auto path_pairs = build_legacy_configuration_path_rewrite_pairs(get_current_base_content_path_set());
	bool failed = false;
	const int migrated_files = migrate_legacy_configuration_file_paths_in_directory(config_path, path_pairs, failed);
	if (migrated_files > 0)
		legacy_migration_state.configurations_migrated = true;
	if (failed)
		legacy_migration_state.configurations_failed = true;
}

static bool write_selftest_text_file(const std::filesystem::path& path, const std::string& text)
{
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	if (ec)
		return false;

	std::ofstream output(path, std::ios::binary);
	if (!output)
		return false;
	output << text;
	return output.good();
}

static bool read_selftest_text_file(const std::filesystem::path& path, std::string& text)
{
	std::ifstream input(path, std::ios::binary);
	if (!input)
		return false;

	std::ostringstream buffer;
	buffer << input.rdbuf();
	text = buffer.str();
	return input.good() || input.eof();
}

static int run_path_migration_selftest_cli()
{
	const auto root = std::filesystem::temp_directory_path() / "amiberry-path-migration-selftest";
	std::error_code ec;
	std::filesystem::remove_all(root, ec);

	const auto paths = get_base_content_path_set(root.string());
	std::filesystem::create_directories(paths.config_path, ec);
	std::filesystem::create_directories(paths.rom_path, ec);
	std::filesystem::create_directories(paths.harddrive_path, ec);
	std::filesystem::create_directories(paths.floppy_path, ec);
	std::filesystem::create_directories(root / "conf", ec);
	if (ec)
	{
		fprintf(stderr, "path migration selftest: failed to create fixture: %s\n", ec.message().c_str());
		return 1;
	}

	const auto default_config = std::filesystem::path(paths.config_path) / "default.uae";
	const auto protected_config = std::filesystem::path(paths.config_path) / "protected.uae";
	const auto legacy_rom = (root / "roms").string();
	const auto legacy_harddrives = (root / "harddrives").string();
	const auto legacy_configurations = (root / "conf").string();

	const std::string default_text =
		"kickstart_rom_file=" + legacy_rom + "/kick.rom\n"
		"uaehf0=hdf,rw,DH0:" + legacy_harddrives + "/system.hdf,0,0,0,512,0,,uae0\n"
		"hardfile_path=../harddrives\n"
		"comment=" + legacy_harddrives + "_backup/system.hdf\n";
	const std::string protected_text =
		"config_path=" + legacy_configurations + "/legacy.uae\n";

	if (!write_selftest_text_file(default_config, default_text)
		|| !write_selftest_text_file(protected_config, protected_text))
	{
		fprintf(stderr, "path migration selftest: failed to write fixture\n");
		std::filesystem::remove_all(root, ec);
		return 1;
	}

	const auto case_only_source = root / "case-only" / "roms";
	const auto case_only_target = root / "case-only" / "ROMs";
	const bool case_only_fixture_written = write_selftest_text_file(
		case_only_source / "kick.rom", "kickstart\n");
	bool case_only_migrated = false;
	bool case_only_failed = false;
	bool case_only_conflicts = false;
	const auto case_only_result = case_only_fixture_written
		? migrate_path_case_if_needed(case_only_target.string(),
			case_only_migrated, case_only_failed, case_only_conflicts)
		: path_case_migration_result::failed;

	bool case_only_rerun_migrated = false;
	bool case_only_rerun_failed = false;
	bool case_only_rerun_conflicts = false;
	const auto case_only_rerun_result = migrate_path_case_if_needed(case_only_target.string(),
		case_only_rerun_migrated, case_only_rerun_failed, case_only_rerun_conflicts);
	const bool case_only_test_ok = case_only_fixture_written
		&& case_only_result == path_case_migration_result::migrated
		&& case_only_migrated
		&& !case_only_failed
		&& !case_only_conflicts
		&& path_entry_exists_with_exact_name(case_only_target.string())
		&& !path_entry_exists_with_exact_name(case_only_source.string())
		&& std::filesystem::exists(case_only_target / "kick.rom")
		&& case_only_rerun_result == path_case_migration_result::no_change
		&& !case_only_rerun_migrated
		&& !case_only_rerun_failed
		&& !case_only_rerun_conflicts;

	const auto verification_rollback_source = root / "verification-rollback" / "roms";
	const auto verification_rollback_target = root / "verification-rollback" / "ROMs";
	const auto verification_rollback_temporary =
		root / "verification-rollback" / "ROMs.amiberry-case-migration-0";
	const bool verification_rollback_fixture_written = write_selftest_text_file(
		verification_rollback_source / "kick.rom", "kickstart\n");
	std::string verification_rollback_error;
	const bool verification_rollback_result = verification_rollback_fixture_written
		&& rename_path_to_canonical_case_impl(
			verification_rollback_source, verification_rollback_target,
			verification_rollback_error,
			[](const std::string&) { return false; });
	const bool verification_rollback_test_ok = verification_rollback_fixture_written
		&& !verification_rollback_result
		&& path_entry_exists_with_exact_name(verification_rollback_source.string())
		&& !path_entry_exists_with_exact_name(verification_rollback_target.string())
		&& !path_entry_exists_with_exact_name(verification_rollback_temporary.string())
		&& std::filesystem::exists(verification_rollback_source / "kick.rom")
		&& verification_rollback_error.find("rolled back to the original name") != std::string::npos;

	const auto path_pairs = build_legacy_configuration_path_rewrite_pairs(paths);
	bool path_rewrite_failed = false;
	const int migrated = migrate_legacy_configuration_file_paths_in_directory(
		paths.config_path, path_pairs, path_rewrite_failed);

	std::string migrated_default;
	std::string migrated_protected;
	const bool read_ok = read_selftest_text_file(default_config, migrated_default)
		&& read_selftest_text_file(protected_config, migrated_protected);
	const auto backup_file = default_config.string() + ".amiberry-case-migration.bak";

	const auto original_settings_dir = settings_dir;
	settings_dir = (root / "Settings").string();
	ensure_directory_exists(settings_dir);

	const auto legacy_settings_dir = root / "legacy-settings";
	const bool settings_fixture_written = write_selftest_text_file(
		legacy_settings_dir / "amiberry.conf", "default_gui_theme=1\n")
		&& write_selftest_text_file(legacy_settings_dir / "amiberry.ini", "Version=old\n");
	const std::vector<std::string> settings_candidates{legacy_settings_dir.string()};
	bool settings_file_failed = false;
	bool state_file_failed = false;
	const bool settings_file_migrated = settings_fixture_written
		&& import_legacy_settings_file_if_needed(
			settings_candidates, "amiberry.conf", true, settings_file_failed);
	const bool state_file_migrated = settings_fixture_written
		&& import_legacy_settings_file_if_needed(
			settings_candidates, "amiberry.ini", true, state_file_failed);
	const bool settings_test_ok = settings_fixture_written
		&& settings_file_migrated
		&& state_file_migrated
		&& !settings_file_failed
		&& !state_file_failed
		&& !std::filesystem::exists(legacy_settings_dir / "amiberry.conf")
		&& !std::filesystem::exists(legacy_settings_dir / "amiberry.ini")
		&& std::filesystem::exists(std::filesystem::path(settings_dir) / "amiberry.conf")
		&& std::filesystem::exists(std::filesystem::path(settings_dir) / "amiberry.ini");

	const auto legacy_source = root / "legacy-conf";
	const auto canonical_destination = root / "rename-test-configurations";
	const auto legacy_config = legacy_source / "deleted.uae";
	const auto canonical_config = canonical_destination / "deleted.uae";
	const bool rename_fixture_written = write_selftest_text_file(
		legacy_config, "config_description=Deleted\n");
	bool rename_failed = false;
	bool rename_conflicts = false;
	const bool rename_completed = rename_fixture_written
		&& migrate_legacy_directory_if_needed(legacy_source.string(), canonical_destination.string(),
			rename_failed, rename_conflicts, "Selftest configuration");
	ec.clear();
	const bool canonical_config_removed = rename_completed
		&& std::filesystem::remove(canonical_config, ec) && !ec;
	bool rename_rerun_failed = false;
	bool rename_rerun_conflicts = false;
	const bool rename_rerun_completed = migrate_legacy_directory_if_needed(
		legacy_source.string(), canonical_destination.string(),
		rename_rerun_failed, rename_rerun_conflicts, "Selftest configuration");
	const bool rename_test_ok = rename_fixture_written
		&& rename_completed
		&& !rename_failed
		&& !rename_conflicts
		&& canonical_config_removed
		&& !rename_rerun_completed
		&& !rename_rerun_failed
		&& !rename_rerun_conflicts
		&& !std::filesystem::exists(legacy_source)
		&& !std::filesystem::exists(canonical_config);

	const auto split_source = root / "split-conf";
	const auto split_destination = root / "split-configurations";
	const bool split_fixture_written = write_selftest_text_file(
		split_source / "unique.uae", "config_description=Unique\n")
		&& write_selftest_text_file(split_source / "identical.uae", "config_description=Same\n")
		&& write_selftest_text_file(split_destination / "identical.uae", "config_description=Same\n")
		&& write_selftest_text_file(split_source / "conflict.uae", "config_description=Legacy\n")
		&& write_selftest_text_file(split_destination / "conflict.uae", "config_description=Current\n");
	bool split_failed = false;
	bool split_conflicts = false;
	const bool split_completed = split_fixture_written
		&& migrate_legacy_directory_if_needed(split_source.string(), split_destination.string(),
			split_failed, split_conflicts, "Selftest split configuration");
	std::string current_conflict_text;
	std::string archived_conflict_text;
	const auto split_archive = std::filesystem::path(get_legacy_migration_backup_root()) / "split-conf";
	const bool split_read_ok = read_selftest_text_file(split_destination / "conflict.uae", current_conflict_text)
		&& read_selftest_text_file(split_archive / "conflict.uae", archived_conflict_text);
	ec.clear();
	const bool split_unique_removed = split_completed
		&& std::filesystem::remove(split_destination / "unique.uae", ec) && !ec;
	bool split_rerun_failed = false;
	bool split_rerun_conflicts = false;
	const bool split_rerun_completed = migrate_legacy_directory_if_needed(
		split_source.string(), split_destination.string(),
		split_rerun_failed, split_rerun_conflicts, "Selftest split configuration");
	const bool split_test_ok = split_fixture_written
		&& split_completed
		&& !split_failed
		&& split_conflicts
		&& split_read_ok
		&& current_conflict_text == "config_description=Current\n"
		&& archived_conflict_text == "config_description=Legacy\n"
		&& split_unique_removed
		&& !split_rerun_completed
		&& !split_rerun_failed
		&& !split_rerun_conflicts
		&& !std::filesystem::exists(split_source)
		&& !std::filesystem::exists(split_destination / "unique.uae")
		&& std::filesystem::exists(split_destination / "identical.uae");

	const auto case_variant_source = root / "case-variant-source";
	const auto case_variant_target = root / "case-variant-target";
	const bool case_variant_fixture_written = write_selftest_text_file(
		case_variant_source / "kick.rom", "legacy-rom\n")
		&& write_selftest_text_file(case_variant_target / "kick.rom", "canonical-rom\n");
	bool case_variant_conflicts = false;
	const bool case_variant_reconciled = case_variant_fixture_written
		&& reconcile_case_variant_with_target(
			case_variant_source, case_variant_target, case_variant_conflicts);
	std::string current_case_variant_text;
	std::string archived_case_variant_text;
	const auto case_variant_archive = std::filesystem::path(get_legacy_migration_backup_root())
		/ case_variant_source.filename();
	const bool case_variant_read_ok = read_selftest_text_file(
		case_variant_target / "kick.rom", current_case_variant_text)
		&& read_selftest_text_file(case_variant_archive / "kick.rom", archived_case_variant_text);
	legacy_migration_state_summary case_variant_state;
	case_variant_state.directory_case_conflicts = case_variant_conflicts;
	const bool case_variant_test_ok = case_variant_fixture_written
		&& case_variant_reconciled
		&& case_variant_conflicts
		&& case_variant_state.any_failures()
		&& case_variant_read_ok
		&& current_case_variant_text == "canonical-rom\n"
		&& archived_case_variant_text == "legacy-rom\n"
		&& !std::filesystem::exists(case_variant_source);
	settings_dir = original_settings_dir;

	// Deleting a configuration removes its own migration backups and no other file.
	const bool backup_created = std::filesystem::exists(backup_file);
	const auto numbered_backup = default_config.string() + ".amiberry-case-migration-1.bak";
	const auto last_backup = default_config.string() + ".amiberry-case-migration-last.bak";
	const auto other_config_backup = (std::filesystem::path(paths.config_path)
		/ "default-2.uae.amiberry-case-migration.bak").string();
	const auto padded_lookalike = default_config.string() + ".amiberry-case-migration-01.bak";
	const bool delete_fixture_written = write_selftest_text_file(numbered_backup, "backup\n")
		&& write_selftest_text_file(last_backup, "backup\n")
		&& write_selftest_text_file(other_config_backup, "backup\n")
		&& write_selftest_text_file(padded_lookalike, "backup\n");
	const bool delete_test_ok = backup_created
		&& delete_fixture_written
		&& remove_configuration_file(default_config.string())
		&& !std::filesystem::exists(default_config)
		&& !std::filesystem::exists(backup_file)
		&& !std::filesystem::exists(numbered_backup)
		&& !std::filesystem::exists(last_backup)
		&& std::filesystem::exists(other_config_backup)
		&& std::filesystem::exists(padded_lookalike)
		&& std::filesystem::exists(protected_config);

	const bool ok = read_ok
		&& !path_rewrite_failed
		&& migrated == 1
		&& migrated_default.find(paths.rom_path + "/kick.rom") != std::string::npos
		&& migrated_default.find(paths.harddrive_path + "/system.hdf") != std::string::npos
		&& migrated_default.find("hardfile_path=../HardDrives") != std::string::npos
		&& migrated_default.find("harddrives_backup") != std::string::npos
		&& migrated_default.find(legacy_rom + "/kick.rom") == std::string::npos
		&& migrated_default.find(legacy_harddrives + "/system.hdf") == std::string::npos
		&& migrated_protected == protected_text
		&& case_only_test_ok
		&& verification_rollback_test_ok
		&& settings_test_ok
		&& rename_test_ok
		&& split_test_ok
		&& case_variant_test_ok
		&& delete_test_ok;

	if (!ok)
	{
		fprintf(stderr, "path migration selftest: failed\n");
		fprintf(stderr, "migrated=%d read_ok=%d path_failed=%d case_only_ok=%d rollback_ok=%d settings_ok=%d rename_ok=%d split_ok=%d case_ok=%d delete_ok=%d root=%s\n",
			migrated, read_ok ? 1 : 0, path_rewrite_failed ? 1 : 0,
			case_only_test_ok ? 1 : 0,
			verification_rollback_test_ok ? 1 : 0,
			settings_test_ok ? 1 : 0, rename_test_ok ? 1 : 0, split_test_ok ? 1 : 0,
			case_variant_test_ok ? 1 : 0, delete_test_ok ? 1 : 0,
			root.string().c_str());
		return 1;
	}

	std::filesystem::remove_all(root, ec);
	printf("path migration selftest: OK\n");
	return 0;
}

static constexpr auto LEGACY_CLEANUP_DISMISSED_KEY = _T("LegacyCleanupDismissed");

static void append_legacy_cleanup_item(const std::string& label, const std::string& path, const bool is_directory)
{
	if (path.empty())
		return;

	for (const auto& item : legacy_cleanup_items)
	{
		if (path_strings_match(item.path, path))
			return;
	}

	legacy_cleanup_items.push_back({label, normalize_path_string(path), is_directory});
}

static void collect_legacy_settings_cleanup_items()
{
	if (amiberry_conf_file_overridden_from_cli)
		return;

	for (const auto& candidate_directory : get_legacy_settings_candidate_directories(g_portable_mode))
	{
		if (candidate_directory.empty())
			continue;

		const auto legacy_conf = join_path(candidate_directory, "amiberry.conf");
		if (my_existsfile2(legacy_conf.c_str()) && !path_strings_match(legacy_conf, amiberry_conf_file))
			append_legacy_cleanup_item("Legacy settings file", legacy_conf, false);

		const auto legacy_ini = join_path(candidate_directory, "amiberry.ini");
		if (my_existsfile2(legacy_ini.c_str()) && !path_strings_match(legacy_ini, amiberry_ini_file))
			append_legacy_cleanup_item("Legacy state file", legacy_ini, false);
	}
}

static void collect_legacy_bookmark_cleanup_items()
{
#if defined(MACOS_APP_STORE)
	const auto current_bookmarks_file = join_path(settings_dir, "bookmarks.plist");
	for (const auto& candidate_directory : get_legacy_bookmark_candidate_directories(g_portable_mode))
	{
		const auto legacy_bookmarks_file = join_path(candidate_directory, "bookmarks.plist");
		if (my_existsfile2(legacy_bookmarks_file.c_str())
			&& !path_strings_match(legacy_bookmarks_file, current_bookmarks_file))
		{
			append_legacy_cleanup_item("Legacy security bookmarks", legacy_bookmarks_file, false);
		}
	}
#endif
}

static std::vector<visual_asset_path_set> get_legacy_visual_asset_candidates_for_current_state()
{
	std::vector<visual_asset_path_set> legacy_candidates;
	append_visual_asset_candidate(legacy_candidates, get_legacy_default_visual_asset_paths(g_portable_mode));

	if (!base_content_path.empty())
	{
		append_visual_asset_candidate(legacy_candidates,
			get_visual_asset_path_set(get_legacy_base_content_path_set(base_content_path)));
	}
	else
	{
		const auto inferred_content_root = infer_content_root_from_configuration_path(config_path);
		if (!inferred_content_root.empty())
		{
			append_visual_asset_candidate(legacy_candidates,
				get_visual_asset_path_set(get_legacy_base_content_path_set(inferred_content_root)));
		}
	}

	return legacy_candidates;
}

static void collect_legacy_visual_cleanup_items()
{
	const auto current_visual_paths = get_current_visual_asset_path_set();
	for (const auto& legacy_paths : get_legacy_visual_asset_candidates_for_current_state())
	{
		if (!legacy_paths.themes_path.empty()
			&& my_existsdir(legacy_paths.themes_path.c_str())
			&& !path_strings_match(legacy_paths.themes_path, current_visual_paths.themes_path))
		{
			append_legacy_cleanup_item("Legacy Themes folder", legacy_paths.themes_path, true);
		}

		if (!legacy_paths.shaders_path.empty()
			&& my_existsdir(legacy_paths.shaders_path.c_str())
			&& !path_strings_match(legacy_paths.shaders_path, current_visual_paths.shaders_path))
		{
			append_legacy_cleanup_item("Legacy Shaders folder", legacy_paths.shaders_path, true);
		}

		if (!legacy_paths.bezels_path.empty()
			&& my_existsdir(legacy_paths.bezels_path.c_str())
			&& !path_strings_match(legacy_paths.bezels_path, current_visual_paths.bezels_path))
		{
			append_legacy_cleanup_item("Legacy Bezels folder", legacy_paths.bezels_path, true);
		}
	}
}

static std::string get_legacy_cleanup_destination_root()
{
#ifdef AMIBERRY_MACOS
	const auto home_dir_env = getenv("HOME");
	if (home_dir_env != nullptr && home_dir_env[0] != '\0')
		return normalize_path_string(std::string(home_dir_env) + "/.Trash");
#endif
	return join_path(settings_dir, "Legacy Cleanup");
}

static void refresh_legacy_cleanup_items()
{
	legacy_cleanup_items.clear();
	collect_legacy_settings_cleanup_items();
	collect_legacy_bookmark_cleanup_items();
	collect_legacy_visual_cleanup_items();
}

static void initialize_legacy_cleanup_prompt_state()
{
	legacy_cleanup_prompt_enabled = false;
	refresh_legacy_cleanup_items();

	if (legacy_cleanup_items.empty())
	{
		regdelete(nullptr, LEGACY_CLEANUP_DISMISSED_KEY);
		return;
	}

	if (legacy_migration_state.any_failures())
		return;

	const bool migration_happened_this_run = legacy_migration_state.any_migrated();
	const int cleanup_dismissed = regexists(nullptr, LEGACY_CLEANUP_DISMISSED_KEY);

	if (migration_happened_this_run)
	{
		regdelete(nullptr, LEGACY_CLEANUP_DISMISSED_KEY);
		return;
	}

	if (cleanup_dismissed)
		return;

	legacy_cleanup_prompt_enabled = true;
}

bool should_show_legacy_cleanup_prompt()
{
	return legacy_cleanup_prompt_enabled && !legacy_cleanup_items.empty();
}

std::vector<std::string> get_legacy_cleanup_prompt_items()
{
	std::vector<std::string> items;
	items.reserve(legacy_cleanup_items.size());
	for (const auto& item : legacy_cleanup_items)
		items.emplace_back(item.label + ": " + item.path);
	return items;
}

bool legacy_cleanup_uses_trash()
{
#if defined(AMIBERRY_MACOS)
	return true;
#else
	return false;
#endif
}

bool cleanup_legacy_items(std::vector<std::string>& failed_items)
{
	failed_items.clear();

	const auto destination_root = get_legacy_cleanup_destination_root();
	ensure_directory_exists(destination_root);

	bool moved_any = false;
	for (const auto& item : legacy_cleanup_items)
	{
		if ((!item.is_directory && !my_existsfile2(item.path.c_str()))
			|| (item.is_directory && !my_existsdir(item.path.c_str())))
		{
			continue;
		}

		const auto destination_path = get_unique_destination_path(destination_root,
			std::filesystem::path(item.path));
		std::string error_message;
		if (!move_path_with_fallback(item.path, destination_path.string(), error_message))
		{
			failed_items.emplace_back(item.label + ": " + item.path);
			write_log("Legacy cleanup: failed to move %s to %s: %s\n",
				item.path.c_str(), destination_path.string().c_str(), error_message.c_str());
		}
		else
		{
			moved_any = true;
			write_log("Legacy cleanup: moved %s to %s\n",
				item.path.c_str(), destination_path.string().c_str());
		}
	}

	refresh_legacy_cleanup_items();
	legacy_cleanup_prompt_enabled = !legacy_cleanup_items.empty() && !failed_items.empty();

	if (legacy_cleanup_items.empty())
	{
		regdelete(nullptr, LEGACY_CLEANUP_DISMISSED_KEY);
	}

	return moved_any && failed_items.empty();
}

void postpone_legacy_cleanup_prompt()
{
	legacy_cleanup_prompt_enabled = false;
}

void dismiss_legacy_cleanup_prompt()
{
	legacy_cleanup_prompt_enabled = false;
	regsetint(nullptr, LEGACY_CLEANUP_DISMISSED_KEY, 1);
}

static void update_startup_migration_notice_state()
{
	startup_migration_notice_pending = legacy_migration_state.any_migrated() || legacy_migration_state.any_failures();
}

static void persist_bootstrap_settings_after_migration_if_needed()
{
	if ((!legacy_migration_state.config_migrated && !legacy_migration_state.settings_rewrite_needed)
		|| amiberry_conf_file_overridden_from_cli)
	{
		return;
	}

	save_amiberry_settings();
	write_log("Settings migration: rewrote bootstrap settings file at %s\n", amiberry_conf_file.c_str());
}

bool consume_startup_migration_notice(std::string& title, std::string& message)
{
	if (!startup_migration_notice_pending)
		return false;

	startup_migration_notice_pending = false;

	const auto settings_root = settings_dir.empty() ? get_settings_directory(g_portable_mode) : settings_dir;
	const auto backup_root = get_legacy_migration_backup_root();
	const auto visuals_root = get_current_visual_assets_root_path();
	const auto subject_description = describe_layout_migration_subjects(legacy_migration_state);
	const auto bootstrap_destination_label = get_bootstrap_destination_label(legacy_migration_state);

	if (legacy_migration_state.any_failures())
	{
		title = "Amiberry Migration Review Needed";
		message = "Amiberry could not fully migrate your " + subject_description + " into the new layout.\n\n";

		if (!bootstrap_destination_label.empty())
			message += bootstrap_destination_label + settings_root + "\n\n";
		if (legacy_migration_state.visuals_migrated
			|| legacy_migration_state.visuals_failed
			|| legacy_migration_state.visuals_conflicts)
		{
			message += "Visual asset folders now default to:\n\n  " + visuals_root + "\n\n";
		}
		if (legacy_migration_state.configurations_conflicts || legacy_migration_state.directory_case_conflicts
			|| legacy_migration_state.visuals_conflicts)
		{
			message += "Conflicting legacy files were preserved under:\n\n  " + backup_root
				+ "\n\n(or left in their original location if they could not be archived).\n\n";
		}
		message += "Files that could not be moved were left in place.\n";
		if (!amiberry_options.write_logfile)
			message += "Enable logging under Paths and restart Amiberry to record the details.";
		else if (debugfile == nullptr)
			message += "The details could not be recorded because the log file could not be opened:\n\n  " + logfile_path;
		else
			message += "Details are in the log file:\n\n  " + logfile_path;
		return true;
	}

	title = "Amiberry Migration";
	message = "Amiberry migrated your " + subject_description + " into the new layout.\n\n";

	if (!bootstrap_destination_label.empty())
		message += bootstrap_destination_label + settings_root + "\n\n";
	if (legacy_migration_state.visuals_migrated)
		message += "Visual asset folders now default to:\n\n  " + visuals_root + "\n\n";
	message += "Your remaining content folders stay in their existing location.";
	return true;
}

static void resolve_bootstrap_settings_paths(const bool portable_mode, const bool ensure_settings_root)
{
	settings_dir = get_settings_directory(portable_mode);
	if (ensure_settings_root)
		ensure_directory_exists(settings_dir);
	amiberry_ini_file = join_path(settings_dir, "amiberry.ini");
	if (!amiberry_conf_file_overridden_from_cli)
		amiberry_conf_file = join_path(settings_dir, "amiberry.conf");
}

static bool ensure_directory_exists_if_missing(const std::string& directory_path)
{
	if (directory_path.empty() || my_existsdir(directory_path.c_str()))
		return false;

	ensure_directory_exists(directory_path);
	return true;
}

#ifdef AMIBERRY_MACOS
static std::string get_macos_app_resources_directory()
{
	char exepath[MAX_DPATH];
	uint32_t size = sizeof exepath;
	std::string app_directory;
	if (_NSGetExecutablePath(exepath, &size) == 0)
	{
		size_t last_slash_idx = string(exepath).rfind('/');
		if (std::string::npos != last_slash_idx)
		{
			app_directory = string(exepath).substr(0, last_slash_idx);
		}
		last_slash_idx = app_directory.rfind('/');
		if (std::string::npos != last_slash_idx)
		{
			app_directory = app_directory.substr(0, last_slash_idx);
		}
	}
	if (app_directory.empty())
		return {};
	return join_path(app_directory, "Resources");
}
#endif

#ifdef LIBRETRO
static void append_libretro_whdboot_seed_root_candidates(std::vector<std::string>& candidates,
	const char* env_name)
{
	const auto* root = std::getenv(env_name);
	if (root == nullptr || root[0] == '\0')
		return;

	const std::string root_path = root;
	append_unique_path_candidate(candidates, join_path(root_path, "whdboot"));
	append_unique_path_candidate(candidates, join_path(join_path(root_path, "amiberry"), "whdboot"));
	append_unique_path_candidate(candidates, join_path(join_path(root_path, "Amiberry"), "whdboot"));
	append_unique_path_candidate(candidates, root_path);
}

static void append_libretro_whdboot_seed_source_candidates(std::vector<std::string>& candidates,
	const std::string& subdirectory)
{
	if (subdirectory != "whdboot")
		return;

	append_libretro_whdboot_seed_root_candidates(candidates, "AMIBERRY_WHDBOOT_ASSETS_DIR");
	append_libretro_whdboot_seed_root_candidates(candidates, "AMIBERRY_WHDBOOT_PATH");
	append_libretro_whdboot_seed_root_candidates(candidates, "AMIBERRY_LIBRETRO_SYSTEM_DIR");
	append_libretro_whdboot_seed_root_candidates(candidates, "AMIBERRY_LIBRETRO_SAVE_DIR");
	append_libretro_whdboot_seed_root_candidates(candidates, "AMIBERRY_LIBRETRO_CONTENT_DIR");
}
#endif

static std::vector<std::string> get_seed_source_candidates(const std::string& subdirectory,
	const bool include_usr_local_share)
{
	std::vector<std::string> candidates;
#ifdef LIBRETRO
	append_libretro_whdboot_seed_source_candidates(candidates, subdirectory);
#endif
#ifdef AMIBERRY_IOS
	const auto app_bundle_dir = get_ios_app_bundle_directory();
	if (!app_bundle_dir.empty())
		append_unique_path_candidate(candidates, join_path(app_bundle_dir, subdirectory));
#elif defined(AMIBERRY_MACOS)
	const auto app_resources_dir = get_macos_app_resources_directory();
	if (!app_resources_dir.empty())
		append_unique_path_candidate(candidates, join_path(app_resources_dir, subdirectory));
#else
#if !defined(LIBRETRO) && !defined(__ANDROID__) && !defined(_WIN32)
	const auto append_existing_seed_directory = [&](const std::string& root)
	{
		const auto candidate = join_path(root, subdirectory);
		if (!candidate.empty() && my_existsdir(candidate.c_str()))
			append_unique_path_candidate(candidates, candidate);
	};
	// Executable-relative resources belong to the binary being run: a portable
	// copy or a development build. A relocated installation root outranks them
	// only outside portable mode, and the compiled data directory follows both.
	if (g_portable_mode)
		append_existing_seed_directory(get_desktop_executable_directory());
	append_existing_seed_directory(get_relocated_installed_resource_roots().data);
	append_existing_seed_directory(get_desktop_executable_directory());
	append_existing_seed_directory(AMIBERRY_DATADIR);
	append_existing_seed_directory("/usr/share/amiberry");
	if (include_usr_local_share)
		append_existing_seed_directory("/usr/local/share/amiberry");
#else
	const auto executable_directory = get_desktop_executable_directory();
	if (!executable_directory.empty())
		append_unique_path_candidate(candidates, join_path(executable_directory, subdirectory));
	append_unique_path_candidate(candidates, join_path(AMIBERRY_DATADIR, subdirectory));
#if !defined(_WIN32)
	append_unique_path_candidate(candidates, join_path("/usr/share/amiberry", subdirectory));
	if (include_usr_local_share)
		append_unique_path_candidate(candidates, join_path("/usr/local/share/amiberry", subdirectory));
#endif
#endif
#endif
	return candidates;
}

static bool copy_missing_directory_contents_if_exists(const std::string& source_dir, const std::string& destination_dir)
{
	if (source_dir.empty() || destination_dir.empty() || !my_existsdir(source_dir.c_str()))
		return false;
	if (path_strings_match(source_dir, destination_dir))
		return false;

	ensure_directory_exists(destination_dir);

	try
	{
		std::filesystem::copy(host_path(source_dir), host_path(destination_dir),
			std::filesystem::copy_options::recursive | std::filesystem::copy_options::skip_existing);
		return true;
	}
	catch (const std::exception& e)
	{
		write_log("Failed to seed missing files from %s to %s: %s\n",
			source_dir.c_str(), destination_dir.c_str(), e.what());
		return false;
	}
}

static bool seed_missing_directory_contents_from_candidates(const std::string& destination_dir,
	const std::vector<std::string>& source_candidates)
{
	for (const auto& candidate : source_candidates)
	{
		if (copy_missing_directory_contents_if_exists(candidate, destination_dir))
			return true;
	}

	return false;
}

static void ensure_amiberry_user_directories()
{
	ensure_directory_exists_if_missing(config_path);
	if (!plugins_dir.empty())
		ensure_directory_exists_if_missing(plugins_dir);

	ensure_directory_exists_if_missing(controllers_path);
	ensure_directory_exists_if_missing(whdboot_path);
	ensure_directory_exists_if_missing(whdload_arch_path);
	ensure_directory_exists_if_missing(floppy_path);
	ensure_directory_exists_if_missing(harddrive_path);
	ensure_directory_exists_if_missing(cdrom_path);
	ensure_directory_exists_if_missing(rom_path);
	ensure_directory_exists_if_missing(rp9_path);
	ensure_directory_exists_if_missing(saveimage_dir);
	ensure_directory_exists_if_missing(savestate_dir);
	ensure_directory_exists_if_missing(ripper_path);
	ensure_directory_exists_if_missing(input_dir);
	ensure_directory_exists_if_missing(screenshot_dir);
	ensure_directory_exists_if_missing(nvram_dir);
	ensure_directory_exists_if_missing(video_dir);
	ensure_directory_exists_if_missing(themes_path);
	ensure_directory_exists_if_missing(shaders_path);
	ensure_directory_exists_if_missing(bezels_path);
}

static bool controller_seed_files_missing()
{
	return !file_exists(join_path(controllers_path, "gamecontrollerdb.txt"));
}

static void seed_default_controller_files_if_needed()
{
	if (!controller_seed_files_missing())
		return;

	seed_missing_directory_contents_from_candidates(controllers_path,
		get_seed_source_candidates("controllers", true));
}

static void ensure_whdboot_runtime_directories()
{
	const char* subdirectories[] = {
		"save-data",
		"save-data/Autoboots",
		"save-data/Debugs",
		"save-data/Kickstarts",
		"save-data/Savegames",
		"game-data",
	};

	for (const auto* subdirectory : subdirectories)
		ensure_directory_exists(join_path(whdboot_path, subdirectory));
}

extern std::string get_xml_timestamp(const std::string& xml_filename);
extern std::string get_json_timestamp(const std::string& json_filename);

static bool should_cancel_whdboot_download(std::atomic<bool>* cancel_flag)
{
	return cancel_flag != nullptr && cancel_flag->load();
}

static bool report_whdboot_download_progress(
	const std::function<bool(const whdboot_download_progress&)>& progress_cb,
	std::atomic<bool>* cancel_flag,
	const int step,
	const int total_steps,
	const std::string& label,
	const int64_t bytes_downloaded,
	const int64_t bytes_total)
{
	if (should_cancel_whdboot_download(cancel_flag))
		return true;

	if (!progress_cb)
		return false;

	whdboot_download_progress progress;
	progress.step = step;
	progress.total_steps = total_steps;
	progress.label = label;
	progress.bytes_downloaded = bytes_downloaded;
	progress.bytes_total = bytes_total;
	return progress_cb(progress);
}

// WHDLoad (Bert Jahn, whdload.de), the Kickstart RTB files (Aminet,
// skick346), JST (Aminet) and the optional Amiga libraries (see below) are
// not bundled with Amiberry: their licences do not allow commercial
// redistribution. They are fetched on demand from their authors'
// distribution points instead.
static const char* const whdload_usr_url = "https://whdload.de/whdload/WHDLoad_usr.lha";
static const char* const skick346_url = "https://aminet.net/util/boot/skick346.lha";
// skick346.lha is frozen on Aminet: its SHA-256 is pinned so a corrupted
// or impersonated download is refused before anything is decoded from it.
static const char* const skick346_sha256 =
	"02b4d01852d12ab391c6469064f917221a0f7319fd0b3ba6c359403ec1d59f96";
static const char* const jst_url = "https://aminet.net/game/patch/jst.lha";

bool whdboot_can_download()
{
#if defined(LIBRETRO)
	return false;
#elif defined(AMIBERRY_HAS_CURL) || defined(AMIBERRY_IOS)
	return true;
#else
	return false;
#endif
}

// The kickstart relocation files skick346.lha provides (the non-beta ones
// the booter links). kick31034.A1000.RTB is not in skick346 and stays
// bundled; kick33192.A500.RTB is byte-identical to skick346's
// kick33180.A500.RTB and is created as its copy when missing.
const std::vector<std::string>& whdboot_skick_rtb_files()
{
	static const std::vector<std::string> files = {
		"kick33180.A500.RTB",
		"kick34005.A500.RTB",
		"kick37175.A500.RTB",
		"kick36143.A3000.RTB",
		"kick39106.A1200.RTB",
		"kick40063.A600.RTB",
		"kick40068.A1200.RTB",
		"kick40068.A4000.RTB"
	};
	return files;
}

static std::string whdboot_rtb_destination(const std::string& filename)
{
	return join_path(whdboot_path, join_path("save-data/Kickstarts", filename));
}

static bool whdboot_skick_rtbs_missing()
{
	for (const auto& filename : whdboot_skick_rtb_files())
	{
		if (!file_exists(whdboot_rtb_destination(filename)))
			return true;
	}
	return false;
}

// The optional Amiga libraries the booter mounts for WHDLoad and slaves:
// the XPK stack (Dirk Stöcker), MMULib's 68040.library (Thomas Richter),
// explode.library (Struijk/Brouwer) and OctaMED's medplayer.library
// (Teijo Kinnunen, RBF Software). Their licences do not allow bundling
// them with Amiberry either, so like WHDLoad and the RTB files they are
// downloaded only on request from their authors' Aminet packages. The
// frozen ones are pinned by SHA-256 so a corrupted or impersonated
// download is refused before anything is decoded from it (MMULib, which
// is updated in place, is not; see below). They install into the WHDBoot folder's
// writable Libs drawer, which set_booter_drives mounts for the boot.
static const char* const xpk_user_url = "https://aminet.net/util/pack/xpk_User.lha";
static const char* const xpk_user_sha256 =
	"ec48c2820e45e64e1c1970592f06dc32c64546a6c7d545b39c79b469012879f3";
// MMULib.lha is re-uploaded in place on Aminet with every release, so a
// pin would reject each new version: it is not pinned, and relies on the
// HTTPS download plus each member's size and CRC check.
static const char* const mmulib_url = "https://aminet.net/util/libs/MMULib.lha";
static const char* const explode_url = "https://aminet.net/util/libs/explode-7.lha";
static const char* const explode_sha256 =
	"140f6b4190c5bf739a587aa3dc14a72b135e35ac22394cc0901001a4647f853a";
// medplayer.library ships inside the OctaMED V5 tutorial disk 4, the
// official Aminet copy of Teijo Kinnunen's player library.
static const char* const medplayer_url = "https://aminet.net/docs/help/OctV5_Tut4.lha";
static const char* const medplayer_sha256 =
	"d6ec0581195b76a3c6b9955e921d431451cd56bbeb74f190c7ce2d7614fff89a";

// The XPK client libraries xpk_User.lha carries in its Libs/compressors
// drawer; xpkmaster.library looks for them in LIBS:Compressors.
const std::vector<std::string>& whdboot_xpk_compressor_files()
{
	static const std::vector<std::string> files = {
		"xpkCBR0.library", "xpkDLTA.library", "xpkDUKE.library", "xpkFAST.library",
		"xpkFRLE.library", "xpkHFMN.library", "xpkHUFF.library", "xpkIMPL.library",
		"xpkMASH.library", "xpkNONE.library", "xpkNUKE.library", "xpkRAKE.library",
		"xpkRLEN.library", "xpkSHRI.library", "xpkSMPL.library", "xpkSQSH.library"
	};
	return files;
}

static std::string whdboot_library_destination(const std::string& root, const std::string& filename)
{
	return join_path(root, join_path("Libs", filename));
}

static bool whdboot_xpk_libraries_missing(const std::string& root)
{
	if (!file_exists(whdboot_library_destination(root, "xpkmaster.library")))
		return true;
	for (const auto& filename : whdboot_xpk_compressor_files())
	{
		if (!file_exists(whdboot_library_destination(root, join_path("Compressors", filename))))
			return true;
	}
	return false;
}

// MMULib's 68040.library needs its mmu.library and 680x0.library.
static const char* const whdboot_mmulib_files[] = {
	"68040.library", "mmu.library", "680x0.library"
};

static bool whdboot_mmu_library_missing(const std::string& root)
{
	for (const auto* filename : whdboot_mmulib_files)
	{
		if (!file_exists(whdboot_library_destination(root, filename)))
			return true;
	}
	return false;
}

static bool whdboot_explode_library_missing(const std::string& root)
{
	return !file_exists(whdboot_library_destination(root, "explode.library"));
}

static bool whdboot_medplayer_library_missing(const std::string& root)
{
	return !file_exists(whdboot_library_destination(root, "medplayer.library"));
}

// True once every optional Amiga library the download installs is
// present. Each of them is optional for a given game, so the status only
// reports that none is missing.
bool whdboot_optional_libraries_installed(const std::string& root)
{
	return !whdboot_xpk_libraries_missing(root) && !whdboot_mmu_library_missing(root)
		&& !whdboot_explode_library_missing(root) && !whdboot_medplayer_library_missing(root);
}

bool whdboot_optional_libraries_installed()
{
	return whdboot_optional_libraries_installed(whdboot_path);
}

// Whether a machine runs that the download's archive handling must not
// touch: extracting uses the zfile/LhA global state a running emulation
// reads its mounted archives through. Paused machines (the pause key, the
// built-in GUI or the native settings window hold them) are fine.
bool whdboot_emulation_blocks_downloads()
{
	if (!emulating)
		return false;
	if (pause_emulation != 0)
		return false;
#ifdef AMIBERRY_NATIVE_HOST
	if (native_host_settings_open())
		return false;
#endif
#ifndef LIBRETRO
	// The built-in GUI (amiberry_gui.cpp, not part of the libretro core).
	extern int gui_active;
	if (gui_active > 0)
		return false;
#endif
	return true;
}

// The LhA CRC (the one the archive headers store), computed over the
// member's original bytes. Runs incrementally over chunks.
static unsigned int whdboot_lha_crc16(const unsigned char* data, size_t length, unsigned int crc)
{
	for (size_t i = 0; i < length; i++)
	{
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++)
			crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
	}
	return crc & 0xffff;
}

struct whdboot_lha_member
{
	bool found = false;
	bool has_crc = false;
	unsigned int crc = 0;
	long long size = -1;
};

static void whdboot_normalize_archive_name(std::string& name)
{
	for (char& c : name)
		if (c == '\\' || c == '\xff' || c == static_cast<char>(0xff))
			c = '/';
}

// Walks the LhA headers of a local archive directly - level 0 (the Aminet
// archives) and level 1 (whdload.de's WHDLoad_usr.lha), the layout
// src/archivers/lha/header.cpp parses - and returns the member's stored
// CRC and original size, so an extraction can be verified before it
// replaces anything. Anything else (other header levels, unreadable
// headers, a missing member) reports "not found", which makes the
// extraction refuse: fail safe.
static whdboot_lha_member whdboot_lha_lookup_member(const std::string& archive_path, const std::string& member_name)
{
	whdboot_lha_member info;
	FILE* fp = host_fopen(archive_path.c_str(), "rb");
	if (!fp)
		return info;

	std::string wanted = member_name;
	whdboot_normalize_archive_name(wanted);
	unsigned char base[1024];

	for (;;)
	{
		const int header_size = fgetc(fp);
		if (header_size == EOF || header_size == 0)
			break; // end of the archive
		if (header_size < 23 || header_size > 1000)
			break; // implausible: refuse
		if (fread(base, 1, header_size - 1, fp) != static_cast<size_t>(header_size - 1))
			break;
		// base[i] is the byte at file offset i + 1 (I_METHOD 2,
		// I_PACKED_SIZE 7, I_ORIGINAL_SIZE 11, I_HEADER_LEVEL 20,
		// I_NAME_LENGTH 21, I_NAME 22; the CRC follows the name).
		const int level = base[19];
		if (level != 0 && level != 1)
			break;
		unsigned int packed_size = base[6] | (base[7] << 8) | (base[8] << 16) | (static_cast<unsigned int>(base[9]) << 24);
		const auto original_size = static_cast<long long>(base[10] | (base[11] << 8)
			| (base[12] << 16) | (static_cast<long long>(base[13]) << 24));
		const size_t name_length = base[20];
		if (name_length == 0 || 22 + name_length > static_cast<size_t>(header_size))
			break;
		std::string name(reinterpret_cast<char*>(base) + 21, name_length);
		whdboot_normalize_archive_name(name);

		bool has_crc = false;
		unsigned int crc = 0;
		if (level == 0)
		{
			// The two bytes behind the base are the CRC of a classic
			// level-0 header (an OS-extended one carries it inside).
			const long extend = header_size - static_cast<long>(name_length) - 22;
			if (extend >= 0)
			{
				has_crc = true;
				unsigned char trailing[2];
				if (fread(trailing, 1, 2, fp) != 2)
					break;
				if (header_size >= 24 + static_cast<int>(name_length))
					crc = base[21 + name_length] | (base[22 + name_length] << 8);
				else
					crc = trailing[0] | (trailing[1] << 8);
			}
			else
			{
				unsigned char trailing[2];
				if (fread(trailing, 1, 2, fp) != 2)
					break;
			}
		}
		else
		{
			// A level-1 header is followed by extension headers - each a
			// 2-byte size N (counting itself), then N - 2 content bytes
			// with a type first - until a zero size. Types 1 and 2 carry
			// the file name and its directory; the packed size counts the
			// extension bytes, so the payload is what remains.
			unsigned int extension_bytes = 0;
			std::string directory;
			for (;;)
			{
				unsigned char size_bytes[2];
				if (fread(size_bytes, 1, 2, fp) != 2)
				{
					fclose(fp);
					return info;
				}
				const unsigned int size = size_bytes[0] | (size_bytes[1] << 8);
				if (size == 0)
					break;
				unsigned char content[256];
				// Extensions carry a type byte and at most a name or a
				// directory: anything longer than the buffer is refused, not
				// read (the size is archive-controlled and 16-bit).
				if (size < 3 || size > 2 + static_cast<unsigned int>(sizeof content)
					|| extension_bytes + size > packed_size)
				{
					fclose(fp);
					return info;
				}
				if (fread(content, 1, size - 2, fp) != size - 2)
				{
					fclose(fp);
					return info;
				}
				extension_bytes += size;
				if (content[0] == 0x01) // the file name
					name.assign(reinterpret_cast<char*>(content) + 1, size - 3);
				else if (content[0] == 0x02) // its directory
					directory.assign(reinterpret_cast<char*>(content) + 1, size - 3);
			}
			if (!directory.empty())
			{
				// The directory extension separates and terminates its
				// path with 0xff; normalized, it already ends in '/'.
				whdboot_normalize_archive_name(directory);
				if (directory.back() != '/')
					directory += '/';
				name = directory + name;
			}
			whdboot_normalize_archive_name(name);
			packed_size -= extension_bytes;
			if (header_size >= 24 + static_cast<int>(name_length))
			{
				has_crc = true;
				crc = base[21 + name_length] | (base[22 + name_length] << 8);
			}
		}

		if (strcasecmp(name.c_str(), wanted.c_str()) == 0)
		{
			info.found = true;
			info.has_crc = has_crc;
			info.crc = crc;
			info.size = original_size;
			break;
		}

		if (fseek(fp, static_cast<long>(packed_size), SEEK_CUR) != 0)
			break;
	}

	fclose(fp);
	return info;
}

static std::string whdboot_file_sha256(const std::string& path)
{
	CSha256 sha;
	Sha256_Init(&sha);

	FILE* fp = host_fopen(path.c_str(), "rb");
	if (!fp)
		return {};
	unsigned char buffer[65536];
	size_t bytes;
	while ((bytes = fread(buffer, 1, sizeof buffer, fp)) > 0)
		Sha256_Update(&sha, buffer, static_cast<unsigned>(bytes));
	const bool read_error = ferror(fp) != 0;
	fclose(fp);
	if (read_error)
		return {};

	unsigned char digest[SHA256_DIGEST_SIZE];
	Sha256_Final(&sha, digest);
	char hex[SHA256_DIGEST_SIZE * 2 + 1];
	for (size_t i = 0; i < SHA256_DIGEST_SIZE; i++)
		snprintf(hex + i * 2, 3, "%02x", digest[i]);
	return hex;
}

// zfile builds its archive paths with the host separator: a '/' inside a
// member name would not be found on Windows.
static std::string whdboot_archive_member_path(const std::string& archive_path, const std::string& member_name)
{
	std::string member = member_name;
	for (char& c : member)
		if (c == '/')
			c = FSDB_DIR_SEPARATOR;
	return archive_path + FSDB_DIR_SEPARATOR_S + member;
}

// Extracts one member of an archive to destination_path, verifying what
// was extracted (size and the header's CRC) before anything is replaced:
// the member goes to a temporary file first and is renamed over the
// destination only after it proved intact, so a corrupt download never
// destroys the previous copy. allow_replace = false (the RTB and JST
// rule: fetch once, never overwrite) extracts only when the destination
// does not exist.
static bool whdboot_extract_archive_member_to_file(const std::string& archive_path, const std::string& member_name,
	const std::string& destination_path, const bool allow_replace)
{
	if (!allow_replace && file_exists(destination_path))
		return true;

	const whdboot_lha_member member = whdboot_lha_lookup_member(archive_path, member_name);
	if (!member.found || member.size <= 0)
	{
		write_log("WHDBooter - could not verify %s in %s (member missing or unsupported header); keeping any previous copy\n",
			member_name.c_str(), archive_path.c_str());
		return false;
	}

	bool ok = false;
	{
	std::lock_guard<std::recursive_mutex> extraction_guard(zarchive_access_mutex);
	struct zvolume* zv = zfile_fopen_archive(archive_path.c_str());
	if (!zv)
	{
		write_log("WHDBooter - could not open archive %s\n", archive_path.c_str());
		return false;
	}

	const std::string member_path = whdboot_archive_member_path(archive_path, member_name);
	struct zfile* zf = zfile_open_archive(member_path.c_str(), 0);
	ok = zf != nullptr;
	if (ok)
	{
		const std::string temp_path = destination_path + ".new";
		FILE* fp = host_fopen(temp_path.c_str(), "wb");
		ok = fp != nullptr;
		if (ok)
		{
			unsigned char buffer[65536];
			size_t bytes;
			while ((bytes = zfile_fread(buffer, 1, sizeof buffer, zf)) > 0)
			{
				if (fwrite(buffer, 1, bytes, fp) != bytes)
				{
					ok = false;
					break;
				}
			}
			fclose(fp);

			if (ok)
			{
				// Verify the extracted bytes against the archive header.
				FILE* verify = host_fopen(temp_path.c_str(), "rb");
				ok = verify != nullptr;
				if (ok)
				{
					unsigned int crc = 0;
					long long total = 0;
					while ((bytes = fread(buffer, 1, sizeof buffer, verify)) > 0)
					{
						crc = whdboot_lha_crc16(buffer, bytes, crc);
						total += static_cast<long long>(bytes);
					}
					fclose(verify);
					if (total != member.size)
					{
						write_log("WHDBooter - %s in %s is %lld bytes, expected %lld; keeping any previous copy\n",
							member_name.c_str(), archive_path.c_str(), total, member.size);
						ok = false;
					}
					else if (member.has_crc && crc != member.crc)
					{
						write_log("WHDBooter - CRC mismatch for %s in %s; keeping any previous copy\n",
							member_name.c_str(), archive_path.c_str());
						ok = false;
					}
				}
			}

			if (ok)
			{
				std::error_code rename_error;
				// std::filesystem::rename replaces an existing destination
				// on Windows as well.
				std::filesystem::rename(host_path(temp_path), host_path(destination_path), rename_error);
				if (rename_error)
				{
					write_log("WHDBooter - could not install %s: %s\n",
						destination_path.c_str(), rename_error.message().c_str());
					ok = false; // the previous copy stays in place
				}
			}
			if (!ok)
				host_remove(temp_path.c_str());
		}
	}
	zfile_fclose_archive(zv); // closes the member's zfile as well
	} // the archive lock ends with the volume

	if (ok)
		write_log("WHDBooter - installed %s from %s\n", destination_path.c_str(), archive_path.c_str());
	return ok;
}

// Downloads one of the on-demand archives to archive_path (a scratch name
// inside the WHDBoot folder; removed by the caller after extraction).
static bool whdboot_fetch_archive(const int step, const int total_steps, const std::string& label,
	const char* const url, const std::string& archive_path,
	const std::function<bool(const whdboot_download_progress&)>& progress_cb,
	std::atomic<bool>* cancel_flag)
{
	if (report_whdboot_download_progress(progress_cb, cancel_flag, step, total_steps, label, 0, 0))
		return false;
	write_log("Downloading %s ...\n", archive_path.c_str());
	return download_file(url, archive_path, false,
		[&](const int64_t dlnow, const int64_t dltotal)
		{
			return report_whdboot_download_progress(progress_cb, cancel_flag, step, total_steps,
				label, dlnow, dltotal);
		},
		cancel_flag);
}

// Downloads one of the optional-library archives and installs the members
// listed, each CRC-verified and moved into place atomically. A frozen
// archive is SHA-256-checked first, like skick346.lha (sha256 == nullptr
// for one that is updated in place). Destinations that already exist are
// left alone, so a library the user placed in the WHDBoot folder is never
// overwritten; the caller only fetches while one of them is missing.
static bool whdboot_install_pinned_library_archive(
	const int step, const int total_steps, const std::string& label,
	const char* const url, const char* const sha256, const char* const archive_name,
	const std::vector<std::pair<std::string, std::string>>& members,
	const std::function<bool(const whdboot_download_progress&)>& progress_cb,
	std::atomic<bool>* cancel_flag)
{
	const auto archive = join_path(whdboot_path, archive_name);
	bool ok = false;
	if (whdboot_fetch_archive(step, total_steps, label, url, archive, progress_cb, cancel_flag))
	{
		const auto digest = sha256 ? whdboot_file_sha256(archive) : std::string();
		if (sha256 && digest != sha256)
		{
			write_log("WHDBooter - %s is not the pinned %s (SHA-256 %s, expected %s); not extracting\n",
				archive.c_str(), archive_name, digest.c_str(), sha256);
		}
		else
		{
			ok = true;
			for (const auto& [member, destination] : members)
			{
				if (file_exists(destination))
					continue;
				if (!whdboot_extract_archive_member_to_file(archive, member, destination, false))
					ok = false;
			}
		}
	}
	host_remove(archive.c_str());
	return ok;
}

// One download at a time: the zfile/LhA state the extraction uses is not
// re-entrant, and two runs would share the same scratch files.
static std::atomic<bool> whdboot_download_active{ false };

whdboot_download_result download_whdboot_assets(
	const std::function<bool(const whdboot_download_progress&)>& progress_cb,
	std::atomic<bool>* cancel_flag)
{
	whdboot_download_result result;
	if (!whdboot_can_download())
	{
		write_log("WHDBooter - downloads are not available in this build\n");
		result.outcome = whdboot_download_outcome::failed;
		return result;
	}

	bool expected = false;
	if (!whdboot_download_active.compare_exchange_strong(expected, true))
	{
		write_log("WHDBooter - a download is already in progress\n");
		result.outcome = whdboot_download_outcome::busy;
		return result;
	}
	struct whdboot_download_guard
	{
		~whdboot_download_guard() { whdboot_download_active.store(false); }
	} download_guard;

	if (whdboot_emulation_blocks_downloads())
	{
		write_log("WHDBooter - a machine is running; stop it (or open the settings) before downloading\n");
		result.outcome = whdboot_download_outcome::busy;
		return result;
	}

	write_log("Downloading WHDBoot runtime assets into %s\n", whdboot_path.c_str());
	write_log("WHDLoad comes from whdload.de; the RTB files, JST and the optional Amiga libraries from Aminet\n");

	ensure_whdboot_runtime_directories();

	// WHDLoad is always re-fetched so an update installs new releases. The
	// RTB files, JST and the optional Amiga libraries (XPK, MMULib's
	// 68040.library, explode.library, medplayer.library) are fetched only
	// while one is missing, JST only when it is selected; existing files
	// are never overwritten.
	const bool jst_step = amiberry_options.use_jst_instead_of_whd
		&& !file_exists(join_path(whdboot_path, "JST"));
	const bool rtbs_step = whdboot_skick_rtbs_missing();
	const bool xpk_step = whdboot_xpk_libraries_missing(whdboot_path);
	const bool mmu_step = whdboot_mmu_library_missing(whdboot_path);
	const bool explode_step = whdboot_explode_library_missing(whdboot_path);
	const bool medplayer_step = whdboot_medplayer_library_missing(whdboot_path);
	const int total_steps = 4 + (jst_step ? 1 : 0) + (rtbs_step ? 1 : 0)
		+ (xpk_step ? 1 : 0) + (mmu_step ? 1 : 0)
		+ (explode_step ? 1 : 0) + (medplayer_step ? 1 : 0);

	bool any_success = false;
	bool any_failure = false;

	const auto do_download = [&](const int step, const std::string& label, const std::string& url,
		const std::string& destination, const bool keep_backup, const bool record_failure = true) -> bool
	{
		if (report_whdboot_download_progress(progress_cb, cancel_flag, step, total_steps, label, 0, 0))
			return false;

		write_log("Downloading %s ...\n", destination.c_str());
		const auto ok = download_file(url, destination, keep_backup,
			[&](const int64_t dlnow, const int64_t dltotal)
			{
				return report_whdboot_download_progress(progress_cb, cancel_flag, step, total_steps,
					label, dlnow, dltotal);
			},
			cancel_flag);
		if (ok)
			any_success = true;
		else if (record_failure && !should_cancel_whdboot_download(cancel_flag))
			any_failure = true;
		return ok;
	};

	const auto cancelled = [&]()
	{
		if (!should_cancel_whdboot_download(cancel_flag))
			return false;
		result.outcome = whdboot_download_outcome::cancelled;
		return true;
	};

	int step = 0;

	// WHDLoad by Bert Jahn, from the author's site. The archive member
	// WHDLoad/C/WHDLoad replaces the previous copy only after it was
	// extracted and verified, so a failure keeps the old version.
	{
		const auto archive = join_path(whdboot_path, "WHDLoad_usr.lha.download");
		if (whdboot_fetch_archive(++step, total_steps, "WHDLoad (whdload.de)", whdload_usr_url,
			archive, progress_cb, cancel_flag))
		{
			if (whdboot_extract_archive_member_to_file(archive, "WHDLoad/C/WHDLoad",
				join_path(whdboot_path, "WHDLoad"), true))
				any_success = true;
			else
				any_failure = true;
		}
		else if (!should_cancel_whdboot_download(cancel_flag))
		{
			any_failure = true;
		}
		host_remove(archive.c_str());
	}
	if (cancelled())
		return result;

	// JST (freeware) only when "Use JST instead of WHDLoad" is enabled.
	if (jst_step)
	{
		const auto archive = join_path(whdboot_path, "jst.lha.download");
		if (whdboot_fetch_archive(++step, total_steps, "JST (Aminet)", jst_url,
			archive, progress_cb, cancel_flag))
		{
			if (whdboot_extract_archive_member_to_file(archive, "jst_usr/bin/jst",
				join_path(whdboot_path, "JST"), false))
				any_success = true;
			else
				any_failure = true;
		}
		else if (!should_cancel_whdboot_download(cancel_flag))
		{
			any_failure = true;
		}
		host_remove(archive.c_str());
	}
	if (cancelled())
		return result;

	auto destination = join_path(whdboot_path, "host-quit");
	do_download(++step, "host-quit",
		"https://github.com/BlitterStudio/amiberry/blob/master/whdboot/host-quit?raw=true",
		destination, false);
	if (cancelled())
		return result;

	destination = join_path(whdboot_path, "boot-data.zip");
	do_download(++step, "boot-data.zip",
		"https://github.com/BlitterStudio/amiberry/blob/master/whdboot/boot-data.zip?raw=true",
		destination, false);
	if (cancelled())
		return result;

	// The kickstart relocation files, all from the one skick346.lha.
	if (rtbs_step)
	{
		const auto archive = join_path(whdboot_path, "skick346.lha.download");
		if (whdboot_fetch_archive(++step, total_steps, "Kickstart RTB files (Aminet)", skick346_url,
			archive, progress_cb, cancel_flag))
		{
			bool rtbs_ok = true;
			// The archive is frozen: anything that does not hash to the
			// pinned digest is refused before a byte is decoded from it.
			const auto digest = whdboot_file_sha256(archive);
			if (digest != skick346_sha256)
			{
				write_log("WHDBooter - %s is not skick346.lha (SHA-256 %s, expected %s); not extracting\n",
					archive.c_str(), digest.c_str(), skick346_sha256);
				rtbs_ok = false;
			}
			else
			{
				for (const auto& rtb : whdboot_skick_rtb_files())
				{
					const auto rtb_destination = whdboot_rtb_destination(rtb);
					if (file_exists(rtb_destination))
						continue;
					if (!whdboot_extract_archive_member_to_file(archive, "Kickstarts/" + rtb,
						rtb_destination, false))
						rtbs_ok = false;
				}
			}
			if (rtbs_ok)
				any_success = true;
			else
				any_failure = true;
		}
		else if (!should_cancel_whdboot_download(cancel_flag))
		{
			any_failure = true;
		}
		host_remove(archive.c_str());
	}
	if (cancelled())
		return result;

	// skick346 carries no kick33192.A500.RTB of its own: it is the same
	// file as kick33180.A500.RTB, so make the copy WHDLoad looks for.
	const auto kick33180_path = whdboot_rtb_destination("kick33180.A500.RTB");
	const auto kick33192_path = whdboot_rtb_destination("kick33192.A500.RTB");
	if (file_exists(kick33180_path) && !file_exists(kick33192_path))
	{
		std::error_code copy_error;
		std::filesystem::copy_file(host_path(kick33180_path), host_path(kick33192_path), copy_error);
		if (!copy_error)
			write_log("WHDBooter - created kick33192.A500.RTB (a copy of kick33180.A500.RTB)\n");
	}

	// The XPK master library and client set (Dirk Stöcker), fetched from
	// Aminet while one of them is missing.
	if (xpk_step)
	{
		ensure_directory_exists(join_path(whdboot_path, "Libs"));
		ensure_directory_exists(join_path(whdboot_path, "Libs/Compressors"));
		std::vector<std::pair<std::string, std::string>> members;
		members.emplace_back("xpk_User/Libs/xpkmaster.library",
			whdboot_library_destination(whdboot_path, "xpkmaster.library"));
		for (const auto& filename : whdboot_xpk_compressor_files())
		{
			members.emplace_back("xpk_User/Libs/compressors/" + filename,
				whdboot_library_destination(whdboot_path, join_path("Compressors", filename)));
		}
		if (whdboot_install_pinned_library_archive(++step, total_steps, "XPK libraries (Aminet)",
			xpk_user_url, xpk_user_sha256, "xpk_User.lha.download", members, progress_cb, cancel_flag))
			any_success = true;
		else if (!should_cancel_whdboot_download(cancel_flag))
			any_failure = true;
	}
	if (cancelled())
		return result;

	// MMULib's 68040.library (Thomas Richter), the FPU-trap FPSP provider
	// a 68040 setup expects in LIBS:, with the mmu.library and
	// 680x0.library it opens.
	if (mmu_step)
	{
		std::vector<std::pair<std::string, std::string>> members;
		for (const auto* filename : whdboot_mmulib_files)
			members.emplace_back(std::string("MMULib/Libs/") + filename, whdboot_library_destination(whdboot_path, filename));
		if (whdboot_install_pinned_library_archive(++step, total_steps, "68040.library (Aminet)",
			mmulib_url, nullptr, "MMULib.lha.download", members, progress_cb, cancel_flag))
			any_success = true;
		else if (!should_cancel_whdboot_download(cancel_flag))
			any_failure = true;
	}
	if (cancelled())
		return result;

	// explode.library (Struijk/Brouwer), which LoadSeg needs for
	// TurboImploder-crunched executables.
	if (explode_step)
	{
		const std::vector<std::pair<std::string, std::string>> members = {
			{ "explode.library", whdboot_library_destination(whdboot_path, "explode.library") }
		};
		if (whdboot_install_pinned_library_archive(++step, total_steps, "explode.library (Aminet)",
			explode_url, explode_sha256, "explode-7.lha.download", members, progress_cb, cancel_flag))
			any_success = true;
		else if (!should_cancel_whdboot_download(cancel_flag))
			any_failure = true;
	}
	if (cancelled())
		return result;

	// OctaMED's medplayer.library (Teijo Kinnunen, RBF Software), which
	// music-playing slaves expect in LIBS:.
	if (medplayer_step)
	{
		const std::vector<std::pair<std::string, std::string>> members = {
			{ "libs/medplayer.library", whdboot_library_destination(whdboot_path, "medplayer.library") }
		};
		if (whdboot_install_pinned_library_archive(++step, total_steps, "medplayer.library (Aminet)",
			medplayer_url, medplayer_sha256, "OctV5_Tut4.lha.download", members, progress_cb, cancel_flag))
			any_success = true;
		else if (!should_cancel_whdboot_download(cancel_flag))
			any_failure = true;
	}
	if (cancelled())
		return result;

	const auto json_destination = join_path(whdboot_path, "game-data/whdload_db.json");
	const auto xml_destination = join_path(whdboot_path, "game-data/whdload_db.xml");
	const auto old_json_timestamp = get_json_timestamp(json_destination);
	const auto old_xml_timestamp = get_xml_timestamp(xml_destination);
	result.previous_db_timestamp = !old_json_timestamp.empty() ? old_json_timestamp : old_xml_timestamp;

	bool db_ok = do_download(++step, "whdload_db.json",
		"https://raw.githubusercontent.com/BlitterStudio/amiberry-game-db/main/whdload_db.json",
		json_destination, true, false);
	if (!db_ok && !should_cancel_whdboot_download(cancel_flag))
	{
		write_log("WHDBooter - JSON download failed, falling back to XML\n");
		db_ok = do_download(step, "whdload_db.xml",
			"https://github.com/HoraceAndTheSpider/Amiberry-XML-Builder/blob/master/whdload_db.xml?raw=true",
			xml_destination, true, true);
	}

	if (cancelled())
		return result;

	const auto new_json_timestamp = get_json_timestamp(json_destination);
	const auto new_xml_timestamp = get_xml_timestamp(xml_destination);
	result.current_db_timestamp = !new_json_timestamp.empty() ? new_json_timestamp : new_xml_timestamp;

	if (!any_failure)
		result.outcome = whdboot_download_outcome::success;
	else if (any_success)
		result.outcome = whdboot_download_outcome::partial_failure;
	else
		result.outcome = whdboot_download_outcome::failed;

	return result;
}

static bool whdboot_seed_files_missing_at(const std::string& root_path)
{
	// Only files Amiberry still bundles may be required here: WHDLoad, JST
	// and the skick346 RTB files are fetched on demand (whdload.de and
	// Aminet), so demanding them would reseed on every start.
	if (!file_exists(join_path(root_path, "host-quit")))
		return true;

	const auto boot_data_zip = join_path(root_path, "boot-data.zip");
	const auto boot_data_dir = join_path(root_path, "boot-data");
	if (!file_exists(boot_data_zip) && !my_existsdir(boot_data_dir.c_str()))
		return true;

	const auto json_destination = join_path(root_path, "game-data/whdload_db.json");
	const auto xml_destination = join_path(root_path, "game-data/whdload_db.xml");
	if (!file_exists(json_destination) && !file_exists(xml_destination))
		return true;

	// kick31034.A1000.RTB is not in skick346 and stays bundled.
	// (kick33192.A500.RTB is skick346's kick33180.A500.RTB byte for byte;
	// the download creates it as a copy.)
	const char* bundled_rtb_files[] = {
		"kick31034.A1000.RTB"
	};
	for (const auto* filename : bundled_rtb_files)
	{
		if (!file_exists(join_path(root_path, std::string("save-data/Kickstarts/") + filename)))
			return true;
	}

	return false;
}

static bool whdboot_seed_files_missing()
{
	return whdboot_seed_files_missing_at(whdboot_path);
}

#ifdef LIBRETRO
static bool seed_whdboot_files_from_candidates(const std::vector<std::string>& source_candidates)
{
	for (const auto& candidate : source_candidates)
	{
		if (path_strings_match(candidate, whdboot_path))
			continue;
		if (whdboot_seed_files_missing_at(candidate))
			continue;
		if (copy_missing_directory_contents_if_exists(candidate, whdboot_path))
			return true;
	}

	return false;
}
#endif

static void seed_default_whdboot_files_if_needed()
{
	if (!whdboot_seed_files_missing())
		return;

	const auto source_candidates = get_seed_source_candidates("whdboot", true);
#ifdef LIBRETRO
	if (!seed_whdboot_files_from_candidates(source_candidates))
#else
	if (!seed_missing_directory_contents_from_candidates(whdboot_path, source_candidates))
#endif
	{
		write_log("WHDLoad, JST and the Kickstart RTB files are not bundled with Amiberry.\n");
		write_log("Download them on demand with the Paths panel's 'Update WHDBooter files' button, "
			"App Settings in the native apps, or --download-whdboot.\n");
	}
}

static std::string get_whdload_db_generated_timestamp(const std::string& json_path)
{
	std::ifstream f(json_path, std::ios::binary);
	if (!f.is_open())
		return "";

	std::string buffer;
	buffer.resize(4096);
	f.read(&buffer[0], buffer.size());
	const std::streamsize bytes_read = f.gcount();
	buffer.resize(static_cast<size_t>(bytes_read));

	const auto key_pos = buffer.find("\"generated\"");
	if (key_pos != std::string::npos)
	{
		const auto colon_pos = buffer.find(':', key_pos + 11);
		if (colon_pos != std::string::npos)
		{
			const auto first_quote = buffer.find('\"', colon_pos + 1);
			if (first_quote != std::string::npos)
			{
				const auto second_quote = buffer.find('\"', first_quote + 1);
				if (second_quote != std::string::npos)
				{
					bool whitespace_only = true;
					for (size_t i = key_pos + 11; i < colon_pos; ++i)
					{
						if (!std::isspace(static_cast<unsigned char>(buffer[i])))
						{
							whitespace_only = false;
							break;
						}
					}
					for (size_t i = colon_pos + 1; whitespace_only && i < first_quote; ++i)
					{
						if (!std::isspace(static_cast<unsigned char>(buffer[i])))
						{
							whitespace_only = false;
							break;
						}
					}
					if (whitespace_only)
					{
						return buffer.substr(first_quote + 1, second_quote - (first_quote + 1));
					}
				}
			}
		}
	}

	// Fallback to full parse for non-standard layout or large header
	f.clear();
	f.seekg(0, std::ios::beg);
	try
	{
		nlohmann::json doc = nlohmann::json::parse(f, nullptr, false);
		if (!doc.is_discarded() && doc.contains("generated") && doc["generated"].is_string())
		{
			return doc["generated"].get<std::string>();
		}
	}
	catch (...)
	{
	}

	return "";
}

static void refresh_whdboot_database_if_outdated()
{
	if (whdboot_path.empty())
		return;

	const auto source_candidates = get_seed_source_candidates("whdboot", true);
	std::string bundled_db_path;
	for (const auto& candidate : source_candidates)
	{
		if (path_strings_match(candidate, whdboot_path))
			continue;
		const auto candidate_db = join_path(candidate, "game-data/whdload_db.json");
		if (file_exists(candidate_db))
		{
			bundled_db_path = candidate_db;
			break;
		}
	}

	if (bundled_db_path.empty())
		return;

	const auto bundled_generated = get_whdload_db_generated_timestamp(bundled_db_path);
	if (bundled_generated.empty())
	{
		// If the bundled file lacks generated, do nothing
		return;
	}

	const auto user_db_path = join_path(whdboot_path, "game-data/whdload_db.json");
	const bool user_db_exists = file_exists(user_db_path);

	if (user_db_exists)
	{
		const auto user_generated = get_whdload_db_generated_timestamp(user_db_path);
		if (!user_generated.empty() && !(user_generated < bundled_generated))
		{
			write_log("WHDBooter - User database is current (%s >= %s), keeping existing database\n",
				user_generated.c_str(), bundled_generated.c_str());
			return;
		}

		write_log("WHDBooter - User database is outdated (%s < %s), updating from bundled database\n",
			user_generated.empty() ? "missing/unparseable" : user_generated.c_str(),
			bundled_generated.c_str());
	}
	else
	{
		write_log("WHDBooter - User database is missing, copying bundled database (%s)\n",
			bundled_generated.c_str());
	}

	const auto game_data_dir = join_path(whdboot_path, "game-data");
	ensure_directory_exists(game_data_dir);

	// Copy to a staging file first: the user's database is only touched once a
	// complete copy exists and the backup has been made.
	const auto staged_path = user_db_path + ".new";
	std::error_code ec;
	std::filesystem::copy_file(bundled_db_path, staged_path,
		std::filesystem::copy_options::overwrite_existing, ec);
	bool staged = !ec;
	if (staged)
	{
		const auto source_size = std::filesystem::file_size(bundled_db_path, ec);
		staged = !ec && std::filesystem::file_size(staged_path, ec) == source_size && !ec;
	}
	if (!staged)
	{
		write_log("WHDBooter - Failed to copy bundled database %s to %s: %s\n",
			bundled_db_path.c_str(), staged_path.c_str(), ec ? ec.message().c_str() : "size mismatch");
		std::filesystem::remove(staged_path, ec);
		return;
	}

	if (user_db_exists && !backup_file(user_db_path))
	{
		write_log("WHDBooter - Could not back up %s, keeping the existing database\n", user_db_path.c_str());
		std::filesystem::remove(staged_path, ec);
		return;
	}

	std::filesystem::rename(staged_path, user_db_path, ec);
	if (ec)
	{
		write_log("WHDBooter - Failed to replace %s: %s\n", user_db_path.c_str(), ec.message().c_str());
		std::filesystem::remove(staged_path, ec);
		if (user_db_exists)
		{
			const auto backup_path = join_path(game_data_dir, "whdload_db.bak");
			std::filesystem::rename(backup_path, user_db_path, ec);
		}
		return;
	}

	write_log("WHDBooter - Bundled database copied successfully to %s\n", user_db_path.c_str());
}


static bool rom_seed_files_missing()
{
	if (!file_exists(join_path(rom_path, aros_ext_rom_file)))
		return true;
	if (!file_exists(join_path(rom_path, aros_main_rom_file)))
		return true;
	if (!file_exists(join_path(rom_path, "mt32-roms/dir.txt")))
		return true;
	return false;
}

static void seed_default_rom_files_if_needed()
{
	if (!rom_seed_files_missing())
		return;

	seed_missing_directory_contents_from_candidates(rom_path,
		get_seed_source_candidates("roms", true));
}

static void refresh_builtin_theme_presets()
{
	// Always regenerate built-in theme presets so they include any new fields.
	// The presets are built in gui_theme, so put the active theme back after:
	// this also runs from the Paths panel while the GUI is showing it.
	const amiberry_gui_theme active_theme = gui_theme;
	load_default_theme();
	save_theme("Default.theme");
	load_default_dark_theme();
	save_theme("Dark.theme");
	gui_theme = active_theme;
}

void create_missing_amiberry_folders()
{
	ensure_amiberry_user_directories();
	seed_default_controller_files_if_needed();
	ensure_whdboot_runtime_directories();
	seed_default_whdboot_files_if_needed();
	refresh_whdboot_database_if_outdated();
	seed_default_rom_files_if_needed();
	refresh_builtin_theme_presets();
}

static void append_path_component(std::string& path, const char* component, const bool trailing_separator = true)
{
	if (path.empty() || component == nullptr)
		return;

#ifdef _WIN32
	constexpr char separator = '\\';
#else
	constexpr char separator = '/';
#endif
	if (path.back() != '/' && path.back() != '\\')
		path += separator;
	if (component[0] == '\0')
		return;
	path += component;
	if (trailing_separator)
		path += separator;
}

static void init_amiberry_dirs(const bool portable_mode, const bool materialize_host_roots)
{
#ifdef __MACH__
	const std::string amiberry_dir = "Amiberry";
#else
	const std::string amiberry_dir = "amiberry";
#endif
	config_path = get_config_directory(portable_mode);
	current_dir = home_dir = get_home_directory(portable_mode);
	data_dir = get_data_directory(portable_mode);
	// plugins_dir is only an explicit user override; defaults are resolved by
	// get_plugin_search_paths() so moving an app bundle cannot stale this setting.
	if (portable_mode)
		plugins_dir.clear();
	const auto visual_content_root = home_dir;

#ifdef LIBRETRO
	if constexpr (true)
#elif defined(__MACH__)
	if constexpr (true)
#elif defined(__ANDROID__)
    if constexpr (true)
#elif defined(_WIN32)
	if constexpr (true)
#else
	if (portable_mode)
#endif
	{
		// These paths are rooted in home_dir. In libretro builds this is the
		// frontend-provided system/save directory, not Amiberry's standalone XDG tree.
		controllers_path = whdboot_path = saveimage_dir = savestate_dir =
		ripper_path = input_dir = screenshot_dir = nvram_dir = video_dir =
		home_dir;

		whdload_arch_path = floppy_path = harddrive_path =
		cdrom_path = logfile_path = rom_path = rp9_path =
		home_dir;
	}
		else
		{
			std::string xdg_data_home = get_xdg_data_home();
			if (materialize_host_roots && !my_existsdir(xdg_data_home.c_str()))
			{
				// Create the XDG_DATA_HOME directory if it doesn't exist
				const auto user_home_dir = getenv("HOME");
			if (user_home_dir != nullptr)
			{
				std::string destination = std::string(user_home_dir) + "/.local";
				my_mkdir(destination.c_str());
				destination += "/share";
				my_mkdir(destination.c_str());
				}
			}
			xdg_data_home += "/" + amiberry_dir;
			if (materialize_host_roots && !my_existsdir(xdg_data_home.c_str()))
				my_mkdir(xdg_data_home.c_str());

			std::string xdg_config_home = get_xdg_config_home();
			if (materialize_host_roots && !my_existsdir(xdg_config_home.c_str()))
				my_mkdir(xdg_config_home.c_str());
			xdg_config_home += "/" + amiberry_dir;
			if (materialize_host_roots && !my_existsdir(xdg_config_home.c_str()))
				my_mkdir(xdg_config_home.c_str());

		// These paths are relative to the XDG_DATA_HOME directory
		controllers_path = whdboot_path = saveimage_dir = 
		ripper_path = input_dir = nvram_dir = video_dir =
		xdg_data_home;

		// These go in $HOME/Amiberry by default
		whdload_arch_path = floppy_path = harddrive_path = screenshot_dir =
		savestate_dir = cdrom_path = logfile_path = rom_path = rp9_path =
			home_dir;
	}

	append_path_component(controllers_path, get_controllers_directory_name());
	append_path_component(whdboot_path, get_whdboot_directory_name());
	append_path_component(whdload_arch_path, get_whdload_archives_directory_name());
	append_path_component(floppy_path, get_floppies_directory_name());
	append_path_component(harddrive_path, get_harddrives_directory_name());
	append_path_component(cdrom_path, get_cdroms_directory_name());
	append_path_component(logfile_path, get_logfile_name(), false);
	append_path_component(rom_path, get_roms_directory_name());
	append_path_component(rp9_path, get_rp9_directory_name());
	append_path_component(saveimage_dir, "");
	append_path_component(savestate_dir, get_savestates_directory_name());
	append_path_component(ripper_path, get_ripper_directory_name());
	append_path_component(input_dir, get_inputrecordings_directory_name());
	append_path_component(screenshot_dir, get_screenshots_directory_name());
	append_path_component(nvram_dir, get_nvram_directory_name());
	append_path_component(video_dir, get_videos_directory_name());

	apply_current_visual_asset_paths(get_visual_asset_paths_from_content_root(visual_content_root));

	// Use join_path so an empty config_path / data_dir (libretro fallback when
	// AMIBERRY_HOME_DIR is unset) yields an empty result instead of a bare
	// absolute "/retroarch.cfg" or relative "floppy_sounds/" path.
	retroarch_file = join_path(config_path, "retroarch.cfg");
	floppy_sounds_dir = data_dir.empty() ? std::string{} : join_path(data_dir, "floppy_sounds");
	if (!floppy_sounds_dir.empty()) {
#ifdef _WIN32
		if (floppy_sounds_dir.back() != '\\' && floppy_sounds_dir.back() != '/')
			floppy_sounds_dir += '\\';
#else
		if (floppy_sounds_dir.back() != '/')
			floppy_sounds_dir += '/';
#endif
	}
	floppy_sounds_dir_is_default = true;

	default_base_content_paths = get_current_base_content_path_set();
}

static void dump_resolved_paths(const bool write_dump_file)
{
	std::string output;
	const auto append_line = [&](const char* key, const std::string& value)
	{
		output.append(key).append("=").append(value).append("\n");
	};

	output.append("portable_mode=").append(g_portable_mode ? "1" : "0").append("\n");
	append_line("portable_root", get_portable_root_directory());
	append_line("portable_marker_file", get_portable_mode_marker_path());
#if !defined(__MACH__) && !defined(__ANDROID__)
	std::string portable_toggle_reason;
	const bool portable_toggle_available = can_toggle_portable_mode(&portable_toggle_reason);
	std::replace(portable_toggle_reason.begin(), portable_toggle_reason.end(), '\n', ' ');
	std::replace(portable_toggle_reason.begin(), portable_toggle_reason.end(), '\r', ' ');
	output.append("portable_toggle_available=").append(portable_toggle_available ? "1" : "0").append("\n");
	append_line("portable_toggle_unavailable_reason", portable_toggle_reason);
#endif
	append_line("relative_paths", relativepaths ? "1" : "0");
	append_line("relative_path_base", get_relative_path_base());
	append_line("settings_resolution_source", get_settings_resolution_source_name(resolved_settings_source));
	append_line("settings_resolution_file", resolved_settings_file);
	append_line("settings_dir", settings_dir);
	append_line("amiberry_conf_file", amiberry_conf_file);
	append_line("amiberry_ini_file", amiberry_ini_file);
	append_line("base_content_path", base_content_path);
	append_line("home_dir", home_dir);
	append_line("config_path", config_path);
	append_line("data_dir", data_dir);
	append_line("floppy_sounds_dir", floppy_sounds_dir);
	append_line("abr_path", get_data_path() + "abr/");
	append_line("install_bindir_relative", get_configured_install_bindir());
	append_line("install_datadir_relative", get_configured_install_datadir());
	append_line("install_libdir_relative", get_configured_install_libdir());
	append_line("compiled_data_dir", join_path(AMIBERRY_DATADIR, "data"));
	append_line("effective_ca_bundle", get_effective_ca_bundle());
	const auto& installed_roots = get_relocated_installed_resource_roots();
	append_line("install_prefix", installed_roots.prefix);
	append_line("relocated_data_root", installed_roots.data);
	append_line("relocated_plugins_root", installed_roots.plugins);
	append_line("plugins_dir", plugins_dir);
	append_line("system_plugins_dir", get_legacy_system_plugins_directory());
	append_line("user_plugins_dir", get_user_plugins_path());
	const auto plugin_search_paths = get_plugin_search_paths();
	for (size_t index = 0; index < plugin_search_paths.size(); ++index)
		append_line(("plugin_search_path_" + std::to_string(index)).c_str(), plugin_search_paths[index]);
	const auto append_seed_sources = [&](const char* name, const std::vector<std::string>& candidates)
	{
		for (size_t index = 0; index < candidates.size(); ++index)
			append_line((std::string(name) + "_seed_source_" + std::to_string(index)).c_str(), candidates[index]);
	};
	append_seed_sources("controllers", get_seed_source_candidates("controllers", true));
	append_seed_sources("roms", get_seed_source_candidates("roms", true));
	append_seed_sources("whdboot", get_seed_source_candidates("whdboot", true));
	append_line("controllers_path", controllers_path);
	append_line("whdboot_path", whdboot_path);
	append_line("whdload_arch_path", whdload_arch_path);
	append_line("floppy_path", floppy_path);
	append_line("harddrive_path", harddrive_path);
	append_line("cdrom_path", cdrom_path);
	append_line("logfile_path", logfile_path);
	append_line("rom_path", rom_path);
	append_line("rp9_path", rp9_path);
	append_line("saveimage_dir", saveimage_dir);
	append_line("savestate_dir", savestate_dir);
	append_line("ripper_path", ripper_path);
	append_line("input_dir", input_dir);
	append_line("screenshot_dir", screenshot_dir);
	append_line("nvram_dir", nvram_dir);
	append_line("video_dir", video_dir);
	append_line("themes_path", themes_path);
	append_line("shaders_path", shaders_path);
	append_line("bezels_path", bezels_path);

	fputs(output.c_str(), stdout);
	fflush(stdout);

	if (write_dump_file)
	{
		const auto dump_file = join_path(settings_dir, "resolved-paths.txt");
		if (!dump_file.empty())
		{
			if (auto* dump_handle = fopen(dump_file.c_str(), "w"))
			{
				fwrite(output.data(), 1, output.size(), dump_handle);
				fclose(dump_handle);
			}
		}
	}
}

void reset_default_paths()
{
	const auto previous_logfile_path = logfile_path;
	base_content_path.clear();
	plugins_dir.clear();
	init_amiberry_dirs(g_portable_mode);
	create_missing_amiberry_folders();
	if (!path_strings_match(previous_logfile_path, logfile_path))
		reopen_active_logfile_if_needed();
}

static void load_amiberry_settings_from_file(const std::string& settings_file)
{
	auto* const fh = zfile_fopen(settings_file.c_str(), _T("r"), ZFD_NORMAL);
	if (fh)
	{
		char linea[CONFIG_BLEN];
		std::vector<std::string> settings_lines;
		std::vector<managed_path_option_line> managed_path_lines;
		std::string configured_base_path;
		std::string serialized_base_path_to_skip;
		bool has_base_content_path = false;

		while (zfile_fgetsa(linea, sizeof linea, fh) != nullptr)
		{
			trim_wsa(linea);
			if (strlen(linea) > 0)
				settings_lines.emplace_back(linea);
		}
		zfile_fclose(fh);

		for (const auto& line : settings_lines)
		{
			char line_copy[CONFIG_BLEN];
			managed_path_option_line managed_path_line;
			strncpy(line_copy, line.c_str(), CONFIG_BLEN - 1);
			line_copy[CONFIG_BLEN - 1] = '\0';

			if (parse_base_content_path_line(settings_file.c_str(), line_copy, configured_base_path))
				has_base_content_path = true;

			strncpy(line_copy, line.c_str(), CONFIG_BLEN - 1);
			line_copy[CONFIG_BLEN - 1] = '\0';
			if (parse_managed_path_option_line(settings_file.c_str(), line_copy, managed_path_line))
				managed_path_lines.emplace_back(managed_path_line);
		}

		const auto inferred_serialized_base_path = infer_serialized_base_content_path(managed_path_lines);
		std::vector<visual_asset_path_set> legacy_visual_candidate_paths;
		legacy_visual_candidate_paths.emplace_back(get_legacy_default_visual_asset_paths(g_portable_mode));
		if (has_base_content_path && !configured_base_path.empty())
			legacy_visual_candidate_paths.emplace_back(
				get_visual_asset_path_set(get_legacy_base_content_path_set(configured_base_path)));
		if (!inferred_serialized_base_path.empty())
			legacy_visual_candidate_paths.emplace_back(
				get_visual_asset_path_set(get_legacy_base_content_path_set(inferred_serialized_base_path)));

		if (has_base_content_path
			&& !configured_base_path.empty()
			&& !inferred_serialized_base_path.empty()
			&& !path_strings_match(inferred_serialized_base_path, configured_base_path))
		{
			serialized_base_path_to_skip = inferred_serialized_base_path;
		}

#ifdef LIBRETRO
		// libretro: never apply a saved base_content_path or infer one from the
		// managed-path lines. All host paths in libretro builds derive from
		// AMIBERRY_HOME_DIR (frontend save_dir); see parse_amiberry_settings_line()
		// for the matching per-line skip and get_home_directory() for rationale.
		(void)inferred_serialized_base_path;
#else
		if (has_base_content_path)
			set_base_content_path(configured_base_path);
		else if (!inferred_serialized_base_path.empty())
		{
			const auto legacy_inferred_visual_paths =
				get_visual_asset_path_set(get_legacy_base_content_path_set(inferred_serialized_base_path));
			if (any_managed_path_line_matches_visual_paths(managed_path_lines, legacy_inferred_visual_paths))
				apply_current_visual_asset_paths(
					get_visual_asset_paths_from_content_root(inferred_serialized_base_path));
		}
#endif

		for (const auto& line : settings_lines)
		{
			char line_copy[CONFIG_BLEN];
			char managed_line_copy[CONFIG_BLEN];
			managed_path_option_line managed_path_line;
			std::string ignored;

			strncpy(line_copy, line.c_str(), CONFIG_BLEN - 1);
			line_copy[CONFIG_BLEN - 1] = '\0';

			if (parse_base_content_path_line(settings_file.c_str(), line_copy, ignored))
				continue;

			if (!serialized_base_path_to_skip.empty())
			{
				strncpy(managed_line_copy, line.c_str(), CONFIG_BLEN - 1);
				managed_line_copy[CONFIG_BLEN - 1] = '\0';
				if (parse_managed_path_option_line(settings_file.c_str(), managed_line_copy, managed_path_line))
				{
					const auto serialized_base_paths = get_base_content_path_set(serialized_base_path_to_skip);
					if (path_strings_match(managed_path_line.value,
						serialized_base_paths.*(managed_path_line.descriptor->member)))
					{
						continue;
					}
				}
			}

			strncpy(managed_line_copy, line.c_str(), CONFIG_BLEN - 1);
			managed_line_copy[CONFIG_BLEN - 1] = '\0';
			if (parse_managed_path_option_line(settings_file.c_str(), managed_line_copy, managed_path_line)
				&& is_visual_managed_path_option(managed_path_line.descriptor))
			{
				bool skip_legacy_visual_line = false;
				for (const auto& legacy_visual_paths : legacy_visual_candidate_paths)
				{
					if (managed_path_line_matches_visual_paths(managed_path_line, legacy_visual_paths))
					{
						skip_legacy_visual_line = true;
						break;
					}
				}
				if (skip_legacy_visual_line)
					continue;
			}

			parse_amiberry_settings_line(settings_file.c_str(), line_copy);
		}

#ifdef __ANDROID__
		// One-time legacy migration, applied only after the whole file has been
		// parsed so the migrated flag (serialized after the toggle) is already
		// loaded: Guide is the Android menu trigger, so a persisted "guide" from
		// a previous version is the stale default, never a working keyboard
		// toggle. The flag is set after inspecting an unmarked file regardless
		// of conversion, so a Guide value chosen deliberately afterwards is
		// preserved on later launches.
		if (!amiberry_options.default_vkbd_toggle_migrated)
		{
			if (_tcscmp(amiberry_options.default_vkbd_toggle, _T("guide")) == 0)
				_tcscpy(amiberry_options.default_vkbd_toggle, _T("leftstick"));
			amiberry_options.default_vkbd_toggle_migrated = true;
		}
#endif
	}
}


void load_amiberry_settings()
{
	load_amiberry_settings_from_file(amiberry_conf_file);
}

static void romlist_add2(const TCHAR* path, romdata* rd)
{
	if (getregmode()) {
		int ok = 0;
		if (path[0] == '/' || path[0] == '\\')
			ok = 1;
		if (_tcslen(path) > 1 && path[1] == ':')
			ok = 1;
		if (!ok) {
			TCHAR tmp[MAX_DPATH];
			_tcscpy(tmp, get_rom_path().c_str());
			_tcscat(tmp, path);
			romlist_add(tmp, rd);
			return;
		}
	}
	romlist_add(path, rd);
}

void read_rom_list(bool initial)
{
	int size, size2;

	romlist_clear();
	const int exists = regexiststree(nullptr, _T("DetectedROMs"));
	UAEREG* fkey = regcreatetree(nullptr, _T("DetectedROMs"));
	if (fkey == nullptr)
		return;
	bool rescan_roms = !exists || forceroms;
#ifdef LIBRETRO
	if (initial)
		rescan_roms = true;
#endif
	if (rescan_roms) {
		//if (initial) {
		//	scaleresource_init(NULL, 0);
		//}
		load_keyring(nullptr, nullptr);
		scan_roms(forceroms ? 0 : 1);
	}
	forceroms = 0;
	int idx = 0;
	for (;;) {
		TCHAR tmp[1000];
		TCHAR tmp2[1000];
		size = sizeof(tmp) / sizeof(TCHAR);
		size2 = sizeof(tmp2) / sizeof(TCHAR);
		if (!regenumstr(fkey, idx, tmp, &size, tmp2, &size2))
			break;
		if (_tcslen(tmp) == 7 || _tcslen(tmp) == 13) {
			int group = 0;
			int subitem = 0;
			const int idx2 = _tstol(tmp + 4);
			if (_tcslen(tmp) == 13) {
				group = _tstol(tmp + 8);
				subitem = _tstol(tmp + 11);
			}
			if (idx2 >= 0 && _tcslen(tmp2) > 0) {
				romdata* rd = getromdatabyidgroup(idx2, group, subitem);
				if (rd) {
					TCHAR* s = _tcschr(tmp2, '\"');
					if (s && _tcslen(s) > 1) {
						TCHAR* s2 = my_strdup(s + 1);
						s = _tcschr(s2, '\"');
						if (s)
							*s = 0;
						romlist_add2(s2, rd);
						xfree(s2);
					}
					else {
						romlist_add2(tmp2, rd);
					}
				}
			}
		}
		idx++;
	}
	romlist_add(nullptr, nullptr);
	regclosetree(fkey);
}

void target_getdate(int* y, int* m, int* d)
{
	*y = GETBDY(AMIBERRYDATE);
	*m = GETBDM(AMIBERRYDATE);
	*d = GETBDD(AMIBERRYDATE);
}

void target_addtorecent(const TCHAR* name, int t)
{
	add_file_to_mru_list(lstMRUDiskList, std::string(name));
}

void target_reset()
{
	clipboard_reset();
	// Runs before devices_reset() -> memory_reset(), so the memory map and
	// chipset setup see the new values.
	if (is_hardreset())
		set_reset_only_chipset_prefs(currprefs, get_reset_only_chipset_prefs(changed_prefs));
}

bool target_can_autoswitchdevice()
{
	if (mouseactive <= 0)
		return false;
	return true;
}

uae_u32 emulib_target_getcpurate(const uae_u32 v, uae_u32* low)
{
	*low = 0;
	if (v == 1)
	{
		*low = 1e+9; /* We have nanoseconds */
		return 0;
	}
	if (v == 2)
	{
		timespec ts{};
		clock_gettime(CLOCK_MONOTONIC, &ts);
		const auto time = static_cast<int64_t>(ts.tv_sec) * 1000000000 + ts.tv_nsec;
		*low = static_cast<uae_u32>(time & 0xffffffff);
		return static_cast<uae_u32>(time >> 32);
	}
	return 0;
}

void target_shutdown()
{
#ifndef __APPLE__
	if (system("sudo poweroff") != 0)
		write_log("Host shutdown failed: 'sudo poweroff' needs passwordless sudo for this user\n");
#endif
}

namespace {
struct winuae	//this struct is put in a6 if you call
	//execute native function
{
	HWND amigawnd;    //address of amiga Window Windows Handle
	unsigned int changenum;   //number to detect screen close/open
	unsigned int z3offset;    //the offset to add to access Z3 mem from Dll side
};
}

void* uaenative_get_uaevar()
{
	static winuae uaevar;
#if defined(_WIN32) && !defined(AMIBERRY)
	uaevar.amigawnd = mon->hAmigaWnd;
#endif
	// WARNING: not 64-bit safe!
	uaevar.z3offset = static_cast<uae_u32>(reinterpret_cast<uae_u64>(get_real_address(z3fastmem_bank[0].start))) - z3fastmem_bank[0].start;
	return &uaevar;
}

const TCHAR** uaenative_get_library_dirs()
{
	static std::vector<std::string> library_dirs;
	static std::vector<const TCHAR*> directories;
	library_dirs = get_plugin_search_paths();
	directories.clear();
	directories.reserve(library_dirs.size() + 2);
	directories.emplace_back(home_dir.c_str());
	for (const auto& directory : library_dirs)
		directories.emplace_back(directory.c_str());
	directories.emplace_back(nullptr);
	return directories.data();
}

static int parseversion(TCHAR** vs)
{
	TCHAR tmp[10];
	int i;

	i = 0;
	while (**vs >= '0' && **vs <= '9') {
		if (i >= sizeof(tmp) / sizeof(TCHAR))
			return 0;
		tmp[i++] = **vs;
		(*vs)++;
	}
	if (**vs == '.')
		(*vs)++;
	tmp[i] = 0;
	return _tstol(tmp);
}

static int checkversion(TCHAR* vs, int* verp)
{
	int ver;
	if (_tcslen(vs) < 10)
		return 0;
	if (_tcsncmp(vs, _T("Amiberry "), 256))
		return 0;
	vs += 7;
	ver = parseversion(&vs) << 16;
	ver |= parseversion(&vs) << 8;
	ver |= parseversion(&vs);
	if (verp)
		*verp = ver;
	if (ver >= ((UAEMAJOR << 16) | (UAEMINOR << 8) | UAESUBREV))
		return 0;
	return 1;
}

static void initialize_ini()
{
	regsetstr(nullptr, _T("Version"), VersionStr);

	if (!regexists(nullptr, _T("MainPosX")) || !regexists(nullptr, _T("GUIPosX"))) {
		const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
		int x = dm ? dm->w : 1920;
		int y = dm ? dm->h : 1080;
		const int dpi = getdpiformonitor(SDL_GetPrimaryDisplay());
		x = (x - (GUI_WIDTH * dpi / 96)) / 2;
		y = (y - (GUI_HEIGHT * dpi / 96)) / 2;
		x = std::max(x, 10);
		y = std::max(y, 10);
		/* Create and initialize all our sub-keys to the default values */
		regsetint(nullptr, _T("MainPosX"), x);
		regsetint(nullptr, _T("MainPosY"), y);
		regsetint(nullptr, _T("GUIPosX"), x);
		regsetint(nullptr, _T("GUIPosY"), y);
	}

	regqueryint(NULL, _T("KeySwapBackslashF11"), &key_swap_hack);
	regqueryint(NULL, _T("KeyEndPageUp"), &key_swap_end_pgup);

	read_rom_list(true);
	load_keyring(nullptr, nullptr);
}

static void makeverstr(TCHAR* s)
{
	if (_tcslen(AMIBERRYBETA) > 0) {
		if (AMIBERRYPUBLICBETA == 2) {
			_sntprintf(BetaStr, sizeof BetaStr, _T(" (DevAlpha %s, %d.%02d.%02d)"), AMIBERRYBETA,
				GETBDY(AMIBERRYDATE), GETBDM(AMIBERRYDATE), GETBDD(AMIBERRYDATE));
		}
		else {
			_sntprintf(BetaStr, sizeof BetaStr, _T(" (%sBeta %s, %d.%02d.%02d)"), AMIBERRYPUBLICBETA > 0 ? _T("Public ") : _T(""), AMIBERRYBETA,
				GETBDY(AMIBERRYDATE), GETBDM(AMIBERRYDATE), GETBDD(AMIBERRYDATE));
		}
#ifdef _WIN64
		_tcscat(BetaStr, _T(" 64-bit"));
#endif
		_sntprintf(s, sizeof VersionStr, _T("Amiberry %d.%d.%d%s%s"),
			UAEMAJOR, UAEMINOR, UAESUBREV, AMIBERRYREV, BetaStr);
	}
	else {
		_sntprintf(s, sizeof VersionStr, _T("Amiberry %d.%d.%d%s (%d.%02d.%02d)"),
			UAEMAJOR, UAEMINOR, UAESUBREV, AMIBERRYREV, GETBDY(AMIBERRYDATE), GETBDM(AMIBERRYDATE), GETBDD(AMIBERRYDATE));
#ifdef _WIN64
		_tcscat(s, _T(" 64-bit"));
#endif
	}
	if (_tcslen(AMIBERRYEXTRA) > 0) {
		_tcscat(s, _T(" "));
		_tcscat(s, AMIBERRYEXTRA);
	}
}

// Resolve and load the bootstrap settings (amiberry.conf) for the early-exit
// dump modes without creating or migrating anything, so --dump-paths and
// --dump-config see the same path overrides a normal start would apply.
static void resolve_and_load_bootstrap_settings_for_dump(const bool portable_mode)
{
	resolved_settings_source = amiberry_conf_file_overridden_from_cli
		? settings_resolution_source::cli_override
		: settings_resolution_source::default_paths_only;
	const auto settings_file_for_resolution = get_existing_settings_file_for_resolution(portable_mode);
	if (!settings_file_for_resolution.empty())
	{
		resolved_settings_file = normalize_path_string(settings_file_for_resolution);
		if (!amiberry_conf_file_overridden_from_cli)
		{
			resolved_settings_source = path_strings_match(settings_file_for_resolution, amiberry_conf_file)
				? settings_resolution_source::settings_dir
				: settings_resolution_source::legacy_settings;
		}
		load_amiberry_settings_from_file(settings_file_for_resolution);
	}
}

int amiberry_main(int argc, char* argv[])
{
	write_log_begin_startup_capture();
#ifdef __ANDROID__
	if (!SDL_Init(0)) {
		write_log("SDL_Init(0) failed: %s\n", SDL_GetError());
	}
	SDL_SetEventFilter(android_touch_event_filter, nullptr);
#endif
	settings_dir.clear();
	amiberry_conf_file.clear();
	amiberry_ini_file.clear();
	resolved_settings_file.clear();
	amiberry_conf_file_overridden_from_cli = false;
	suppress_runtime_path_side_effects = false;
	legacy_migration_state = {};
	startup_migration_notice_pending = false;
	resolved_settings_source = settings_resolution_source::default_paths_only;
	max_uae_width = 8192;
	max_uae_height = 8192;

	makeverstr(VersionStr);

	bool run_jit_selftest = false;
	bool run_path_migration_selftest = false;
	bool dump_paths = false;
	bool dump_config = false;
	bool settings_schema = false;
#ifndef LIBRETRO
	const char* settings_schema_options = nullptr;
#endif
	bool download_whdboot = false;
	for (auto i = 1; i < argc; i++) {
		if (_tcscmp(argv[i], _T("-h")) == 0 || _tcscmp(argv[i], _T("--help")) == 0)
			usage();
		if (_tcscmp(argv[i], _T("--version")) == 0)
			print_version();
		if (_tcscmp(argv[i], _T("--log")) == 0)
			console_logging = 1;
		if (_tcscmp(argv[i], _T("--jit-selftest")) == 0)
			run_jit_selftest = true;
		if (_tcscmp(argv[i], _T("--path-migration-selftest")) == 0)
			run_path_migration_selftest = true;
		if (_tcscmp(argv[i], _T("--dump-paths")) == 0)
			dump_paths = true;
		if (_tcscmp(argv[i], _T("--dump-config")) == 0)
			dump_config = true;
#ifndef LIBRETRO
		// The libretro core does not link the settings layer.
		if (_tcscmp(argv[i], _T("--settings-schema")) == 0)
			settings_schema = true;
		if (_tcsncmp(argv[i], _T("--settings-schema="), 18) == 0) {
			settings_schema = true;
			settings_schema_options = argv[i] + 18;
		}
#endif
		if (_tcscmp(argv[i], _T("--download-whdboot")) == 0)
			download_whdboot = true;
#ifdef AMIBERRY_NATIVE_UI_TESTS
		if (_tcsncmp(argv[i], _T("--native-ui-tests="), 18) == 0)
			native_ui_tests_request(argv[i] + 18);
#endif
		if (_tcscmp(argv[i], _T("--rescan-roms")) == 0)
			forceroms = 1;
		if (_tcscmp(argv[i], _T("--perf-log")) == 0)
			force_perf_log = true;
	}
	// write_log() console output goes to stdout, which would interleave with
	// the serialized configuration; --log is therefore ignored in dump mode
	// (file logging never initializes this early anyway). Reset it here,
	// before any code path that can log.
	if (dump_config || settings_schema)
		console_logging = 0;
	amiberry_dump_config_mode = dump_config;

	if (run_jit_selftest)
		return run_jit_selftest_cli();
	if (run_path_migration_selftest)
		return run_path_migration_selftest_cli();

#ifdef AMIBERRY_FAULT_SIGNAL_HANDLERS
	struct sigaction action{};
#endif
	mainthreadid = uae_thread_get_id(nullptr);
	const bool early_dump_mode = dump_paths || dump_config || settings_schema;



#ifdef USE_IPC_SOCKET
	if (!early_dump_mode)
		Amiberry::IPC::IPCSetup();
#endif

	suppress_runtime_path_side_effects = early_dump_mode;

	// Parse the command line to possibly set amiberry_config.
	// Do not remove used args yet.
	if (!parse_amiberry_cmd_line(&argc, argv, false))
	{
		printf("Error in Amiberry command line option parsing.\n");
		usage();
		abort();
	}

	// Portable mode is enabled by an amiberry.portable marker next to the executable.
	// This keeps portable installs stable even when shortcuts or shell launches use
	// a different working directory.
	g_portable_mode = is_portable_mode_enabled();
#if defined(__MACH__) || defined(__ANDROID__)
	if (g_portable_mode)
		write_log("Portable mode marker ignored on this platform.\n");
	g_portable_mode = false;
	#endif
	const bool portable_mode = g_portable_mode;
	// Portable installs default to relative paths; amiberry.conf can override this.
	// The iOS app's container moves (reinstall, update, restore), so it
	// always stores paths relative to its home.
#ifdef AMIBERRY_IOS
	relativepaths = 1;
#else
	relativepaths = portable_mode ? 1 : 0;
#endif
	resolve_bootstrap_settings_paths(portable_mode, !early_dump_mode);
	if (dump_paths)
	{
		init_amiberry_dirs(portable_mode, false);
		resolve_and_load_bootstrap_settings_for_dump(portable_mode);
		dump_resolved_paths(false);
		return 0;
	}
#ifndef LIBRETRO
	if (settings_schema)
	{
		// Built-in defaults only, neither amiberry.conf nor the ROM
		// inventory: the schema must not depend on the machine making it.
		// default_prefs() needs the keyboard translation table, the core's
		// checks a display list and the Zorro III window a normal start
		// sets up before any configuration is resolved; quit_program keeps
		// them from probing attached hardware.
		keyboard_settrans();
		install_headless_display_fallback();
		preinit_shm();
		quit_program = UAE_QUIT;
		return settings_schema_and_exit(settings_schema_options);
	}
#endif
	if (dump_config)
	{
		init_amiberry_dirs(portable_mode, false);
		resolve_and_load_bootstrap_settings_for_dump(portable_mode);
		// Mirror the first-run slow-host default a normal start applies after
		// this early exit point: with no amiberry.conf on a known-slow SBC,
		// resolution autoswitch is enabled before target_default_options()
		// copies it into currprefs, so the dump must reflect it too.
		if (!my_existsfile2(amiberry_conf_file.c_str()) && host_detect_slow_sbc())
			amiberry_options.default_gfx_autoresolution = 1;
		// default_prefs() dereferences the keyboard translation table that
		// keyboard_settrans() installs later on a normal start; it has not run
		// yet at this early exit point.
		keyboard_settrans();
		// Populate the ROM inventory from the existing DetectedROMs cache in
		// amiberry.ini, read-only: --model presets and config loading resolve
		// Kickstart paths through configure_rom(), which needs the inventory a
		// normal start builds in initialize_ini(). A missing cache is left
		// alone -- --dump-config must not write scan results back.
		bool rom_inventory_available = false;
		if (my_existsfile2(get_ini_file_path().c_str())) {
			// recover_by_recreate=false: a malformed ini must be left
			// untouched -- the normal self-heal deletes and recreates it,
			// which a diagnostic command must never do.
			reginitializeinit(&inipath, false);
			if (regexiststree(nullptr, _T("DetectedROMs"))) {
				// --rescan-roms asks for a cache refresh, which writes; the
				// dump resolves against the existing cache instead, so the
				// inventory is loaded even when a rescan was requested.
				const int saved_forceroms = forceroms;
				forceroms = 0;
				read_rom_list(false);
				forceroms = saved_forceroms;
				rom_inventory_available = true;
			}
		}
		if (!rom_inventory_available)
			fprintf(stderr, "; no ROM inventory: amiberry.ini has no DetectedROMs cache (first run?).\n"
				"; ROM-dependent settings resolve unselected until a normal launch scans once.\n");
		// fixup_prefs() resolves gfx options through the enumerated display
		// list (getdisplay() exits when no display was ever enumerated) and
		// sound options through the enumerated sound device list. Enumerate
		// for real when SDL is available; otherwise the synthetic primary
		// display below lets headless hosts and CI runners resolve offline.
		if (osdep_platform_init_sdl()) {
			enumeratedisplays();
			sortdisplays();
			enumerate_sound_devices();
		}
		install_headless_display_fallback();
		// fixup_prefs() clamps Zorro III memory against the reserved window
		// (max_z3fastmem), which preinit_shm() computes on a normal start
		// before any configuration is resolved. Without it the dump would
		// report Z3 fake chip RAM and Z3 graphics card memory as corrected
		// to zero; mirror the reservation so the dump resolves exactly like
		// a normal start (the reservation is address space only and is
		// released when the process exits).
		preinit_shm();
		// Resolving a WHDLoad autoload in dump mode must not prepare the
		// host for a real boot: no booter temp tree, no save-data links.
		whdload_set_host_writes_enabled(false);
		// drawbridge_update_profiles() skips floppybridge_init() while
		// quitting, which is the code's own lever against probing bridge
		// hardware; use it so the dump never touches attached devices.
		quit_program = UAE_QUIT;
		// RP9 media marked for deployment must not be copied into the
		// persistent Shared tree by a diagnostic dump.
		rp9_set_host_writes_enabled(false);
		// Remove Amiberry's -o options so the core command line parser below
		// sees the same argv a normal start would.
		if (!parse_amiberry_cmd_line(&argc, argv, true))
		{
			printf("Error in Amiberry command line option parsing.\n");
			usage();
			abort();
		}
		return dump_config_and_exit(argc, argv);
	}

	if (!amiberry_conf_file_overridden_from_cli)
		migrate_legacy_settings_files(portable_mode);
	const bool config_found = my_existsfile2(amiberry_conf_file.c_str());

	init_amiberry_dirs(portable_mode);
	if (config_found)
		load_amiberry_settings();
	else if (host_detect_slow_sbc())
	{
		// First run on a known-slow board: enable resolution autoswitch by
		// default. It drops the output to lores only when the displayed content
		// allows it (lossless), cutting per-CCK Denise cost while keeping full
		// cycle-exact accuracy and compatibility. Persisted to amiberry.conf,
		// so the user can change it. (Accuracy is deliberately NOT lowered here:
		// clearing the cycle-exact flags is a no-op for the common <=68020
		// cpu_compatible case and only risks breaking timing-sensitive titles.)
		amiberry_options.default_gfx_autoresolution = 1;
	}
#ifdef _WIN32
	remove_stale_user_plugin_backups();
#endif

#ifdef __ANDROID__
	// First run with no amiberry.conf: nothing legacy to migrate. Marking now
	// prevents the first save from persisting default_vkbd_toggle_migrated=no,
	// which would let a deliberately chosen Guide value be treated as stale
	// legacy on the next launch.
	if (!config_found)
		amiberry_options.default_vkbd_toggle_migrated = true;
#endif
	if (force_perf_log)
		amiberry_options.perf_log = true;
	quickstart_compa = amiberry_options.default_quickstart_compatibility;
	migrate_legacy_configuration_directories(portable_mode);
	migrate_legacy_visual_asset_directories();
	migrate_legacy_lowercase_content_directories();
	migrate_legacy_configuration_file_paths();
	const auto legacy_bookmark_directories = get_legacy_bookmark_candidate_directories(portable_mode);
	const auto bookmarks_migration_result = macos_bookmarks_init(settings_dir, legacy_bookmark_directories);
	finalize_legacy_bookmarks_migration(legacy_bookmark_directories, bookmarks_migration_result);
	create_missing_amiberry_folders();
	int whdboot_download_exit_code = 0;
	if (download_whdboot)
	{
		const auto download_result = download_whdboot_assets({}, nullptr);
		switch (download_result.outcome)
		{
		case whdboot_download_outcome::success:
			whdboot_download_exit_code = 0;
			break;
		case whdboot_download_outcome::partial_failure:
			whdboot_download_exit_code = 2;
			break;
		case whdboot_download_outcome::cancelled:
			whdboot_download_exit_code = 130;
			break;
		case whdboot_download_outcome::failed:
		default:
			whdboot_download_exit_code = 1;
			break;
		}
	}
	persist_bootstrap_settings_after_migration_if_needed();
	update_startup_migration_notice_state();
	if (download_whdboot)
		return whdboot_download_exit_code;

	uae_time_init();

	// Parse the command line, remove used amiberry specific args
	// and modify both argc & argv accordingly
	if (!parse_amiberry_cmd_line(&argc, argv, true))
	{
		printf("Error in Amiberry command line option parsing.\n");
		usage();
		abort();
	}

	ensure_parent_directory_exists(amiberry_ini_file);
	reginitializeinit(&inipath);
	if (getregmode() == nullptr)
	{
		const std::string ini_file_path = get_ini_file_path();
		TCHAR* path = my_strdup(ini_file_path.c_str());;
		auto f = fopen(path, _T("r"));
		if (!f)
			f = fopen(path, _T("w"));
		if (f)
		{
			fclose(f);
			reginitializeinit(&path);
		}
		xfree(path);
	}

	logging_init();
	rp9_init();
#ifdef AMIBERRY_FAULT_SIGNAL_HANDLERS
	if (!install_fault_signal_handlers())
	{
#ifndef __ANDROID__
		abort();
#endif
	}

	memset(&action, 0, sizeof action);
	action.sa_sigaction = signal_term;
	action.sa_flags = SA_SIGINFO;
	if (sigaction(SIGTERM, &action, nullptr) < 0)
	{
		write_log("Failed to set signal handler (SIGTERM).\n");
#ifndef __ANDROID__
		abort();
#endif
	}
#endif

	preinit_shm ();

	if (!init_mmtimer())
		return 0;
	uae_time_calibrate();
	
	if (!osdep_platform_init_sdl())
		abort();
	install_fault_signal_handlers();

	initialize_ini();
	initialize_legacy_cleanup_prompt_state();
	write_log(_T("Enumerating display devices.. \n"));
	enumeratedisplays();
	write_log(_T("Sorting devices and modes...\n"));
	sortdisplays();
	enumerate_sound_devices();
	for (int i = 0; i < MAX_SOUND_DEVICES && sound_devices[i]; i++) {
		const int type = sound_devices[i]->type;
		write_log(_T("%d:%s: %s\n"), i, type == SOUND_DEVICE_SDL ? _T("SDL") : (type == SOUND_DEVICE_DS ? _T("DS") : (type == SOUND_DEVICE_AL ? _T("AL") : (type == SOUND_DEVICE_WASAPI ? _T("WA") : (type == SOUND_DEVICE_WASAPI_EXCLUSIVE ? _T("WX") : _T("PA"))))), sound_devices[i]->name);
	}
	write_log(_T("Enumerating recording devices:\n"));
	for (int i = 0; i < MAX_SOUND_DEVICES && record_devices[i]; i++) {
		const int type = record_devices[i]->type;
		write_log(_T("%d:%s: %s\n"), i, type == SOUND_DEVICE_SDL ? _T("SDL") : (type == SOUND_DEVICE_DS ? _T("DS") : (type == SOUND_DEVICE_AL ? _T("AL") : (type == SOUND_DEVICE_WASAPI ? _T("WA") : (type == SOUND_DEVICE_WASAPI_EXCLUSIVE ? _T("WX") : _T("PA"))))), record_devices[i]->name);
	}
	write_log(_T("Enumeration done\n"));

	osdep_platform_init_ui();
#if !defined(__ANDROID__) && !defined(LIBRETRO)
	SDL_AddEventWatch(app_lifecycle_watch, nullptr);
#endif
#ifdef AMIBERRY_NATIVE_HOST
	native_host_install_menus();
#endif
	keyboard_settrans();

	open_led_console();
	osdep_platform_sync_keyboard_leds();

#ifdef USE_GPIOD
#if defined(GPIOD_VERSION_MAJOR) && GPIOD_VERSION_MAJOR >= 2
	// Open GPIO chip and request output lines (v2 API)
	chip = gpiod_chip_open("/dev/gpiochip0");
	if (chip) {
		struct gpiod_line_settings* settings = gpiod_line_settings_new();
		gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_OUTPUT);
		gpiod_line_settings_set_output_value(settings, GPIOD_LINE_VALUE_INACTIVE);

		struct gpiod_line_config* line_cfg = gpiod_line_config_new();
		unsigned int offsets[] = {GPIO_LINE_RED, GPIO_LINE_YELLOW, GPIO_LINE_GREEN};
		gpiod_line_config_add_line_settings(line_cfg, offsets, 3, settings);

		struct gpiod_request_config* req_cfg = gpiod_request_config_new();
		gpiod_request_config_set_consumer(req_cfg, "amiberry");

		gpio_request = gpiod_chip_request_lines(chip, req_cfg, line_cfg);

		gpiod_request_config_free(req_cfg);
		gpiod_line_config_free(line_cfg);
		gpiod_line_settings_free(settings);
	}
#else
	// Open GPIO chip (v1 API)
	chip = gpiod_chip_open_by_name(chipname);

	// Open GPIO lines
	lineRed = gpiod_chip_get_line(chip, 18);
	lineGreen = gpiod_chip_get_line(chip, 24);
	lineYellow = gpiod_chip_get_line(chip, 23);

	// Open LED lines for output
	gpiod_line_request_output(lineRed, "amiberry", 0);
	gpiod_line_request_output(lineGreen, "amiberry", 0);
	gpiod_line_request_output(lineYellow, "amiberry", 0);
#endif
#endif
#ifdef CATWEASEL
	catweasel_init ();
#endif
#ifdef PARALLEL_DIRECT
	paraport_mask = paraport_init ();
#endif
#ifdef SERIAL_PORT
	shmem_serial_create();
	enumserialports();
#endif
	enummidiports();

	{
#if defined(_WIN32) && !defined(LIBRETRO)
		const WindowsResumeNotifications resume_notifications;
#endif
		osdep_platform_call_real_main(argc, argv);
	}

#ifdef USE_GPIOD
#if defined(GPIOD_VERSION_MAJOR) && GPIOD_VERSION_MAJOR >= 2
	if (gpio_request)
		gpiod_line_request_release(gpio_request);
#else
	gpiod_line_release(lineRed);
	gpiod_line_release(lineGreen);
	gpiod_line_release(lineYellow);
#endif
	if (chip)
		gpiod_chip_close(chip);
#endif
	// restore keyboard LEDs to normal state and release console fd
	close_led_console();

#ifdef SERIAL_PORT
	shmem_serial_delete();
#endif
#ifdef AHI
	ahi_close_sound();
#endif
#ifdef PARALLEL_DIRECT
	paraport_free();
	closeprinter();
#endif
#ifdef RETROPLATFORM
	rp_free();
#endif
	close_console();
	regclosetree(nullptr);

	romlist_clear();
	free_keyring();
	rp9_cleanup();

#ifdef VIDEOGRAB
	if (shutdownvideograb())
#endif
		osdep_platform_shutdown_sdl();

	if (host_poweroff)
		target_shutdown();

	logging_cleanup();
#ifdef AMIBERRY_NATIVE_UI_TESTS
	if (native_ui_tests_requested())
		return native_ui_tests_exit_status();
#endif
	return 0;
}

void toggle_mousegrab()
{
	activationtoggle(0, false);
}

bool get_plugin_path(TCHAR* out, const int len, const TCHAR* path)
{
	if (strcmp(path, "floppysounds") == 0) {
		if (floppy_sounds_dir[0])
			strncpy(out, floppy_sounds_dir.c_str(), len);
		else
			strncpy(out, "floppy_sounds", len);
		out[len - 1] = '\0';
		return TRUE;
	}
	if (strcmp(path, "abr") == 0) {
		const auto abr_path = get_data_path() + "abr/";
		strncpy(out, abr_path.c_str(), len - 1);
		out[len - 1] = '\0';
		return TRUE;
	}
	for (const auto& plugin_directory : get_plugin_search_paths()) {
		auto candidate = join_path(plugin_directory, path);
		candidate = fix_trailing(candidate);
		if (!my_existsfile2(candidate.c_str()))
			continue;
		strncpy(out, candidate.c_str(), len - 1);
		out[len - 1] = '\0';
		return true;
	}
	out[0] = '\0';
	return false;
}

#ifdef FLOPPYBRIDGE
static_assert(DRAWBRIDGE_OPTION_AUTOCACHE == FloppyBridgeAPI::ConfigOption_AutoCache
	&& DRAWBRIDGE_OPTION_COMPORT == FloppyBridgeAPI::ConfigOption_ComPort
	&& DRAWBRIDGE_OPTION_AUTODETECT_COMPORT == FloppyBridgeAPI::ConfigOption_AutoDetectComport
	&& DRAWBRIDGE_OPTION_DRIVE_CABLE == FloppyBridgeAPI::ConfigOption_DriveABCable
	&& DRAWBRIDGE_OPTION_SMARTSPEED == FloppyBridgeAPI::ConfigOption_SmartSpeed
	&& DRAWBRIDGE_OPTION_SHUGART == FloppyBridgeAPI::ConfigOption_SupportsShugartMode,
	"DRAWBRIDGE_OPTION_* must match FloppyBridgeAPI::ConfigOption_*");

static std::vector<FloppyBridgeAPI::DriverInformation>& drawbridge_drivers()
{
	static std::vector<FloppyBridgeAPI::DriverInformation> drivers;
	return drivers;
}
static bool drawbridge_drivers_read = false;
#endif

int drawbridge_driver_count(bool refresh)
{
#ifdef FLOPPYBRIDGE
	if (refresh || !drawbridge_drivers_read) {
		drawbridge_drivers().clear();
		if (FloppyBridgeAPI::isAvailable())
			FloppyBridgeAPI::getDriverList(drawbridge_drivers());
		drawbridge_drivers_read = true;
	}
	return static_cast<int>(drawbridge_drivers().size());
#else
	return 0;
#endif
}

const char* drawbridge_driver_name(int index)
{
#ifdef FLOPPYBRIDGE
	if (index >= 0 && index < drawbridge_driver_count(false))
		return drawbridge_drivers()[index].name;
#endif
	return "";
}

unsigned int drawbridge_driver_options(int index)
{
#ifdef FLOPPYBRIDGE
	if (index >= 0 && index < drawbridge_driver_count(false))
		return drawbridge_drivers()[index].configOptions;
#endif
	return 0;
}

// Applies DrawBridge changes to the running configuration and the
// FloppyBridge profiles. Called when the GUI closes and from the floppy
// code's per-frame change check, so a change committed through the settings
// layer while running reaches the hardware too.
void drawbridge_check_prefs_changed()
{
	if (currprefs.drawbridge_driver == changed_prefs.drawbridge_driver &&
		currprefs.drawbridge_serial_auto == changed_prefs.drawbridge_serial_auto &&
		_tcsicmp(currprefs.drawbridge_serial_port, changed_prefs.drawbridge_serial_port) == 0 &&
		currprefs.drawbridge_smartspeed == changed_prefs.drawbridge_smartspeed &&
		currprefs.drawbridge_autocache == changed_prefs.drawbridge_autocache &&
		currprefs.drawbridge_drive_cable == changed_prefs.drawbridge_drive_cable)
		return;
	currprefs.drawbridge_driver = changed_prefs.drawbridge_driver;
	currprefs.drawbridge_serial_auto = changed_prefs.drawbridge_serial_auto;
	_tcscpy(currprefs.drawbridge_serial_port, changed_prefs.drawbridge_serial_port);
	currprefs.drawbridge_smartspeed = changed_prefs.drawbridge_smartspeed;
	currprefs.drawbridge_autocache = changed_prefs.drawbridge_autocache;
	currprefs.drawbridge_drive_cable = changed_prefs.drawbridge_drive_cable;
	if (quit_program != UAE_QUIT)
		drawbridge_update_profiles(&currprefs);
}

// The serialization logic here is taken from FloppyBridge.cpp -> void BridgeConfig::toString(char** serialisedOptions)
void drawbridge_update_profiles(uae_prefs* p)
{
#ifdef FLOPPYBRIDGE
	// sanity check
	if (p->drawbridge_drive_cable < 0 || p->drawbridge_drive_cable > 5)
		p->drawbridge_drive_cable = 0;

	const unsigned int flags = (p->drawbridge_autocache ? 1 : 0) | (p->drawbridge_drive_cable & 1) << 1 | (p->drawbridge_drive_cable & 6) << 3 | (p->drawbridge_serial_auto ? 4 : 0) | (p->drawbridge_smartspeed ? 8 : 0);

	const std::string profile_name_normal = "Normal";
	const std::string profile_name_comp = "Compatible";
	const std::string profile_name_turbo = "Turbo";
	const std::string profile_name_stalling = "Stalling";

	const std::string bridge_mode_normal = "0";
	const std::string bridge_mode_comp = "1";
	const std::string bridge_mode_turbo = "2";
	const std::string bridge_mode_stalling = "3";

	const std::string bridge_density_auto = "0";

	std::string serial_port = p->drawbridge_serial_port;
	if (serial_port.empty())
		serial_port = "/dev/ttyUSB0";

	// profileID | profileName [ drawbridge_driver | flags | serial_port | bridge_mode | bridge_density ]
	std::string tmp;
	// Normal
	tmp = std::string("1") + "|" + profile_name_normal + "[" + std::to_string(p->drawbridge_driver) + "|" + std::to_string(flags) + "|" + serial_port + "|" + bridge_mode_normal + "|" + bridge_density_auto + "]";
	// Compatible
	tmp += std::string("2") + "|" + profile_name_comp + "[" + std::to_string(p->drawbridge_driver) + "|" + std::to_string(flags) + "|" + serial_port + "|" + bridge_mode_comp + "|" + bridge_density_auto + "]";
	// Turbo
	tmp += std::string("3") + "|" + profile_name_turbo + "[" + std::to_string(p->drawbridge_driver) + "|" + std::to_string(flags) + "|" + serial_port + "|" + bridge_mode_turbo + "|" + bridge_density_auto + "]";
	// Stalling
	tmp += std::string("4") + "|" + profile_name_stalling + "[" + std::to_string(p->drawbridge_driver) + "|" + std::to_string(flags) + "|" + serial_port + "|" + bridge_mode_stalling + "|" + bridge_density_auto + "]";

	floppybridge_set_config(tmp.c_str());
	if (quit_program != UAE_QUIT)
		floppybridge_init(p);
#endif
}

bool is_mainthread()
{
	static thread_local const SDL_ThreadID tid = uae_thread_get_id(nullptr);
	return tid == mainthreadid;
}

void clear_whdload_prefs()
{
	whdload_prefs.filename.clear();
	whdload_prefs.game_name.clear();
	whdload_prefs.sub_path.clear();
	whdload_prefs.variant_uuid.clear();
	whdload_prefs.slave_count = 0;
	whdload_prefs.slave_default.clear();
	whdload_prefs.slave_libraries = false;
	whdload_prefs.exp_chip = false;
	whdload_prefs.slaves = {};
	whdload_prefs.selected_slave = {};
	whdload_prefs.custom.clear();
}

void save_controller_mapping_to_file(const controller_mapping& input, const std::string& filename)
{
	// A running game's database controls are the game's, not the
	// controller's default mapping.
	controller_mapping own = input;
	amiberry_revert_content_custom_controls(own);

	FILE* out_file = fopen(filename.c_str(), "wb");
	if (!out_file) {
		std::cerr << "Unable to open file " << filename << '\n';
		return;
	}

	fputs("button=", out_file);
	for (const auto& b : input.button) {
		fprintf(out_file, "%d ", b);
	}
	fputs("\naxis=", out_file);
	for (const auto& a : input.axis) {
		fprintf(out_file, "%d ", a);
	}
	fprintf(out_file, "\nlstick_axis_y_invert=%d", input.lstick_axis_y_invert);
	fprintf(out_file, "\nlstick_axis_x_invert=%d", input.lstick_axis_x_invert);
	fprintf(out_file, "\nrstick_axis_y_invert=%d", input.rstick_axis_y_invert);
	fprintf(out_file, "\nrstick_axis_x_invert=%d", input.rstick_axis_x_invert);
	fprintf(out_file, "\nhotkey_button=%d", input.hotkey_button);
	fprintf(out_file, "\nquit_button=%d", input.quit_button);
	fprintf(out_file, "\nreset_button=%d", input.reset_button);
	fprintf(out_file, "\nmenu_button=%d", input.menu_button);
	fprintf(out_file, "\nload_state_button=%d", input.load_state_button);
	fprintf(out_file, "\nsave_state_button=%d", input.save_state_button);
	fprintf(out_file, "\nvkbd_button=%d", input.vkbd_button);
	fprintf(out_file, "\nnumber_of_hats=%d", input.number_of_hats);
	fprintf(out_file, "\nnumber_of_axis=%d", input.number_of_axis);
	fprintf(out_file, "\nis_retroarch=%d", input.is_retroarch);
	fputs("\namiberry_custom_none=", out_file);
	for (const auto& b : own.amiberry_custom_none) {
		fprintf(out_file, "%d ", b);
	}
	fputs("\namiberry_custom_hotkey=", out_file);
	for (const auto& b : own.amiberry_custom_hotkey) {
		fprintf(out_file, "%d ", b);
	}
	fputs("\namiberry_custom_axis_none=", out_file);
	for (const auto& a : own.amiberry_custom_axis_none) {
		fprintf(out_file, "%d ", a);
	}
	fputs("\namiberry_custom_axis_hotkey=", out_file);
	for (const auto& a : own.amiberry_custom_axis_hotkey) {
		fprintf(out_file, "%d ", a);
	}

	fclose(out_file);
}

void read_controller_mapping_from_file(controller_mapping& input, const std::string& filename)
{
	FILE* in_file = fopen(filename.c_str(), "rb");
	if (!in_file) {
		std::cerr << "Unable to open file " << filename << '\n';
		return;
	}

	char buffer[1024];
	std::string line;
	while (fgets(buffer, sizeof(buffer), in_file)) {
		line = buffer;
		while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
			line.pop_back();

		std::istringstream iss(line);
		std::string key;
		if (std::getline(iss, key, '=')) {
			if (key == "button") {
				for (auto& b : input.button) {
					iss >> b;
				}
			}
			else if (key == "axis") {
				for (auto& a : input.axis) {
					iss >> a;
				}
			}
			else if (key == "lstick_axis_y_invert") {
				iss >> input.lstick_axis_y_invert;
			}
			else if (key == "lstick_axis_x_invert") {
				iss >> input.lstick_axis_x_invert;
			}
			else if (key == "rstick_axis_y_invert") {
				iss >> input.rstick_axis_y_invert;
			}
			else if (key == "rstick_axis_x_invert") {
				iss >> input.rstick_axis_x_invert;
			}
			else if (key == "hotkey_button") {
				iss >> input.hotkey_button;
			}
			else if (key == "quit_button") {
				iss >> input.quit_button;
			}
			else if (key == "reset_button") {
				iss >> input.reset_button;
			}
			else if (key == "menu_button") {
				iss >> input.menu_button;
			}
			else if (key == "load_state_button") {
				iss >> input.load_state_button;
			}
			else if (key == "save_state_button") {
				iss >> input.save_state_button;
			}
			else if (key == "vkbd_button") {
				iss >> input.vkbd_button;
			}
			else if (key == "number_of_hats") {
				iss >> input.number_of_hats;
			}
			else if (key == "number_of_axis") {
				iss >> input.number_of_axis;
			}
			else if (key == "is_retroarch") {
				iss >> input.is_retroarch;
			}
			else if (key == "amiberry_custom_none") {
				for (auto& b : input.amiberry_custom_none) {
					iss >> b;
				}
			}
			else if (key == "amiberry_custom_hotkey") {
				for (auto& b : input.amiberry_custom_hotkey) {
					iss >> b;
				}
			}
			else if (key == "amiberry_custom_axis_none") {
				for (auto& a : input.amiberry_custom_axis_none) {
					iss >> a;
				}
			}
			else if (key == "amiberry_custom_axis_hotkey") {
				for (auto& a : input.amiberry_custom_axis_hotkey) {
					iss >> a;
				}
			}
		}
	}

	fclose(in_file);
}

std::vector<std::string> get_cd_drives()
{
	// Cache results to avoid expensive system calls on every GUI frame.
	// CD drives rarely change, so a 5-second refresh interval is sufficient.
	static std::vector<std::string> cached_results;
	static uint64_t last_query_time = 0;
	constexpr uint64_t cache_interval_ms = 5000;

	uint64_t now = SDL_GetTicks();
	if (last_query_time != 0 && (now - last_query_time) < cache_interval_ms) {
		return cached_results;
	}
	last_query_time = now;

	std::vector<std::string> results{};
#ifdef AMIBERRY_MACOS
	DASessionRef session = DASessionCreate(kCFAllocatorDefault);
	if (!session) {
		write_log("Failed to create DiskArbitration session, cannot auto-detect CD drives in system\n");
		return results;
	}

	DIR* devdir = opendir("/dev");
	if (!devdir) {
		write_log("Failed to open /dev, cannot auto-detect CD drives in system\n");
		CFRelease(session);
		return results;
	}

	auto is_whole_disk_name = [](const char* name) -> bool {
		if (!name) return false;
		if (strncmp(name, "disk", 4) != 0) return false;
		const char* p = name + 4;
		if (!*p) return false;
		for (; *p; ++p) {
			if (*p < '0' || *p > '9') return false;
		}
		return true;
	};

	auto cfstring_contains_ci = [](CFStringRef str, const char* needle) -> bool {
		if (!str || !needle) return false;
		char buf[256];
		if (!CFStringGetCString(str, buf, sizeof(buf), kCFStringEncodingUTF8))
			return false;
		for (char* p = buf; *p; ++p) *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
		std::string hay(buf);
		std::string ndl(needle);
		for (char& c : ndl) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		return hay.find(ndl) != std::string::npos;
	};

	struct dirent* entry = nullptr;
	while ((entry = readdir(devdir)) != nullptr) {
		if (!is_whole_disk_name(entry->d_name))
			continue;

		DADiskRef disk = DADiskCreateFromBSDName(kCFAllocatorDefault, session, entry->d_name);
		if (!disk)
			continue;

		CFDictionaryRef desc = DADiskCopyDescription(disk);
		if (!desc) {
			CFRelease(disk);
			continue;
		}

		CFBooleanRef whole = (CFBooleanRef)CFDictionaryGetValue(desc, kDADiskDescriptionMediaWholeKey);
		if (whole != kCFBooleanTrue) {
			CFRelease(desc);
			CFRelease(disk);
			continue;
		}

		CFBooleanRef ejectable = (CFBooleanRef)CFDictionaryGetValue(desc, kDADiskDescriptionMediaEjectableKey);
		CFBooleanRef removable = (CFBooleanRef)CFDictionaryGetValue(desc, kDADiskDescriptionMediaRemovableKey);
		if (ejectable != kCFBooleanTrue && removable != kCFBooleanTrue) {
			CFRelease(desc);
			CFRelease(disk);
			continue;
		}

		CFStringRef kind = (CFStringRef)CFDictionaryGetValue(desc, kDADiskDescriptionMediaKindKey);
		bool is_optical = cfstring_contains_ci(kind, "cd") || cfstring_contains_ci(kind, "dvd");
		if (is_optical) {
			std::string devpath = "/dev/";
			devpath.append(entry->d_name);
			results.emplace_back(devpath);
		}

		CFRelease(desc);
		CFRelease(disk);
	}

	closedir(devdir);
	CFRelease(session);

	if (results.empty())
		write_log("DiskArbitration did not find any CD drives on this system\n");
#elif defined(_WIN32)
	DWORD drive_mask = GetLogicalDrives();
	for (char letter = 'A'; letter <= 'Z'; letter++, drive_mask >>= 1) {
		if (!(drive_mask & 1))
			continue;
		char root[] = { letter, ':', '\\', '\0' };
		if (GetDriveTypeA(root) == DRIVE_CDROM) {
			results.emplace_back(root);
		}
	}
#elif defined(__HAIKU__)
	write_log("CD drive auto-detection not supported on Haiku\n");
#else
	char path[MAX_DPATH];
	FILE* fp = popen("lsblk -o NAME,TYPE | awk '$2==\"rom\"{print \"/dev/\"$1}'", "r");
	if (fp == nullptr) {
		write_log("Failed to run 'lsblk' command, cannot auto-detect CD drives in system\n");
		return results;
	}

	while (fgets(path, sizeof(path), fp) != nullptr) {
		path[strcspn(path, "\n")] = 0;
		results.emplace_back(path);
	}
	pclose(fp);
#endif
	cached_results = results;
	return cached_results;
}

void target_setdefaultstatefilename(const TCHAR* name)
{
	TCHAR path[MAX_DPATH];
	get_savestate_path(path, sizeof(path) / sizeof(TCHAR));
	if (!name || !name[0]) {
		_tcscat(path, _T("default.uss"));
	}
	else {
		const TCHAR* p2 = _tcsrchr(name, '\\');
		const TCHAR* p3 = _tcsrchr(name, '/');
		const TCHAR* p1 = nullptr;
		if (p2 >= p3) {
			p1 = p2;
		}
		else if (p3 >= p2) {
			p1 = p3;
		}
		if (p1) {
			_tcscat(path, p1 + 1);
		}
		else {
			_tcscat(path, name);
		}
		const TCHAR* p = _tcsrchr(path, '.');
		if (p) {
			path[_tcslen(path) - ((path + _tcslen(path)) - p)] = 0;
			_tcscat(path, _T(".uss"));
		}
	}
	_tcscpy(savestate_fname, path);
}



struct netdriverdata** target_ethernet_enumerate()
{
	if (net_enumerated)
		return ndd;
	ethernet_enumerate(ndd, 0);
	net_enumerated = 1;
	return ndd;
}
