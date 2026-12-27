/*
 * LD_PRELOAD helper for tests/whdload_custom_controls_test.py: a virtual SDL
 * gamepad, attached before the emulator first lists its joysticks, so a
 * headless host without controllers has exactly one.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <SDL3/SDL.h>

SDL_JoystickID *SDL_GetJoysticks(int *count)
{
	static SDL_JoystickID *(*real)(int *);
	static int attached;

	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "SDL_GetJoysticks");
	if (!attached) {
		SDL_VirtualJoystickDesc desc;

		attached = 1;
		SDL_INIT_INTERFACE(&desc);
		desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
		desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
		desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
		desc.name = "Virtual Pad";
		if (!SDL_AttachVirtualJoystick(&desc))
			fprintf(stderr, "virtual pad: %s\n", SDL_GetError());
	}
	return real(count);
}
