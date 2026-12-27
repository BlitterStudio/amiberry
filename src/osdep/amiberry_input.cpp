#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <limits>
#include <string>
#include <vector>

#include "sysdeps.h"
#include "options.h"
#include "inputdevice.h"
#include "amiberry_input.h"
#include "input_platform.h"
#include "amiberry_gfx.h"
#include "fsdb.h"
#include "target.h"
#include "tabletlibrary.h"

enum
{
	MAX_MOUSE_BUTTONS = 3,
	MAX_MOUSE_AXES = 4,
	FIRST_MOUSE_AXIS = 0
};

#define FIRST_MOUSE_BUTTON	MAX_MOUSE_AXES
#define CHECK_BIT(var,pos) ((var) & (1<<(pos)))
#define SET_BIT(var,pos) ((var) |= 1 << (pos))

enum
{
	MAX_JOY_BUTTONS = 16,
	MAX_JOY_AXES = 8,
	FIRST_JOY_AXIS = 0
};

#define FIRST_JOY_BUTTON	MAX_JOY_AXES

int tablet_log = 0;
int key_swap_hack = 0;
int key_swap_end_pgup = 0;

static struct didata di_mouse[MAX_INPUT_DEVICES];
static struct didata di_keyboard[MAX_INPUT_DEVICES];
struct didata di_joystick[MAX_INPUT_DEVICES];

static SDL_MouseID mouse_id_map[MAX_INPUT_DEVICES]{};
static std::string mouse_unique_names[MAX_INPUT_DEVICES];

static int num_mouse = 1, num_keyboard = 1, num_joystick = 0, num_retroarch_kbdjoy = 0;
static int joystick_inited, retroarch_inited;
// Index of the on-screen joystick inside di_joystick[]; -1 when not registered
static int osj_device_index = -1;
constexpr auto analog_upper_bound = 32767;
constexpr auto analog_lower_bound = -analog_upper_bound;

namespace
{
struct cached_joystick_custom_mapping
{
	amiberry_joystick_identity identity;
	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> buttons;
	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> hotkey_buttons;
	std::array<int, SDL_GAMEPAD_AXIS_COUNT> axes;
	std::array<int, SDL_GAMEPAD_AXIS_COUNT> hotkey_axes;
	uae_u64 last_seen{};
};

struct preserved_port_joystick_custom_mapping
{
	struct inputdevconfig idc;
	amiberry_joystick_identity identity;
	controller_mapping mapping;
	bool valid{};
	bool has_identity{};
};

std::array<cached_joystick_custom_mapping, MAX_INPUT_DEVICES> cached_joystick_custom_mappings;
int cached_joystick_custom_mapping_count;
uae_u64 cached_joystick_custom_mapping_generation;
std::array<preserved_port_joystick_custom_mapping, MAX_JPORTS> preserved_port_joystick_custom_mappings;
// A configuration's joyportN_amiberry_custom lines for a port that has no
// joystick while the file parses: the on-screen joystick, which the file
// does not name (the launcher leaves joyport1 out and the runtime assigns
// the device later, on_screen_joystick_set_enabled). The lines wait here
// and are applied when the port's device appears; cleared with the
// preserved mappings when the next configuration loads (cfgfile.cpp).
std::array<std::vector<std::pair<std::string, std::string>>, MAX_JPORTS> pending_config_custom_options;
// The custom controls a game database added to the joysticks' mappings
// (amiberry_begin/end_content_custom_controls): what each joystick had before
// and after, so that the next content does not inherit them. It has every
// joystick of that moment, changed or not, so that a reconnected one is told
// apart from its twins as the mapping restore does.
struct content_custom_mapping {
	cached_joystick_custom_mapping before;
	cached_joystick_custom_mapping after;
};
std::vector<content_custom_mapping> content_custom_mappings;
std::vector<cached_joystick_custom_mapping> content_custom_baseline;
std::array<size_t, MAX_JPORTS> content_custom_pending_baseline;
bool content_custom_pending;

bool matches_joystick_config(const struct inputdevconfig& idc,
	const TCHAR* name, const TCHAR* configname)
{
	return name && configname &&
		!_tcscmp(idc.name, name) && !_tcscmp(idc.configname, configname);
}

amiberry_joystick_identity get_joystick_identity(const didata& did)
{
	return {
		did.guid,
		did.serial,
		did.path,
		did.name,
		did.is_controller
	};
}

int find_cached_joystick_mapping(const amiberry_joystick_identity& identity,
	const std::array<bool, MAX_INPUT_DEVICES>& used)
{
	return amiberry_joystick_identity_find(identity, cached_joystick_custom_mapping_count,
		[](const int i) -> const amiberry_joystick_identity& {
			return cached_joystick_custom_mappings[i].identity;
		},
		[&used](const int i) { return used[i]; });
}

void copy_custom_mapping_to_cache(const controller_mapping& source,
	cached_joystick_custom_mapping& destination)
{
	destination.buttons = source.amiberry_custom_none;
	destination.hotkey_buttons = source.amiberry_custom_hotkey;
	destination.axes = source.amiberry_custom_axis_none;
	destination.hotkey_axes = source.amiberry_custom_axis_hotkey;
}

void copy_custom_mapping_from_cache(const cached_joystick_custom_mapping& source,
	controller_mapping& destination)
{
	destination.amiberry_custom_none = source.buttons;
	destination.amiberry_custom_hotkey = source.hotkey_buttons;
	destination.amiberry_custom_axis_none = source.axes;
	destination.amiberry_custom_axis_hotkey = source.hotkey_axes;
}

void copy_custom_mapping(const controller_mapping& source,
	controller_mapping& destination)
{
	destination.amiberry_custom_none = source.amiberry_custom_none;
	destination.amiberry_custom_hotkey = source.amiberry_custom_hotkey;
	destination.amiberry_custom_axis_none = source.amiberry_custom_axis_none;
	destination.amiberry_custom_axis_hotkey = source.amiberry_custom_axis_hotkey;
}
}

void amiberry_begin_content_custom_controls()
{
	content_custom_baseline.assign(num_joystick, {});
	for (int i = 0; i < num_joystick; ++i) {
		content_custom_baseline[i].identity = get_joystick_identity(di_joystick[i]);
		copy_custom_mapping_to_cache(di_joystick[i].mapping, content_custom_baseline[i]);
	}
	for (int i = 0; i < MAX_JPORTS; ++i)
		content_custom_pending_baseline[i] = pending_config_custom_options[i].size();
}

void amiberry_end_content_custom_controls()
{
	// Same call as begin, with no event handling in between: the indexes
	// still name the same joysticks.
	std::vector<content_custom_mapping> records;
	bool changed = false;
	for (size_t i = 0; i < content_custom_baseline.size() && i < static_cast<size_t>(num_joystick); ++i) {
		const auto& before = content_custom_baseline[i];
		cached_joystick_custom_mapping after;
		after.identity = before.identity;
		copy_custom_mapping_to_cache(di_joystick[i].mapping, after);
		records.push_back({ before, after });
		if (after.buttons == before.buttons && after.hotkey_buttons == before.hotkey_buttons
			&& after.axes == before.axes && after.hotkey_axes == before.hotkey_axes)
			continue;
		changed = true;
		write_log("Custom controls of the game applied to JOY%d (%s)\n",
			static_cast<int>(i), di_joystick[i].name.c_str());
	}
	content_custom_baseline.clear();
	if (changed)
		content_custom_mappings = std::move(records);
	for (int i = 0; i < MAX_JPORTS; ++i) {
		if (pending_config_custom_options[i].size() > content_custom_pending_baseline[i]) {
			content_custom_pending = true;
			write_log("Custom controls of the game for port %d wait for a joystick\n", i);
		}
	}
	if (!content_custom_mappings.empty()) {
		// The joysticks hold the lines now; a port mapping kept from before
		// would hide them.
		preserved_port_joystick_custom_mappings = {};
		inputdevice_config_change();
	}
}

void amiberry_revert_content_custom_controls()
{
	if (content_custom_pending) {
		pending_config_custom_options = {};
		content_custom_pending = false;
	}
	if (content_custom_mappings.empty())
		return;
	// A controller that reconnected since, on another path, has the game's
	// lines from the mapping restore: find it the way the restore does.
	const auto revert = [](const amiberry_joystick_identity& identity, auto& buttons,
		auto& hotkey_buttons, auto& axes, auto& hotkey_axes) {
		const int index = amiberry_joystick_identity_locate(identity,
			static_cast<int>(content_custom_mappings.size()),
			[](const int i) -> const amiberry_joystick_identity& {
				return content_custom_mappings[i].before.identity;
			});
		if (index < 0)
			return;
		const auto& record = content_custom_mappings[index];
		amiberry_revert_custom_slots(buttons, record.before.buttons, record.after.buttons);
		amiberry_revert_custom_slots(hotkey_buttons, record.before.hotkey_buttons, record.after.hotkey_buttons);
		amiberry_revert_custom_slots(axes, record.before.axes, record.after.axes);
		amiberry_revert_custom_slots(hotkey_axes, record.before.hotkey_axes, record.after.hotkey_axes);
	};
	for (int i = 0; i < num_joystick; ++i) {
		auto& mapping = di_joystick[i].mapping;
		revert(get_joystick_identity(di_joystick[i]), mapping.amiberry_custom_none,
			mapping.amiberry_custom_hotkey, mapping.amiberry_custom_axis_none,
			mapping.amiberry_custom_axis_hotkey);
	}
	// A joystick unplugged since then gets its mapping back from here.
	for (int i = 0; i < cached_joystick_custom_mapping_count; ++i) {
		auto& cached = cached_joystick_custom_mappings[i];
		revert(cached.identity, cached.buttons, cached.hotkey_buttons, cached.axes, cached.hotkey_axes);
	}
	content_custom_mappings.clear();
	preserved_port_joystick_custom_mappings = {};
	inputdevice_config_change();
}

void amiberry_preserve_port_joystick_custom_mapping(const int portnum,
	const TCHAR* name, const TCHAR* configname)
{
	if (portnum < 0 || portnum >= MAX_JPORTS)
		return;
	if (!name || !configname)
		return;

	auto& preserved = preserved_port_joystick_custom_mappings[portnum];
	const int joystick_index = amiberry_get_joystick_index(configname);
	if (joystick_index < 0 || joystick_index >= num_joystick)
		return;

	const auto& did = di_joystick[joystick_index];
	if (name && name[0] && did.name != name)
		return;

	if (preserved.valid && matches_joystick_config(preserved.idc, name, configname)) {
		preserved.mapping = did.mapping;
		if (!preserved.has_identity) {
			preserved.identity = get_joystick_identity(did);
			preserved.has_identity = true;
		}
		return;
	}

	preserved = {};
	_tcsncpy(preserved.idc.name, name, MAX_JPORT_NAME - 1);
	_tcsncpy(preserved.idc.configname, configname, MAX_JPORT_CONFIG - 1);
	preserved.idc.name[MAX_JPORT_NAME - 1] = 0;
	preserved.idc.configname[MAX_JPORT_CONFIG - 1] = 0;
	preserved.identity = get_joystick_identity(did);
	preserved.mapping = did.mapping;
	preserved.valid = true;
	preserved.has_identity = true;
}

void amiberry_clear_port_joystick_custom_mapping(const int portnum)
{
	if (portnum >= 0 && portnum < MAX_JPORTS)
		preserved_port_joystick_custom_mappings[portnum] = {};
}

void amiberry_clear_port_joystick_custom_mappings()
{
	amiberry_revert_content_custom_controls();
	preserved_port_joystick_custom_mappings = {};
	pending_config_custom_options = {};
}

bool amiberry_get_port_joystick_custom_mapping(const int portnum,
	const TCHAR* name, const TCHAR* configname, controller_mapping& mapping)
{
	if (portnum < 0 || portnum >= MAX_JPORTS)
		return false;

	const auto& preserved = preserved_port_joystick_custom_mappings[portnum];
	if (preserved.valid && matches_joystick_config(preserved.idc, name, configname)) {
		mapping = preserved.mapping;
		return true;
	}

	const int joystick_index = amiberry_get_joystick_index(configname);
	if (joystick_index < 0 || joystick_index >= num_joystick)
		return false;

	const auto& did = di_joystick[joystick_index];
	if (name && name[0] && did.name != name)
		return false;

	mapping = did.mapping;
	return true;
}

void amiberry_set_port_joystick_custom_mapping(const int portnum,
	const TCHAR* name, const TCHAR* configname, const controller_mapping& mapping)
{
	if (portnum < 0 || portnum >= MAX_JPORTS || !name || !configname)
		return;

	const int joystick_index = amiberry_get_joystick_index(configname);
	if (joystick_index < 0)
		return;

	auto& preserved = preserved_port_joystick_custom_mappings[portnum];
	if (!preserved.valid || !matches_joystick_config(preserved.idc, name, configname)) {
		preserved = {};
		_tcsncpy(preserved.idc.name, name, MAX_JPORT_NAME - 1);
		_tcsncpy(preserved.idc.configname, configname, MAX_JPORT_CONFIG - 1);
		preserved.idc.name[MAX_JPORT_NAME - 1] = 0;
		preserved.idc.configname[MAX_JPORT_CONFIG - 1] = 0;
	}
	copy_custom_mapping(mapping, preserved.mapping);
	preserved.valid = true;

	if (joystick_index >= num_joystick)
		return;

	auto& did = di_joystick[joystick_index];
	if (name[0] && did.name != name)
		return;
	if (!preserved.has_identity) {
		preserved.identity = get_joystick_identity(did);
		preserved.has_identity = true;
	}
	copy_custom_mapping(mapping, did.mapping);
}

