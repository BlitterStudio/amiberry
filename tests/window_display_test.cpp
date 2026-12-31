#include <SDL3/SDL.h>
#include <cstdio>

#define write_log SDL_Log
#include "window_display.h"

int main()
{
	SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		std::fprintf(stderr, "SDL video init failed: %s\n", SDL_GetError());
		return 1;
	}
	const SDL_DisplayID previous = SDL_GetPrimaryDisplay();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
		std::fprintf(stderr, "SDL video restart failed: %s\n", SDL_GetError());
		return 1;
	}
	const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
	SDL_Rect expected;
	if (!previous || previous == primary || !SDL_GetDisplayBounds(primary, &expected)) {
		std::fprintf(stderr, "Could not replace the SDL display\n");
		return 1;
	}
	SDL_Rect actual{-696, 1080, 720, 568};
	if (amiberry_window_display_bounds(previous, actual) != primary || !SDL_RectsEqual(&actual, &expected)) {
		std::fprintf(stderr, "A disconnected display must fall back to the new primary's bounds\n");
		return 1;
	}
	SDL_Rect usable;
	if (!SDL_GetDisplayUsableBounds(primary, &usable)
		|| amiberry_window_display_bounds(previous, actual, true, &expected) != primary
		|| !SDL_RectsEqual(&actual, &usable)) {
		std::fprintf(stderr, "A reconnected display must supply its live work area\n");
		return 1;
	}
	const SDL_Rect cached{expected.x, expected.y, expected.w / 2, expected.h / 2};
	actual = amiberry_window_fullscreen_rect(previous, cached);
	if (!SDL_RectsEqual(&actual, &expected)) {
		std::fprintf(stderr, "Full-window mode must use the reconnected display's live size\n");
		return 1;
	}
	actual = amiberry_window_fullscreen_rect(0, cached);
	if (!SDL_RectsEqual(&actual, &cached)) {
		std::fprintf(stderr, "A display without an SDL ID must keep its enumerated size\n");
		return 1;
	}
	SDL_Quit();
	if (amiberry_window_display_bounds(primary, actual) || !SDL_RectEmpty(&actual)) {
		std::fprintf(stderr, "Without a display, don't reuse the last known desktop\n");
		return 1;
	}
	return 0;
}
