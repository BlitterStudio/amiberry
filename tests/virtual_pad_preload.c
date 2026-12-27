/*
 * LD_PRELOAD helper for tests/whdload_custom_controls_test.py: a virtual SDL
 * gamepad, attached before the emulator first lists its joysticks, so a
 * headless host without controllers has exactly one. Creating the file named
 * by VIRTUAL_PAD_REPLUG unplugs it and plugs it back in on another device
 * path.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <SDL3/SDL.h>

static SDL_JoystickID pad;
static int plugs;

static void plug(void)
{
	SDL_VirtualJoystickDesc desc;

	SDL_INIT_INTERFACE(&desc);
	desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
	desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
	desc.name = "Virtual Pad";
	plugs++;
	pad = SDL_AttachVirtualJoystick(&desc);
	if (!pad)
		fprintf(stderr, "virtual pad: %s\n", SDL_GetError());
}

static int replug(void *file)
{
	for (;;) {
		if (unlink(file) == 0) {
			SDL_DetachVirtualJoystick(pad);
			/* Let the emulator see the removal first, as with a cable. */
			SDL_Delay(500);
			plug();
		}
		SDL_Delay(50);
	}
	return 0;
}

/* Virtual joysticks have no device path; a physical one changes it on replug. */
const char *SDL_GetJoystickPath(SDL_Joystick *joystick)
{
	static const char *(*real)(SDL_Joystick *);
	static char path[32];

	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "SDL_GetJoystickPath");
	if (SDL_GetJoystickID(joystick) != pad)
		return real(joystick);
	snprintf(path, sizeof path, "/virtual/pad%d", plugs);
	return path;
}

SDL_JoystickID *SDL_GetJoysticks(int *count)
{
	static SDL_JoystickID *(*real)(int *);

	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "SDL_GetJoysticks");
	if (!plugs) {
		char *file = getenv("VIRTUAL_PAD_REPLUG");

		plug();
		if (file)
			SDL_DetachThread(SDL_CreateThread(replug, "replug", file));
	}
	return real(count);
}