bool amiberry_resolve_port_joystick(const int portnum, int& joystick_index)
{
	joystick_index = -1;
	if (portnum < 0 || portnum >= MAX_JPORTS)
		return false;

	const auto& preserved = preserved_port_joystick_custom_mappings[portnum];
	if (!preserved.valid || !preserved.has_identity)
		return false;

	std::array<bool, MAX_INPUT_DEVICES> used{};
	for (int i = 0; i < num_joystick; ++i) {
		const int cache_index = find_cached_joystick_mapping(
			get_joystick_identity(di_joystick[i]), used);
		if (cache_index < 0 ||
			!amiberry_joystick_identity_equal(
				preserved.identity, cached_joystick_custom_mappings[cache_index].identity)) {
			continue;
		}
		if (joystick_index >= 0) {
			joystick_index = -1;
			return true;
		}
		joystick_index = i;
	}
	return true;
}

bool amiberry_apply_port_joystick_custom_mapping(const int portnum,
	const TCHAR* name, const TCHAR* configname)
{
	if (portnum < 0 || portnum >= MAX_JPORTS || !name || !configname)
		return false;

	const auto& preserved = preserved_port_joystick_custom_mappings[portnum];
	if (!preserved.valid)
		return false;
	const int joystick_index = amiberry_get_joystick_index(configname);
	if (joystick_index < 0 || joystick_index >= num_joystick)
		return false;

	int resolved_joystick = -1;
	if (amiberry_resolve_port_joystick(portnum, resolved_joystick)) {
		if (resolved_joystick != joystick_index)
			return false;
	} else if (preserved.idc.name[0]) {
		if (_tcscmp(preserved.idc.name, name))
			return false;
	} else if (_tcscmp(preserved.idc.configname, configname)) {
		return false;
	}

	auto& did = di_joystick[joystick_index];
	if (name[0] && did.name != name)
		return false;

	copy_custom_mapping(preserved.mapping, did.mapping);
	return true;
}

void amiberry_cache_joystick_custom_mappings()
{
	std::array<bool, MAX_INPUT_DEVICES> used{};
	for (int i = 0; i < num_joystick; ++i) {
		const auto identity = get_joystick_identity(di_joystick[i]);
		int cache_index = find_cached_joystick_mapping(identity, used);
		if (cache_index < 0) {
			if (cached_joystick_custom_mapping_count < MAX_INPUT_DEVICES) {
				cache_index = cached_joystick_custom_mapping_count++;
			} else {
				uae_u64 oldest_generation = std::numeric_limits<uae_u64>::max();
				for (int candidate = 0; candidate < cached_joystick_custom_mapping_count; ++candidate) {
					if (!used[candidate] &&
						cached_joystick_custom_mappings[candidate].last_seen < oldest_generation) {
						cache_index = candidate;
						oldest_generation = cached_joystick_custom_mappings[candidate].last_seen;
					}
				}
			}
		}
		if (cache_index < 0)
			continue;

		auto& cached = cached_joystick_custom_mappings[cache_index];
		cached.identity = identity;
		copy_custom_mapping_to_cache(di_joystick[i].mapping, cached);
		cached.last_seen = ++cached_joystick_custom_mapping_generation;
		used[cache_index] = true;
	}
}

void amiberry_restore_joystick_custom_mappings()
{
	std::array<bool, MAX_INPUT_DEVICES> used{};
	for (int i = 0; i < num_joystick; ++i) {
		const int cache_index = find_cached_joystick_mapping(
			get_joystick_identity(di_joystick[i]), used);
		if (cache_index < 0)
			continue;

		copy_custom_mapping_from_cache(cached_joystick_custom_mappings[cache_index],
			di_joystick[i].mapping);
		cached_joystick_custom_mappings[cache_index].last_seen =
			++cached_joystick_custom_mapping_generation;
		used[cache_index] = true;
	}
}

static int isrealbutton(const struct didata* did, const int num)
{
	if (num >= did->buttons)
		return 0;
	if (did->buttonaxisparent[num] >= 0)
		return 0;
	return 1;
}

static void fixbuttons(struct didata* did)
{
	if (did->buttons > 0)
		return;
	write_log(_T("'%s' has no buttons, adding single default button\n"), did->name.c_str());
	did->buttonmappings[0] = 0;
	did->buttonsort[0] = 0;
	did->buttonname[0] = "Button";
	did->buttons++;
}

static void addplusminus(struct didata* did, const int i)
{
	if (did->buttons + 1 >= ID_BUTTON_TOTAL)
		return;
	for (uae_s16 j = 0; j < 2; j++) {
		did->buttonname[did->buttons] = did->axisname[i];
		if (j)
			did->buttonname[did->buttons] += " [+]";
		else
			did->buttonname[did->buttons] += " [-]";
		did->buttonmappings[did->buttons] = did->axismappings[i];
		did->buttonsort[did->buttons] = 1000 + (did->axismappings[i] + did->axistype[i]) * 2 + j;
		did->buttonaxisparent[did->buttons] = i;
		did->buttonaxisparentdir[did->buttons] = j;
		did->buttonaxistype[did->buttons] = did->axistype[i];
		did->buttons++;
	}
}

static void fixthings(struct didata* did)
{
	did->buttons_real = did->buttons;
	for (int i = 0; i < did->axles; i++)
		addplusminus(did, i);
}

int find_in_array(const int arr[], const int n, const int key)
{
	int index = -1;

	for (int i = 0; i < n; i++)
	{
		if (arr[i] == key)
		{
			index = i;
			break;
		}
	}
	return index;
}

