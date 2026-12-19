#include "imgui.h"
#include "sysdeps.h"
#include "imgui_panels.h"
#include "options.h"
#include "statusline.h"
#include "inputdevice.h"
#include "registry.h"
#include "gui.h"
#include "gui/gui_handling.h"
#include "target.h"
#include "gdb_server.h"

#include <algorithm>

enum MiscSpecial {
	MISC_NORMAL = 0,
	MISC_DARK_THEME,
	MISC_KEY_SWAP_BS_F11,
	MISC_KEY_SWAP_END_PGUP,
};

struct MiscListItem {
	const char* label;
	const char* tooltip;
	bool*       b;        // simple bool toggle (mutually exclusive with i)
	int*        i;        // int flag / bitmask toggle
	int         imask;    // mask applied to *i
	int         ival;     // value OR'd into *i when checked
	MiscSpecial special;  // non-zero for entries needing custom logic
};

static bool get_misc_checked(const MiscListItem& item)
{
	if (item.b) return *item.b;
	if (item.i) return (*item.i & item.imask) != 0;
	return false;
}

static void set_misc_checked(const MiscListItem& item, bool checked)
{
	if (item.b) {
		*item.b = checked;
	} else if (item.i) {
		*item.i &= ~item.imask;
		if (checked)
			*item.i |= item.ival & item.imask;
	}
}

