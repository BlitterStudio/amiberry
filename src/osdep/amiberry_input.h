#pragma once
#include "options.h"
#include "amiberry_input_identity.h"
#include "amiberry_content_controls.h"
#include <SDL3/SDL.h>

#ifdef AMIBERRY
#define MAX_MAPPINGS 128
#else
#define MAX_MAPPINGS 256
#endif

enum
{
	AXISTYPE_NORMAL = 0,
	AXISTYPE_POV_X = 1,
	AXISTYPE_POV_Y = 2,
	AXISTYPE_SLIDER = 3,
	AXISTYPE_DIAL = 4
};

struct controller_mapping {
	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> button;
	// Pristine copy of button[], captured before the hotkey masking loop
	// invalidates entries; used to resolve configured buttons to raw indices.
	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> button_unmasked;
	std::array<int, SDL_GAMEPAD_AXIS_COUNT> axis;
	bool lstick_axis_y_invert{};
	bool lstick_axis_x_invert{};

	bool rstick_axis_y_invert{};
	bool rstick_axis_x_invert{};

	int hotkey_button{};
	int quit_button{};
	int reset_button{};
	int menu_button{};
	int load_state_button{};
	int save_state_button{};
	int vkbd_button{};

	int number_of_hats{};
	int number_of_axis{};

	bool is_retroarch{};

	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> amiberry_custom_none;
	std::array<int, SDL_GAMEPAD_BUTTON_COUNT> amiberry_custom_hotkey;
	std::array<int, SDL_GAMEPAD_AXIS_COUNT> amiberry_custom_axis_none;
	std::array<int, SDL_GAMEPAD_AXIS_COUNT> amiberry_custom_axis_hotkey;
	// The custom controls above that a game database wrote.
	amiberry_content_slots content_slots;
};

struct didata {
	int type{};
	int acquired{};
	std::string name{};
	std::string controller_name{};
	std::string joystick_name{};

	std::string guid{};
	std::string serial{};
	std::string path{};
	bool is_controller{};
	SDL_Gamepad* controller{};
	SDL_Joystick* joystick{};
	SDL_JoystickID joystick_id{};
	uae_s16 axles{};
	uae_s16 buttons{}, buttons_real{};

	controller_mapping mapping;

	std::array<uae_s16, MAX_MAPPINGS> axismappings;
	std::array<std::string, MAX_MAPPINGS> axisname;
	std::array<uae_s16, MAX_MAPPINGS> axissort;
	std::array<uae_s16, MAX_MAPPINGS> axistype;
	bool analogstick{};

	std::array<uae_s16, MAX_MAPPINGS> buttonmappings;
	std::array<std::string, MAX_MAPPINGS> buttonname;
	std::array<uae_s16, MAX_MAPPINGS> buttonsort;
	std::array<uae_s16, MAX_MAPPINGS> buttonaxisparent;
	std::array<uae_s16, MAX_MAPPINGS> buttonaxisparentdir;
	std::array<uae_s16, MAX_MAPPINGS> buttonaxistype;

	bool hotkey_held{}; // per-device hotkey state, updated in event order
	Uint32 remapped_press_mask{}; // logical buttons whose press used the hotkey remap offset
	std::array<Uint8, 8> hat_values{}; // last value per hat; the D-pad follows their union
};

#define REMAP_BUTTONS 32
static int axisold[MAX_INPUT_DEVICES][256], buttonold[MAX_INPUT_DEVICES][256];

extern struct didata di_joystick[MAX_INPUT_DEVICES];

extern int kb_retroarch_player1[14];
extern int kb_retroarch_player1_3[15];
extern int kb_cd32_retroarch_player1[23];
extern int kb_retroarch_player2[14];
extern int kb_retroarch_player2_3[15];
extern int kb_cd32_retroarch_player2[23];
extern int kb_retroarch_player3[14];
extern int kb_retroarch_player3_3[15];
extern int kb_cd32_retroarch_player3[23];
extern int kb_retroarch_player4[14];
extern int kb_retroarch_player4_3[15];
extern int kb_cd32_retroarch_player4[23];

extern const TCHAR* find_inputevent_name(int key);
extern int find_inputevent(const TCHAR* key);
extern int custom_event_of(const TCHAR* value);
extern const TCHAR* custom_event_name(int event);
extern int find_in_array(const int arr[], int n, int key);
extern const int default_button_mapping[];
extern const int default_axis_mapping[];
extern const int remap_event_list[];
extern const int remap_event_list_size;