void fill_default_controller(controller_mapping& mapping)
{
	mapping.hotkey_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.quit_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.reset_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.menu_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.vkbd_button = SDL_GAMEPAD_BUTTON_INVALID;

	mapping.lstick_axis_y_invert = false;
	mapping.lstick_axis_x_invert = false;
	mapping.rstick_axis_y_invert = false;
	mapping.rstick_axis_x_invert = false;

	mapping.number_of_hats = 1;
	mapping.number_of_axis = -1;
	mapping.is_retroarch = false;

	for (auto b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
		mapping.button[b] = b;

	for (auto a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
		mapping.axis[a] = a;
}

void fill_blank_controller(controller_mapping& mapping)
{
	mapping.hotkey_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.quit_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.reset_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.menu_button = SDL_GAMEPAD_BUTTON_INVALID;
	mapping.vkbd_button = SDL_GAMEPAD_BUTTON_INVALID;

	mapping.lstick_axis_y_invert = false;
	mapping.lstick_axis_x_invert = false;
	mapping.rstick_axis_y_invert = false;
	mapping.rstick_axis_x_invert = false;

	mapping.number_of_hats = -1;
	mapping.number_of_axis = -1;
	mapping.is_retroarch = false;

	for (auto& b : mapping.button)
		b = SDL_GAMEPAD_BUTTON_INVALID;

	for (auto& axi : mapping.axis)
		axi = SDL_GAMEPAD_AXIS_INVALID;
}

constexpr int default_button_mapping[] = {
	INPUTEVENT_JOY2_CD32_RED,  INPUTEVENT_JOY2_CD32_BLUE, INPUTEVENT_JOY2_CD32_GREEN, INPUTEVENT_JOY2_CD32_YELLOW,
	0, 0, INPUTEVENT_JOY2_CD32_PLAY, 0, 0, INPUTEVENT_JOY2_CD32_RWD, INPUTEVENT_JOY2_CD32_FFW,
	INPUTEVENT_JOY2_UP, INPUTEVENT_JOY2_DOWN, INPUTEVENT_JOY2_LEFT, INPUTEVENT_JOY2_RIGHT,
	0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0
};

constexpr int default_axis_mapping[] = {
	INPUTEVENT_JOY2_HORIZ, INPUTEVENT_JOY2_VERT, INPUTEVENT_JOY2_HORIZ, INPUTEVENT_JOY2_VERT,
	0, 0
};

constexpr int remap_event_list[] = {
	// joystick port 1
	INPUTEVENT_JOY2_UP, INPUTEVENT_JOY2_DOWN, INPUTEVENT_JOY2_LEFT, INPUTEVENT_JOY2_RIGHT,
	INPUTEVENT_JOY2_HORIZ, INPUTEVENT_JOY2_VERT, INPUTEVENT_JOY2_HORIZ_POT, INPUTEVENT_JOY2_VERT_POT,
	INPUTEVENT_JOY2_AUTOFIRE_BUTTON, INPUTEVENT_JOY2_FIRE_BUTTON, INPUTEVENT_JOY2_2ND_BUTTON, INPUTEVENT_JOY2_3RD_BUTTON,
	INPUTEVENT_JOY2_CD32_RED, INPUTEVENT_JOY2_CD32_BLUE, INPUTEVENT_JOY2_CD32_GREEN, INPUTEVENT_JOY2_CD32_YELLOW,
	INPUTEVENT_JOY2_CD32_RWD, INPUTEVENT_JOY2_CD32_FFW, INPUTEVENT_JOY2_CD32_PLAY,
	// mouse port 1
	INPUTEVENT_MOUSE2_UP, INPUTEVENT_MOUSE2_DOWN, INPUTEVENT_MOUSE2_LEFT, INPUTEVENT_MOUSE2_RIGHT,
	INPUTEVENT_MOUSE2_HORIZ, INPUTEVENT_MOUSE2_VERT,
	// joystick port 0            
	INPUTEVENT_JOY1_UP, INPUTEVENT_JOY1_DOWN, INPUTEVENT_JOY1_LEFT, INPUTEVENT_JOY1_RIGHT,
	INPUTEVENT_JOY1_HORIZ, INPUTEVENT_JOY1_VERT, INPUTEVENT_JOY1_HORIZ_POT, INPUTEVENT_JOY1_VERT_POT,
	INPUTEVENT_JOY1_AUTOFIRE_BUTTON, INPUTEVENT_JOY1_FIRE_BUTTON, INPUTEVENT_JOY1_2ND_BUTTON, INPUTEVENT_JOY1_3RD_BUTTON,
	INPUTEVENT_JOY1_CD32_RED, INPUTEVENT_JOY1_CD32_BLUE, INPUTEVENT_JOY1_CD32_GREEN, INPUTEVENT_JOY1_CD32_YELLOW,
	INPUTEVENT_JOY1_CD32_RWD, INPUTEVENT_JOY1_CD32_FFW, INPUTEVENT_JOY1_CD32_PLAY,
	// mouse port 0
	INPUTEVENT_MOUSE1_UP, INPUTEVENT_MOUSE1_DOWN, INPUTEVENT_MOUSE1_LEFT, INPUTEVENT_MOUSE1_RIGHT,
	INPUTEVENT_MOUSE1_HORIZ, INPUTEVENT_MOUSE1_VERT,
	// joystick port 2 (parallel 1)
	INPUTEVENT_PAR_JOY1_UP, INPUTEVENT_PAR_JOY1_DOWN, INPUTEVENT_PAR_JOY1_LEFT, INPUTEVENT_PAR_JOY1_RIGHT,
	INPUTEVENT_PAR_JOY1_HORIZ, INPUTEVENT_PAR_JOY1_VERT,
	INPUTEVENT_PAR_JOY1_AUTOFIRE_BUTTON, INPUTEVENT_PAR_JOY1_FIRE_BUTTON, INPUTEVENT_PAR_JOY1_2ND_BUTTON,
	// joystick port 3 (parallel 2)
	INPUTEVENT_PAR_JOY2_UP, INPUTEVENT_PAR_JOY2_DOWN, INPUTEVENT_PAR_JOY2_LEFT, INPUTEVENT_PAR_JOY2_RIGHT,
	INPUTEVENT_PAR_JOY2_HORIZ, INPUTEVENT_PAR_JOY2_VERT,
	INPUTEVENT_PAR_JOY2_AUTOFIRE_BUTTON, INPUTEVENT_PAR_JOY2_FIRE_BUTTON, INPUTEVENT_PAR_JOY2_2ND_BUTTON,
	// keyboard
	INPUTEVENT_SPC_QUALIFIER_SPECIAL,
	INPUTEVENT_KEY_F1, INPUTEVENT_KEY_F2, INPUTEVENT_KEY_F3, INPUTEVENT_KEY_F4, INPUTEVENT_KEY_F5,
	INPUTEVENT_KEY_F6, INPUTEVENT_KEY_F7, INPUTEVENT_KEY_F8, INPUTEVENT_KEY_F9, INPUTEVENT_KEY_F10,
	// special keys
	INPUTEVENT_KEY_ESC, INPUTEVENT_KEY_TAB, INPUTEVENT_KEY_CTRL, INPUTEVENT_KEY_CAPS_LOCK,
	INPUTEVENT_KEY_SHIFT_LEFT, INPUTEVENT_KEY_ALT_LEFT, INPUTEVENT_KEY_AMIGA_LEFT,
	INPUTEVENT_KEY_AMIGA_RIGHT, INPUTEVENT_KEY_ALT_RIGHT, INPUTEVENT_KEY_SHIFT_RIGHT,
	INPUTEVENT_KEY_CURSOR_UP, INPUTEVENT_KEY_CURSOR_DOWN, INPUTEVENT_KEY_CURSOR_LEFT, INPUTEVENT_KEY_CURSOR_RIGHT,
	INPUTEVENT_KEY_SPACE, INPUTEVENT_KEY_HELP, INPUTEVENT_KEY_DEL, INPUTEVENT_KEY_BACKSPACE, INPUTEVENT_KEY_RETURN,
	
	INPUTEVENT_KEY_A, INPUTEVENT_KEY_B, INPUTEVENT_KEY_C, INPUTEVENT_KEY_D,
	INPUTEVENT_KEY_E, INPUTEVENT_KEY_F, INPUTEVENT_KEY_G, INPUTEVENT_KEY_H,
	INPUTEVENT_KEY_I, INPUTEVENT_KEY_J, INPUTEVENT_KEY_K, INPUTEVENT_KEY_L,
	INPUTEVENT_KEY_M, INPUTEVENT_KEY_N, INPUTEVENT_KEY_O, INPUTEVENT_KEY_P,
	INPUTEVENT_KEY_Q, INPUTEVENT_KEY_R, INPUTEVENT_KEY_S, INPUTEVENT_KEY_T,
	INPUTEVENT_KEY_U, INPUTEVENT_KEY_V, INPUTEVENT_KEY_W, INPUTEVENT_KEY_X,
	INPUTEVENT_KEY_Y, INPUTEVENT_KEY_Z,
	// numpad
	INPUTEVENT_KEY_ENTER,
	INPUTEVENT_KEY_NP_0, INPUTEVENT_KEY_NP_1, INPUTEVENT_KEY_NP_2,
	INPUTEVENT_KEY_NP_3, INPUTEVENT_KEY_NP_4, INPUTEVENT_KEY_NP_5,
	INPUTEVENT_KEY_NP_6, INPUTEVENT_KEY_NP_7, INPUTEVENT_KEY_NP_8,
	INPUTEVENT_KEY_NP_9, INPUTEVENT_KEY_NP_PERIOD, INPUTEVENT_KEY_NP_ADD,
	INPUTEVENT_KEY_NP_SUB, INPUTEVENT_KEY_NP_MUL, INPUTEVENT_KEY_NP_DIV,
	INPUTEVENT_KEY_NP_LPAREN, INPUTEVENT_KEY_NP_RPAREN,

	INPUTEVENT_KEY_BACKQUOTE,
	INPUTEVENT_KEY_1, INPUTEVENT_KEY_2, INPUTEVENT_KEY_3, INPUTEVENT_KEY_4,
	INPUTEVENT_KEY_5, INPUTEVENT_KEY_6, INPUTEVENT_KEY_7, INPUTEVENT_KEY_8,
	INPUTEVENT_KEY_9, INPUTEVENT_KEY_0,
	INPUTEVENT_KEY_SUB, INPUTEVENT_KEY_EQUALS, INPUTEVENT_KEY_BACKSLASH,

	INPUTEVENT_KEY_LEFTBRACKET, INPUTEVENT_KEY_RIGHTBRACKET,
	INPUTEVENT_KEY_SEMICOLON, INPUTEVENT_KEY_SINGLEQUOTE,
	INPUTEVENT_KEY_COMMA, INPUTEVENT_KEY_PERIOD, INPUTEVENT_KEY_DIV,
	// mouse wheel "keys"
	INPUTEVENT_MOUSEWHEEL_DOWN, INPUTEVENT_MOUSEWHEEL_UP,
	// Emulator and machine events
	INPUTEVENT_SPC_ENTERGUI, INPUTEVENT_SPC_QUIT, INPUTEVENT_SPC_PAUSE,
	INPUTEVENT_SPC_SOFTRESET, INPUTEVENT_SPC_HARDRESET, INPUTEVENT_SPC_FREEZEBUTTON,
	INPUTEVENT_SPC_STATESAVE, INPUTEVENT_SPC_STATERESTORE,
	INPUTEVENT_SPC_STATESAVEDIALOG, INPUTEVENT_SPC_STATERESTOREDIALOG,
	INPUTEVENT_SPC_MASTER_VOLUME_DOWN, INPUTEVENT_SPC_MASTER_VOLUME_UP, INPUTEVENT_SPC_MASTER_VOLUME_MUTE,
	INPUTEVENT_SPC_TOGGLEWINDOWFULLWINDOW, INPUTEVENT_SPC_TOGGLEMOUSEGRAB,
	INPUTEVENT_SPC_DECREASE_REFRESHRATE, INPUTEVENT_SPC_INCREASE_REFRESHRATE,
	INPUTEVENT_SPC_SWAPJOYPORTS, INPUTEVENT_SPC_PASTE, INPUTEVENT_SPC_SCREENSHOT,

	INPUTEVENT_SPC_DISKSWAPPER_NEXT_INSERT0, INPUTEVENT_SPC_DISKSWAPPER_PREVIOUS_INSERT0,

	INPUTEVENT_SPC_DISKSWAPPER_NEXT, INPUTEVENT_SPC_DISKSWAPPER_PREV,
	INPUTEVENT_SPC_DISKSWAPPER_INSERT0, INPUTEVENT_SPC_DISKSWAPPER_INSERT1,
	INPUTEVENT_SPC_DISKSWAPPER_INSERT2, INPUTEVENT_SPC_DISKSWAPPER_INSERT3,

	INPUTEVENT_SPC_MOUSEMAP_PORT0_LEFT, INPUTEVENT_SPC_MOUSEMAP_PORT0_RIGHT,
	INPUTEVENT_SPC_MOUSEMAP_PORT1_LEFT, INPUTEVENT_SPC_MOUSEMAP_PORT1_RIGHT,
	INPUTEVENT_SPC_MOUSE_SPEED_DOWN, INPUTEVENT_SPC_MOUSE_SPEED_UP,
#ifndef __APPLE__
	// No host poweroff on macOS/iOS (see target_shutdown), so it is not offered there.
	INPUTEVENT_SPC_SHUTDOWN,
#endif
	INPUTEVENT_SPC_WARP, INPUTEVENT_SPC_TOGGLE_JIT, INPUTEVENT_SPC_TOGGLE_JIT_FPU,
	INPUTEVENT_SPC_AUTO_CROP_IMAGE, INPUTEVENT_SPC_OSK
};

constexpr int remap_event_list_size = std::size(remap_event_list);

const TCHAR* find_inputevent_name(const int key)
{
	const auto* output = "None";

	for (const int i : remap_event_list)
	{
		if (i == key)
		{
			const auto* input_event = inputdevice_get_eventinfo(i);
			output = _T(input_event->name);
			break;
		}
		output = "None";
	}
	return output;
}

int find_inputevent(const TCHAR* key)
{
	for (auto i = 0; i < remap_event_list_size; ++i)
	{
		const auto* input_event = inputdevice_get_eventinfo(remap_event_list[i]);

		if (!_tcscmp(input_event->name, key))
		{
			return i;
		}
	}
	return -1;
}

//# Keyboard input. Will recognize letters (a to z) and the following special keys (where kp_
//# is for keypad keys):
//#
//#   "left", right, up, down, enter, kp_enter, tab, insert, del, end, home,
//#   rshift, shift, ctrl, alt, space, escape, add, subtract, kp_plus, kp_minus,
//#   f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12,
//#   num0, num1, num2, num3, num4, num5, num6, num7, num8, num9, pageup, pagedown,
//#   keypad0, keypad1, keypad2, keypad3, keypad4, keypad5, keypad6, keypad7, keypad8, keypad9,
//#   period, capslock, numlock, backspace, multiply, divide, print_screen, scroll_lock,
//#   tilde, backquote, pause, quote, comma, minus, slash, semicolon, equals, leftbracket,
//#   backslash, rightbracket, kp_period, kp_equals, rctrl, ralt

constexpr int remap_key_map_list[] = {
	-1,
	SDL_SCANCODE_A, SDL_SCANCODE_B, SDL_SCANCODE_C, SDL_SCANCODE_D, SDL_SCANCODE_E,
	SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_H, SDL_SCANCODE_I, SDL_SCANCODE_J,
	SDL_SCANCODE_K, SDL_SCANCODE_L, SDL_SCANCODE_M, SDL_SCANCODE_N, SDL_SCANCODE_O,
	SDL_SCANCODE_P, SDL_SCANCODE_Q, SDL_SCANCODE_R, SDL_SCANCODE_S, SDL_SCANCODE_T,
	SDL_SCANCODE_U, SDL_SCANCODE_V, SDL_SCANCODE_W, SDL_SCANCODE_X, SDL_SCANCODE_Y, SDL_SCANCODE_Z,
	SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_RETURN,
	SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_TAB, SDL_SCANCODE_INSERT, SDL_SCANCODE_DELETE, SDL_SCANCODE_END,
	SDL_SCANCODE_HOME,
	SDL_SCANCODE_RSHIFT, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_SPACE,
	SDL_SCANCODE_ESCAPE, SDL_SCANCODE_KP_PLUSMINUS, SDL_SCANCODE_MINUS, SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_KP_MINUS,
	SDL_SCANCODE_F1, SDL_SCANCODE_F2, SDL_SCANCODE_F3, SDL_SCANCODE_F4, SDL_SCANCODE_F5, SDL_SCANCODE_F6,
	SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_F10, SDL_SCANCODE_F11, SDL_SCANCODE_F12,
	SDL_SCANCODE_0, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5, SDL_SCANCODE_6,
	SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN,
	SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_2, SDL_SCANCODE_KP_3, SDL_SCANCODE_KP_4,
	SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_9,
	SDL_SCANCODE_PERIOD, SDL_SCANCODE_CAPSLOCK, SDL_SCANCODE_NUMLOCKCLEAR, SDL_SCANCODE_BACKSPACE,
	SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_KP_DIVIDE, SDL_SCANCODE_PRINTSCREEN, SDL_SCANCODE_SCROLLLOCK,
	SDL_SCANCODE_GRAVE, SDL_SCANCODE_GRAVE, SDL_SCANCODE_PAUSE, SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_COMMA,
	SDL_SCANCODE_MINUS, SDL_SCANCODE_SLASH, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_EQUALS, SDL_SCANCODE_LEFTBRACKET,
	SDL_SCANCODE_BACKSLASH, SDL_SCANCODE_RIGHTBRACKET,
	SDL_SCANCODE_KP_PERIOD, SDL_SCANCODE_KP_EQUALS, SDL_SCANCODE_RCTRL, SDL_SCANCODE_RALT
};

std::vector<std::string> remap_key_map_list_strings = {
	"nul",
	"a", "b", "c", "d", "e",
	"f", "g", "h", "i", "j",
	"k", "l", "m", "n", "o",
	"p", "q", "r", "s", "t",
	"u", "v", "w", "x", "y", "z",
	"left", "right", "up", "down", "enter",
	"kp_enter", "tab", "insert", "del", "end", "home",
	"rshift", "shift", "ctrl", "alt", "space",
	"escape", "add", "subtract", "kp_plus", "kp_minus",
	"f1", "f2", "f3", "f4", "f5", "f6",
	"f7", "f8", "f9", "f10", "f11", "f12",
	"num0", "num1", "num2", "num3", "num4", "num5",
	"num6", "num7", "num8", "num9", "pageup", "pagedown",
	"keypad0", "keypad1", "keypad2", "keypad3", "keypad4",
	"keypad5", "keypad6", "keypad7", "keypad8", "keypad9",
	"period", "capslock", "numlock", "backspace",
	"multiply", "divide", "print_screen", "scroll_lock",
	"tilde", "backquote", "pause", "quote", "comma",
	"minus", "slash", "semicolon", "equals", "leftbracket",
	"backslash", "rightbracket",
	"kp_period", "kp_equals", "rctrl", "ralt"
};

//#define	MAX_KEYCODES 256
//static uae_u8 di_keycodes[MAX_INPUT_DEVICES][MAX_KEYCODES];
static int keyboard_german;

int keyhack (const int scancode, const int pressed, const int num)
{
	static unsigned char backslashstate, apostrophstate;
	const bool* state = SDL_GetKeyboardState(nullptr);

	// Reserve Alt-Tab for the host when the option is enabled. Focus loss will
	// perform the actual capture teardown and pressed-key cleanup.
	if (currprefs.alt_tab_release)
	{
		if (pressed && scancode == SDL_SCANCODE_TAB && (key_altpressed() || state[SDL_SCANCODE_LALT] || state[SDL_SCANCODE_RALT])) {
			if (ismouseactive())
				disablecapture();
			return -1;
		}
	}
#if 0
	if (!keyboard_german)
		return scancode;

	if (scancode == SDL_SCANCODE_BACKSLASH)
	{
		if (state[SDL_SCANCODE_LSHIFT] || state[SDL_SCANCODE_RSHIFT] || apostrophstate)
		{
			if (pressed)
			{
				apostrophstate = 1;
				inputdevice_translatekeycode(num, SDL_SCANCODE_RSHIFT, 0, false);
				inputdevice_translatekeycode(num, SDL_SCANCODE_LSHIFT, 0, false);
				return SDL_SCANCODE_APOSTROPHE;           // the german ' key
			}
			else
			{
				apostrophstate = 0;
				inputdevice_translatekeycode(num, SDL_SCANCODE_LALT, 0, true);
				inputdevice_translatekeycode(num, SDL_SCANCODE_LSHIFT, 0, true);
				inputdevice_translatekeycode(num, SDL_SCANCODE_3, 0, true);  // release also the # key
				return SDL_SCANCODE_APOSTROPHE;
			}

		}
		if (pressed)
		{
			inputdevice_translatekeycode(num, SDL_SCANCODE_LALT, 1, false);
			inputdevice_translatekeycode(num, SDL_SCANCODE_LSHIFT, 1, false);
			return SDL_SCANCODE_3;           // the german # key
		}
		else
		{
			inputdevice_translatekeycode(num, SDL_SCANCODE_LALT, 0, true);
			inputdevice_translatekeycode(num, SDL_SCANCODE_LSHIFT, 0, true);
			return SDL_SCANCODE_3;           // the german # key

		}
	}
	if (state[SDL_SCANCODE_RALT] || backslashstate) {
		switch (scancode)
		{
		case SDL_SCANCODE_BACKSLASH: // WinUAE had 12 here -> is this the correct scancode?
			if (pressed)
			{
				backslashstate = 1;
				inputdevice_translatekeycode(num, SDL_SCANCODE_LALT, 0, true);
				return SDL_SCANCODE_BACKSLASH;
			}
			else
			{
				backslashstate = 0;
				return SDL_SCANCODE_BACKSLASH;
			}
		}
	}
#endif
	return scancode;
}

static void cleardid(struct didata* did)
{
	*did = didata{};
	for (int i = 0; i < MAX_MAPPINGS; i++) {
		did->axismappings[i] = -1;
		did->buttonmappings[i] = -1;
		did->buttonaxisparent[i] = -1;
	}
}

static void di_dev_free(struct didata* did)
{
	if (did->controller != nullptr)
	{
		SDL_CloseGamepad(did->controller);
		did->controller = nullptr;
	}
	if (did->joystick != nullptr && !did->is_controller)
	{
		SDL_CloseJoystick(did->joystick);
		did->joystick = nullptr;
	}
	cleardid(did);
}

static int tablet_detected;
static int tablet_initialized;
static int axmax, aymax, azmax;
static int xmax, ymax, zmax;
static int xres, yres;
static int maxpres;
static int tablet_x, tablet_y, tablet_z, tablet_pressure, tablet_buttons, tablet_proximity;
static int tablet_ax, tablet_ay, tablet_az, tablet_flags;

#define TABLET_FLAG_ERASER (1 << 0)

static void tablet_send(void)
{
	static int eraser;

	// Button bit 2 = eraser (WinUAE TPS_INVERT compatibility)
	if ((tablet_flags & TABLET_FLAG_ERASER) && tablet_pressure > 0) {
		tablet_buttons |= 2;
		eraser = 1;
	} else if (eraser) {
		tablet_buttons &= ~2;
		eraser = 0;
	}
	if (tablet_x < 0)
		return;
	inputdevice_tablet(tablet_x, tablet_y, tablet_z, tablet_pressure, tablet_buttons, tablet_proximity,
		tablet_ax, tablet_ay, tablet_az, 0);
	tabletlib_tablet(tablet_x, tablet_y, tablet_z, tablet_pressure, maxpres, tablet_buttons, tablet_proximity,
		tablet_ax, tablet_ay, tablet_az);
}

void send_tablet_proximity(int inproxi)
{
	if (tablet_proximity == inproxi)
		return;
	tablet_proximity = inproxi;
	if (!tablet_proximity) {
		tablet_flags &= ~TABLET_FLAG_ERASER;
	}
	if (tablet_log & 4)
		write_log(_T("TABLET: Proximity=%d\n"), inproxi);
	tablet_send();
}

void send_tablet(int x, int y, int z, int pres, uae_u32 buttons, int flags, int ax, int ay, int az, int rx, int ry, int rz, SDL_Rect* r)
{
	if (tablet_log & 4)
		write_log(_T("TABLET: B=%08X F=%08X X=%d Y=%d P=%d (%d,%d,%d)\n"), buttons, flags, x, y, pres, ax, ay, az);

	tablet_x = x;
	tablet_y = y;
	tablet_z = z;
	tablet_pressure = pres;
	tablet_buttons = buttons;
	tablet_ax = abs(ax);
	tablet_ay = abs(ay);
	tablet_az = abs(az);
	tablet_flags = flags;

	tablet_send();
}

static int initialize_tablet(void);

void* open_tablet(SDL_Window* window)
{
	initialize_tablet();

	if (inputdevice_is_tablet() <= 0 && !is_touch_lightpen())
		return nullptr;

#ifndef LIBRETRO
	SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "0");
	SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "0");
#endif

	xmax = 4095; // Amiga tablet.library max coordinate range
	ymax = 4095;
	zmax = 0;
	maxpres = 255;
	xres = 100;
	yres = 100;

	tablet_proximity = -1;
	tablet_x = -1;
	tablet_pressure = 0;
	tablet_buttons = 0;
	tablet_flags = 0;

	inputdevice_tablet_info(xmax, ymax, zmax, axmax, aymax, azmax, xres, yres);
	tabletlib_tablet_info(xmax, ymax, zmax, axmax, aymax, azmax, xres, yres);

	write_log(_T("Tablet: SDL3 pen support initialized (Xmax=%d,Ymax=%d,Pmax=%d)\n"), xmax, ymax, maxpres);

	return reinterpret_cast<void*>(1);
}

