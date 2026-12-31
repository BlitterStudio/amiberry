#pragma once

#include <SDL3/SDL.h>

// A reconnect can replace the display ID enumerated before the GUI opened.
// SDL leaves the rectangle untouched when it doesn't recognize the ID.
static inline SDL_DisplayID amiberry_window_display_bounds(SDL_DisplayID preferred,
	SDL_Rect& bounds, bool usable = false, const SDL_Rect* previous = nullptr)
{
	const auto query = [&](SDL_DisplayID id) {
		if (usable && SDL_GetDisplayUsableBounds(id, &bounds) && bounds.w > 0 && bounds.h > 0)
			return true;
		if (SDL_GetDisplayBounds(id, &bounds) && bounds.w > 0 && bounds.h > 0)
			return true;
		write_log("Cannot get bounds for display %u: %s\n", id, SDL_GetError());
		return false;
	};
	if (preferred && query(preferred))
		return preferred;
	if (previous && !SDL_RectEmpty(previous)) {
		// SDL can return the nearest display even if the old one is gone.
		const SDL_DisplayID replacement = SDL_GetDisplayForRect(previous);
		if (replacement && replacement != preferred && query(replacement)
			&& SDL_HasRectIntersection(previous, &bounds))
			return replacement;
	}
	const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
	if (primary && primary != preferred && query(primary))
		return primary;
	bounds = {};
	return 0;
}

// Full-window size of an enumerated display, which may have reconnected with
// another ID or resolution since. Without an SDL ID the cached one is all there is.
static inline SDL_Rect amiberry_window_fullscreen_rect(const SDL_DisplayID id, const SDL_Rect& cached)
{
	SDL_Rect bounds;
	if (id && amiberry_window_display_bounds(id, bounds, false, &cached))
		return bounds;
	return cached;
}
