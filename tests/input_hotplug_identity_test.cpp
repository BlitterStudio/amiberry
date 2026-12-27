#include <array>
#include <iostream>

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

// A game's custom controls on a joystick: what its slots held before and after.
struct content_record {
	amiberry_joystick_identity identity;
	std::array<int, 2> before;
	std::array<int, 2> after;
};

// What the next content does to the joystick with [current] identity, as
// amiberry_revert_content_custom_controls() does.
template <size_t Count>
static std::array<int, 2> next_content(const amiberry_joystick_identity& current,
	std::array<int, 2> slots, const std::array<content_record, Count>& records)
{
	const int index = amiberry_joystick_identity_locate(current, static_cast<int>(Count),
		[&records](const int i) -> const amiberry_joystick_identity& { return records[i].identity; });
	if (index >= 0)
		amiberry_revert_custom_slots(slots, records[index].before, records[index].after);
	return slots;
}

// A game's custom controls must not survive into the next content, also on a
// controller that reconnected on another path while the game ran (the mapping
// restore gives it the game's controls).
static void check_content_controls_after_reconnect()
{
	const auto pad = identity("guid-a", "", "/dev/input/event3", "Gamepad");
	const auto reconnected = identity("guid-a", "", "/dev/input/event7", "Gamepad");
	const std::array records = { content_record{pad, {0, 5}, {41, 5}} };

	expect_true(next_content(pad, {41, 5}, records) == std::array{0, 5},
		"The next content must take a game's controls off its controller");
	expect_true(next_content(reconnected, {41, 5}, records) == std::array{0, 5},
		"A game's controls must come off a controller that reconnected on another path");
	expect_true(next_content(reconnected, {7, 5}, records) == std::array{7, 5},
		"A control changed since the game started must stay");
	expect_true(next_content(identity("guid-b", "", "/dev/input/event7", "Other"), {41, 5}, records)
		== std::array{41, 5}, "Another controller must keep its controls");

	// Two pads of one model, one of which had the game's controls: the one
	// still on its path is known, a new path could be either of them.
	const auto twin = identity("guid-a", "", "/dev/input/event4", "Gamepad");
	const std::array both = { content_record{pad, {0, 5}, {41, 5}}, content_record{twin, {9, 5}, {9, 5}} };
	expect_true(next_content(pad, {41, 5}, both) == std::array{0, 5},
		"A twin must not hide the controller that stayed connected");
	expect_true(next_content(reconnected, {41, 5}, both) == std::array{41, 5},
		"A reconnect that fits two controllers must not be resolved arbitrarily");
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

	check_content_controls_after_reconnect();

	return failures == 0 ? 0 : 1;
}