int close_tablet(void* ctx)
{
	if (ctx == nullptr)
		return 0;
	// Don't reset tablet_detected — it represents hardware availability,
	// not session state. Matches WinUAE behavior where close_tablet()
	// only closes the Wintab context without clearing the detection flag.
#ifndef LIBRETRO
	SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "1");
	SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "1");
#endif
	tablet_proximity = -1;
	tablet_x = -1;
	write_log(_T("Tablet: SDL3 pen session closed\n"));
	return 1;
}

int is_touch_lightpen()
{
	return 0;
}

int is_tablet()
{
	return tablet_detected ? 1 : 0;
}

static int initialize_tablet(void)
{
	if (tablet_initialized)
		return tablet_detected;

	tablet_initialized = 1;
	tablet_detected = 1;
	axmax = aymax = azmax = 255;
	write_log(_T("Tablet: SDL3 pen support available\n"));
	return 1;
}

static void setup_mouse_device(struct didata* did, const char* name)
{
	cleardid(did);
	did->name = name ? name : "Mouse";
	did->buttons = 3;
	did->buttons_real = 3;
	did->axles = 4;
	did->axissort[0] = 0;
	did->axisname[0] = "X Axis";
	did->axissort[1] = 1;
	did->axisname[1] = "Y Axis";
	if (did->axles > 2) {
		did->axissort[2] = 2;
		did->axisname[2] = "Wheel";
		addplusminus(did, 2);
	}
	if (did->axles > 3) {
		did->axissort[3] = 3;
		did->axisname[3] = "HWheel";
		addplusminus(did, 3);
	}
}

#ifndef LIBRETRO
// Returns true when an SDL-reported mouse name looks like a virtual/aggregator
// device rather than a real physical pointer. Used in multi-mouse mode to keep
// the user-visible device list sane on X11/XWayland, where SDL_GetMice() often
// exposes master pointers ("Virtual core pointer"), XTEST slaves, and Wayland
// pointer proxies alongside the real USB/Bluetooth mouse.
//
// Patterns are case-insensitive but deliberately scoped to avoid clipping
// legitimate product names (e.g., Kensington's "Orbit Core Pointer" trackball
// would hit a bare "core pointer" match — so we require "virtual core pointer"
// specifically for the X11 master pointer).
//
// Empty / null names: NOT treated as virtual. Some SDL3 backends (older
// Wayland + mutter, certain Android HID stacks) return an empty string for
// valid physical devices. Filtering those out would hide real mice; instead
// we name them "Mouse N" downstream.
static bool mouse_name_looks_virtual(const char* name)
{
	if (!name)
		return false;
	std::string lower;
	lower.reserve(std::strlen(name));
	for (const char* p = name; *p; ++p)
		lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
	if (lower.empty())
		return false;
	if (lower.find("virtual core pointer") != std::string::npos) return true;
	if (lower.find("virtual core xtest") != std::string::npos) return true;
	if (lower.find("xtest pointer") != std::string::npos) return true;
	if (lower.find("pointer proxy") != std::string::npos) return true;
	// Broad "virtual" match as last resort — X11 sometimes prefixes with just
	// "Virtual" and a suffix we don't recognise; real products very rarely
	// include the exact word in their name.
	if (lower.find("virtual") != std::string::npos) return true;
	return false;
}

// Set up a single logical "System mouse" that absorbs all SDL mouse events
// regardless of SDL_MouseID. This is the default and handles the common case
// (one real user moving one physical mouse) without any platform-specific
// device-name guessing. In this mode, mouse_id_map[0]=0 acts as a sentinel:
// get_mouse_index_from_sdl_id() routes every event to index 0.
static void setup_single_system_mouse()
{
	num_mouse = 1;
	mouse_id_map[0] = 0;
	setup_mouse_device(&di_mouse[0], "System mouse");
}
#endif

static int init_mouse()
{
	memset(mouse_id_map, 0, sizeof mouse_id_map);
	for (auto& s : mouse_unique_names)
		s.clear();

#ifndef LIBRETRO
	// Single-mouse mode (default): one logical device, all SDL mouse events
	// collapse to it. This eliminates confusion from virtual/aggregator
	// devices ("Virtual core pointer" etc.) on X11/XWayland — the default
	// path does not depend on device names at all.
	if (!currprefs.input_multi_mouse) {
		setup_single_system_mouse();
		int sdl_count = 0;
		if (SDL_MouseID* tmp = SDL_GetMice(&sdl_count)) {
			SDL_free(tmp);
		}
		write_log(_T("Mouse: single-device mode (SDL reports %d mice, all routed to System mouse)\n"),
			sdl_count);
		return 1;
	}

	// Multi-mouse mode (opt-in): enumerate physical devices for 2-player
	// games that need independent mice (e.g., Lemmings). Filter out known
	// virtual/aggregator devices and fall back to single-mouse mode if no
	// real devices remain after filtering.
	int count = 0;
	SDL_MouseID* sdl_mice = SDL_GetMice(&count);
	if (!sdl_mice || count < 1) {
		if (sdl_mice)
			SDL_free(sdl_mice);
		setup_single_system_mouse();
		write_log(_T("Mouse: multi-mouse requested but SDL reports no mice; using System mouse\n"));
		return 1;
	}

	// Partition into real vs virtual. We register only the reals (virtuals are
	// discarded entirely, not just re-ordered), which guarantees that mouse
	// index 0 — the default binding for Port 1 — is always a real device.
	// SDL's order within each group is preserved so hot-plug-stable IDs don't
	// drift between launches.
	std::vector<SDL_MouseID> real_mice;
	std::vector<SDL_MouseID> virtual_mice;
	real_mice.reserve(count);
	virtual_mice.reserve(count);
	for (int i = 0; i < count; i++) {
		const char* n = SDL_GetMouseNameForID(sdl_mice[i]);
		if (mouse_name_looks_virtual(n))
			virtual_mice.push_back(sdl_mice[i]);
		else
			real_mice.push_back(sdl_mice[i]);
	}
	SDL_free(sdl_mice);

	if (real_mice.empty()) {
		// Every device SDL reported looks virtual (common on locked-down X11
		// sessions). Fall back rather than exposing confusing entries — this
		// is the robustness win over the previous sort-only approach.
		setup_single_system_mouse();
		write_log(_T("Mouse: multi-mouse enabled but all %zu detected devices look virtual; using System mouse\n"),
			virtual_mice.size());
		for (SDL_MouseID id : virtual_mice) {
			const char* vn = SDL_GetMouseNameForID(id);
			write_log(_T("  filtered: \"%s\" (SDL ID %u)\n"), vn ? vn : "(unnamed)",
				static_cast<unsigned>(id));
		}
		return 1;
	}

	num_mouse = std::min(static_cast<int>(real_mice.size()), static_cast<int>(MAX_INPUT_DEVICES));
	for (int i = 0; i < num_mouse; i++) {
		mouse_id_map[i] = real_mice[i];
		const char* sdl_name = SDL_GetMouseNameForID(real_mice[i]);
		std::string device_name;
		if (sdl_name && sdl_name[0]) {
			device_name = sdl_name;
		} else {
			device_name = (num_mouse > 1)
				? "Mouse " + std::to_string(i + 1)
				: "System mouse";
		}
		setup_mouse_device(&di_mouse[i], device_name.c_str());
	}
	write_log(_T("Multi-mouse: %d real mice detected (%zu virtual filtered)\n"),
		num_mouse, virtual_mice.size());
	for (int i = 0; i < num_mouse; i++) {
		write_log(_T("  Mouse %d: \"%s\" (SDL ID %u)\n"), i, di_mouse[i].name.c_str(),
			static_cast<unsigned>(mouse_id_map[i]));
	}
#else
	num_mouse = 1;
	mouse_id_map[0] = 0;
	setup_mouse_device(&di_mouse[0], "System mouse");
#endif
	return 1;
}

static void close_mouse()
{
	for (auto i = 0; i < MAX_INPUT_DEVICES; i++)
		di_dev_free(&di_mouse[i]);
	memset(mouse_id_map, 0, sizeof mouse_id_map);
	for (auto& s : mouse_unique_names)
		s.clear();
	num_mouse = 1;
}

static int acquire_mouse(const int num, int flags)
{
	if (num < 0) {
		return 1;
	}

	struct didata* did = &di_mouse[num];
	did->acquired = 1;
	return did->acquired > 0 ? 1 : 0;
}

static void unacquire_mouse(int num)
{
	if (num < 0) {
		return;
	}

	struct didata* did = &di_mouse[num];
	did->acquired = 0;
}

static int get_mouse_num()
{
	return num_mouse;
}

static const TCHAR* get_mouse_friendlyname(const int mouse)
{
	return di_mouse[mouse].name.c_str();
}

static const TCHAR* get_mouse_uniquename(const int mouse)
{
	if (mouse >= 0 && mouse < num_mouse) {
		if (mouse_unique_names[mouse].empty())
			mouse_unique_names[mouse] = "MOUSE" + std::to_string(mouse);
		return mouse_unique_names[mouse].c_str();
	}
	return "";
}

static int get_mouse_widget_num(const int mouse)
{
	return di_mouse[mouse].axles + di_mouse[mouse].buttons;
}

static int get_mouse_widget_first(const int mouse, const int type)
{
	switch (type)
	{
	case IDEV_WIDGET_BUTTON:
		return di_mouse[mouse].axles;
	case IDEV_WIDGET_AXIS:
		return 0;
	case IDEV_WIDGET_BUTTONAXIS:
		return di_mouse[mouse].axles + di_mouse[mouse].buttons_real;
	default:
		return -1;
	}
}

static int get_mouse_widget_type(const int mouse, const int num, TCHAR* name, uae_u32* code)
{
	struct didata* did = &di_mouse[mouse];

	int axles = did->axles;
	int buttons = did->buttons;
	int realbuttons = did->buttons_real;
	if (num >= axles + realbuttons && num < axles + buttons) {
		if (name)
			_tcscpy(name, did->buttonname[num - axles].c_str());
		return IDEV_WIDGET_BUTTONAXIS;
	}
	if (num >= axles && num < axles + realbuttons) {
		if (name)
			_tcscpy(name, did->buttonname[num - axles].c_str());
		return IDEV_WIDGET_BUTTON;
	}
	if (num < axles) {
		if (name)
			_tcscpy(name, did->axisname[num].c_str());
		return IDEV_WIDGET_AXIS;
	}
	return IDEV_WIDGET_NONE;
}

static void read_mouse()
{
}