// Ordered to match WinUAE misclist[]. Platform-neutral items first, Amiberry-specific at end.
static MiscListItem misc_items[] = {
	{"Untrap = middle button",
	 "Use middle mouse button to release mouse capture",
	 nullptr, &changed_prefs.input_mouse_untrap,
	 MOUSEUNTRAP_MIDDLEBUTTON, MOUSEUNTRAP_MIDDLEBUTTON, MISC_NORMAL},

	{"Show GUI on startup",
	 "Show the configuration GUI when Amiberry starts",
	 &changed_prefs.start_gui, nullptr, 0, 0, MISC_NORMAL},

	{"Always on top",
	 "Keep the emulator window on top of other windows",
	 &changed_prefs.main_alwaysontop, nullptr, 0, 0, MISC_NORMAL},

	{"GUI always on top",
	 "Keep the configuration GUI on top of other windows",
	 &changed_prefs.gui_alwaysontop, nullptr, 0, 0, MISC_NORMAL},

	{"Synchronize clock",
	 "Sync Amiga's clock with host system time",
	 &changed_prefs.tod_hack, nullptr, 0, 0, MISC_NORMAL},

	{"One second reboot pause",
	 "Add a 1 second delay when resetting the emulated Amiga",
	 &changed_prefs.reset_delay, nullptr, 0, 0, MISC_NORMAL},

	{"Clipboard sharing",
	 "Share clipboard between Amiga and host system",
	 &changed_prefs.clipboard_sharing, nullptr, 0, 0, MISC_NORMAL},

	{"Allow native code",
	 "Let Amiga programs run host code through the emulator's native code interface",
	 &changed_prefs.native_code, nullptr, 0, 0, MISC_NORMAL},

	{"Native on-screen display",
	 "Show status line with LED indicators in native chipset modes",
	 nullptr, &changed_prefs.leds_on_screen,
	 STATUSLINE_CHIPSET, STATUSLINE_CHIPSET, MISC_NORMAL},

	{"RTG on-screen display",
	 "Show status line with LED indicators in RTG modes",
	 nullptr, &changed_prefs.leds_on_screen,
	 STATUSLINE_RTG, STATUSLINE_RTG, MISC_NORMAL},

	{"Log illegal memory accesses",
	 "Log attempts to access invalid memory addresses",
	 &changed_prefs.illegal_mem, nullptr, 0, 0, MISC_NORMAL},

	{"Blank unused displays",
	 "Blank secondary displays when running in Full-window mode",
	 &changed_prefs.blankmonitors, nullptr, 0, 0, MISC_NORMAL},

	{"Start mouse uncaptured",
	 "Start emulation with the mouse uncaptured",
	 &changed_prefs.start_uncaptured, nullptr, 0, 0, MISC_NORMAL},

	{"Start minimized",
	 "Start emulation with the window minimized",
	 &changed_prefs.start_minimized, nullptr, 0, 0, MISC_NORMAL},

	{"Minimize when focus is lost",
	 "Automatically minimize the emulator window when it loses focus",
	 &changed_prefs.minimize_inactive, nullptr, 0, 0, MISC_NORMAL},

	{"Master floppy write protection",
	 "Enable write protection for all floppy disk images",
	 &changed_prefs.floppy_read_only, nullptr, 0, 0, MISC_NORMAL},

	{"Master harddrive write protection",
	 "Enable write protection for all hard drive images",
	 &changed_prefs.harddrive_read_only, nullptr, 0, 0, MISC_NORMAL},

	{"Hide all UAE autoconfig boards",
	 "Hide UAE expansion boards from Amiga's autoconfig system",
	 &changed_prefs.uae_hide_autoconfig, nullptr, 0, 0, MISC_NORMAL},

	{"RCtrl = RAmiga",
	 "Map Right Control key to Right Amiga key",
	 &changed_prefs.right_control_is_right_win_key, nullptr, 0, 0, MISC_NORMAL},

	{"Swap Backslash (\\) and F11 keys",
	 "Swap the host F11 and \\| keys before Amiga-side mapping. "
	 "With this on, the host \\| key produces the Amiga \\ key (its natural label) "
	 "and host F11 produces Amiga #.",
	 nullptr, nullptr, 0, 0, MISC_KEY_SWAP_BS_F11},

	{"Swap End and Page Up keys",
	 "Swap the host End and Page Up keys before they reach the Amiga. "
	 "Useful on keyboard layouts where these keys are positioned differently.",
	 nullptr, nullptr, 0, 0, MISC_KEY_SWAP_END_PGUP},

	{"Power LED dims when audio filter is disabled",
	 "Dim the power LED indicator when the audio filter is off",
	 nullptr, &changed_prefs.power_led_dim, 255, 128, MISC_NORMAL},

	{"Capture mouse when window is activated",
	 "Automatically capture mouse when clicking on the emulator window",
	 &changed_prefs.capture_always, nullptr, 0, 0, MISC_NORMAL},

	{"Debug memory space",
	 "Enable debug memory space for diagnostic purposes",
	 &changed_prefs.debug_mem, nullptr, 0, 0, MISC_NORMAL},

	{"Force hard reset if CPU halted",
	 "Automatically reset the Amiga if the CPU becomes halted",
	 &changed_prefs.crash_auto_reset, nullptr, 0, 0, MISC_NORMAL},

	{"A600/A1200/A4000 IDE scsi.device disable",
	 "Disable scsi.device for built-in IDE controllers on these models",
	 &changed_prefs.scsidevicedisable, nullptr, 0, 0, MISC_NORMAL},

	{"Warp mode reset",
	 "Enable turbo/warp mode during reset for faster booting",
	 &changed_prefs.turbo_boot, nullptr, 0, 0, MISC_NORMAL},

	// Amiberry-specific
	{"Dark theme",
	 "Switch between light and dark GUI appearance",
	 nullptr, nullptr, 0, 0, MISC_DARK_THEME},

	{"Alt-Tab releases control",
	 "Reserve Alt-Tab for the host and release capture when focus is lost",
	 &changed_prefs.alt_tab_release, nullptr, 0, 0, MISC_NORMAL},

	{"Ctrl+Alt releases capture",
	 "Press Ctrl+Alt to release mouse capture (useful on laptops without a middle mouse button)",
	 &changed_prefs.ctrl_alt_release, nullptr, 0, 0, MISC_NORMAL},

	{"Use RetroArch Quit Button",
	 "Enable RetroArch-style quit button mapping",
	 &changed_prefs.use_retroarch_quit, nullptr, 0, 0, MISC_NORMAL},

	{"Use RetroArch Menu Button",
	 "Enable RetroArch-style menu button mapping",
	 &changed_prefs.use_retroarch_menu, nullptr, 0, 0, MISC_NORMAL},

	{"Use RetroArch Reset Button",
	 "Enable RetroArch-style reset button mapping",
	 &changed_prefs.use_retroarch_reset, nullptr, 0, 0, MISC_NORMAL},
};

static constexpr int misc_items_count = IM_ARRAYSIZE(misc_items);

