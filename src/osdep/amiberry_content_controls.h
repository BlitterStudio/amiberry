#pragma once

// Ownership of the custom controls a game database writes into joystick
// mappings, so that the next content can take exactly those back.
//
// A slot of a mapping is content-owned while the mapping has an entry for it:
// a database line wrote it, and the entry holds what it wrote and what the
// slot held before. A line from a configuration (a game's .uae, the user's
// own, -s) writes the slot and drops any entry for it, so it is never taken
// back; a change in the Custom Controls editor leaves a value the entry did
// not write, which is kept too. The entries are part of the mapping and go
// wherever it is copied (reconnect cache, per-port snapshot, a controller the
// mapping is restored to), so every copy can be reverted on its own.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

struct amiberry_content_slot
{
	int control{};	// which slot of the mapping; the mapping's owner decides
	int written{};
	int previous{};
};

using amiberry_content_slots = std::vector<amiberry_content_slot>;

// Writes [event] into [slot], the custom control [control] of a mapping with
// the entries [owned]. [content] is true for a game database's line, false
// for a configuration's. The one place a custom-control line becomes a value.
inline void amiberry_write_custom_control(int& slot, amiberry_content_slots& owned,
	const int control, const int event, const bool content)
{
	const auto entry = std::find_if(owned.begin(), owned.end(),
		[control](const amiberry_content_slot& owned_slot) { return owned_slot.control == control; });
	if (!content) {
		if (entry != owned.end())
			owned.erase(entry);
	} else if (entry == owned.end()) {
		owned.push_back({ control, event, slot });
	} else {
		entry->written = event;
	}
	slot = event;
}

// Gives every content-owned slot back what it held before, unless something
// else has changed it since; [slot_of](control) is the slot. Returns whether
// any slot changed.
template <typename SlotOf>
bool amiberry_revert_content_slots(amiberry_content_slots& owned, const SlotOf slot_of)
{
	bool changed = false;
	for (const auto& entry : owned) {
		int& slot = slot_of(entry.control);
		if (slot == entry.written && slot != entry.previous) {
			slot = entry.previous;
			changed = true;
		}
	}
	owned.clear();
	return changed;
}

// A custom-control line waiting for its port's joystick.
struct amiberry_deferred_control
{
	std::string option;
	std::string value;
	bool content{};	// from the game database, not a configuration
};

// Hands each waiting line to [apply] as what it was queued as. A line
// [apply] queues again stays in [lines].
template <typename Apply>
void amiberry_replay_deferred_controls(std::vector<amiberry_deferred_control>& lines, const Apply apply)
{
	const auto waiting = std::move(lines);
	lines.clear();
	for (const auto& line : waiting)
		apply(line);
}

// Drops the database's waiting lines; a configuration's stay.
inline void amiberry_drop_content_controls(std::vector<amiberry_deferred_control>& lines)
{
	lines.erase(std::remove_if(lines.begin(), lines.end(),
		[](const amiberry_deferred_control& line) { return line.content; }), lines.end());
}
