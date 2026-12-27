#pragma once

#include <array>
#include <cstddef>
#include <string>

struct amiberry_joystick_identity
{
	std::string guid;
	std::string serial;
	std::string path;
	std::string name;
	bool is_controller{};
};

inline bool amiberry_joystick_identity_equal(const amiberry_joystick_identity& first,
	const amiberry_joystick_identity& second)
{
	return first.guid == second.guid &&
		first.serial == second.serial &&
		first.path == second.path &&
		first.name == second.name &&
		first.is_controller == second.is_controller;
}

// SDL instance IDs change whenever a controller reconnects. Prefer physical
// identity data when the backend exposes it, with GUID/name as a deterministic
// fallback for devices that do not report a serial number or stable path.
inline int amiberry_joystick_identity_score(const amiberry_joystick_identity& previous,
	const amiberry_joystick_identity& current)
{
	if (previous.is_controller != current.is_controller)
		return -1;

	if (!previous.guid.empty() && !current.guid.empty() && previous.guid != current.guid)
		return -1;

	if (!previous.serial.empty() && !current.serial.empty())
		return previous.serial == current.serial ? 400 : -1;

	if (!previous.path.empty() && !current.path.empty() && previous.path == current.path)
		return 300;

	if (!previous.guid.empty() && previous.guid == current.guid) {
		if (!previous.name.empty() && previous.name == current.name)
			return 200;
		return 100;
	}

	if (!previous.name.empty() && previous.name == current.name)
		return 50;

	return -1;
}

// The entry among [count] identities that a joystick with [current] identity
// is, as a reconnected controller is recognised: the best score, and none (-1)
// when two tie or nothing matches. Entries [skip] accepts are left out.
template <typename IdentityAt, typename Skip>
int amiberry_joystick_identity_find(const amiberry_joystick_identity& current,
	const int count, const IdentityAt identity_at, const Skip skip)
{
	int best_index = -1;
	int best_score = -1;
	bool ambiguous = false;
	for (int i = 0; i < count; ++i) {
		if (skip(i))
			continue;
		const int score = amiberry_joystick_identity_score(identity_at(i), current);
		if (score > best_score) {
			best_index = i;
			best_score = score;
			ambiguous = false;
		} else if (score >= 0 && score == best_score) {
			ambiguous = true;
		}
	}
	return ambiguous ? -1 : best_index;
}

// The entry that records something about the joystick with [current] identity:
// the one holding that very identity, else the one a reconnect recognises it
// as (the same controller on another device path).
template <typename IdentityAt>
int amiberry_joystick_identity_locate(const amiberry_joystick_identity& current,
	const int count, const IdentityAt identity_at)
{
	for (int i = 0; i < count; ++i) {
		if (amiberry_joystick_identity_equal(identity_at(i), current))
			return i;
	}
	return amiberry_joystick_identity_find(current, count, identity_at,
		[](int) { return false; });
}

// Gives [current] back what [before] held wherever it still holds what
// [after] put there, so that a change made since then stays.
template <std::size_t N>
void amiberry_revert_custom_slots(std::array<int, N>& current,
	const std::array<int, N>& before, const std::array<int, N>& after)
{
	for (std::size_t n = 0; n < N; ++n) {
		if (before[n] != after[n] && current[n] == after[n])
			current[n] = before[n];
	}
}