static int get_mouse_flags(int num)
{
	return 0;
}

struct inputdevice_functions inputdevicefunc_mouse = {
	init_mouse, close_mouse, acquire_mouse, unacquire_mouse, read_mouse,
	get_mouse_num, get_mouse_friendlyname, get_mouse_uniquename,
	get_mouse_widget_num, get_mouse_widget_type,
	get_mouse_widget_first,
	get_mouse_flags
};

int get_mouse_index_from_sdl_id(SDL_MouseID which)
{
#ifndef LIBRETRO
	// Single-mouse mode: collapse every SDL mouse event to index 0, including
	// touch-synthesised mouse events (SDL_TOUCH_MOUSEID) and pen/stylus events
	// (SDL_PEN_MOUSEID). This is defence-in-depth — the fall-through at the
	// end of the function would also return 0 — but the explicit short-circuit
	// makes the single-device contract obvious and survives any future change
	// to mouse_id_map semantics.
	if (!currprefs.input_multi_mouse)
		return 0;
	// Multi-mouse mode: touch and pen events are still absorbed by mouse 0 so
	// a user with multiple USB mice doesn't see their trackpad/stylus hijacked
	// by an unrelated port binding.
	if (which == 0 || which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID)
		return 0;
	for (int i = 0; i < num_mouse; i++) {
		if (mouse_id_map[i] == which)
			return i;
	}
#endif
	return 0;
}

#ifndef LIBRETRO
int get_tracked_mouse_index_from_sdl_id(SDL_MouseID which)
{
	if (!currprefs.input_multi_mouse || which == 0
		|| which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID)
		return -1;
	for (int i = 0; i < num_mouse; ++i) {
		if (mouse_id_map[i] == which)
			return i;
	}
	return -1;
}

void handle_sdl_mouse_added(SDL_MouseID which)
{
	// In single-mouse mode the hotplug event is irrelevant: the newly added
	// mouse's events are routed to index 0 by get_mouse_index_from_sdl_id().
	if (!currprefs.input_multi_mouse)
		return;
	if (which == 0 || which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID)
		return;
	if (mouse_name_looks_virtual(SDL_GetMouseNameForID(which)))
		return;

	for (int i = 0; i < num_mouse; i++) {
		if (mouse_id_map[i] == which)
			return;
	}

	int idx = -1;
	for (int i = 0; i < num_mouse; i++) {
		if (mouse_id_map[i] == 0) {
			idx = i;
			break;
		}
	}
	if (idx < 0) {
		if (num_mouse >= MAX_INPUT_DEVICES)
			return;
		idx = num_mouse;
		num_mouse++;
	}

	mouse_id_map[idx] = which;
	const char* sdl_name = SDL_GetMouseNameForID(which);
	std::string device_name;
	if (sdl_name && sdl_name[0]) {
		device_name = sdl_name;
	} else {
		device_name = "Mouse " + std::to_string(idx + 1);
	}
	setup_mouse_device(&di_mouse[idx], device_name.c_str());
	mouse_unique_names[idx] = "MOUSE" + std::to_string(idx);

	write_log(_T("Multi-mouse: added \"%s\" (SDL ID %u) as mouse %d\n"),
		di_mouse[idx].name.c_str(), static_cast<unsigned>(which), idx);
}

void handle_sdl_mouse_removed(SDL_MouseID which)
{
	// See handle_sdl_mouse_added(): single-mouse mode does not track
	// per-device SDL_MouseIDs, so unplug events are no-ops.
	if (!currprefs.input_multi_mouse)
		return;
	if (which == 0 || which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID)
		return;

	for (int i = 0; i < num_mouse; i++) {
		if (mouse_id_map[i] == which) {
			write_log(_T("Multi-mouse: removed \"%s\" (SDL ID %u, mouse %d)\n"),
				di_mouse[i].name.c_str(), static_cast<unsigned>(which), i);
			for (int b = 0; b < di_mouse[i].buttons; b++)
				setmousebuttonstate(i, b, 0);
			mouse_id_map[i] = 0;
			cleardid(&di_mouse[i]);
			mouse_unique_names[i].clear();
			break;
		}
	}
	while (num_mouse > 1 && mouse_id_map[num_mouse - 1] == 0)
		num_mouse--;
}
#endif

static void setid(struct uae_input_device* uid, const int i, const int slot, const int sub, const int port, int evt, const bool gp)
{
	if (gp)
		inputdevice_sparecopy(&uid[i], slot, 0);
	uid[i].eventid[slot][sub] = evt;
	uid[i].port[slot][sub] = port + 1;
}

static void setid(struct uae_input_device* uid, const int i, const int slot, const int sub, const int port, const int evt, const int af, const bool gp)
{
	setid(uid, i, slot, sub, port, evt, gp);
	uid[i].flags[slot][sub] &= ~ID_FLAG_AUTOFIRE_MASK;
	if (af >= JPORT_AF_NORMAL)
		uid[i].flags[slot][sub] |= ID_FLAG_AUTOFIRE;
	if (af == JPORT_AF_TOGGLE)
		uid[i].flags[slot][sub] |= ID_FLAG_TOGGLE;
	if (af == JPORT_AF_ALWAYS)
		uid[i].flags[slot][sub] |= ID_FLAG_INVERTTOGGLE;
	if (af == JPORT_AF_TOGGLENOAF)
		uid[i].flags[slot][sub] |= ID_FLAG_INVERT;
}

// Applies the device's Custom Controls and RetroArch shortcuts on top of the
// default mapping its port mode gave it.
static void set_custom_controls(struct uae_input_device* uid, const int i, const int port, const int af, const bool gp, const controller_mapping& mapping)
{
	const std::array<int, SDL_GAMEPAD_BUTTON_COUNT>* const button_map[] = {
		&mapping.amiberry_custom_none, &mapping.amiberry_custom_hotkey };
	const std::array<int, SDL_GAMEPAD_AXIS_COUNT>* const axis_map[] = {
		&mapping.amiberry_custom_axis_none, &mapping.amiberry_custom_axis_hotkey };

	for (int n = 0; n < 2; ++n)
	{
		const int function_offset = n * REMAP_BUTTONS;
		for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; button++)
		{
			// -1 is "none": the control does nothing (no event, 0),
			// rather than the default it would otherwise get.
			const int event = (*button_map[n])[button];
			if (event)
				setid(uid, i, ID_BUTTON_OFFSET + button + function_offset, 0, port, std::max(event, 0), af, gp);
		}

		// Skip the first 2 axes (Horizontal / Vertical on Left stick):
		// the port mode maps those.
		for (int axis = 2; axis < SDL_GAMEPAD_AXIS_COUNT; axis++)
		{
			const int event = (*axis_map[n])[axis];
			if (event)
				setid(uid, i, ID_AXIS_OFFSET + axis + function_offset, 0, port, std::max(event, 0), af, gp);
		}
	}

	// We put any RetroArch special mappings above the controller's max value (Max Buttons + Max Axes)
	// to avoid clashing with any custom mappings above, as well as the axis-as-button mappings.
	// Note that newer versions of SDL3 might have a higher value in SDL_GAMEPAD_BUTTON_COUNT / SDL_GAMEPAD_AXIS_COUNT
	// This is already the case between 2.0.10 and 2.0.18 for example
	const int retroarch_offset = SDL_GAMEPAD_BUTTON_COUNT + SDL_GAMEPAD_AXIS_COUNT * 2;
	if (currprefs.use_retroarch_menu)
		setid(uid, i, ID_BUTTON_OFFSET + retroarch_offset + 1, 0, port, INPUTEVENT_SPC_ENTERGUI, gp);

	if (currprefs.use_retroarch_quit)
		setid(uid, i, ID_BUTTON_OFFSET + retroarch_offset + 2, 0, port, INPUTEVENT_SPC_QUIT, gp);

	if (currprefs.use_retroarch_reset)
		setid(uid, i, ID_BUTTON_OFFSET + retroarch_offset + 3, 0, port, INPUTEVENT_SPC_SOFTRESET, gp);

	if (currprefs.use_retroarch_vkbd)
		setid(uid, i, ID_BUTTON_OFFSET + retroarch_offset + 4, 0, port, INPUTEVENT_SPC_OSK, gp);
}

int input_get_default_mouse(struct uae_input_device* uid, const int i, const int port, const int af, const bool gp, bool wheel, bool joymouseswap)
{
	struct didata* did;
	
	if (!joymouseswap) {
		if (i >= num_mouse)
			return 0;
		did = &di_mouse[i];
	}
	else {
		if (i >= num_joystick)
			return 0;
		did = &di_joystick[i];
	}
	setid(uid, i, ID_AXIS_OFFSET + 0, 0, port, port ? INPUTEVENT_MOUSE2_HORIZ : INPUTEVENT_MOUSE1_HORIZ, gp);
	setid(uid, i, ID_AXIS_OFFSET + 1, 0, port, port ? INPUTEVENT_MOUSE2_VERT : INPUTEVENT_MOUSE1_VERT, gp);
	if (wheel)
		setid(uid, i, ID_AXIS_OFFSET + 2, 0, port, port ? 0 : INPUTEVENT_MOUSE1_WHEEL, gp);
	setid(uid, i, ID_BUTTON_OFFSET + 0, 0, port, port ? INPUTEVENT_JOY2_FIRE_BUTTON : INPUTEVENT_JOY1_FIRE_BUTTON, af, gp);
	setid(uid, i, ID_BUTTON_OFFSET + 1, 0, port, port ? INPUTEVENT_JOY2_2ND_BUTTON : INPUTEVENT_JOY1_2ND_BUTTON, gp);
	setid(uid, i, ID_BUTTON_OFFSET + 2, 0, port, port ? INPUTEVENT_JOY2_3RD_BUTTON : INPUTEVENT_JOY1_3RD_BUTTON, gp);
	if (wheel && port == 0) { /* map back and forward to ALT+LCUR and ALT+RCUR */
		if (isrealbutton(did, 3)) {
			setid(uid, i, ID_BUTTON_OFFSET + 3, 0, port, INPUTEVENT_KEY_ALT_LEFT, gp);
			setid(uid, i, ID_BUTTON_OFFSET + 3, 1, port, INPUTEVENT_KEY_CURSOR_LEFT, gp);
			if (isrealbutton(did, 4)) {
				setid(uid, i, ID_BUTTON_OFFSET + 4, 0, port, INPUTEVENT_KEY_ALT_LEFT, gp);
				setid(uid, i, ID_BUTTON_OFFSET + 4, 1, port, INPUTEVENT_KEY_CURSOR_RIGHT, gp);
			}
		}
	}
	if (i == 0)
		return 1;
	return 0;
}

int input_get_default_lightpen(struct uae_input_device* uid, int i, int port, int af, bool gp, bool joymouseswap, int submode)
{
	struct didata* did;

	if (!joymouseswap) {
		if (i >= num_mouse)
			return 0;
		did = &di_mouse[i];
	}
	else {
		if (i >= num_joystick)
			return 0;
		did = &di_joystick[i];
	}
	setid(uid, i, ID_AXIS_OFFSET + 0, 0, port, INPUTEVENT_LIGHTPEN_HORIZ, gp);
	setid(uid, i, ID_AXIS_OFFSET + 1, 0, port, INPUTEVENT_LIGHTPEN_VERT, gp);
	int button = port ? INPUTEVENT_JOY2_3RD_BUTTON : INPUTEVENT_JOY1_3RD_BUTTON;
	switch (submode)
	{
	case 1:
		button = port ? INPUTEVENT_JOY2_LEFT : INPUTEVENT_JOY1_LEFT;
		break;
	}
	setid(uid, i, ID_BUTTON_OFFSET + 0, 0, port, button, gp);
	if (joymouseswap)
		set_custom_controls(uid, i, port, af, gp, did->mapping);
	if (i == 0)
		return 1;
	return 0;
}

static int get_kb_num()
{
	return num_keyboard;
}

int get_retroarch_kb_num()
{
	return num_retroarch_kbdjoy;
}

static const TCHAR* get_kb_friendlyname(int kb)
{
	return "Default Keyboard";
}

static const TCHAR* get_kb_uniquename(int kb)
{
	return "KEYBOARD0";
}

static int get_kb_widget_num(int kb)
{
	return 255;
}

static int get_kb_widget_first(int kb, int type)
{
	return 0;
}

static int get_kb_widget_type(int kb, int num, TCHAR* name, uae_u32* code)
{
	if (code)
		*code = num;
	return IDEV_WIDGET_KEY;
}

static int init_kb()
{
	osdep_init_keyboard(&keyboard_german, &retroarch_inited, &num_retroarch_kbdjoy);
	return 1;
}

static void close_kb()
{
}

void release_keys()
{
	// Special handling in case Alt-Tab was still stuck in pressed state
	if (currprefs.alt_tab_release && key_altpressed())
	{
		my_kbd_handler(0, SDL_SCANCODE_LALT, 0, true);
		my_kbd_handler(0, SDL_SCANCODE_TAB, 0, true);
	}

	// Always force-release modifier keys, even if SDL doesn't report them as pressed.
	// When the window loses focus (e.g. Windows/GUI key opens the desktop menu),
	// SDL internally clears its keyboard state, so SDL_GetKeyboardState() won't
	// show these keys as pressed. But the emulator's internal qualifier state
	// still has them set from the original KEYDOWN, causing stuck modifiers.
	static const SDL_Scancode modifier_keys[] = {
		SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL,
		SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT,
		SDL_SCANCODE_LALT, SDL_SCANCODE_RALT,
		SDL_SCANCODE_LGUI, SDL_SCANCODE_RGUI
	};
	for (const auto mod_scancode : modifier_keys) {
		my_kbd_handler(0, mod_scancode, 0, true);
	}

	const bool* state = SDL_GetKeyboardState(nullptr);
	SDL_Event event;

	for (int i = 0; i < SDL_SCANCODE_COUNT; ++i) {
		if (state[i]) {
			event.type = SDL_EVENT_KEY_UP;
			event.key.scancode = static_cast<SDL_Scancode>(i);
			event.key.key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(i), SDL_KMOD_NONE, false);
			event.key.mod = SDL_KMOD_NONE;
			event.key.down = false;
			SDL_PushEvent(&event);

			my_kbd_handler(0, i, 0, true);
		}
	}
}

