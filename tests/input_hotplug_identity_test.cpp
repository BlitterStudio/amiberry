#include <array>
#include <iostream>
#include <vector>

#include "amiberry_content_controls.h"
#include "amiberry_input_identity.h"

static int failures;

static void expect_eq(const int actual, const int expected, const char* message)
{
	if (actual != expected) {
		std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
		failures++;
	}
}

static void expect_true(const bool actual, const char* message)
{
	if (!actual) {
		std::cerr << message << '\n';
		failures++;
	}
}

static amiberry_joystick_identity identity(const char* guid, const char* serial,
	const char* path, const char* name, const bool is_controller = true)
{
	return {guid, serial, path, name, is_controller};
}

template <size_t Count>
static int best_match(const amiberry_joystick_identity& current,
	const std::array<amiberry_joystick_identity, Count>& previous)
{
	return amiberry_joystick_identity_find(current, static_cast<int>(Count),
		[&previous](const int i) -> const amiberry_joystick_identity& { return previous[i]; },
		[](int) { return false; });
}

// A joystick's custom controls with their content entries, as a controller
// mapping keeps them.
struct test_mapping {
	std::array<int, 4> slots{};
	amiberry_content_slots owned;
};

static void write_line(test_mapping& mapping, const int slot, const int event, const bool content)
{
	amiberry_write_custom_control(mapping.slots[slot], mapping.owned, slot, event, content);
}

static void next_content(test_mapping& mapping)
{
	amiberry_revert_content_slots(mapping.owned,
		[&mapping](const int slot) -> int& { return mapping.slots[slot]; });
}

// Lines queued for a port without a joystick are written when it appears, as
// what they were: the database's come off with the next content, a .uae's
// stay.
static void check_deferred_controls()
{
	std::vector<amiberry_deferred_control> waiting = {
		{ "0", "11", true }, { "1", "22", false } };
	test_mapping joystick;
	amiberry_replay_deferred_controls(waiting, [&joystick](const amiberry_deferred_control& line) {
		write_line(joystick, std::stoi(line.option), std::stoi(line.value), line.content);
	});
	expect_true(waiting.empty() && joystick.slots == std::array{ 11, 22, 0, 0 },
		"Waiting lines must reach the joystick that appears");
	next_content(joystick);
	expect_true(joystick.slots == std::array{ 0, 22, 0, 0 },
		"The next content must take back a waiting database line and keep the .uae's");

	// The next content comes before the joystick does.
	waiting = { { "0", "11", true }, { "1", "22", false } };
	amiberry_drop_content_controls(waiting);
	expect_true(waiting.size() == 1 && waiting[0].option == "1",
		"A database line still waiting must be dropped, a .uae's kept");

	// A line queued again while replaying keeps waiting.
	amiberry_replay_deferred_controls(waiting,
		[&waiting](const amiberry_deferred_control& line) { waiting.push_back(line); });
	expect_true(waiting.size() == 1, "A line that still has no joystick must stay queued");
}

static void check_content_ownership()
{
	test_mapping joystick;
	joystick.slots = { 1, 2, 3, 4 };
	write_line(joystick, 0, 11, true);
	write_line(joystick, 0, 12, true);
	write_line(joystick, 1, 22, true);
	write_line(joystick, 1, 22, false);	// the user's own configuration, same value
	write_line(joystick, 2, 33, true);
	joystick.slots[2] = 34;			// changed in the Custom Controls editor
	write_line(joystick, 3, 44, false);

	// The reconnect cache and the per-port snapshot keep copies; a
	// controller that reconnects, on whatever path, gets one of them.
	test_mapping reconnected = joystick;
	next_content(joystick);
	next_content(reconnected);
	expect_true(joystick.slots == std::array{ 1, 22, 34, 44 },
		"Only the database's controls must be taken back, to what they replaced");
	expect_true(reconnected.slots == joystick.slots,
		"A copy of the mapping must be reverted as the mapping is");
}

int main()
{
	const auto original = identity("guid-a", "serial-a", "/dev/input/js0", "Gamepad");

	expect_true(amiberry_joystick_identity_equal(
		original, identity("guid-a", "serial-a", "/dev/input/js0", "Gamepad")),
		"An unchanged physical identity must compare equal");
	expect_true(!amiberry_joystick_identity_equal(
		original, identity("guid-a", "serial-a", "/dev/input/js1", "Gamepad")),
		"A changed physical path must not compare exactly equal");
	expect_eq(amiberry_joystick_identity_score(original,
		identity("guid-a", "serial-a", "/dev/input/js4", "Renamed Gamepad")), 400,
		"A serial number must survive a changed path and display name");
	expect_eq(amiberry_joystick_identity_score(original,
		identity("guid-a", "serial-b", "/dev/input/js0", "Gamepad")), -1,
		"Different serial numbers must distinguish otherwise identical devices");
	expect_eq(amiberry_joystick_identity_score(
		identity("guid-a", "", "/dev/input/by-path/controller-a", "Gamepad"),
		identity("guid-a", "", "/dev/input/by-path/controller-a", "Gamepad")), 300,
		"A stable device path must distinguish controllers without serial numbers");
	expect_eq(amiberry_joystick_identity_score(
		identity("guid-a", "", "/dev/input/js0", "Gamepad"),
		identity("guid-a", "", "/dev/input/js1", "Gamepad")), 200,
		"GUID and name must provide a reconnect fallback when a path changes");
	expect_eq(amiberry_joystick_identity_score(original,
		identity("guid-b", "serial-a", "/dev/input/js0", "Gamepad")), -1,
		"A conflicting GUID must reject a serial collision");
	expect_eq(amiberry_joystick_identity_score(original,
		identity("guid-a", "serial-a", "/dev/input/js0", "Gamepad", false)), -1,
		"Gamepad and raw joystick mappings must not be mixed");
	expect_eq(amiberry_joystick_identity_score(
		identity("", "", "", "Legacy Joystick"),
		identity("", "", "", "Legacy Joystick")), 50,
		"The friendly name must remain a fallback for legacy backends");
	expect_eq(amiberry_joystick_identity_score(
		identity("", "", "", "Joystick A"),
		identity("", "", "", "Joystick B")), -1,
		"Devices without a shared identity must not inherit mappings");

	const std::array duplicate_controllers = {
		identity("shared-guid", "", "/dev/input/by-path/controller-a", "Twin Gamepad"),
		identity("shared-guid", "", "/dev/input/by-path/controller-b", "Twin Gamepad")
	};
	expect_eq(best_match(
		identity("shared-guid", "", "/dev/input/by-path/controller-b", "Twin Gamepad"),
		duplicate_controllers), 1,
		"A reordered duplicate controller must retain the mapping for its physical path");

	const std::array indistinguishable_controllers = {
		identity("shared-guid", "", "", "Twin Gamepad"),
		identity("shared-guid", "", "", "Twin Gamepad")
	};
	expect_eq(best_match(
		identity("shared-guid", "", "", "Twin Gamepad"),
		indistinguishable_controllers), -1,
		"An ambiguous identical-controller match must be rejected");

	check_deferred_controls();
	check_content_ownership();

	return failures == 0 ? 0 : 1;
}
