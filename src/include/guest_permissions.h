#pragma once

#include <algorithm>
#include <iterator>
#include <string_view>

namespace guest_permissions {

// A pending enable is not active yet; a pending revoke takes effect immediately.
inline bool native_access(bool active, bool pending)
{
	return active && pending;
}

// ASCII case-insensitive comparison against a lower-case name.
inline bool is_name(std::string_view key, std::string_view name)
{
	return std::equal(key.begin(), key.end(), name.begin(), name.end(),
		[](char c, char expected) {
			return (c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) == expected;
		});
}

inline bool host_only(std::string_view key)
{
	// Console commands never run for a guest.
	if (is_name(key, "dbg") || is_name(key, "shellexec"))
		return true;
	// The host parser accepts the permission itself with a prefix, in any case.
	const auto dot = key.rfind('.');
	if (dot != std::string_view::npos)
		key.remove_prefix(dot + 1);
	return is_name(key, "native_code");
}

inline bool can_modify(const char* const* args, int count, bool native_code)
{
	// Without host opt-in, allow only scalar emulation settings.
	// With it, everything except host_only() names.
	static constexpr std::string_view settings[] = {
		"cpu_speed", "finegrain_cpu_speed", "cpu_throttle", "cpu_multiplier", "cpu_frequency",
		"cpu_model", "cpu_compatible", "cpu_cycle_exact", "cpu_memory_cycle_exact",
		"cpu_data_cache", "cpu_24bit_addressing", "fpu_model", "fpu_mode", "mmu_model",
		"cachesize", "compfpu", "cycle_exact", "blitter_cycle_exact", "immediate_blits",
		"waiting_blits", "collision_level", "chipset", "chipset_compatible", "ntsc",
		"floppy_speed", "sound_output", "sound_volume", "sound_frequency", "sound_channels",
		"gfx_framerate", "gfx_resolution", "gfx_linemode", "gfx_center_horizontal",
		"gfx_center_vertical", "gfx_vsync", "gfx_fullscreen_amiga", "gfx_fullscreen_picasso"
	};
	if (count % 2)
		return false;
	for (int i = 0; i < count; i += 2) {
		const std::string_view key = args[i];
		if (native_code) {
			if (host_only(key))
				return false;
			continue;
		}
		// The host parser interprets bracketed values as config expressions.
		if (args[i + 1][0] == '[' || std::find(std::begin(settings), std::end(settings), key) == std::end(settings))
			return false;
	}
	return true;
}

// Only live guest requests may use the host opt-in, never state restoration.
template<typename SpareList>
bool can_insert(std::string_view path, const char* current, const SpareList& spares, bool native_code = false)
{
	if (native_code || path.empty() || path == current)
		return true;
	for (const auto& spare : spares) {
		if (path == spare)
			return true;
	}
	return false;
}

} // namespace guest_permissions
