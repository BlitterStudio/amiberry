#pragma once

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
