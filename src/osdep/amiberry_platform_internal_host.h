#pragma once

#include "clipboard_host.h"

// Returns true if mouse activation should be skipped when no SDL window exists.
// Host always has a window, so this guard is unnecessary — return false.
// Libretro returns true since it runs without an SDL window.
static inline bool osdep_platform_require_window_for_mouse()
{
	return false;
}

static inline bool osdep_platform_use_event_pump()
{
	return true;
}

static inline bool osdep_platform_should_delay_on_pause()
{
	return true;
}

// Starts SDL audio. A driver named in SDL_AUDIODRIVER may be missing from this SDL build
// or out of reach (PipeWire from inside a sandbox, for example). Then SDL's own choice is
// used, and the dummy driver when no audio backend works at all, so the emulator still
// starts.
static inline bool osdep_platform_init_sdl_audio()
{
	if (SDL_InitSubSystem(SDL_INIT_AUDIO))
		return true;

	const char* const fallbacks[] = { "", "dummy" };
	for (const char* driver : fallbacks) {
		write_log("SDL audio could not initialize: %s\n", SDL_GetError());
		SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, driver, SDL_HINT_OVERRIDE);
		if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
			write_log("SDL audio: using the '%s' driver instead\n", SDL_GetCurrentAudioDriver());
			return true;
		}
	}
	write_log("SDL audio could not initialize: %s\n", SDL_GetError());
	return false;
}

static inline bool osdep_platform_init_sdl()
{
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD | SDL_INIT_EVENTS))
	{
		write_log("SDL could not initialize! SDL_Error: %s\n", SDL_GetError());
		int num = SDL_GetNumVideoDrivers();
		for (int i = 0; i < num; ++i) {
			write_log("Video Driver %d: %s\n", i, SDL_GetVideoDriver(i));
		}
		return false;
	}
	if (!osdep_platform_init_sdl_audio())
		return false;

	// SDL 3.2.x KMSDRM's default triple-buffer path leaves interval-0 page flips
	// asynchronous, avoiding the immediate drain imposed by the double-buffer
	// hint. Keep that lower-latency path; the shared-window terminal guard avoids
	// submitting another GUI flip after the exit decision.
	// SDL 3.4+ uses the hint for its existing blocking atomic presentation path.
	const char* video_driver = SDL_GetCurrentVideoDriver();
	if (video_driver && SDL_strcasecmp(video_driver, "kmsdrm") == 0) {
		if (SDL_GetVersion() < SDL_VERSIONNUM(3, 4, 0)) {
			write_log("KMSDRM: using SDL 3.2.x default triple-buffered presentation\n");
		} else if (SDL_SetHintWithPriority(SDL_HINT_VIDEO_DOUBLE_BUFFER, "1", SDL_HINT_OVERRIDE)) {
			write_log("KMSDRM: enabled double-buffered blocking atomic presentation\n");
		} else {
			write_log("KMSDRM: failed to enable double-buffered presentation: %s\n", SDL_GetError());
		}
	}

	// Enable native IME for international text input
	SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "1");

#ifdef __ANDROID__
	// Trap the Android back button so SDL delivers it as SDL_SCANCODE_AC_BACK
	// instead of letting the system handle it (which would exit/minimize the app)
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif

	(void)atexit(SDL_Quit);
	return true;
}

static inline void osdep_platform_shutdown_sdl()
{
	SDL_Quit();
}

static inline void osdep_platform_init_ui()
{
	normalcursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
	if (!normalcursor)
		normalcursor = SDL_GetDefaultCursor();
}

static inline void osdep_platform_sync_keyboard_leds()
{
#if defined(__linux__)
	if (!amiberry_led_console_get_flags(&kbd_flags))
		return;
	if (!amiberry_led_console_get_leds(&kbd_led_status))
		return;
	if (kbd_flags & 07 & LED_CAP)
	{
		kbd_led_status |= LED_CAP;
		inputdevice_do_keyboard(AK_CAPSLOCK, 1);
	}
	else
	{
		kbd_led_status &= ~LED_CAP;
		inputdevice_do_keyboard(AK_CAPSLOCK, 0);
	}
	amiberry_led_console_set_leds(kbd_led_status);
#else
	int caps = SDL_GetModState();
	caps = caps & SDL_KMOD_CAPS;
	if (caps == SDL_KMOD_CAPS)
		kbd_led_status |= ~0x04;
	else
		kbd_led_status &= ~0x04;
#endif
}

static inline void osdep_platform_update_clipboard()
{
	clipboard_host_flush();
}

static inline void osdep_platform_clipboard_update(const SDL_ClipboardEvent& event)
{
	clipboard_host_update_event(event);
}

static inline void osdep_platform_call_real_main(int argc, char** argv)
{
#ifdef __APPLE__
	SDL_PumpEvents();
	SDL_Event event;
	if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_DROP_FILE, SDL_EVENT_DROP_FILE) > 0)
	{
		write_log("Intercepted SDL_EVENT_DROP_FILE event: %s\n", event.drop.data);
		char** new_argv = new char*[argc + 2];
		for (int i = 0; i < argc; ++i)
		{
			new_argv[i] = argv[i];
		}
		new_argv[argc] = const_cast<char*>(event.drop.data);
		new_argv[argc + 1] = nullptr;
		real_main(argc + 1, new_argv);
		delete[] new_argv;
	}
	else
	{
		real_main(argc, argv);
	}
#else
	real_main(argc, argv);
#endif
}