static char* target_hotkey_string = nullptr;
static size_t target_hotkey_string_size = 0;
static bool  open_hotkey_popup = false;
static bool  hotkey_capture_active = false;

bool HotkeyCapture_IsActive()
{
	// Cannot use ImGui::IsPopupOpen here — this is called from the SDL event
	// loop in run_gui(), where there is no current ImGui window on the stack
	// and IsPopupOpen dereferences g.CurrentWindow.
	return hotkey_capture_active;
}

static void set_captured_hotkey(const char* value)
{
	if (!target_hotkey_string || target_hotkey_string_size == 0)
		return;
	strncpy(target_hotkey_string, value, target_hotkey_string_size - 1);
	target_hotkey_string[target_hotkey_string_size - 1] = '\0';
}

bool HotkeyPicker(const char* id, char* config_value, const size_t config_value_size)
{
	bool changed = false;
	ImGui::PushID(id);
	if (ImGui::BeginTable("##HotkeyPicker", 2, ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Input", ImGuiTableColumnFlags_WidthStretch, 1.0f);
		ImGui::TableSetupColumn("Btns", ImGuiTableColumnFlags_WidthFixed,
			SMALL_BUTTON_WIDTH * 2 + ImGui::GetStyle().ItemSpacing.x);

		ImGui::TableNextRow();
		ImGui::TableNextColumn();

		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::BeginDisabled();
		ImGui::InputText("##Display", config_value, config_value_size, ImGuiInputTextFlags_ReadOnly);
		AmigaBevel(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true);
		ImGui::EndDisabled();

		ImGui::TableNextColumn();
		if (AmigaButton("...")) {
			target_hotkey_string = config_value;
			target_hotkey_string_size = config_value_size;
			open_hotkey_popup = true;
		}
		ImGui::SameLine();
		if (AmigaButton(ICON_FA_XMARK "##clear") && config_value[0]) {
			config_value[0] = '\0';
			changed = true;
		}

		ImGui::EndTable();
	}
	ImGui::PopID();
	return changed;
}

void HotkeyCapture_RenderPopup()
{
	// Per-capture state used to distinguish "modifier-only" bindings (where the
	// user presses and releases a single qualifier with nothing else) from the
	// usual "modifier+key" combinations.
	static bool non_mod_pressed_session = false;
	static int  mod_press_count_session = 0;

	if (open_hotkey_popup) {
		ImGui::OpenPopup("Set Hotkey");
		open_hotkey_popup = false;
		hotkey_capture_active = true;
		non_mod_pressed_session = false;
		mod_press_count_session = 0;
	}

	// BeginPopupModal returns false once the popup has closed (via any path:
	// captured key, Escape, Cancel button, programmatic close). Clear the
	// capture-active flag here so HotkeyCapture_IsActive() tracks state
	// centrally without per-close-path bookkeeping.
	const bool popup_open = ImGui::BeginPopupModal("Set Hotkey", NULL, ImGuiWindowFlags_AlwaysAutoResize);
	if (!popup_open)
		hotkey_capture_active = false;
	if (popup_open) {
		ImGui::Text("Press a key to map...");
		ImGui::TextDisabled("(release a modifier alone to assign just that qualifier)");
		ImGui::Separator();

		struct ModEntry { ImGuiKey key; const char* name; };
		static const ModEntry mods[] = {
			{ImGuiKey_LeftCtrl,   "LCtrl"},
			{ImGuiKey_RightCtrl,  "RCtrl"},
			{ImGuiKey_LeftShift,  "LShift"},
			{ImGuiKey_RightShift, "RShift"},
			{ImGuiKey_LeftAlt,    "LAlt"},
			{ImGuiKey_RightAlt,   "RAlt"},
			{ImGuiKey_LeftSuper,  "LGUI"},
			{ImGuiKey_RightSuper, "RGUI"},
		};

		// Count modifier press transitions during this capture (no repeats)
		// so we can later distinguish a clean single-modifier press from a
		// multi-modifier combo.
		for (const auto& m : mods) {
			if (ImGui::IsKeyPressed(m.key, false))
				++mod_press_count_session;
		}

		bool emitted = false;

		for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++) {
			// Skip modifier keys — they should only act as prefixes, not as
			// the final key. This covers both the physical L/R modifier keys
			// and the ReservedForMod* slots (named "ModCtrl"/"ModShift"/etc.
			// in GetKeyName) which ImGui marks as pressed alongside the
			// physical key. Without skipping these, pressing Shift would
			// immediately close the popup with "LShift+ModShift".
			switch (key) {
				case ImGuiKey_LeftCtrl:  case ImGuiKey_RightCtrl:
				case ImGuiKey_LeftShift: case ImGuiKey_RightShift:
				case ImGuiKey_LeftAlt:   case ImGuiKey_RightAlt:
				case ImGuiKey_LeftSuper: case ImGuiKey_RightSuper:
				case ImGuiKey_ReservedForModCtrl:
				case ImGuiKey_ReservedForModShift:
				case ImGuiKey_ReservedForModAlt:
				case ImGuiKey_ReservedForModSuper:
					continue;
				default:
					break;
			}
			if (ImGui::IsKeyPressed((ImGuiKey)key)) {
				non_mod_pressed_session = true;
				const char* key_name = ImGui::GetKeyName((ImGuiKey)key);
				if (key_name && target_hotkey_string && !emitted) {
					// Emit side-specific modifier tokens (LCtrl/RCtrl/LShift/RShift/
					// LAlt/RAlt/LGUI/RGUI) to match the parser in
					// get_hotkey_from_config(). If both sides of a modifier are
					// held, prefer the left variant.
					std::string full_key;
					if      (ImGui::IsKeyDown(ImGuiKey_LeftCtrl))   full_key += "LCtrl+";
					else if (ImGui::IsKeyDown(ImGuiKey_RightCtrl))  full_key += "RCtrl+";
					if      (ImGui::IsKeyDown(ImGuiKey_LeftShift))  full_key += "LShift+";
					else if (ImGui::IsKeyDown(ImGuiKey_RightShift)) full_key += "RShift+";
					if      (ImGui::IsKeyDown(ImGuiKey_LeftAlt))    full_key += "LAlt+";
					else if (ImGui::IsKeyDown(ImGuiKey_RightAlt))   full_key += "RAlt+";
					if      (ImGui::IsKeyDown(ImGuiKey_LeftSuper))  full_key += "LGUI+";
					else if (ImGui::IsKeyDown(ImGuiKey_RightSuper)) full_key += "RGUI+";
					full_key += key_name;
					set_captured_hotkey(full_key.c_str());
					ImGui::CloseCurrentPopup();
					emitted = true;
				}
			}
		}

		if (!emitted) {
			int gamepad_count = 0;
			SDL_JoystickID* ids = SDL_GetGamepads(&gamepad_count);
			if (ids) {
				for (int gi = 0; gi < gamepad_count && !emitted; gi++) {
					SDL_Gamepad* gp = SDL_GetGamepadFromID(ids[gi]);
					if (!gp) continue;
					for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && !emitted; b++) {
						if (SDL_GetGamepadButton(gp, static_cast<SDL_GamepadButton>(b))) {
							const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b));
							if (name && target_hotkey_string) {
								set_captured_hotkey(name);
								non_mod_pressed_session = true;
								ImGui::CloseCurrentPopup();
								emitted = true;
							}
						}
					}
				}
				SDL_free(ids);
			}
		}

		// Modifier-only binding: when a single modifier was pressed and is
		// now released, with no other key seen during this capture, commit
		// just that modifier. Required so users can map e.g. RCtrl alone to
		// Right Amiga (issue #1990).
		if (!emitted && !non_mod_pressed_session && mod_press_count_session == 1) {
			for (const auto& m : mods) {
				if (ImGui::IsKeyReleased(m.key)) {
					if (target_hotkey_string) {
						set_captured_hotkey(m.name);
						ImGui::CloseCurrentPopup();
					}
					break;
				}
			}
		}

		if (ImGui::IsKeyPressed(ImGuiKey_Escape))
			ImGui::CloseCurrentPopup();

		if (AmigaButton(ICON_FA_XMARK " Cancel"))
			ImGui::CloseCurrentPopup();

		ImGui::EndPopup();
	}
}