static int acquire_kb(const int num, int flags)
{
	struct didata* did = &di_keyboard[num];
	did->acquired = 1;
	return did->acquired > 0 ? 1 : 0;
}

static void unacquire_kb(const int num)
{
	struct didata* did = &di_keyboard[num];
	did->acquired = 0;
}

static void read_kb()
{
}

void wait_keyrelease()
{
	release_keys();
}

static int get_kb_flags(int num)
{
	return 0;
}

struct inputdevice_functions inputdevicefunc_keyboard = {
	init_kb, close_kb, acquire_kb, unacquire_kb, read_kb,
	get_kb_num, get_kb_friendlyname, get_kb_uniquename,
	get_kb_widget_num, get_kb_widget_type,
	get_kb_widget_first,
	get_kb_flags
};

int input_get_default_keyboard(int num)
{
	if (num == 0)
		return 1;

	return 0;
}

static int get_joystick_num()
{
	return num_joystick;
}

// Helper functions
void open_as_game_controller(struct didata* did, const int i)
{
	char guid_str[33];
	did->controller = SDL_OpenGamepad(i);
	if (did->controller == nullptr)
	{
		write_log("Warning: Unable to open game controller! SDL Error: %s\n", SDL_GetError());
		return;
	}
	did->is_controller = true;
	did->joystick = SDL_GetGamepadJoystick(did->controller);
	did->joystick_id = SDL_GetJoystickID(did->joystick);
	SDL_GUIDToString(SDL_GetJoystickGUID(did->joystick), guid_str, 33);
	did->guid = std::string(guid_str);
	if (const char* serial = SDL_GetJoystickSerial(did->joystick))
		did->serial = serial;
	if (const char* path = SDL_GetJoystickPath(did->joystick))
		did->path = path;

	if (SDL_GetGamepadNameForID(i) != nullptr)
		did->controller_name.assign(SDL_GetGamepadNameForID(i));
	write_log("Controller #%i: %s\n      GUID: %s\n", did->joystick_id, SDL_GetGamepadName(did->controller), guid_str);

	// Try to get the Joystick Name as well, we will need it in case of RetroArch mapping files
	if (SDL_GetJoystickNameForID(i) != nullptr)
		did->joystick_name.assign(SDL_GetJoystickNameForID(i));
	else
		did->joystick_name = "";

	if (!did->controller_name.empty())
		did->name = did->controller_name;
	else
		did->name = did->joystick_name;
}

void open_as_joystick(struct didata* did, const int i)
{
	char guid_str[33];
	did->joystick = SDL_OpenJoystick(i);
	if (did->joystick == nullptr)
	{
		write_log("Warning: Unable to open Joystick! SDL Error: %s\n", SDL_GetError());
		return;
	}
	did->is_controller = false;
	did->joystick_id = SDL_GetJoystickID(did->joystick);
	SDL_GUIDToString(SDL_GetJoystickGUID(did->joystick), guid_str, 33);
	did->guid = std::string(guid_str);
	if (const char* serial = SDL_GetJoystickSerial(did->joystick))
		did->serial = serial;
	if (const char* path = SDL_GetJoystickPath(did->joystick))
		did->path = path;

	if (SDL_GetJoystickNameForID(i) != nullptr)
		did->joystick_name.assign(SDL_GetJoystickNameForID(i));
	else
		did->joystick_name = "";

	did->name = did->joystick_name;
	write_log("Joystick #%i: %s\n      GUID: %s\n      Axes: %d\n      Buttons: %d\n      Balls: %d\n",
		did->joystick_id, SDL_GetJoystickName(did->joystick), guid_str, SDL_GetNumJoystickAxes(did->joystick),
		SDL_GetNumJoystickButtons(did->joystick), SDL_GetNumJoystickBalls(did->joystick));
}

void setup_controller_mappings(const struct didata* did, const int i)
{
	auto* const mapping = SDL_GetGamepadMapping(did->controller);
	write_log("Controller %i is mapped as \"%s\".\n", i, mapping);
	SDL_free(mapping);
}

void fix_didata(struct didata* did)
{
	did->axles = static_cast<uae_s16>(SDL_GetNumJoystickAxes(did->joystick));
	if (did->axles > MAX_MAPPINGS) {
		write_log("Warning: Joystick '%s' reports %d axes, clamping to %d\n",
			did->name.c_str(), did->axles, MAX_MAPPINGS);
		did->axles = MAX_MAPPINGS;
	}
	int hats = SDL_GetNumJoystickHats(did->joystick);
	if (hats > 0) hats = hats * 4;
	did->buttons_real = did->buttons = static_cast<uae_s16>(SDL_GetNumJoystickButtons(did->joystick) + hats);
	if (did->buttons > MAX_MAPPINGS) {
		write_log("Warning: Joystick '%s' reports %d buttons (incl. %d hat switches), clamping to %d\n",
			did->name.c_str(), did->buttons, hats / 4, MAX_MAPPINGS);
		did->buttons_real = did->buttons = MAX_MAPPINGS;
	}
	if (did->is_controller)
	{
		for (uae_s16 b = 0; b < did->buttons; b++)
		{
			did->buttonsort[b] = b;
			did->buttonmappings[b] = b;
			const auto button_name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b));
			if (button_name != nullptr)
				did->buttonname[b] = button_name;
		}
		for (uae_s16 a = 0; a < did->axles; a++)
		{
			did->axissort[a] = a;
			did->axismappings[a] = a;
			const auto axis_name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(a));
			if (axis_name != nullptr)
				did->axisname[a] = axis_name;
			else
				did->axisname[a] = std::string("Axis ").append(std::to_string(a));
			if (a == SDL_GAMEPAD_AXIS_LEFTX || a == SDL_GAMEPAD_AXIS_RIGHTX)
				did->axistype[a] = AXISTYPE_POV_X;
			else if (a == SDL_GAMEPAD_AXIS_LEFTY || a == SDL_GAMEPAD_AXIS_RIGHTY)
				did->axistype[a] = AXISTYPE_POV_Y;
			else did->axistype[a] = AXISTYPE_NORMAL;
			if (a >= 2)
				did->analogstick = true;
		}
	}
	else
	{
		for (uae_s16 b = 0; b < did->buttons; b++)
		{
			did->buttonsort[b] = b;
			did->buttonmappings[b] = b;
			did->buttonname[b] = std::string("Button ").append(std::to_string(b));
		}
		for (uae_s16 a = 0; a < did->axles; a++)
		{
			did->axissort[a] = a;
			did->axismappings[a] = a;
			did->axisname[a] = std::string("Axis ").append(std::to_string(a));
			if (a == SDL_GAMEPAD_AXIS_LEFTX || a == SDL_GAMEPAD_AXIS_RIGHTX)
				did->axistype[a] = AXISTYPE_POV_X;
			else if (a == SDL_GAMEPAD_AXIS_LEFTY || a == SDL_GAMEPAD_AXIS_RIGHTY)
				did->axistype[a] = AXISTYPE_POV_Y;
			else did->axistype[a] = AXISTYPE_NORMAL;
			if (a >= 2)
				did->analogstick = true;
		}
	}

	fixbuttons(did);
	fixthings(did);
}

void sync_controller_shortcuts(didata* did)
{
	if (did->mapping.is_retroarch)
		return;
	const auto button_index = [did](int logical) {
		if (logical == SDL_GAMEPAD_BUTTON_INVALID || did->is_controller)
			return logical;
		return did->mapping.button_unmasked[logical];
	};
	did->mapping.menu_button = button_index(enter_gui_button);
	did->mapping.vkbd_button = button_index(vkbd_button);
}

void setup_mapping(didata* did, const std::string& controllers, const int id)
{
	std::string retroarch_config_file;
	if (!did->joystick_name.empty())
	{
		const auto sanitized_name = sanitize_retroarch_name(did->joystick_name);
		retroarch_config_file = controllers + sanitized_name + ".cfg";
		write_log("Joystick name: '%s', sanitized to: '%s'\n", did->joystick_name.c_str(), sanitized_name.c_str());
		write_log("Checking for Retroarch cfg file: '%s'\n", retroarch_config_file.c_str());
	}

	const std::string retroarch_file = get_retroarch_file();
	const bool retroarch_config_exists = !retroarch_config_file.empty() && my_existsfile2(retroarch_config_file.c_str());
	const bool retroarch_file_exists = my_existsfile2(retroarch_file.c_str());

	if (retroarch_config_exists || retroarch_file_exists)
	{
		fill_blank_controller(did->mapping);

		if (retroarch_config_exists)
		{
			write_log("Retroarch controller cfg file found, using that for mapping\n");
			map_from_retroarch(did->mapping, retroarch_config_file, -1);
		}
		else
		{
			write_log("No Retroarch controller cfg file found, checking for mapping in retroarch.cfg\n");
			int found_player = -1;
			for (auto p = 1; p < 5; p++)
			{
				const int pindex = find_retroarch("input_player" + std::to_string(p) + "_joypad_index", retroarch_file);
				if (pindex == id)
				{
					found_player = p;
					break;
				}
			}
			if (found_player != -1)
			{
				write_log("Controller index found in retroarch cfg, using that for mapping\n");
				map_from_retroarch(did->mapping, retroarch_file, found_player);
			}
		}
	}
	else
	{
		const std::string controller_name = did->name;
		const std::string controller_path = get_controllers_path();
		const std::string controller_file = controller_path + controller_name + ".controller";
		if (my_existsfile2(controller_file.c_str()))
		{
			write_log("Controller cfg file found, using that for mapping\n");
			// Seed with current defaults so older SDL2-era files that don't have
			// the newer SDL3 button slots keep sane identity mappings.
			fill_default_controller(did->mapping);
			read_controller_mapping_from_file(did->mapping, controller_file);
		}
		else
		{
			// No retroarch file, no controller file, use the default mapping
			write_log("No Retroarch controller cfg file found, using the default mapping\n");
			fill_default_controller(did->mapping);
		}
	}

	// Pristine copy for resolving configured buttons after the hotkey mask
	// below invalidates shared entries.
	did->mapping.button_unmasked = did->mapping.button;
	sync_controller_shortcuts(did);

	if (did->mapping.hotkey_button != SDL_GAMEPAD_BUTTON_INVALID)
	{
		for (auto& k : did->mapping.button)
		{
			if (k == did->mapping.hotkey_button)
				k = SDL_GAMEPAD_BUTTON_INVALID;
		}
	}
}

#include "input_platform_internal.h"

static int init_joystick()
{
	if (joystick_inited)
		return 1;
	joystick_inited = 1;
	
	input_platform_init_joystick(&num_joystick, di_joystick);
	return 1;
}

int amiberry_get_joystick_index(const TCHAR* configname)
{
	if (!configname || _tcsncmp(configname, _T("JOY"), 3) != 0)
		return -1;

	const TCHAR* digits = configname + 3;
	if (!digits[0])
		return -1;

	TCHAR* endptr;
	const long index = _tcstol(digits, &endptr, 10);
	if (endptr == digits || endptr[0] || index < 0 || index >= MAX_INPUT_DEVICES)
		return -1;
	return static_cast<int>(index);
}

// A custom control's event as the configuration names it: "none" is no
// event (-1, which keeps the control from its default), anything else
// unknown or empty the default (0).
int custom_event_of(const TCHAR* value)
{
	const int event_index = find_inputevent(value);
	if (event_index > -1)
		return remap_event_list[event_index];
	return !_tcsicmp(value, _T("none")) ? -1 : 0;
}

// How the configuration names a custom control's event (see
// custom_event_of): "none" for -1, empty for the default.
const TCHAR* custom_event_name(const int event)
{
	if (event < 0)
		return _T("none");
	if (event > 0) {
		for (int i = 0; i < remap_event_list_size; ++i) {
			if (remap_event_list[i] == event)
				return inputdevice_get_eventinfo(event)->name;
		}
	}
	return _T("");
}

// Whether [option] is one of port [port]'s custom-control lines, spelled
// as the configuration writes it.
static bool is_custom_control_option(const std::string& option, const int port)
{
	const std::string prefix = "joyport" + std::to_string(port) + "_amiberry_custom_";
	if (option.rfind(prefix, 0) != 0)
		return false;
	const std::string rest = option.substr(prefix.length());
	for (const auto& mode : {"none_", "hotkey_"}) {
		const size_t at = rest.find(mode);
		if (at == 0)
			return rest.length() > strlen(mode);
	}
	const std::string axis_prefix = "axis_";
	if (rest.rfind(axis_prefix, 0) != 0)
		return false;
	const std::string axis_rest = rest.substr(axis_prefix.length());
	for (const auto& mode : {"none_", "hotkey_"}) {
		const size_t at = axis_rest.find(mode);
		if (at == 0)
			return axis_rest.length() > strlen(mode);
	}
	return false;
}

// The configuration name of the joystick a port names while the file
// parses: its joyportname line's (configname), else the one its joyport
// line's short id spells ("joy1" is JOY1), which a file without a
// joyportname line (the Android launcher's) and the WHDLoad booter only
// have; empty for a port with no joystick named. A short id past the last
// joystick names the first one, as inputdevice_joyport_config() assigns it
// (the booter's "joy1" on a host with one controller).
static std::string port_joystick_configname(const jport& jp)
{
	if (amiberry_get_joystick_index(jp.idc.configname) != -1)
		return jp.idc.configname;
	if (_tcsnicmp(jp.idc.shortid, _T("joy"), 3) == 0) {
		std::string configname = "JOY";
		configname += jp.idc.shortid + 3;
		const int index = amiberry_get_joystick_index(configname.c_str());
		if (index != -1)
			return num_joystick > 0 && index >= num_joystick ? "JOY0" : configname;
	}
	return {};
}