extern const int remap_key_map_list[];
extern std::vector<std::string> remap_key_map_list_strings;

//extern bool key_used_by_retroarch_joy(int scancode);
extern int keyhack(int scancode, int pressed, int num);
extern int get_retroarch_kb_num();
extern bool init_kb_from_retroarch(int index, const std::string& retroarch_file);
extern std::string sanitize_retroarch_name(std::string s);
extern int find_retroarch(const std::string& find_setting, const std::string& retroarch_file);
extern void map_from_retroarch(controller_mapping& mapping, const std::string& control_config, const int player);

extern void read_joystick_button_single(int id, int button, int state);
extern void read_joystick_axis(int id, int axis, int value);
extern void read_joystick_hat(int id, int hat, int value);

// Returns the joystick device index of the built-in on-screen joystick, or -1 if not registered
extern int get_onscreen_joystick_device_index();

// Register the on-screen joystick device if not already present.
// Unlike import_joysticks(), this does not re-enumerate physical devices,
// so custom controller mappings are preserved.
extern void ensure_onscreen_joystick_registered();

extern void read_controller_button(int id, int button, int state);
extern void read_controller_axis(int id, int axis, int value);
// Uses logical axes, matching read_controller_axis and normalized RetroArch axes.
extern bool controller_axis_has_gameplay_input(int id, int axis, int value);

// Preserve RetroArch's own raw shortcuts; other devices use the global hotkeys
// in the index space consumed by their SDL event path.
extern void sync_controller_shortcuts(didata* did);

extern void save_controller_mapping_to_file(const controller_mapping& input, const std::string& filename);
extern void read_controller_mapping_from_file(controller_mapping& input, const std::string& filename);

extern int amiberry_get_joystick_index(const TCHAR* configname);
extern bool load_custom_options(uae_prefs* p, const std::string& option, const TCHAR* value);

// A game database's custom controls (WHDBooter): parse its lines between
// begin and end, once the game's ports are set. What they write is
// content-owned (amiberry_content_controls.h) until revert, which the next
// content calls; the overload gives one mapping back its own values.
extern void amiberry_begin_content_custom_controls();
extern void amiberry_end_content_custom_controls();
extern void amiberry_revert_content_custom_controls();
extern bool amiberry_revert_content_custom_controls(controller_mapping& mapping);

// Keep per-port custom mappings independent of SDL device lifetime, including
// configurations loaded while their controller is disconnected.
extern void amiberry_preserve_port_joystick_custom_mapping(int portnum,
	const TCHAR* name, const TCHAR* configname);
extern void amiberry_clear_port_joystick_custom_mapping(int portnum);
extern void amiberry_clear_port_joystick_custom_mappings();
// Applies the custom-control lines (a configuration's or a game database's)
// queued for a port that had no joystick while they parsed, now that the port's device is
// assigned (the on-screen joystick); see amiberry_input.cpp.
extern void amiberry_apply_pending_custom_options(int portnum);
extern bool amiberry_get_port_joystick_custom_mapping(int portnum,
	const TCHAR* name, const TCHAR* configname, controller_mapping& mapping);
extern void amiberry_set_port_joystick_custom_mapping(int portnum,
	const TCHAR* name, const TCHAR* configname, const controller_mapping& mapping);
// Returns true when the port has a physical identity constraint. In that case,
// joystick_index is the unique matching live device, or -1 if none is safe.
extern bool amiberry_resolve_port_joystick(int portnum, int& joystick_index);
extern bool amiberry_apply_port_joystick_custom_mapping(int portnum,
	const TCHAR* name, const TCHAR* configname);
extern void amiberry_cache_joystick_custom_mappings();
extern void amiberry_restore_joystick_custom_mappings();

// Multi-mouse support: SDL_MouseID to UAE device index mapping
extern int get_mouse_index_from_sdl_id(SDL_MouseID which);
#ifndef LIBRETRO
extern int get_tracked_mouse_index_from_sdl_id(SDL_MouseID which);
extern void handle_sdl_mouse_added(SDL_MouseID which);
extern void handle_sdl_mouse_removed(SDL_MouseID which);
#endif