#if defined(DEBUGGER) && defined(GDBSERVER)
static void render_gdb_server()
{
	bool enabled = (changed_prefs.debugging_features & DEBUG_FEATURE_GDBSERVER) != 0;
	if (AmigaCheckbox("GDB server", &enabled)) {
		if (enabled)
			changed_prefs.debugging_features |= DEBUG_FEATURE_GDBSERVER;
		else
			changed_prefs.debugging_features &= ~DEBUG_FEATURE_GDBSERVER;
	}
	ShowHelpMarker("Let a GDB client debug the emulated 68k CPU over the GDB remote protocol. "
		"The server listens on 127.0.0.1 only and has no password: any program on this computer "
		"can connect and take full control of the emulation.");

	ImGui::SameLine();
	ImGui::BeginDisabled(!enabled);
	ImGui::Text("Port:");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::CalcTextSize("000000").x + ImGui::GetStyle().FramePadding.x * 2);
	int port = changed_prefs.gdb_port;
	if (ImGui::InputInt("##GdbPort", &port, 0, 0))
		changed_prefs.gdb_port = std::clamp(port, 1, 65535);
	AmigaBevel(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true);
	ImGui::EndDisabled();
	ShowHelpMarker("TCP port on 127.0.0.1 for the GDB client (target remote 127.0.0.1:PORT). "
		"The default is 2345.");

	// What the running server does with the settings now in use; pending
	// changes apply when the emulation resumes.
	if (!emulating || !enabled || !(currprefs.debugging_features & DEBUG_FEATURE_GDBSERVER)
		|| currprefs.gdb_port != changed_prefs.gdb_port)
		return;
	if (gdb_server_connected())
		ImGui::TextColored(GetSuccessTextColor(), "Client connected");
	else if (gdb_server_listening())
		ImGui::Text("Listening on 127.0.0.1:%d", currprefs.gdb_port);
	else
		ImGui::TextColored(GetErrorTextColor(), "Cannot listen on port %d", currprefs.gdb_port);
}
#endif