bool load_custom_options(uae_prefs* p, const std::string& option, const TCHAR* value)
{
	// Only do this loop if the option starts with "joyport"
	if (option.rfind("joyport", 0) == 0)
	{
		std::string buffer;

		for (int i = 0; i < MAX_JPORTS; ++i)
		{
			const jport *jp = &p->jports[i];

			const std::string configname = port_joystick_configname(*jp);
			if (configname.empty()) {
				// The port names no joystick: a custom-control line for it
				// waits for the device the file does not name (the
				// on-screen joystick, assigned later by
				// on_screen_joystick_set_enabled), and is applied by
				// amiberry_apply_pending_custom_options.
				if (is_custom_control_option(option, i)) {
					pending_config_custom_options[i].emplace_back(option, value);
					return true;
				}
				continue;
			}

			controller_mapping mapping{};
			amiberry_get_port_joystick_custom_mapping(
				i, jp->idc.name, configname.c_str(), mapping);

			for (int m = 0; m < 2; ++m)
			{
				std::string mode = m == 0 ? "none" : "hotkey";
				for (int n = 0; n < SDL_GAMEPAD_BUTTON_COUNT; ++n)
				{
					buffer = "joyport" + std::to_string(i) + "_amiberry_custom_" + mode + "_" + SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(n));
					if (buffer == option)
					{
						const int b = custom_event_of(value);
						if (m == 0)
							mapping.amiberry_custom_none[n] = b;
						else
							mapping.amiberry_custom_hotkey[n] = b;
						amiberry_set_port_joystick_custom_mapping(
							i, jp->idc.name, configname.c_str(), mapping);
						return true;
					}
				}

				for (int n = 0; n < SDL_GAMEPAD_AXIS_COUNT; ++n)
				{
					buffer = "joyport" + std::to_string(i) + "_amiberry_custom_axis_" + mode + "_" + SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(n));
					if (buffer == option)
					{
						const int b = custom_event_of(value);
						if (m == 0)
							mapping.amiberry_custom_axis_none[n] = b;
						else
							mapping.amiberry_custom_axis_hotkey[n] = b;
						amiberry_set_port_joystick_custom_mapping(
							i, jp->idc.name, configname.c_str(), mapping);
						return true;
					}
				}
			}
		}
	}

	return false;
}

// Applies the custom-control lines a configuration carried for [portnum]
// while the port had no joystick, now that its device is there (the
// on-screen joystick's assignment): replayed through the file's own codec,
// against the port's device as the configuration would have named it.
void amiberry_apply_pending_custom_options(const int portnum)
{
	if (portnum < 0 || portnum >= MAX_JPORTS)
		return;
	auto& pending = pending_config_custom_options[portnum];
	if (pending.empty())
		return;
	jport& jp = changed_prefs.jports[portnum];
	const int joy = jp.id - JSEM_JOYS;
	if (joy >= 0 && joy < num_joystick && !jp.idc.configname[0]) {
		// The port's device was assigned by index; the codec reads the
		// device by its configuration name (JOY<n>, as the joyport line
		// would name it).
		_tcsncpy(jp.idc.name, di_joystick[joy].name.c_str(), MAX_JPORT_NAME - 1);
		_sntprintf(jp.idc.configname, MAX_JPORT_CONFIG, _T("JOY%d"), joy);
		jp.idc.name[MAX_JPORT_NAME - 1] = 0;
	}
	for (const auto& [option, value] : pending) {
		const TCHAR* text = value.c_str();
		load_custom_options(&changed_prefs, option, text);
	}
	pending.clear();
}

static void close_joystick()
{
	if (!joystick_inited)
		return;
	joystick_inited = 0;
	for (auto i = 0; i < MAX_INPUT_DEVICES; i++)
		di_dev_free(&di_joystick[i]);
	num_joystick = 0;
	osj_device_index = -1;
}

void import_joysticks()
{
	close_joystick();
	init_joystick();
}

static int acquire_joystick(const int num, int flags)
{
	if (num < 0)
		return 1;

	struct didata* did = &di_joystick[num];
	did->acquired = 1;
	
	return did->acquired > 0 ? 1 : 0;
}

static void unacquire_joystick(const int num)
{
	if (num < 0) {
		return;
	}

	struct didata* did = &di_joystick[num];
	did->acquired = 0;
	did->hotkey_held = false;
	did->hat_values.fill(0);
}

static const TCHAR* get_joystick_friendlyname(const int joy)
{
	if (!di_joystick[joy].name.empty())
		return di_joystick[joy].name.c_str();
	return "";
}

static const TCHAR* get_joystick_uniquename(const int joy)
{
	TCHAR tmp[MAX_DPATH];
	_sntprintf(tmp, MAX_DPATH, _T("JOY%d"), joy);
	return my_strdup(tmp);
}

static int get_joystick_widget_num(const int joy)
{
	return di_joystick[joy].axles + di_joystick[joy].buttons;
}

static int get_joystick_widget_type(const int joy, const int num, TCHAR* name, uae_u32* code)
{
	//struct didata* did = &di_joystick[joy];
	if (num >= MAX_JOY_AXES && num < MAX_JOY_AXES + MAX_JOY_BUTTONS)
	{
		if (name)
		{
			switch (num)
			{
			case FIRST_JOY_BUTTON:
				_sntprintf(name, sizeof name, "Button X/CD32 red");
				break;
			case FIRST_JOY_BUTTON + 1:
				_sntprintf(name, sizeof name, "Button B/CD32 blue");
				break;
			case FIRST_JOY_BUTTON + 2:
				_sntprintf(name, sizeof name, "Button A/CD32 green");
				break;
			case FIRST_JOY_BUTTON + 3:
				_sntprintf(name, sizeof name, "Button Y/CD32 yellow");
				break;
			case FIRST_JOY_BUTTON + 4:
				_sntprintf(name, sizeof name, "CD32 start");
				break;
			case FIRST_JOY_BUTTON + 5:
				_sntprintf(name, sizeof name, "CD32 ffw");
				break;
			case FIRST_JOY_BUTTON + 6:
				_sntprintf(name, sizeof name, "CD32 rwd");
				break;
			default:
				break;
			}
		}
		return IDEV_WIDGET_BUTTON;
	}
	if (num < MAX_JOY_AXES)
	{
		if (name)
		{
			if (num == 0)
				_sntprintf(name, sizeof name, "X Axis");
			else if (num == 1)
				_sntprintf(name, sizeof name, "Y Axis");
			else
				_sntprintf(name, sizeof name, "Axis %d", num + 1);
		}
		return IDEV_WIDGET_AXIS;
	}

	return IDEV_WIDGET_NONE;
}

static int get_joystick_widget_first(const int joy, const int type)
{
	switch (type)
	{
	case IDEV_WIDGET_BUTTON:
		return di_joystick[joy].axles;
	case IDEV_WIDGET_AXIS:
		return 0;
	case IDEV_WIDGET_BUTTONAXIS:
		return di_joystick[joy].axles + di_joystick[joy].buttons;
	default:
		return -1;
	}
}

static int get_joystick_flags(int num)
{
	return 0;
}

int get_onscreen_joystick_device_index()
{
	return osj_device_index;
}

void ensure_onscreen_joystick_registered()
{
	// If the on-screen joystick is already registered, nothing to do.
	if (osj_device_index >= 0)
		return;
	if (num_joystick >= MAX_INPUT_DEVICES)
		return;

	osj_device_index = num_joystick;
	struct didata* did = &di_joystick[osj_device_index];
	cleardid(did);
	did->name = "On-Screen Joystick";
	did->joystick_name = "On-Screen Joystick";
	did->is_controller = false;
	did->controller = nullptr;
	did->joystick = nullptr;
	did->joystick_id = -1;
	did->axles = 2;
	did->buttons = 2;
	did->buttons_real = 2;
	did->axismappings[0] = 0;
	did->axisname[0] = "X Axis";
	did->axissort[0] = 0;
	did->axistype[0] = AXISTYPE_NORMAL;
	did->axismappings[1] = 1;
	did->axisname[1] = "Y Axis";
	did->axissort[1] = 1;
	did->axistype[1] = AXISTYPE_NORMAL;
	did->buttonmappings[0] = 0;
	did->buttonname[0] = "Fire";
	did->buttonsort[0] = 0;
	did->buttonmappings[1] = 1;
	did->buttonname[1] = "2nd Fire";
	did->buttonsort[1] = 1;
	fixthings(did);
	num_joystick++;
	write_log("On-Screen Joystick registered as JOY%d\n", osj_device_index);
}

#ifdef LIBRETRO
// The libretro frontend polls the left stick every frame and drives the
// port 0 mouse itself (route_libretro_stick_mouse), so its left stick keeps
// the joystick-direction mapping that also steers the on-screen keyboard.
static int assigned_joyport(const int device_index)
{
	for (int port = 0; port < MAX_JPORTS; port++) {
		if (jsem_isjoy(port, &currprefs) == device_index)
			return port;
	}
	return -1;
}

// Mouse device the left stick of joystick device_index drives while its
// joyport's analog mouse map is on, or -1 when the map is off for that port.
int joystick_mousemap_mouse_device(const int device_index)
{
	const int port = assigned_joyport(device_index);
	if (port < 0 || currprefs.jports[port].mousemap <= 0)
		return -1;
	const int mouse = jsem_ismouse(0, &currprefs);
	return mouse >= 0 ? mouse : 0;
}
#endif

static bool invert_axis(int axis, const didata* did)
{
	switch (axis)
	{
	case SDL_GAMEPAD_AXIS_LEFTX:
		return did->mapping.lstick_axis_x_invert != 0;
	case SDL_GAMEPAD_AXIS_LEFTY:
		return did->mapping.lstick_axis_y_invert != 0;
	case SDL_GAMEPAD_AXIS_RIGHTX:
		return did->mapping.rstick_axis_x_invert != 0;
	case SDL_GAMEPAD_AXIS_RIGHTY:
		return did->mapping.rstick_axis_y_invert != 0;
	default:
		return false;
	}
}

bool controller_axis_has_gameplay_input(const int id, const int axis, const int value)
{
	return inputdevice_is_joystick_axis_active(id, axis, value, analog_upper_bound);
}

void set_axis_state(const int id, const int axis, int value, const bool invert)
{
	if (invert)
	{
		value = value * -1;
	}
	if (axisold[id][axis] != value)
	{
		setjoystickstate(id, axis, value, analog_upper_bound);
		axisold[id][axis] = value;
	}
}

void read_controller_button(const int id, const int button, const int state)
{
	const didata* did = &di_joystick[id];
	const inputdevice_osk_passthrough passthrough;

	if (isfocus() || currprefs.inactive_input & 4)
	{
		// Use per-device hotkey state maintained in event order by handle_controller_button_event()
		const auto held_offset = did->hotkey_held ? REMAP_BUTTONS : 0;

		int retroarch_offset = SDL_GAMEPAD_BUTTON_COUNT + SDL_GAMEPAD_AXIS_COUNT * 2;

		// detect RetroArch events — only check the specific button that changed
		if (button == did->mapping.menu_button)
			setjoybuttonstate(id, retroarch_offset + 1, state);
		else if (button == did->mapping.quit_button)
			setjoybuttonstate(id, retroarch_offset + 2, state);
		else if (button == did->mapping.reset_button)
			setjoybuttonstate(id, retroarch_offset + 3, state);

		if (held_offset) {
			auto& mask = di_joystick[id].remapped_press_mask;
			mask = state ? mask | (1u << button) : mask & ~(1u << button);
		}
		setjoybuttonstate(id, button + held_offset, state);
	}
}

void read_controller_axis(const int id, const int axis, const int value)
{
	const didata* did = &di_joystick[id];
	const inputdevice_osk_passthrough passthrough;

	if (isfocus() || currprefs.inactive_input & 4)
		set_axis_state(id, axis, value, invert_axis(axis, did));
}

void read_joystick_button_single(const int id, const int button, const int state)
{
	const didata* did = &di_joystick[id];
	const inputdevice_osk_passthrough passthrough(did->is_controller);

	if (isfocus() || currprefs.inactive_input & 4)
	{
		// Use per-device hotkey state maintained in event order by handle_joy_button_event()
		const auto held_offset = did->hotkey_held ? REMAP_BUTTONS : 0;

		int retroarch_offset = SDL_GAMEPAD_BUTTON_COUNT + SDL_GAMEPAD_AXIS_COUNT * 2;

		if (did->mapping.hotkey_button == SDL_GAMEPAD_BUTTON_INVALID || did->hotkey_held)
		{
			// detect RetroArch events, with or without Hotkey
			// Only check the specific RetroArch button that matches the event
			if (button == did->mapping.menu_button)
				setjoybuttonstate(id, retroarch_offset + 1, state);
			else if (button == did->mapping.quit_button)
				setjoybuttonstate(id, retroarch_offset + 2, state);
			else if (button == did->mapping.reset_button)
				setjoybuttonstate(id, retroarch_offset + 3, state);
		}

		// Find which logical button this physical button maps to and dispatch directly
		int num_buttons = did->buttons > 15 ? did->buttons : 15;
		if (num_buttons > SDL_GAMEPAD_BUTTON_COUNT)
			num_buttons = SDL_GAMEPAD_BUTTON_COUNT;
		for (int did_button = 0; did_button < num_buttons; did_button++)
		{
			if (did->mapping.button[did_button] == button)
			{
				if (held_offset) {
					auto& mask = di_joystick[id].remapped_press_mask;
					mask = state ? mask | (1u << did_button) : mask & ~(1u << did_button);
				}
				setjoybuttonstate(id, did_button + held_offset, state);
				break;
			}
		}
	}
}