void render_panel_misc()
{
	ImGui::Indent(4.0f);

	if (ImGui::BeginTable("MiscPanelTable", 2,
		ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable))
	{
		ImGui::TableSetupColumn("Options", ImGuiTableColumnFlags_WidthStretch, 0.6f);
		ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthStretch, 0.4f);

		ImGui::TableNextRow();
		ImGui::TableNextColumn();

		const float list_height = ImGui::GetContentRegionAvail().y;

		if (ImGui::BeginTable("##MiscOptionsList", 1,
			ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter,
			ImVec2(0, list_height)))
		{
			for (int idx = 0; idx < misc_items_count; idx++)
			{
				const auto& item = misc_items[idx];

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID(idx);

				if (item.special == MISC_DARK_THEME)
				{
					bool is_dark = (strcmp(amiberry_options.gui_theme, "Dark.theme") == 0);
					if (AmigaCheckbox(item.label, &is_dark))
					{
						const char* theme = is_dark ? "Dark.theme" : "Default.theme";
						strncpy(amiberry_options.gui_theme, theme,
							sizeof(amiberry_options.gui_theme) - 1);
						amiberry_options.gui_theme[sizeof(amiberry_options.gui_theme) - 1] = '\0';
						load_theme(amiberry_options.gui_theme);
						apply_imgui_theme();
						save_amiberry_settings();
					}
				}
				else if (item.special == MISC_KEY_SWAP_BS_F11)
				{
					bool checked = (key_swap_hack != 0);
					if (AmigaCheckbox(item.label, &checked))
					{
						key_swap_hack = checked ? 1 : 0;
						regsetint(nullptr, _T("KeySwapBackslashF11"), key_swap_hack);
						regclosetree(nullptr); // flush amiberry.ini to disk
					}
				}
				else if (item.special == MISC_KEY_SWAP_END_PGUP)
				{
					bool checked = (key_swap_end_pgup != 0);
					if (AmigaCheckbox(item.label, &checked))
					{
						key_swap_end_pgup = checked ? 1 : 0;
						regsetint(nullptr, _T("KeyEndPageUp"), key_swap_end_pgup);
						regclosetree(nullptr); // flush amiberry.ini to disk
					}
				}
				else
				{
					bool checked = get_misc_checked(item);
					if (AmigaCheckbox(item.label, &checked))
						set_misc_checked(item, checked);
				}

				if (item.tooltip)
					ShowHelpMarker(item.tooltip);

				ImGui::PopID();
			}
			ImGui::EndTable();
		}

		ImGui::TableNextColumn();

		auto HotkeyRow = [&](const char* label, char* config_val) {
			ImGui::PushID(label);
			ImGui::Text("%s", label);
			HotkeyPicker("##picker", config_val, 256);
			ImGui::PopID();
		};

		ImGui::TextDisabled("Hotkeys are saved with the configuration");
		ShowHelpMarker("These hotkeys belong to the current configuration and are stored in its .uae file "
			"when you save it. Defaults for Open GUI, Quit, Action Replay and Full-window are set in "
			"Global Settings and stored in amiberry.conf.");

		HotkeyRow("Open GUI:", changed_prefs.open_gui);
		ShowHelpMarker("Keyboard shortcut to open the configuration GUI. F12 is used when empty");
		HotkeyRow("Quit Key:", changed_prefs.quit_amiberry);
		ShowHelpMarker("Keyboard shortcut to quit the emulator");
		HotkeyRow("Action Replay:", changed_prefs.action_replay);
		ShowHelpMarker("Keyboard shortcut to activate Action Replay cartridge. Pause is used when empty");
		HotkeyRow("Full-window:", changed_prefs.fullscreen_toggle);
		ShowHelpMarker("Keyboard shortcut to toggle Windowed and Full-window modes");
		HotkeyRow("Minimize:", changed_prefs.minimize);
		ShowHelpMarker("Keyboard shortcut to minimize the emulator window");
		HotkeyRow("Left Amiga:", changed_prefs.left_amiga);
		ShowHelpMarker("Keyboard shortcut to simulate Left Amiga key press");
		HotkeyRow("Right Amiga:", changed_prefs.right_amiga);
		ShowHelpMarker("Keyboard shortcut to simulate Right Amiga key press");
		HotkeyRow("Screenshot:", changed_prefs.screenshot);
		ShowHelpMarker("Keyboard shortcut or controller button to take a screenshot");
		HotkeyRow("Debugger:", changed_prefs.debugger_trigger);
		ShowHelpMarker("Keyboard shortcut or controller button to activate the built-in debugger");

		ImGui::Separator();

		if (ImGui::BeginTable("MiscLEDTable", 2, ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, BUTTON_WIDTH);
			ImGui::TableSetupColumn("Combo", ImGuiTableColumnFlags_WidthStretch);

			const char* led_items[] = {"none", "POWER", "DF0", "DF1", "DF2", "DF3", "HD", "CD"};
			const int led_values[] = {-1, LED_POWER, LED_DF0, LED_DF1, LED_DF2, LED_DF3, LED_HD, LED_CD};
			static_assert(IM_ARRAYSIZE(led_items) == IM_ARRAYSIZE(led_values));

			auto LedRow = [&](const char* label, int* val) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("%s", label);
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-ImGui::GetStyle().ItemSpacing.x * 2);
				const std::string combo_label = "##" + std::string(label);
				int combo_index = 0;
				for (int i = 0; i < IM_ARRAYSIZE(led_values); ++i) {
					if (*val == led_values[i]) {
						combo_index = i;
						break;
					}
				}
				if (ImGui::Combo(combo_label.c_str(), &combo_index, led_items, IM_ARRAYSIZE(led_items)))
					*val = led_values[combo_index];
				AmigaBevel(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::IsItemActive());
			};

			LedRow("NumLock:", &changed_prefs.kbd_led_num);
			ShowHelpMarker("Map Amiga status LED to keyboard NumLock indicator");
			LedRow("ScrollLock:", &changed_prefs.kbd_led_scr);
			ShowHelpMarker("Map Amiga status LED to keyboard ScrollLock indicator");
			LedRow("CapsLock:", &changed_prefs.kbd_led_cap);
			ShowHelpMarker("Map Amiga status LED to keyboard CapsLock indicator");

			ImGui::EndTable();
		}

#if defined(DEBUGGER) && defined(GDBSERVER)
		ImGui::Separator();
		render_gdb_server();
#endif

		ImGui::EndTable();
	}

	HotkeyCapture_RenderPopup();
}