void read_joystick_axis(const int id, const int axis, int value)
{
	const didata* did = &di_joystick[id];
	const inputdevice_osk_passthrough passthrough(did->is_controller);

	if (isfocus() || currprefs.inactive_input & 4)
	{
		// Find which logical axis this physical axis maps to and dispatch directly
		const int num_axes = did->axles < SDL_GAMEPAD_AXIS_COUNT ? did->axles : SDL_GAMEPAD_AXIS_COUNT;
		for (auto did_axis = 0; did_axis < num_axes; did_axis++)
		{
			if (did->mapping.axis[did_axis] == axis)
			{
				set_axis_state(id, did_axis, value, invert_axis(did_axis, did));
				break;
			}
		}
	}
}

void read_joystick_hat(const int id, const int hat, const int value)
{
	auto& did = di_joystick[id];
	// Every hat drives the D-pad. Combine them so centering one hat does not
	// release directions another hat still holds.
	int combined = value;
	if (hat >= 0 && hat < static_cast<int>(did.hat_values.size()))
		did.hat_values[hat] = static_cast<Uint8>(value);
	for (const Uint8 hat_value : did.hat_values)
		combined |= hat_value;

	const inputdevice_osk_passthrough passthrough(did.is_controller);
	if (isfocus() || currprefs.inactive_input & 4)
	{
		for (int button = SDL_GAMEPAD_BUTTON_DPAD_UP; button <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT; button++)
		{
			int state = 0;
			switch (button) {
			case SDL_GAMEPAD_BUTTON_DPAD_UP:
				state = combined & SDL_HAT_UP;
				break;
			case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
				state = combined & SDL_HAT_DOWN;
				break;
			case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
				state = combined & SDL_HAT_LEFT;
				break;
			case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
				state = combined & SDL_HAT_RIGHT;
				break;
			default: break;
			}
			setjoybuttonstate(id, button, state);
		}
	}
}

static void read_joystick()
{
	// Amiberry does not use this anymore.
	// All input events are handled in process_event()
}

struct inputdevice_functions inputdevicefunc_joystick = {
	init_joystick, close_joystick, acquire_joystick, unacquire_joystick,
	read_joystick, get_joystick_num, get_joystick_friendlyname, get_joystick_uniquename,
	get_joystick_widget_num, get_joystick_widget_type,
	get_joystick_widget_first,
	get_joystick_flags
};

// We use setid to set up custom events
int input_get_default_joystick(struct uae_input_device* uid, int i, int port, int af, int mode, bool gp, bool joymouseswap, bool default_osk)
{
	struct didata* did = nullptr;
	int h, v;

	if (joymouseswap) {
		if (i >= num_mouse)
			return 0;
		did = &di_mouse[i];
	}
	else {
		if (i >= num_joystick)
			return 0;
		did = &di_joystick[i];
	}
	if (mode == JSEM_MODE_MOUSE_CDTV) {
		h = INPUTEVENT_MOUSE_CDTV_HORIZ;
		v = INPUTEVENT_MOUSE_CDTV_VERT;
	} else if (port >= 2) {
		h = port == 3 ? INPUTEVENT_PAR_JOY2_HORIZ : INPUTEVENT_PAR_JOY1_HORIZ;
		v = port == 3 ? INPUTEVENT_PAR_JOY2_VERT : INPUTEVENT_PAR_JOY1_VERT;
	} else {
		// In Amiberry, we treat Mouse type option as real Mouse input events
		if (mode == JSEM_MODE_MOUSE)
		{
			h = port ? INPUTEVENT_MOUSE2_HORIZ : INPUTEVENT_MOUSE1_HORIZ;
			v = port ? INPUTEVENT_MOUSE2_VERT : INPUTEVENT_MOUSE1_VERT;
		}
		else
		{
			h = port ? INPUTEVENT_JOY2_HORIZ : INPUTEVENT_JOY1_HORIZ;
			v = port ? INPUTEVENT_JOY2_VERT : INPUTEVENT_JOY1_VERT;
		}
	}
	const bool mousemap = currprefs.jports[port].mousemap > 0;
#ifdef LIBRETRO
	setid(uid, i, ID_AXIS_OFFSET + SDL_GAMEPAD_AXIS_LEFTX, 0, port, h, gp);
	setid(uid, i, ID_AXIS_OFFSET + SDL_GAMEPAD_AXIS_LEFTY, 0, port, v, gp);
#else
	// Mouse map: SDL reports stick changes, not a held position, so the left
	// stick drives the port 0 Amiga mouse through the core analog joy-mouse
	// path. "Analog joy-mouse speed" and the joy-mouse dead zone apply, and a
	// held stick keeps the pointer moving.
	setid(uid, i, ID_AXIS_OFFSET + SDL_GAMEPAD_AXIS_LEFTX, 0, port, mousemap ? INPUTEVENT_MOUSE1_HORIZ : h, gp);
	setid(uid, i, ID_AXIS_OFFSET + SDL_GAMEPAD_AXIS_LEFTY, 0, port, mousemap ? INPUTEVENT_MOUSE1_VERT : v, gp);
#endif

	if (port >= 2) {
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_SOUTH, 0, port, port == 3 ? INPUTEVENT_PAR_JOY2_FIRE_BUTTON : INPUTEVENT_PAR_JOY1_FIRE_BUTTON, af, gp);
	}
	else {
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_SOUTH, 0, port, port ? INPUTEVENT_JOY2_FIRE_BUTTON : INPUTEVENT_JOY1_FIRE_BUTTON, af, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_EAST))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_EAST, 0, port, port ? INPUTEVENT_JOY2_2ND_BUTTON : INPUTEVENT_JOY1_2ND_BUTTON, gp);
		if (mode != JSEM_MODE_JOYSTICK) {
			//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_WEST))
				setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_WEST, 0, port, port ? INPUTEVENT_JOY2_3RD_BUTTON : INPUTEVENT_JOY1_3RD_BUTTON, gp);
		}
	}

	for (int j = 2; j < MAX_MAPPINGS - 1; j++) {
		const int type = did->axistype[j];
		if (type == AXISTYPE_POV_X) {
			setid(uid, i, ID_AXIS_OFFSET + j + 0, 0, port, h, gp);
			setid(uid, i, ID_AXIS_OFFSET + j + 1, 0, port, v, gp);
			j++;
		}
	}

	if (mode == JSEM_MODE_JOYSTICK_CD32) {
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_SOUTH, port, port ? INPUTEVENT_JOY2_CD32_RED : INPUTEVENT_JOY1_CD32_RED, af, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_EAST)) {
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_EAST, 0, port, port ? INPUTEVENT_JOY2_CD32_BLUE : INPUTEVENT_JOY1_CD32_BLUE, gp);
		//}
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_WEST))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_WEST, 0, port, port ? INPUTEVENT_JOY2_CD32_GREEN : INPUTEVENT_JOY1_CD32_GREEN, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_NORTH))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_NORTH, 0, port, port ? INPUTEVENT_JOY2_CD32_YELLOW : INPUTEVENT_JOY1_CD32_YELLOW, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0, port, port ? INPUTEVENT_JOY2_CD32_RWD : INPUTEVENT_JOY1_CD32_RWD, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0, port, port ? INPUTEVENT_JOY2_CD32_FFW : INPUTEVENT_JOY1_CD32_FFW, gp);
		//if (isrealbutton(did, SDL_GAMEPAD_BUTTON_START))
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_START, 0, port, port ? INPUTEVENT_JOY2_CD32_PLAY : INPUTEVENT_JOY1_CD32_PLAY, gp);
	}

	// Map D-Pad buttons if they exist. If Mouse Mode is set, they function as mouse movements, otherwise as digital Joystick directions
	if (mode == JSEM_MODE_MOUSE)
	{
		// Map D-Pad buttons to mouse movement
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_UP, 0, port, port ? INPUTEVENT_MOUSE2_UP : INPUTEVENT_MOUSE1_UP, gp);
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0, port, port ? INPUTEVENT_MOUSE2_DOWN : INPUTEVENT_MOUSE1_DOWN, gp);
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, port, port ? INPUTEVENT_MOUSE2_LEFT : INPUTEVENT_MOUSE1_LEFT, gp);
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0, port, port ? INPUTEVENT_MOUSE2_RIGHT : INPUTEVENT_MOUSE1_RIGHT, gp);
	}
	else
	{
		if (port >= 2)
		{
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_UP, 0, port, port == 3 ? INPUTEVENT_PAR_JOY2_UP : INPUTEVENT_PAR_JOY1_UP, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0, port, port == 3 ? INPUTEVENT_PAR_JOY2_DOWN : INPUTEVENT_PAR_JOY1_DOWN, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, port, port == 3 ? INPUTEVENT_PAR_JOY2_LEFT : INPUTEVENT_PAR_JOY1_LEFT, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0, port, port == 3 ? INPUTEVENT_PAR_JOY2_RIGHT : INPUTEVENT_PAR_JOY1_RIGHT, gp);
		}
		else
		{
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_UP, 0, port, port ? INPUTEVENT_JOY2_UP : INPUTEVENT_JOY1_UP, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0, port, port ? INPUTEVENT_JOY2_DOWN : INPUTEVENT_JOY1_DOWN, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0, port, port ? INPUTEVENT_JOY2_LEFT : INPUTEVENT_JOY1_LEFT, gp);
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0, port, port ? INPUTEVENT_JOY2_RIGHT : INPUTEVENT_JOY1_RIGHT, gp);
		}
	}

	// If mouse map is enabled (we're emulating a mouse on Port 0 from this controller's Analog stick)
	// we need to enable 2 mouse buttons for Port 0 as well. These are currently LShoulder / RShoulder respectively
	if (mousemap)
	{
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0, port, INPUTEVENT_JOY1_FIRE_BUTTON, gp);
		setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0, port, INPUTEVENT_JOY1_2ND_BUTTON, gp);
	}

	// Configure a few extra default mappings, for convenience
	const auto& custom_buttons = did->mapping.amiberry_custom_none;

	// Only applies for normal joysticks, as CD32 pads will use these buttons already
	if (mode < JSEM_MODE_JOYSTICK_CD32)
	{
		// Key P: commonly used for Pause in many games => START
		if (!custom_buttons[SDL_GAMEPAD_BUTTON_START])
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_START, 0, port, INPUTEVENT_KEY_P, gp);

		// Mouse map uses these already, so we skip them if that's enabled
		if (currprefs.jports[port].mousemap == 0)
		{
			// Space bar used on many games as a 2nd fire button => LShoulder
			if (!custom_buttons[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER])
				setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0, port, INPUTEVENT_KEY_SPACE, gp);

			// Return => RShoulder
			if (!custom_buttons[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER])
				setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0, port, INPUTEVENT_KEY_RETURN, gp);
		}

		// FS-UAE-style extra Up bind on WEST (X/Square) so modern pads get a free jump button.
		// Applies only in real joystick modes on ports 0/1; in DEFAULT mode this overrides the
		// rarely-used 3rd fire button. Respect any user-defined custom mapping on WEST.
		// Analog mode has its own default-mapping function (input_get_default_joystick_analog).
		if (currprefs.input_joystick_up_button
			&& port < 2
			&& (mode == JSEM_MODE_DEFAULT || mode == JSEM_MODE_JOYSTICK)
			&& !custom_buttons[SDL_GAMEPAD_BUTTON_WEST])
		{
			setid(uid, i, ID_BUTTON_OFFSET + SDL_GAMEPAD_BUTTON_WEST, 0, port,
				port ? INPUTEVENT_JOY2_UP : INPUTEVENT_JOY1_UP, gp);
		}
	}

	set_custom_controls(uid, i, port, af, gp, did->mapping);

	if (i >= 0 && i < num_joystick)
		return 1;
	
	return 0;
}

int input_get_default_joystick_analog(struct uae_input_device* uid, int i, int port, int af, bool gp, bool joymouseswap, bool default_osk)
{
	struct didata* did;
	
	if (joymouseswap) {
		if (i >= num_mouse)
			return 0;
		did = &di_mouse[i];
	}
	else {
		if (i >= num_joystick)
			return 0;
		did = &di_joystick[i];
	}
	setid(uid, i, ID_AXIS_OFFSET + 0, 0, port, port ? INPUTEVENT_JOY2_HORIZ_POT : INPUTEVENT_JOY1_HORIZ_POT, gp);
	setid(uid, i, ID_AXIS_OFFSET + 1, 0, port, port ? INPUTEVENT_JOY2_VERT_POT : INPUTEVENT_JOY1_VERT_POT, gp);
	setid(uid, i, ID_BUTTON_OFFSET + 0, 0, port, port ? INPUTEVENT_JOY2_LEFT : INPUTEVENT_JOY1_LEFT, af, gp);
	if (isrealbutton(did, 1))
		setid(uid, i, ID_BUTTON_OFFSET + 1, 0, port, port ? INPUTEVENT_JOY2_RIGHT : INPUTEVENT_JOY1_RIGHT, gp);
	if (isrealbutton(did, 2))
		setid(uid, i, ID_BUTTON_OFFSET + 2, 0, port, port ? INPUTEVENT_JOY2_UP : INPUTEVENT_JOY1_UP, gp);
	if (isrealbutton(did, 3))
		setid(uid, i, ID_BUTTON_OFFSET + 3, 0, port, port ? INPUTEVENT_JOY2_DOWN : INPUTEVENT_JOY1_DOWN, gp);

	for (auto j = 2; j < MAX_MAPPINGS - 1; j++) {
		const int type = did->axistype[j];
		if (type == AXISTYPE_POV_X) {
			setid(uid, i, ID_AXIS_OFFSET + j + 0, 0, port, port ? INPUTEVENT_JOY2_HORIZ_POT : INPUTEVENT_JOY1_HORIZ_POT, gp);
			setid(uid, i, ID_AXIS_OFFSET + j + 1, 0, port, port ? INPUTEVENT_JOY2_VERT_POT : INPUTEVENT_JOY1_VERT_POT, gp);
			j++;
		}
	}

	if (!joymouseswap)
		set_custom_controls(uid, i, port, af, gp, did->mapping);

	if (i == 0)
		return 1;
	return 0;
}
