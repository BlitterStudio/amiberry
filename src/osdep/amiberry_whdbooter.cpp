/*
 * UAE - The Un*x Amiga Emulator
 *
 * Amiberry interface
 *
 */
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <system_error>
#include "sysdeps.h"
#include "uae.h"
#include "options.h"
#include "rommgr.h"
#include "fsdb.h"
#include "tinyxml2.h"
#include <nlohmann/json.hpp>
#include "custom.h"
#include "xwin.h"
#include "drawing.h"
#include "midiemu.h"
#include "zfile.h"
#include "zarchive.h"
#include "amiberry_whdload_icon.h"
#include "amiberry_input.h"
#include "amiberry_whd_splash.h"
#include "amiberry_gfx.h"
#include "memory.h"
#include "newcpu.h"

extern void set_last_active_config_from_media(const char* filename);
extern void forget_loaded_config();
#ifdef LIBRETRO
// libretro.cpp: shows a message in the frontend (RETRO_ENVIRONMENT_SET_MESSAGE).
extern void libretro_show_whdboot_message(const char* text);
#endif
extern std::string current_dir;

// Use configs with 8MB Fast RAM, to make it likely
// that WHDLoad preload will cache everything.
enum
{
	A600_CONFIG = 3, // 8MB fast ram
	A1200_CONFIG = 1 // 8MB fast ram
};

struct game_hardware_options
{
	std::string port0 = "nul";
	std::string port1 = "nul";
	std::string control = "nul";
	std::string control2 = "nul";
	std::string cpu = "nul";
	std::string blitter = "nul";
	std::string clock = "nul";
	std::string chipset = "nul";
	std::string jit = "nul";
	std::string cpu_comp = "nul";
	std::string cpu_24bit = "nul";
	std::string cpu_exact = "nul";
	std::string sprites = "nul";
	std::string scr_width = "nul";
	std::string scr_height = "nul";
	std::string scr_autoheight = "nul";
	std::string scr_centerh = "nul";
	std::string scr_centerv = "nul";
	std::string scr_offseth = "nul";
	std::string scr_offsetv = "nul";
	std::string scr_lores_filtered = "nul";
	std::string ntsc = "nul";
	std::string chip = "nul";
	std::string fast = "nul";
	std::string z3 = "nul";
};

std::filesystem::path whdbooter_path;
std::filesystem::path boot_path;
std::filesystem::path save_path;
std::filesystem::path conf_path;
std::filesystem::path whd_path;
std::filesystem::path kickstart_path;

std::string uae_config;
std::string whd_config;
std::string whd_startup;

// Returns the temporary directory for WHDBooter boot files
// Uses whdboot/tmp/ which is always user-writable on all platforms
std::filesystem::path get_whdboot_temp_path()
{
	std::filesystem::path temp_path = get_whdbootpath();
	temp_path /= "tmp";
	return temp_path;
}

static TCHAR* parse_text(const TCHAR* s)
{
	if (*s == '"' || *s == '\'')
	{
		const auto c = *s++;
		auto* const d = my_strdup(s);
		for (unsigned int i = 0; i < _tcslen(d); i++)
		{
			if (d[i] == c)
			{
				d[i] = 0;
				break;
			}
		}
		return d;
	}
	return my_strdup(s);
}

static int safe_stoi(const std::string& s, const int default_val = 0)
{
	try { return std::stoi(s); }
	catch (...) { return default_val; }
}

// The Amiga sees a host file without the owner execute bit as not
// executable, and Android and Windows copy the tools instead of linking
// them (a symlink's own permissions allow execution). Tools that were
// downloaded, seeded or copied in without the bit must still run.
static void ensure_executable(const std::filesystem::path& path)
{
#ifndef _WIN32
	std::error_code ec;
	if (!std::filesystem::is_regular_file(path, ec))
		return;
	std::filesystem::permissions(path,
		std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
		std::filesystem::perm_options::add, ec);
	if (ec)
		write_log("WHDBooter - Could not make %s executable: %s\n", path.string().c_str(), ec.message().c_str());
#else
	(void)path;
#endif
}

static void create_link_or_copy(const std::filesystem::path& source, const std::filesystem::path& link_path, const char* name)
{
	if (std::filesystem::is_symlink(link_path) || std::filesystem::exists(link_path))
	{
		try
		{
			std::filesystem::remove_all(link_path);
		}
		catch (std::filesystem::filesystem_error& e)
		{
			write_log("WHDBooter - Failed to remove existing %s link/tree %s: %s\n", name, link_path.string().c_str(), e.what());
		}
	}

	if (!std::filesystem::exists(source))
	{
		write_log("WHDBooter - %s source not found: %s\n", name, source.string().c_str());
		return;
	}

	if (std::filesystem::exists(link_path))
		return;

	write_log("WHDBooter - Creating link/copy to %s in %s\n", name, link_path.parent_path().string().c_str());
	try
	{
#if defined(__ANDROID__) || defined(_WIN32)
		std::filesystem::copy(source, link_path, std::filesystem::copy_options::recursive);
#else
		std::filesystem::create_symlink(source, link_path);
#endif
	}
	catch (std::filesystem::filesystem_error& e)
	{
		write_log("WHDBooter - %s link creation failed (%s). Falling back to copy: %s\n", name, link_path.string().c_str(), e.what());
		try
		{
			std::filesystem::copy(source, link_path, std::filesystem::copy_options::recursive);
		}
		catch (std::filesystem::filesystem_error& e2)
		{
			write_log("WHDBooter - %s copy also failed: %s\n", name, e2.what());
		}
	}
}

std::string trim_full_line(std::string full_line)
{
	const std::string tab = "\t";

	auto found = full_line.find(tab);
	while (found != std::string::npos)
	{
		full_line.replace(found, tab.size(), "");
		found = full_line.find(tab);
	}

	return full_line;
}

std::string find_substring(const std::string& search_string, const std::string& whole_string)
{
	const std::string lf = "\n";
	const auto check = string(search_string);
	auto full_line = trim_full_line(string(whole_string));

	auto lf_found = full_line.find(lf);
	while (lf_found != std::string::npos)
	{
		const auto start = full_line.find_first_of(lf, lf_found);
		auto end = full_line.find_first_of(lf, start + 1);
		if (end == std::string::npos) end = full_line.size();

		const auto found = full_line.find(check);
		if (found != std::string::npos)
		{
			const auto found_end = full_line.find_first_of(lf, found);
			auto result = full_line.substr(found + check.size() + 1, found_end - found - check.size() - 1);
			return result;
		}

		if (end < full_line.size())
			lf_found = end;
		else
			lf_found = std::string::npos;
	}

	return "nul";
}

void parse_cfg_line(uae_prefs* prefs, const std::string& line_string)
{
	TCHAR* line = my_strdup(line_string.c_str());
	cfgfile_parse_line(prefs, line, 0);
	xfree(line);
}

// The XML database's custom-control lines in [settings], added to [lines].
void collect_custom_settings(const std::string& settings, std::vector<std::string>& lines)
{
	const std::string lf = "\n";
	const std::string check = "amiberry_custom";
	auto full_line = trim_full_line(settings);

	auto lf_found = full_line.find(lf);
	while (lf_found != std::string::npos)
	{
		const auto start = full_line.find_first_of(lf, lf_found);
		auto end = full_line.find_first_of(lf, start + 1);
		if (end == std::string::npos) end = full_line.size();

		std::string line = full_line.substr(start + 1, end - start - 1);
		if (line.find(check) != std::string::npos)
		{
			lines.push_back(line);
		}

		if (end < full_line.size())
			lf_found = end;
		else
			lf_found = std::string::npos;
	}
}

std::string find_whdload_game_option(const std::string& find_setting, const std::string& whd_options)
{
	return find_substring(find_setting, whd_options);
}

game_hardware_options get_game_hardware_settings(const std::string& hardware)
{
	game_hardware_options output_detail;
	output_detail.port0 = find_whdload_game_option("PORT0", hardware);
	output_detail.port1 = find_whdload_game_option("PORT1", hardware);
	output_detail.control = find_whdload_game_option("PRIMARY_CONTROL", hardware);
	output_detail.control2 = find_whdload_game_option("SECONDARY_CONTROL", hardware);
	output_detail.cpu = find_whdload_game_option("CPU", hardware);
	output_detail.blitter = find_whdload_game_option("BLITTER", hardware);
	output_detail.clock = find_whdload_game_option("CLOCK", hardware);
	output_detail.chipset = find_whdload_game_option("CHIPSET", hardware);
	output_detail.jit = find_whdload_game_option("JIT", hardware);
	output_detail.cpu_24bit = find_whdload_game_option("CPU_24BITADDRESSING", hardware);
	output_detail.cpu_comp = find_whdload_game_option("CPU_COMPATIBLE", hardware);
	output_detail.sprites = find_whdload_game_option("SPRITES", hardware);
	output_detail.scr_height = find_whdload_game_option("SCREEN_HEIGHT", hardware);
	output_detail.scr_width = find_whdload_game_option("SCREEN_WIDTH", hardware);
	output_detail.scr_autoheight = find_whdload_game_option("SCREEN_AUTOHEIGHT", hardware);
	output_detail.scr_centerh = find_whdload_game_option("SCREEN_CENTERH", hardware);
	output_detail.scr_centerv = find_whdload_game_option("SCREEN_CENTERV", hardware);
	output_detail.scr_offseth = find_whdload_game_option("SCREEN_OFFSETH", hardware);
	output_detail.scr_offsetv = find_whdload_game_option("SCREEN_OFFSETV", hardware);
	output_detail.scr_lores_filtered = find_whdload_game_option("SCREEN_LORES_FILTERED", hardware);
	output_detail.ntsc = find_whdload_game_option("NTSC", hardware);
	output_detail.fast = find_whdload_game_option("FAST_RAM", hardware);
	output_detail.z3 = find_whdload_game_option("Z3_RAM", hardware);
	output_detail.cpu_exact = find_whdload_game_option("CPU_EXACT", hardware);

	return output_detail;
}

void make_rom_symlink(const std::string& kickstart_short_name, const int kickstart_number, struct uae_prefs* prefs)
{
	std::filesystem::path kickstart_long_path = kickstart_path;
	kickstart_long_path /= kickstart_short_name;

	// Remove the symlink if it already exists
	if (std::filesystem::is_symlink(kickstart_long_path)) {
		std::filesystem::remove(kickstart_long_path);
	}

	if (!std::filesystem::exists(kickstart_long_path))
	{
		const int roms[2] = { kickstart_number, -1 };
		// copy the existing prefs->romfile to a backup variable, so we can restore it afterward
		const std::string old_romfile = prefs->romfile;
		if (configure_rom(prefs, roms, 0) == 1)
		{
			try {
#if defined(__ANDROID__) || defined(_WIN32)
				// Android's external storage and Windows often do not support symlinks; copy instead
				std::filesystem::copy(prefs->romfile, kickstart_long_path);
				write_log("Copying Kickstart ROM: %s  [Ok]\n", kickstart_long_path.c_str());
#else
				std::filesystem::create_symlink(prefs->romfile, kickstart_long_path);
				write_log("Making SymLink for Kickstart ROM: %s  [Ok]\n", kickstart_long_path.c_str());
#endif
			}
			catch (std::filesystem::filesystem_error& e) {
#if !defined(__ANDROID__) && !defined(_WIN32)
				// Fallback to copying file if symlink creation fails for any reason
				try {
					std::filesystem::copy(prefs->romfile, kickstart_long_path);
					write_log("SymLink failed, copying Kickstart ROM instead: %s  [Ok]\n", kickstart_long_path.c_str());
				}
				catch (std::filesystem::filesystem_error& e2) {
					write_log("Error copying Kickstart ROM: %s  [Fail]: %s\n", kickstart_long_path.c_str(), e2.what());
				}
#else
				write_log("Error copying Kickstart ROM: %s  [Fail]: %s\n", kickstart_long_path.c_str(), e.what());
#endif
			}
		}
		// restore the original prefs->romfile
		_tcsncpy(prefs->romfile, old_romfile.c_str(), MAX_DPATH - 1);
		prefs->romfile[MAX_DPATH - 1] = '\0';
	}
}

void symlink_roms(struct uae_prefs* prefs)
{
	write_log("SymLink Kickstart ROMs for Booter\n");

	// here we can do some checks for Kickstarts we might need to make symlinks for
	current_dir = home_dir;

	// are we using save-data/ ?
	kickstart_path = get_savedatapath(true);
	kickstart_path /= "Kickstarts";

	if (!std::filesystem::exists(kickstart_path)) {
		// otherwise, use the old route
		whdbooter_path = get_whdbootpath();
		kickstart_path = whdbooter_path / "game-data" / "Devs" / "Kickstarts";
	}
	write_log("WHDBoot - using kickstarts from %s\n", kickstart_path.c_str());

	// The kickstart images WHDLoad's kickstart emulation may want, linked
	// under the names WHDLoad expects. The matching .RTB relocation files
	// come from skick346.lha (http://aminet.net/package/util/boot/skick346)
	// and are downloaded on demand.

	make_rom_symlink("kick31034.A1000", 2, prefs);
	make_rom_symlink("kick33180.A500", 5, prefs);
	make_rom_symlink("kick34005.A500", 6, prefs);
	make_rom_symlink("kick37175.A500", 7, prefs);
	make_rom_symlink("kick39106.A1200", 11, prefs);
	make_rom_symlink("kick40063.A600", 14, prefs);
	make_rom_symlink("kick40068.A1200", 15, prefs);
	make_rom_symlink("kick40068.A4000", 16, prefs);

	// Symlink rom.key also
	// source file
	std::filesystem::path rom_key_source_path = get_rom_path();
	rom_key_source_path /= "rom.key";

	// destination file (symlink)
	std::filesystem::path rom_key_destination_path = kickstart_path;
	rom_key_destination_path /= "rom.key";

	if (std::filesystem::exists(rom_key_source_path) && !std::filesystem::exists(rom_key_destination_path)) {
		try {
#if defined(__ANDROID__) || defined(_WIN32)
			write_log("Copying rom.key\n");
			std::filesystem::copy(rom_key_source_path, rom_key_destination_path);
#else
			write_log("Making SymLink for rom.key\n");
			std::filesystem::create_symlink(rom_key_source_path, rom_key_destination_path);
#endif
		}
		catch (std::filesystem::filesystem_error& e) {
#if !defined(__ANDROID__) && !defined(_WIN32)
			try {
				std::filesystem::copy(rom_key_source_path, rom_key_destination_path);
			}
			catch (std::filesystem::filesystem_error& e2) {
				write_log("Error copying rom.key: %s\n", e2.what());
			}
#else
			write_log("Error copying rom.key: %s\n", e.what());
#endif
		}
	}
}

std::string get_game_filename(const char* filepath)
{
	const std::string game_name = extract_filename(filepath);
	return remove_file_extension(game_name);
}

void set_jport_modes(uae_prefs* prefs, const bool is_cd32)
{
	if (is_cd32)
	{
		prefs->jports[0].mode = 7;
		prefs->jports[1].mode = 7;
	}
	else
	{
		// JOY
		prefs->jports[1].mode = 3;
		// MOUSE
		prefs->jports[0].mode = 2;
	}
}
void clear_jports(uae_prefs* prefs)
{
	for (auto& jport : prefs->jports)
	{
		jport.id = JPORT_NONE;
		jport.idc.configname[0] = 0;
		jport.idc.name[0] = 0;
		jport.idc.shortid[0] = 0;
	}
}

void build_uae_config_filename(const std::string& game_name)
{
	uae_config = (conf_path / (game_name + ".uae")).string();
}

void cd_auto_prefs(uae_prefs* prefs, char* filepath)
{
	TCHAR tmp[MAX_DPATH];

	write_log("\nCD Autoload: %s  \n\n", filepath);
	// The CD builds a new machine: the configuration loaded before must not
	// keep naming it (title, save name, Reload) (#2719).
	forget_loaded_config();
	set_last_active_config_from_media(filepath);

	conf_path = get_configuration_path();
	whdload_prefs.filename = get_game_filename(filepath);

	// LOAD GAME SPECIFICS FOR EXISTING .UAE - USE SHA1 IF AVAILABLE
	//  CONFIG LOAD IF .UAE IS IN CONFIG PATH
	build_uae_config_filename(whdload_prefs.filename);

	if (std::filesystem::exists(uae_config))
	{
		target_cfgfile_load(prefs, uae_config.c_str(), CONFIG_TYPE_DEFAULT, 0);
		config_loaded = true;
		return;
	}

	prefs->start_gui = false;

    const auto is_mt32 = whdload_prefs.filename.find("MT32") != std::string::npos || whdload_prefs.filename.find("mt32") != std::string::npos;
    const auto is_cdtv = whdload_prefs.filename.find("CDTV") != std::string::npos || whdload_prefs.filename.find("cdtv") != std::string::npos;
    const auto is_cd32 = whdload_prefs.filename.find("CD32") != std::string::npos || whdload_prefs.filename.find("cd32") != std::string::npos;

	if (is_cdtv && !is_cd32)
	{
		_tcscpy(prefs->description, _T("AutoBoot Configuration [CDTV]"));
		// SET THE BASE AMIGA (CDTV)
		built_in_prefs(prefs, 9, 0, 0, 0);
	}
	else
	{
		_tcscpy(prefs->description, _T("AutoBoot Configuration [CD32]"));
		// SET THE BASE AMIGA (CD32)
		built_in_prefs(prefs, 8, 3, 0, 0);
	}

	if (is_mt32)
	{
		// Check if we have the MT32 ROMs
		auto mt32_available = midi_emu_available(_T("MT-32"));
		auto cm32_available = midi_emu_available(_T("CM-32L"));
		if (!mt32_available && !cm32_available)
		{
			write_log("MT32/CM32L MIDI Emulation not available (ROMs missing)\n");
		}
		else
		{
			// Enable MIDI output
			_tcscpy(prefs->midioutdev, mt32_available ? "Munt MT-32" : "Munt CM-32L");
		}
	}

	// enable CD
	_sntprintf(tmp, MAX_DPATH, "cd32cd=1");
	TCHAR* parsed = parse_text(tmp);
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	// mount the image
	_sntprintf(tmp, MAX_DPATH, "cdimage0=%s,image", filepath);
	parsed = parse_text(tmp);
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	//APPLY THE SETTINGS FOR MOUSE/JOYSTICK ETC
	set_jport_modes(prefs, is_cd32);

	// APPLY SPECIAL CONFIG E.G. MOUSE OR ALT. JOYSTICK SETTINGS
	clear_jports(prefs);

	// WHAT IS THE MAIN CONTROL?
	// PORT 0 - MOUSE
	std::string line_string;
	if (is_cd32 && strcmpi(amiberry_options.default_controller2, "") != 0)
	{
		line_string = "joyport0=";
		line_string.append(amiberry_options.default_controller2);
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(amiberry_options.default_mouse1, "") != 0)
	{
		line_string = "joyport0=";
		line_string.append(amiberry_options.default_mouse1);
		parse_cfg_line(prefs, line_string);
	}
	else
	{
		line_string = "joyport0=mouse";
		parse_cfg_line(prefs, line_string);
	}

	// PORT 1 - JOYSTICK
	if (strcmpi(amiberry_options.default_controller1, "") != 0)
	{
		line_string = "joyport1=";
		line_string.append(amiberry_options.default_controller1);
		parse_cfg_line(prefs, line_string);
	}
	else
	{
		line_string = "joyport1=joy1";
		parse_cfg_line(prefs, line_string);
	}
}

void set_input_settings(uae_prefs* prefs, const game_hardware_options& game_detail, const bool is_cd32)
{
	// APPLY SPECIAL CONFIG E.G. MOUSE OR ALT. JOYSTICK SETTINGS
	clear_jports(prefs);

	//  CD32
	if (is_cd32 || strcmpi(game_detail.port0.c_str(), "cd32") == 0)
		prefs->jports[0].mode = 7;

	if (is_cd32	|| strcmpi(game_detail.port1.c_str(), "cd32") == 0)
		prefs->jports[1].mode = 7;

	// JOY
	if (strcmpi(game_detail.port0.c_str(), "joy") == 0)
		prefs->jports[0].mode = 0;
	if (strcmpi(game_detail.port1.c_str(), "joy") == 0)
		prefs->jports[1].mode = 0;

	// MOUSE
	if (strcmpi(game_detail.port0.c_str(), "mouse") == 0)
		prefs->jports[0].mode = 2;
	if (strcmpi(game_detail.port1.c_str(), "mouse") == 0)
		prefs->jports[1].mode = 2;

	// WHAT IS THE MAIN CONTROL?
	// PORT 0 - MOUSE GAMES
	std::string line_string;
	if (strcmpi(game_detail.control.c_str(), "mouse") == 0 && strcmpi(amiberry_options.default_mouse1, "") != 0)
	{
		line_string = "joyport0=";
		line_string.append(amiberry_options.default_mouse1);
		parse_cfg_line(prefs, line_string);
	}
	// PORT 0 - JOYSTICK GAMES
	else if (strcmpi(amiberry_options.default_controller2, "") != 0)
	{
		line_string = "joyport0=";
		line_string.append(amiberry_options.default_controller2);
		parse_cfg_line(prefs, line_string);
	}
	else
	{
		line_string = "joyport0=mouse";
		parse_cfg_line(prefs, line_string);
	}

	// PORT 1 - MOUSE GAMES
	if (strcmpi(game_detail.control.c_str(), "mouse") == 0 && strcmpi(amiberry_options.default_mouse2, "") != 0)
	{
		line_string = "joyport1=";
		line_string.append(amiberry_options.default_mouse2);
		parse_cfg_line(prefs, line_string);
	}
	// PORT 1 - JOYSTICK GAMES
	else if (strcmpi(amiberry_options.default_controller1, "") != 0)
	{
		line_string = "joyport1=";
		line_string.append(amiberry_options.default_controller1);
		parse_cfg_line(prefs, line_string);
	}
	else
	{
		line_string = "joyport1=joy1";
		parse_cfg_line(prefs, line_string);
	}

	// PARALLEL PORT GAMES
	if (strcmpi(amiberry_options.default_controller3, "") != 0)
	{
		line_string = "joyport2=";
		line_string.append(amiberry_options.default_controller3);
		parse_cfg_line(prefs, line_string);
	}
	if (strcmpi(amiberry_options.default_controller4, "") != 0)
	{
		line_string = "joyport3=";
		line_string.append(amiberry_options.default_controller4);
		parse_cfg_line(prefs, line_string);
	}
}

void set_gfx_settings(uae_prefs* prefs, const game_hardware_options& game_detail)
{
	std::string line_string;
	// Display > Filtered low resolution, for games that build each pixel from
	// several narrower ones and need them averaged, not every other one dropped.
	// HighRes output averages them in pairs. SuperHiRes output, chosen or
	// picked by the resolution autoswitch, shows each one, and LoRes output
	// does not draw such SuperHires screens.
	if (strcmpi(game_detail.scr_lores_filtered.c_str(), "true") == 0)
	{
		prefs->gfx_lores_mode = 1;
		prefs->gfx_resolution = RES_HIRES;
		prefs->gfx_autoresolution = 0;
		whdload_prefs.lores_filtered = true;
	}
	// SCREEN AUTO-HEIGHT
	if (strcmpi(game_detail.scr_autoheight.c_str(), "true") == 0)
	{
		prefs->gfx_auto_crop = true;
	}
	else if (strcmpi(game_detail.scr_autoheight.c_str(), "false") == 0)
	{
		prefs->gfx_auto_crop = false;
	}

	// SCREEN CENTER/HEIGHT/WIDTH
	if (strcmpi(game_detail.scr_centerh.c_str(), "smart") == 0)
	{
		if (prefs->gfx_auto_crop)
		{
			// Disable if using Auto-Crop, otherwise the output won't be correct
			prefs->gfx_xcenter = 0;
		}
		else
		{
			prefs->gfx_xcenter = 2;
		}
	}
	else if (strcmpi(game_detail.scr_centerh.c_str(), "none") == 0)
	{
		prefs->gfx_xcenter = 0;
	}

	if (strcmpi(game_detail.scr_centerv.c_str(), "smart") == 0)
	{
		if (prefs->gfx_auto_crop)
		{
			// Disable if using Auto-Crop, otherwise the output won't be correct
			prefs->gfx_ycenter = 0;
		}
		else
		{
			prefs->gfx_ycenter = 2;
		}
	}
	else if (strcmpi(game_detail.scr_centerv.c_str(), "none") == 0)
	{
		prefs->gfx_ycenter = 0;
	}

	if (strcmpi(game_detail.scr_height.c_str(), "nul") != 0)
	{
		if (!prefs->gfx_auto_crop)
		{
			prefs->gfx_manual_crop = true;
			prefs->gfx_manual_crop_height = safe_stoi(game_detail.scr_height);
			prefs->gfx_vertical_offset = ((AMIGA_HEIGHT_MAX << prefs->gfx_vresolution) - prefs->gfx_manual_crop_height) / 2;
		}
	}

	if (strcmpi(game_detail.scr_width.c_str(), "nul") != 0)
	{
		if (!prefs->gfx_auto_crop)
		{
			prefs->gfx_manual_crop = true;
			prefs->gfx_manual_crop_width = safe_stoi(game_detail.scr_width);
			prefs->gfx_horizontal_offset = ((AMIGA_WIDTH_MAX << prefs->gfx_resolution) - prefs->gfx_manual_crop_width) / 2;
		}
	}

	if (strcmpi(game_detail.scr_offseth.c_str(), "nul") != 0)
	{
		if (!prefs->gfx_auto_crop)
		{
			prefs->gfx_horizontal_offset = safe_stoi(game_detail.scr_offseth);
		}
	}

	if (strcmpi(game_detail.scr_offsetv.c_str(), "nul") != 0)
	{
		if (!prefs->gfx_auto_crop)
		{
			prefs->gfx_vertical_offset = safe_stoi(game_detail.scr_offsetv);
		}
	}
	whdload_prefs.manual_crop = prefs->gfx_manual_crop;
}

void set_compatibility_settings(uae_prefs* prefs, const game_hardware_options& game_detail, const bool a600_available, const bool use_aga)
{
	std::string line_string;
	// CPU 68020/030/040, or AGA/CD32 (A1200 preset): those need at least a 68020,
	// so a requested 68020, 68030 or 68040 is kept and anything else becomes 68020
	const bool cpu_030 = strcmpi(game_detail.cpu.c_str(), "68030") == 0;
	const bool cpu_020_or_040 = strcmpi(game_detail.cpu.c_str(), "68020") == 0 || strcmpi(game_detail.cpu.c_str(), "68040") == 0;
	if (cpu_030)
	{
		// cpu_type has no 68030 value. cpu_model has, but unlike cpu_type it
		// keeps the preset's 24-bit addressing, which a 68030 does not have.
		line_string = "cpu_model=68030";
		parse_cfg_line(prefs, line_string);

		line_string = "cpu_24bit_addressing=false";
		parse_cfg_line(prefs, line_string);
	}
	else if (cpu_020_or_040 || use_aga)
	{
		line_string = "cpu_type=";
		line_string.append(cpu_020_or_040 ? game_detail.cpu : "68020");
		parse_cfg_line(prefs, line_string);
	}

	// CPU 68000/010 (requires a600 rom)
	else if ((strcmpi(game_detail.cpu.c_str(), "68000") == 0 || strcmpi(game_detail.cpu.c_str(), "68010") == 0) && a600_available)
	{
		line_string = "cpu_type=";
		line_string.append(game_detail.cpu);
		parse_cfg_line(prefs, line_string);

		line_string = "chipmem_size=4";
		parse_cfg_line(prefs, line_string);
	}

	// Invalid or no CPU value specified, but A600 ROM is available? Use 68000
	else if (a600_available)
	{
		write_log("Invalid or no CPU value, A600 ROM available, using CPU: 68000\n");
		line_string = "cpu_type=68000";
		parse_cfg_line(prefs, line_string);
	}
	// Fallback for any invalid values - 68020 CPU
	else
	{
		write_log("Invalid or no CPU value, A600 ROM NOT found, falling back to CPU: 68020\n");
		line_string = "cpu_type=68020";
		parse_cfg_line(prefs, line_string);
	}

	// CPU SPEED
	if (strcmpi(game_detail.clock.c_str(), "7") == 0)
	{
		line_string = "cpu_multiplier=2";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.clock.c_str(), "14") == 0)
	{
		line_string = "cpu_multiplier=4";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.clock.c_str(), "28") == 0 || strcmpi(game_detail.clock.c_str(), "25") == 0)
	{
		line_string = "cpu_multiplier=8";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.clock.c_str(), "max") == 0)
	{
		line_string = "cpu_speed=max";
		parse_cfg_line(prefs, line_string);
	}

	// COMPATIBLE CPU
	if (strcmpi(game_detail.cpu_comp.c_str(), "true") == 0)
	{
		line_string = "cpu_compatible=true";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.cpu_comp.c_str(), "false") == 0)
	{
		line_string = "cpu_compatible=false";
		parse_cfg_line(prefs, line_string);
	}

	// COMPATIBLE CPU
	if (strcmpi(game_detail.cpu_24bit.c_str(), "false") == 0 || strcmpi(game_detail.z3.c_str(), "nul") != 0)
	{
		line_string = "cpu_24bit_addressing=false";
		parse_cfg_line(prefs, line_string);
	}

	// CYCLE-EXACT CPU
	// The A600/A1200 presets whdload_auto_prefs() starts from are already fully
	// cycle-exact. Cycle-exact needs the compatible CPU (fixup_prefs turns it
	// back on), so turning compatible mode off has to turn cycle-exact off too.
	// Without cycle-exact, wait for the blitter as built_in_prefs() does for
	// presets that are not cycle-exact; fixup_prefs drops it again if the
	// immediate blitter is selected below.
	if (strcmpi(game_detail.cpu_exact.c_str(), "true") == 0)
	{
		line_string = "cpu_cycle_exact=true";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.cpu_exact.c_str(), "false") == 0 || strcmpi(game_detail.cpu_comp.c_str(), "false") == 0)
	{
		line_string = "cycle_exact=false";
		parse_cfg_line(prefs, line_string);

		line_string = "waiting_blits=automatic";
		parse_cfg_line(prefs, line_string);
	}

	// FAST / Z3 MEMORY REQUIREMENTS
	if (strcmpi(game_detail.fast.c_str(), "nul") != 0)
	{
		line_string = "fastmem_size=";
		line_string.append(game_detail.fast);
		parse_cfg_line(prefs, line_string);
	}
	if (strcmpi(game_detail.z3.c_str(), "nul") != 0)
	{
		line_string = "z3mem_size=";
		line_string.append(game_detail.z3);
		parse_cfg_line(prefs, line_string);
	}

	// BLITTER=IMMEDIATE/WAIT/NORMAL
	if (strcmpi(game_detail.blitter.c_str(), "immediate") == 0)
	{
		line_string = "immediate_blits=true";
		parse_cfg_line(prefs, line_string);
	}
	else if (strcmpi(game_detail.blitter.c_str(), "normal") == 0)
	{
		line_string = "waiting_blits=automatic";
		parse_cfg_line(prefs, line_string);
	}

	// JIT
	if (strcmpi(game_detail.jit.c_str(), "true") == 0)
	{
		line_string = "cachesize=16384";
		parse_cfg_line(prefs, line_string);

		line_string = "cpu_compatible=false";
		parse_cfg_line(prefs, line_string);

		line_string = "cpu_cycle_exact=false";
		parse_cfg_line(prefs, line_string);

		line_string = "cpu_memory_cycle_exact=false";
		parse_cfg_line(prefs, line_string);

		line_string = "address_space_24=false";
		parse_cfg_line(prefs, line_string);
	}

	// NTSC
	if (strcmpi(game_detail.ntsc.c_str(), "true") == 0)
	{
		line_string = "ntsc=true";
		parse_cfg_line(prefs, line_string);
	}

	// SPRITE COLLISION
	if (strcmpi(game_detail.sprites.c_str(), "nul") != 0)
	{
		line_string = "collision_level=";
		line_string.append(game_detail.sprites);
		parse_cfg_line(prefs, line_string);
	}

	// Screen settings, only if allowed to override the defaults from amiberry.conf
	if (amiberry_options.allow_display_settings_from_json)
	{
		set_gfx_settings(prefs, game_detail);
	}
}

void parse_slave_custom_fields(whdload_slave& slave, const std::string& custom)
{
	std::istringstream stream(custom);
	std::string line;

	while (std::getline(stream, line)) {
		if (line.find("C1") != std::string::npos || line.find("C2") != std::string::npos ||
			line.find("C3") != std::string::npos || line.find("C4") != std::string::npos ||
			line.find("C5") != std::string::npos) {

			std::istringstream lineStream(line);
			std::string segment;
			std::vector<std::string> seglist;

			while (std::getline(lineStream, segment, ':')) {
				segment.erase(std::remove(segment.begin(), segment.end(), '\t'), segment.end());
				seglist.push_back(segment);
			}

			if (seglist.size() < 2)
				continue;

			for (int ci = 1; ci <= 5; ++ci)
			{
				if (seglist[0] == "C" + std::to_string(ci))
				{
					auto& custom_field = slave.get_custom(ci);
					if (seglist[1] == "B")
					{
						if (seglist.size() < 3)
							break;
						custom_field.type = bool_type;
						custom_field.caption = seglist[2];
						custom_field.value = 0;
					}
					else if (seglist[1] == "X")
					{
						if (seglist.size() < 4)
							break;
						custom_field.type = bit_type;
						custom_field.value = 0;
						custom_field.label_bit_pairs.insert(custom_field.label_bit_pairs.end(), { seglist[2], safe_stoi(seglist[3]) });
					}
					else if (seglist[1] == "L")
					{
						if (seglist.size() < 4)
							break;
						custom_field.type = list_type;
						custom_field.caption = seglist[2];
						custom_field.value = 0;
						std::string token;
						std::istringstream token_stream(seglist[3]);
						while (std::getline(token_stream, token, ',')) {
							custom_field.labels.push_back(token);
						}
					}
					break;
				}
			}
		}
	}
}

static std::string json_string_or_nul(const nlohmann::json& obj, const std::string& key)
{
	auto it = obj.find(key);
	if (it == obj.end() || it->is_null())
		return "nul";
	if (it->is_boolean())
		return it->get<bool>() ? "TRUE" : "FALSE";
	if (it->is_number_integer())
		return std::to_string(it->get<int>());
	return it->get<std::string>();
}

static game_hardware_options get_game_hardware_from_json(const nlohmann::json& hw)
{
	game_hardware_options detail;
	detail.port0 = json_string_or_nul(hw, "port0");
	detail.port1 = json_string_or_nul(hw, "port1");
	detail.control = json_string_or_nul(hw, "primary_control");
	detail.control2 = json_string_or_nul(hw, "secondary_control");
	detail.cpu = json_string_or_nul(hw, "cpu");
	detail.blitter = json_string_or_nul(hw, "blitter");
	detail.clock = json_string_or_nul(hw, "clock");
	detail.chipset = json_string_or_nul(hw, "chipset");
	detail.jit = json_string_or_nul(hw, "jit");
	detail.cpu_24bit = json_string_or_nul(hw, "cpu_24bitaddressing");
	detail.cpu_comp = json_string_or_nul(hw, "cpu_compatible");
	detail.sprites = json_string_or_nul(hw, "sprites");
	detail.scr_height = json_string_or_nul(hw, "screen_height");
	detail.scr_width = json_string_or_nul(hw, "screen_width");
	detail.scr_autoheight = json_string_or_nul(hw, "screen_autoheight");
	detail.scr_centerh = json_string_or_nul(hw, "screen_centerh");
	detail.scr_centerv = json_string_or_nul(hw, "screen_centerv");
	detail.scr_offseth = json_string_or_nul(hw, "screen_offseth");
	detail.scr_offsetv = json_string_or_nul(hw, "screen_offsetv");
	detail.scr_lores_filtered = json_string_or_nul(hw, "screen_lores_filtered");
	detail.ntsc = json_string_or_nul(hw, "ntsc");
	detail.fast = json_string_or_nul(hw, "fast_ram");
	detail.z3 = json_string_or_nul(hw, "z3_ram");
	detail.cpu_exact = json_string_or_nul(hw, "cpu_exact");
	return detail;
}

static void parse_slave_custom_fields_from_json(whdload_slave& slave, const nlohmann::json& fields)
{
	for (const auto& field : fields)
	{
		int slot = field.value("slot", 0);
		if (slot < 1 || slot > 5)
			continue;

		auto& custom_field = slave.get_custom(slot);
		std::string type = field.value("type", "");

		if (type == "bool")
		{
			custom_field.type = bool_type;
			custom_field.caption = field.value("caption", "");
			custom_field.value = 0;
		}
		else if (type == "bit")
		{
			custom_field.type = bit_type;
			custom_field.value = 0;
			std::string label = field.value("label", "");
			int bit = field.value("bit", 0);
			custom_field.label_bit_pairs.insert(custom_field.label_bit_pairs.end(), { label, bit });
		}
		else if (type == "list")
		{
			custom_field.type = list_type;
			custom_field.caption = field.value("caption", "");
			custom_field.value = 0;
			if (field.contains("options"))
			{
				for (const auto& opt : field["options"])
					custom_field.labels.push_back(opt.get<std::string>());
			}
		}
	}
}

game_hardware_options parse_settings_from_json(std::vector<std::string>& custom_controls, const char* filepath)
{
	write_log("WHDBooter - Searching whdload_db.json for %s\n", whdload_prefs.filename.c_str());

	std::ifstream f(whd_config);
	if (!f.is_open())
	{
		write_log("Failed to open '%s'\n", whd_config.c_str());
		return {};
	}

	nlohmann::json doc;
	try
	{
		doc = nlohmann::json::parse(f);
	}
	catch (const nlohmann::json::parse_error& e)
	{
		write_log("Failed to parse '%s': %s\n", whd_config.c_str(), e.what());
		return {};
	}
	f.close();

	if (!doc.contains("games") || !doc["games"].is_array())
	{
		write_log("WHDBooter - whdload_db.json has no 'games' array\n");
		return {};
	}

	game_hardware_options game_detail{};
	auto sha1 = my_get_sha1_of_file(filepath);
	std::transform(sha1.begin(), sha1.end(), sha1.begin(),
		[](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });
	if (!sha1.empty())
		write_log("WHDBooter - Archive SHA1: %s\n", sha1.c_str());

	const nlohmann::json* selected_game = nullptr;
	bool matched_by_sha1 = false;

	for (const auto& game : doc["games"])
	{
		std::string entry_sha1 = game.value("sha1", "");
		std::transform(entry_sha1.begin(), entry_sha1.end(), entry_sha1.begin(),
			[](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });

		if (!sha1.empty() && entry_sha1 == sha1)
		{
			selected_game = &game;
			matched_by_sha1 = true;
			break;
		}

		std::string entry_filename = game.value("filename", "");
		if (entry_filename == whdload_prefs.filename)
		{
			selected_game = &game;
		}
	}

	if (!selected_game)
	{
		write_log("WHDBooter - No matching entry found in whdload_db.json\n");
		return game_detail;
	}

	if (matched_by_sha1)
	{
		write_log("WHDBooter - Matched entry by SHA1 (%s)\n", sha1.c_str());
	}
	else
	{
		write_log("WHDBooter - Matched entry by filename (%s)\n", whdload_prefs.filename.c_str());
	}

	const auto& game = *selected_game;
	whdload_prefs.game_name = game.value("name", "");
	whdload_prefs.sub_path = game.value("subpath", "");
	whdload_prefs.variant_uuid = game.value("variant_uuid", "");
	whdload_prefs.slave_count = game.value("slave_count", 0);
	whdload_prefs.slave_default = game.value("slave_default", "");
	whdload_prefs.slave_libraries = game.value("slave_libraries", false);
	whdload_prefs.exp_chip = game.value("exp_chip", false);

	write_log("WHDBooter - Selected Slave: %s \n", whdload_prefs.slave_default.c_str());

	whdload_prefs.slaves.clear();
	if (game.contains("slaves") && game["slaves"].is_array())
	{
		for (const auto& slave_json : game["slaves"])
		{
			whdload_slave slave;
			slave.filename = slave_json.value("filename", "");
			slave.data_path = slave_json.value("datapath", "");

			if (slave_json.contains("custom_fields") && slave_json["custom_fields"].is_array())
			{
				parse_slave_custom_fields_from_json(slave, slave_json["custom_fields"]);
			}

			whdload_prefs.slaves.emplace_back(slave);

			if (slave.filename == whdload_prefs.slave_default)
				whdload_prefs.selected_slave = slave;
		}
	}

	if (game.contains("hardware") && game["hardware"].is_object())
	{
		game_detail = get_game_hardware_from_json(game["hardware"]);
		write_log("WHDBooter - Game H/W Settings loaded from JSON\n");
	}

	if (game.contains("custom_controls") && game["custom_controls"].is_array())
	{
		for (const auto& line : game["custom_controls"])
		{
			std::string cfg_line = line.get<std::string>();
			if (!cfg_line.empty())
			{
				custom_controls.push_back(std::move(cfg_line));
			}
		}
		write_log("WHDBooter - Game Custom Settings loaded from JSON\n");
	}

	return game_detail;
}

game_hardware_options parse_settings_from_xml(std::vector<std::string>& custom_controls, const char* filepath)
{
	tinyxml2::XMLDocument doc;
	write_log(_T("WHDBooter - Searching whdload_db.xml for %s\n"), whdload_prefs.filename.c_str());

	FILE* f = fopen(whd_config.c_str(), _T("rb"));
	if (!f)
	{
		write_log(_T("Failed to open '%s'\n"), whd_config.c_str());
		return {};
	}

	tinyxml2::XMLError err = doc.LoadFile(f);
	fclose(f);
	if (err != tinyxml2::XML_SUCCESS)
	{
		write_log(_T("Failed to parse '%s':  %d\n"), whd_config.c_str(), err);
		return {};
	}

	game_hardware_options game_detail{};
	auto sha1 = my_get_sha1_of_file(filepath);
	std::transform(sha1.begin(), sha1.end(), sha1.begin(),
		[](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });
	if (!sha1.empty())
		write_log("WHDBooter - Archive SHA1: %s\n", sha1.c_str());

	auto* root_element = doc.FirstChildElement("whdbooter");
	if (!root_element)
	{
		write_log(_T("WHDBooter - whdload_db.xml has no <whdbooter> root element\n"));
		return {};
	}
	tinyxml2::XMLElement* selected_game = nullptr;
	bool matched_by_sha1 = false;

	for (tinyxml2::XMLElement* game_node = root_element->FirstChildElement("game");
		game_node != nullptr;
		game_node = game_node->NextSiblingElement())
	{
		const char* entry_sha1_attr = game_node->Attribute("sha1");
		if (!sha1.empty() && entry_sha1_attr != nullptr)
		{
			std::string entry_sha1 = entry_sha1_attr;
			std::transform(entry_sha1.begin(), entry_sha1.end(), entry_sha1.begin(),
				[](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });
			if (entry_sha1 == sha1)
			{
				selected_game = game_node;
				matched_by_sha1 = true;
				break;
			}
		}

		const char* entry_filename_attr = game_node->Attribute("filename");
		if (entry_filename_attr != nullptr && whdload_prefs.filename == entry_filename_attr)
		{
			selected_game = game_node;
		}
	}

	if (!selected_game)
	{
		write_log(_T("WHDBooter - No matching entry found in whdload_db.xml\n"));
		return game_detail;
	}

	if (matched_by_sha1)
	{
		write_log("WHDBooter - Matched entry by SHA1 (%s)\n", sha1.c_str());
	}
	else
	{
		write_log("WHDBooter - Matched entry by filename (%s)\n", whdload_prefs.filename.c_str());
	}

	tinyxml2::XMLElement* game_node = selected_game;
	auto xml_element = game_node->FirstChildElement("name");
	if (xml_element && xml_element->GetText())
	{
		whdload_prefs.game_name.assign(xml_element->GetText());
	}

	xml_element = game_node->FirstChildElement("subpath");
	if (xml_element && xml_element->GetText())
	{
		whdload_prefs.sub_path.assign(xml_element->GetText());
	}

	xml_element = game_node->FirstChildElement("variant_uuid");
	if (xml_element && xml_element->GetText())
	{
		whdload_prefs.variant_uuid.assign(xml_element->GetText());
	}

	xml_element = game_node->FirstChildElement("slave_count");
	if (xml_element)
	{
		whdload_prefs.slave_count = xml_element->IntText(0);
	}

	xml_element = game_node->FirstChildElement("slave_default");
	if (xml_element && xml_element->GetText())
	{
		whdload_prefs.slave_default.assign(xml_element->GetText());
		write_log("WHDBooter - Selected Slave: %s \n", whdload_prefs.slave_default.c_str());
	}

	xml_element = game_node->FirstChildElement("slave_libraries");
	if (xml_element && xml_element->GetText() != nullptr)
	{
		if (strcmpi(xml_element->GetText(), "true") == 0)
			whdload_prefs.slave_libraries = true;
	}

	xml_element = game_node->FirstChildElement("slave");
	whdload_prefs.slaves.clear();

	for (int i = 0; i < whdload_prefs.slave_count && xml_element; ++i)
	{
		whdload_slave slave;
		const char* slave_text = nullptr;

		auto* filename_elem = xml_element->FirstChildElement("filename");
		if (filename_elem && (slave_text = filename_elem->GetText()))
			slave.filename.assign(slave_text);

		auto* datapath_elem = xml_element->FirstChildElement("datapath");
		if (datapath_elem && (slave_text = datapath_elem->GetText()))
			slave.data_path.assign(slave_text);

		auto customElement = xml_element->FirstChildElement("custom");
		if (customElement && ((slave_text = customElement->GetText())))
		{
			auto custom = std::string(slave_text);
			parse_slave_custom_fields(slave, custom);
		}

		whdload_prefs.slaves.emplace_back(slave);

		// Set the default slave as the selected one
		if (slave.filename == whdload_prefs.slave_default)
			whdload_prefs.selected_slave = slave;

		xml_element = xml_element->NextSiblingElement("slave");
	}

	xml_element = game_node->FirstChildElement("hardware");
	if (xml_element && xml_element->GetText())
	{
		std::string hardware(xml_element->GetText());
		if (!hardware.empty())
		{
			game_detail = get_game_hardware_settings(hardware);
			write_log("WHDBooter - Game H/W Settings: \n%s\n", hardware.c_str());
		}
	}

	xml_element = game_node->FirstChildElement("custom_controls");
	if (xml_element && xml_element->GetText())
	{
		std::string custom_settings(xml_element->GetText());
		if (!custom_settings.empty())
		{
			collect_custom_settings(custom_settings, custom_controls);
			write_log("WHDBooter - Game Custom Settings: \n%s\n", custom_settings.c_str());
		}
	}

	return game_detail;
}

static void detect_slave_hardware_from_header(const char* filepath,
	const std::string& subpath, const std::string& slave_filename,
	game_hardware_options& game_detail)
{
	std::string slave_path(filepath);
	slave_path += "/";
	if (!subpath.empty())
		slave_path += subpath + "/";
	slave_path += slave_filename;

	struct zfile* sf = zfile_fopen(slave_path.c_str(), _T("rb"), ZFD_ARCHIVE);
	if (!sf)
		return;

	uae_u8 buf[256];
	auto bytes_read = zfile_fread(buf, 1, sizeof(buf), sf);
	zfile_fclose(sf);

	if (bytes_read < 14)
		return;

	static const uae_u8 magic[] = { 'W','H','D','L','O','A','D','S' };
	for (size_t i = 0; i + 12 <= bytes_read; i++)
	{
		if (memcmp(buf + i, magic, 8) != 0)
			continue;

		uae_u16 ws_version = (buf[i + 8] << 8) | buf[i + 9];
		uae_u16 ws_flags = (buf[i + 10] << 8) | buf[i + 11];

		write_log("WHDBooter - Slave header: version=%d, flags=0x%04x\n",
			ws_version, ws_flags);

		constexpr uae_u16 WHDLF_Req68020 = (1 << 4);
		constexpr uae_u16 WHDLF_ReqAGA   = (1 << 5);

		if (ws_flags & WHDLF_ReqAGA)
			game_detail.chipset = "AGA";
		if (ws_flags & WHDLF_Req68020)
			game_detail.cpu = "68020";

		return;
	}
}

struct auto_detect_slave_entry {
	std::string filename;
	std::string subpath;
};

static std::string lowercase_string(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(),
		[](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });
	return value;
}

static bool is_slave_filename(const std::string& name)
{
	const auto lower_name = lowercase_string(name);
	return lower_name.length() > 6 &&
		lower_name.compare(lower_name.length() - 6, 6, ".slave") == 0;
}

static bool apply_auto_detected_slave(const char* filepath,
	const std::vector<auto_detect_slave_entry>& found_slaves,
	game_hardware_options& game_detail,
	const char* source_type)
{
	if (found_slaves.empty())
	{
		write_log("WHDBooter - Auto-detect: no .slave files found in %s\n", source_type);
		return false;
	}

	const auto filename_lower = lowercase_string(whdload_prefs.filename);

	const auto* best = &found_slaves[0];
	for (const auto& s : found_slaves)
	{
		const auto slave_lower = lowercase_string(s.filename);
		const std::string slave_base = slave_lower.substr(0, slave_lower.length() - 6);
		if (slave_base == filename_lower)
		{
			best = &s;
			break;
		}
	}

	whdload_prefs.sub_path = best->subpath;
	whdload_prefs.slave_default = best->filename;
	whdload_prefs.selected_slave = whdload_slave{};
	whdload_prefs.selected_slave.filename = best->filename;
	whdload_prefs.selected_slave.sub_path = best->subpath;
	whdload_prefs.selected_slave.has_sub_path = true;
	whdload_prefs.slave_count = static_cast<int>(found_slaves.size());

	whdload_prefs.slaves.clear();
	for (const auto& s : found_slaves)
	{
		whdload_slave slave;
		slave.filename = s.filename;
		slave.sub_path = s.subpath;
		slave.has_sub_path = true;
		whdload_prefs.slaves.emplace_back(slave);
	}

	detect_slave_hardware_from_header(filepath, best->subpath, best->filename, game_detail);

	write_log("WHDBooter - Auto-detected slave: %s (subpath: %s, total slaves found: %d, source: %s)\n",
		best->filename.c_str(), best->subpath.c_str(), static_cast<int>(found_slaves.size()), source_type);

	return true;
}

static bool auto_detect_slave_from_archive(const char* filepath,
	game_hardware_options& game_detail)
{
	struct zvolume* zv = zfile_fopen_archive(filepath);
	if (!zv)
	{
		write_log("WHDBooter - Auto-detect: failed to open archive %s\n", filepath);
		return false;
	}

	std::vector<auto_detect_slave_entry> found_slaves;

	std::function<void(struct znode*, const std::string&)> scan_nodes;
	scan_nodes = [&](struct znode* node, const std::string& current_path) {
		while (node)
		{
			std::string name(node->name ? node->name : "");

			if (node->type == ZNODE_FILE && name.length() > 6)
			{
				if (is_slave_filename(name))
					found_slaves.push_back({name, current_path});
			}

			if (node->child)
			{
				std::string child_path = current_path.empty() ? name : current_path + "/" + name;
				scan_nodes(node->child, child_path);
			}

			node = node->sibling;
		}
	};

	scan_nodes(zv->root.child, "");
	zfile_fclose_archive(zv);

	return apply_auto_detected_slave(filepath, found_slaves, game_detail, "archive");
}

static bool auto_detect_slave_from_directory(const char* filepath,
	game_hardware_options& game_detail)
{
	std::error_code ec;
	if (!std::filesystem::is_directory(filepath, ec))
		return false;

	const std::filesystem::path root(filepath);
	std::vector<auto_detect_slave_entry> found_slaves;
	constexpr auto options = std::filesystem::directory_options::skip_permission_denied;

	try
	{
		std::filesystem::recursive_directory_iterator it(root, options, ec);
		const std::filesystem::recursive_directory_iterator end;
		for (; !ec && it != end; it.increment(ec))
		{
			std::error_code type_ec;
			if (!it->is_regular_file(type_ec) || type_ec)
				continue;

			const auto filename = it->path().filename().string();
			if (!is_slave_filename(filename))
				continue;

			std::string subpath;
			std::error_code relative_ec;
			const auto relative_parent = std::filesystem::relative(it->path().parent_path(), root, relative_ec);
			if (!relative_ec && !relative_parent.empty())
			{
				const auto relative_parent_string = relative_parent.generic_string();
				if (relative_parent_string != ".")
					subpath = relative_parent_string;
			}

			found_slaves.push_back({filename, subpath});
		}
	}
	catch (const std::filesystem::filesystem_error& e)
	{
		write_log("WHDBooter - Auto-detect: failed to scan directory %s: %s\n", filepath, e.what());
		return false;
	}

	if (ec)
		write_log("WHDBooter - Auto-detect: stopped scanning directory %s: %s\n", filepath, ec.message().c_str());

	return apply_auto_detected_slave(filepath, found_slaves, game_detail, "directory");
}

static std::string selected_slave_sub_path()
{
	if (whdload_prefs.selected_slave.has_sub_path)
		return whdload_prefs.selected_slave.sub_path;
	return whdload_prefs.sub_path;
}

// The icons in the game drawer `drawer` of an archive or a directory.
static std::vector<WhdloadIcon> read_drawer_icons(const char* filepath, const std::string& drawer)
{
	// Icons with pictures stay far below this; anything bigger is not one.
	constexpr uae_s64 max_icon_size = 1024 * 1024;
	const auto is_icon_name = [](const std::string& name) {
		const auto lower_name = lowercase_string(name);
		return lower_name.length() > 5 &&
			lower_name.compare(lower_name.length() - 5, 5, ".info") == 0;
	};

	std::vector<WhdloadIcon> icons;
	const auto add_icon = [&](const std::string& name, const std::vector<uae_u8>& data) {
		std::vector<std::string> tooltypes;
		if (whdload_icon_tooltypes(data.data(), data.size(), tooltypes))
			icons.push_back({ name.substr(0, name.length() - 5), whdload_icon_args(tooltypes) });
	};

	std::error_code ec;
	if (std::filesystem::is_directory(filepath, ec))
	{
		const std::filesystem::path dir = drawer.empty()
			? std::filesystem::path(filepath)
			: std::filesystem::path(filepath) / drawer;
		std::filesystem::directory_iterator it(dir, ec);
		const std::filesystem::directory_iterator end;
		for (; !ec && it != end; it.increment(ec))
		{
			std::error_code entry_ec;
			const auto name = it->path().filename().string();
			if (!it->is_regular_file(entry_ec) || entry_ec || !is_icon_name(name))
				continue;
			const auto size = it->file_size(entry_ec);
			if (entry_ec || size == 0 || size > static_cast<uintmax_t>(max_icon_size))
				continue;
			std::vector<uae_u8> data(static_cast<size_t>(size));
			std::ifstream file(it->path(), std::ios::binary);
			if (file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
				add_icon(name, data);
		}
		return icons;
	}

	// Archive members are opened by their node's full name: a path built with
	// '/' does not match a member on Windows, where the names use '\'.
	std::lock_guard<std::recursive_mutex> archive_guard(zarchive_access_mutex);
	struct zvolume* zv = zfile_fopen_archive(filepath);
	if (!zv)
		return icons;
	struct znode* node = zv->root.child;
	std::istringstream components(drawer);
	std::string component;
	while (node && std::getline(components, component, '/'))
	{
		while (node && !(node->name && strcmpi(node->name, component.c_str()) == 0 && node->child))
			node = node->sibling;
		node = node ? node->child : nullptr;
	}
	for (; node; node = node->sibling)
	{
		if (node->type != ZNODE_FILE || !node->name || !node->fullname || !is_icon_name(node->name))
			continue;
		if (node->size <= 0 || node->size > max_icon_size)
			continue;
		struct zfile* f = zfile_open_archive(node->fullname, 0);
		if (!f)
			continue;
		std::vector<uae_u8> data(static_cast<size_t>(node->size));
		if (zfile_fread(data.data(), 1, data.size(), f) == data.size())
			add_icon(node->name, data);
	}
	zfile_fclose_archive(zv); // closes the members' zfiles as well
	return icons;
}

// WHDLoad options that the game's icon sets in its tool types: the CUSTOM1-5
// values and the CUSTOM text. Applied before a per-game config, which keeps
// the user's own choices.
static void apply_icon_tooltypes(const char* filepath)
{
	auto& selected = whdload_prefs.selected_slave;
	if (selected.filename.empty())
		return;

	const std::string drawer = selected_slave_sub_path();
	const auto icons = read_drawer_icons(filepath, drawer);
	const std::string drawer_name = drawer.substr(drawer.find_last_of('/') + 1);
	const auto* icon = whdload_pick_icon(icons, drawer_name, selected.filename);
	if (!icon)
	{
		if (!icons.empty())
			write_log("WHDBooter - No single icon in \"%s\" starts %s; tool types not used\n",
				drawer.c_str(), selected.filename.c_str());
		return;
	}

	std::string applied;
	for (int i = 1; i <= 5; ++i)
	{
		const auto& value = icon->args.custom[i - 1];
		if (!value)
			continue;
		selected.get_custom(i).value = *value;
		for (auto& slave : whdload_prefs.slaves)
		{
			if (strcmpi(slave.filename.c_str(), selected.filename.c_str()) == 0 && slave.sub_path == selected.sub_path)
				slave.get_custom(i).value = *value;
		}
		applied += " CUSTOM" + std::to_string(i) + "=" + std::to_string(*value);
	}
	if (icon->args.custom_text)
	{
		whdload_prefs.custom = *icon->args.custom_text;
		applied += " CUSTOM=\"" + whdload_prefs.custom + "\"";
	}
	if (!applied.empty())
		write_log("WHDBooter - Tool types from icon %s.info:%s\n", icon->name.c_str(), applied.c_str());
}

// A per-game config restores only the selected slave's filename (and, from
// configs saved since, its whdload_slave_sub_path). Re-pair it with the
// auto-detected slave it names, so a slave from a drawer other than the
// default doesn't boot from the default's drawer: keep an exact
// filename + drawer match, else take the first slave with that filename.
static void reconcile_auto_detected_slave()
{
	auto& selected = whdload_prefs.selected_slave;
	if (!selected.has_sub_path || selected.filename.empty())
		return;
	const whdload_slave* by_name = nullptr;
	for (const auto& slave : whdload_prefs.slaves)
	{
		if (strcmpi(slave.filename.c_str(), selected.filename.c_str()) != 0)
			continue;
		if (slave.sub_path == selected.sub_path)
			return;
		if (!by_name)
			by_name = &slave;
	}
	if (by_name)
		selected.sub_path = by_name->sub_path;
}

// True when the WHDBoot folder's Libs drawer holds one of the optional
// Amiga libraries the download installs (the XPK stack with its
// Compressors drawer, MMULib's 68040.library, explode.library,
// medplayer.library). Those cannot ship inside boot-data.zip, which is
// read-only in the bundle, so the download puts them in a real directory
// the booter mounts as an extra volume and appends to LIBS:.
static bool whdboot_downloaded_libraries_present()
{
	std::error_code ec;
	const std::filesystem::path libraries_path = whdbooter_path / "Libs";
	if (!std::filesystem::is_directory(libraries_path, ec))
		return false;
	try
	{
		for (const auto& entry : std::filesystem::directory_iterator(libraries_path))
		{
			if (entry.is_regular_file())
				return true;
		}
	}
	catch (const std::filesystem::filesystem_error& e)
	{
		write_log("WHDBooter - could not scan %s: %s\n",
			libraries_path.string().c_str(), e.what());
	}
	return false;
}

void create_startup_sequence()
{
	std::ostringstream whd_bootscript;
	whd_bootscript << "FAILAT 999\n";

	if (whdload_prefs.slave_libraries)
		whd_bootscript << "DH3:C/Assign LIBS: DH3:LIBS/ ADD\n";

	// The libraries downloaded on demand are mounted as DH4:; appending
	// the volume to LIBS: also puts its Compressors drawer within reach of
	// xpkmaster.library as LIBS:Compressors. The assign is guarded:
	// DH4: is only mounted by set_booter_drives(), and a per-game config
	// (or a script regenerated from the WHDLoad panel) may not have it, so
	// a bare assign would stop the boot with an "insert volume" requester.
	// "Assign DH4: EXISTS" only sets WARN when it is absent.
	if (whdboot_downloaded_libraries_present())
		whd_bootscript << "DH3:C/Assign >NIL: DH4: EXISTS\n"
			"IF NOT WARN\n"
			"DH3:C/Assign LIBS: DH4: ADD\n"
			"ENDIF\n";

	if (amiberry_options.use_jst_instead_of_whd)
		whd_bootscript << "IF NOT EXISTS JST\n";
	else
		whd_bootscript << "IF NOT EXISTS WHDLoad\n";

	whd_bootscript << "DH3:C/Assign C: DH3:C/ ADD\n";
	whd_bootscript << "ENDIF\n";

	const std::string sub_path = selected_slave_sub_path();
	whd_bootscript << "CD \"Games:" << sub_path << "\"\n";
	const std::string slave_path = sub_path.empty()
		? whdload_prefs.selected_slave.filename
		: sub_path + "/" + whdload_prefs.selected_slave.filename;
	if (amiberry_options.use_jst_instead_of_whd)
		whd_bootscript << "JST SLAVE=\"Games:" << slave_path << "\"";
	else
		whd_bootscript << "WHDLoad SLAVE=\"Games:" << slave_path << "\"";

	// Write Cache
	if (amiberry_options.use_jst_instead_of_whd)
		whd_bootscript << " PRELOAD ";
	else
		whd_bootscript << " PRELOAD NOREQ";
	if (!whdload_prefs.write_cache)
	{
		if (amiberry_options.use_jst_instead_of_whd)
			whd_bootscript << " NOCACHE";
		else
			whd_bootscript << " NOWRITECACHE";
	}

	// WHDLoad waits 3 seconds after every write by default, for filesystems
	// that write to disk late. Saves: is a host directory, so data has reached
	// the host when the DOS call returns. This also covers the write cache,
	// which only moves the writes to when WHDLoad exits. JST has no such option.
	if (!amiberry_options.use_jst_instead_of_whd)
		whd_bootscript << " WRITEDELAY=0";

	// EXPCHIP: the slave's expansion memory must come from Chip RAM. JST
	// has no such option.
	if (whdload_prefs.exp_chip && !amiberry_options.use_jst_instead_of_whd)
		whd_bootscript << " EXPCHIP";

	// CUSTOM options
	for (int i = 1; i <= 5; ++i) {
		auto& custom = whdload_prefs.selected_slave.get_custom(i);
		if (custom.value != 0) {
			whd_bootscript << " CUSTOM" << i << "=" << custom.value;
		}
	}
	if (!whdload_prefs.custom.empty())
	{
		whd_bootscript << " CUSTOM=\"" << whdload_prefs.custom << "\"";
	}

	// BUTTONWAIT
	if (whdload_prefs.button_wait)
	{
		whd_bootscript << " BUTTONWAIT";
	}

	// SPLASH
	if (!whdload_prefs.show_splash)
	{
		// Slaves with configurable options still show the startup window unless both delays are zero.
		whd_bootscript << " SPLASHDELAY=0 CONFIGDELAY=0";
	}

	// CONFIGDELAY
	if (whdload_prefs.show_splash && whdload_prefs.config_delay != 0)
	{
		whd_bootscript << " CONFIGDELAY=" << whdload_prefs.config_delay;
	}

	// SPECIAL SAVE PATH
	whd_bootscript << " SAVEPATH=Saves:Savegames/ SAVEDIR=\"" << sub_path << "\"";

	// DATA PATH
	if (!whdload_prefs.selected_slave.data_path.empty())
		whd_bootscript << " DATA=\"" << whdload_prefs.selected_slave.data_path << "\"";

	whd_bootscript << '\n';

	// Launches utility program to quit the emulator (via a UAE trap in RTAREA)
	if (whdload_prefs.quit_on_exit)
	{
		whd_bootscript << "DH0:C/host-quit\n";
	}

	write_log("WHDBooter - Created Startup-Sequence  \n\n%s\n", whd_bootscript.str().c_str());
	write_log("WHDBooter - Saved Auto-Startup to %s\n", whd_startup.c_str());

	std::ofstream myfile(whd_startup, std::ios::binary);
	if (myfile.is_open())
	{
		myfile << whd_bootscript.str();
		myfile.close();
	}
}

bool is_a600_available(uae_prefs* prefs)
{
	int roms[3] = { 10, 9, -1 }; // kickstart 2.05 A600HD
	const auto rom_test = configure_rom(prefs, roms, 0);
	return rom_test == 1;
}

void set_booter_drives(uae_prefs* prefs, const char* filepath)
{
	std::string tmp;

	boot_path = get_whdboot_temp_path();

	tmp = "filesystem2=rw,DH0:DH0:" + boot_path.string() + ",10";
	TCHAR* parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	tmp = "uaehf0=dir,rw,DH0:DH0::" + boot_path.string() + ",10";
	parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	boot_path = whdbooter_path / "boot-data.zip";
	if (!std::filesystem::exists(boot_path))
		boot_path = whdbooter_path / "boot-data";

	tmp = "filesystem2=rw,DH3:DH3:" + boot_path.string() + ",-10";
	parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	tmp = "uaehf3=dir,rw,DH3:DH3::" + boot_path.string() + ",-10";
	parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	// The optional Amiga libraries (downloaded on demand) get their own
	// read-write volume, so nothing ever writes into the bundled
	// boot-data.zip.
	if (whdboot_downloaded_libraries_present())
	{
		boot_path = whdbooter_path / "Libs";
		tmp = "filesystem2=rw,DH4:Libs:" + boot_path.string() + ",-10";
		parsed = parse_text(tmp.c_str());
		cfgfile_parse_line(prefs, parsed, 0);
		xfree(parsed);

		tmp = "uaehf4=dir,rw,DH4:Libs::" + boot_path.string() + ",-10";
		parsed = parse_text(tmp.c_str());
		cfgfile_parse_line(prefs, parsed, 0);
		xfree(parsed);
	}

	tmp = "filesystem2=rw,DH1:Games:\"" + std::string(filepath) + "\",0";
	parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	tmp = "uaehf1=dir,rw,DH1:Games:\"" + std::string(filepath) + "\",0";
	parsed = parse_text(tmp.c_str());
	cfgfile_parse_line(prefs, parsed, 0);
	xfree(parsed);

	if (std::filesystem::exists(save_path))
	{
		tmp = "filesystem2=rw,DH2:Saves:" + save_path.string() + ",0";
		parsed = parse_text(tmp.c_str());
		cfgfile_parse_line(prefs, parsed, 0);
		xfree(parsed);

		tmp = "uaehf2=dir,rw,DH2:Saves:" + save_path.string() + ",0";
		parsed = parse_text(tmp.c_str());
		cfgfile_parse_line(prefs, parsed, 0);
		xfree(parsed);
	}
}

// True when the configuration file loaded into prefs carries an explicit option
// line. Mirrors cfgfile's all_lines lookup: every parsed (known or unknown)
// option of the loaded file is listed there.
static bool loaded_config_has_option(const uae_prefs* prefs, const TCHAR* option)
{
	for (auto* sl = prefs->all_lines; sl != nullptr; sl = sl->next) {
		if (sl->option != nullptr && _tcsicmp(sl->option, option) == 0)
			return true;
	}
	return false;
}

// The game database's custom controls, for the joysticks [prefs]'s ports name
// now. A control the game's own configuration names is left to it.
static void apply_database_custom_controls(uae_prefs* prefs, const std::vector<std::string>& lines)
{
	if (lines.empty())
		return;
	amiberry_begin_content_custom_controls();
	for (const auto& line : lines)
	{
		if (!config_loaded || !loaded_config_has_option(prefs, line.substr(0, line.find('=')).c_str()))
			parse_cfg_line(prefs, line);
	}
	amiberry_end_content_custom_controls();
}

// Diagnostic early-exit modes (--dump-config) resolve WHDLoad preferences
// through whdload_auto_prefs() without preparing the host for a real boot:
// the booter temp tree, the startup-sequence and the save-data Kickstart
// links are transient launch state, not part of the resolved configuration.
static bool whdload_host_writes_suppressed = false;

void whdload_set_host_writes_enabled(const bool enabled)
{
	whdload_host_writes_suppressed = !enabled;
}

void whdload_auto_prefs(uae_prefs* prefs, const char* filepath, const bool preserve_quickstart_hardware)
{
#ifdef __ANDROID__
	const bool android_onscreen_joystick = prefs->onscreen_joystick;
	const bool android_vkbd_enabled = prefs->vkbd_enabled;
	const bool android_vkbd_touch_button = prefs->vkbd_touch_button;
	const bool android_vkbd_numpad = prefs->vkbd_numpad;
	const bool android_input_default_osk = prefs->input_default_onscreen_keyboard;
	TCHAR android_vkbd_toggle[256];
	_tcscpy(android_vkbd_toggle, prefs->vkbd_toggle);
#endif

	// A WHDLoad game builds a new machine, or loads the game's own
	// configuration below: the configuration loaded before must not keep
	// naming it (title, save name, Reload) (#2719).
	forget_loaded_config();
	set_last_active_config_from_media(filepath);

	config_loaded = false;

	amiberry_whd_splash_end("another title is being loaded");

	whdload_prefs.game_name.clear();
	whdload_prefs.sub_path.clear();
	whdload_prefs.variant_uuid.clear();
	whdload_prefs.slave_count = 0;
	whdload_prefs.slave_default.clear();
	whdload_prefs.slave_libraries = false;
	whdload_prefs.exp_chip = false;
	whdload_prefs.manual_crop = false;
	whdload_prefs.lores_filtered = false;
	whdload_prefs.slaves.clear();
	whdload_prefs.selected_slave = whdload_slave{};
	whdload_prefs.custom.clear();

	write_log("WHDBooter Launched\n");
	if (amiberry_options.use_jst_instead_of_whd)
		write_log("WHDBooter - Using JST instead of WHDLoad\n");

	conf_path = get_configuration_path();
	whdbooter_path = get_whdbootpath();
	save_path = get_savedatapath(false);

	if (!whdload_host_writes_suppressed)
		symlink_roms(prefs);

	// this allows A600HD to be used to slow games down
	const auto a600_available = is_a600_available(prefs);
	if (a600_available)
	{
		write_log("WHDBooter - Host: A600 ROM available, will use it for non-AGA titles\n");
	}
	else
	{
		write_log("WHDBooter - Host: A600 ROM not found, falling back to A1200 config for all titles\n");
	}

	// REMOVE THE FILE PATH AND EXTENSION
	const auto* filename = my_getfilepart(filepath);
	const std::string filename_no_extension = get_game_filename(filepath);
	whdload_prefs.filename = filename_no_extension;
	// setup for tmp folder.
	std::filesystem::path temp_base = get_whdboot_temp_path();
	if (!whdload_host_writes_suppressed) {
		// Clean up any stale files from previous runs to ensure a fresh tmp
		// This helps avoid stale/broken symlinks causing WHDLoad not found
		try {
			if (std::filesystem::exists(temp_base)) {
				write_log("WHDBooter - Cleaning existing tmp directory %s\n", temp_base.string().c_str());
				std::filesystem::remove_all(temp_base);
			}
		}
		catch (std::filesystem::filesystem_error &e) {
			write_log("WHDBooter - Failed to clean tmp directory %s: %s\n", temp_base.string().c_str(), e.what());
		}

		try {
			std::filesystem::create_directories(temp_base / "s");
			std::filesystem::create_directories(temp_base / "c");
			std::filesystem::create_directories(temp_base / "devs");
		}
		catch (std::filesystem::filesystem_error& e) {
			write_log("WHDBooter - Failed to create tmp directories: %s\n", e.what());
		}
	}
	whd_startup = (temp_base / "s" / "startup-sequence").string();
	if (!whdload_host_writes_suppressed) {
		try {
			std::filesystem::remove(whd_startup);
		}
		catch (std::filesystem::filesystem_error& e) {
			write_log("WHDBooter - Failed to remove old startup-sequence: %s\n", e.what());
		}
	}

	// are we using save-data/ ?
	kickstart_path = std::filesystem::path(get_savedatapath(true)) / "Kickstarts";

	// LOAD GAME SPECIFICS - prefer JSON, fall back to XML
	whd_path = whdbooter_path / "game-data";
	game_hardware_options game_detail;
	// Parsed once the game's ports are set: they belong to the joysticks the
	// ports then name, not to the previous configuration's.
	std::vector<std::string> custom_controls;

	const auto json_path = (whd_path / "whdload_db.json").string();
	const auto xml_path = (whd_path / "whdload_db.xml").string();

	if (std::filesystem::exists(json_path))
	{
		whd_config = json_path;
		game_detail = parse_settings_from_json(custom_controls, filepath);
	}
	else if (std::filesystem::exists(xml_path))
	{
		whd_config = xml_path;
		game_detail = parse_settings_from_xml(custom_controls, filepath);
	}
	else
	{
		write_log("WHDBooter - Could not load whdload_db.json or whdload_db.xml - do not exist?\n");
	}

	bool used_slave_auto_detect = false;
	if (whdload_prefs.selected_slave.filename.empty())
	{
		std::error_code ec;
		if (std::filesystem::is_directory(filepath, ec))
		{
			write_log("WHDBooter - No XML match found, scanning directory for .slave files\n");
			used_slave_auto_detect = auto_detect_slave_from_directory(filepath, game_detail);
		}
		else
		{
			write_log("WHDBooter - No XML match found, scanning archive for .slave files\n");
			used_slave_auto_detect = auto_detect_slave_from_archive(filepath, game_detail);
		}
	}

	apply_icon_tooltypes(filepath);

	build_uae_config_filename(whdload_prefs.filename);
	if (!preserve_quickstart_hardware && std::filesystem::exists(uae_config))
	{
		write_log("WHDBooter - %s found. Loading Config for WHDLoad options.\n", uae_config.c_str());
		target_cfgfile_load(prefs, uae_config.c_str(), CONFIG_TYPE_DEFAULT, 0);
		config_loaded = true;
		apply_database_custom_controls(prefs, custom_controls);
		whdload_prefs.manual_crop = prefs->gfx_manual_crop && !prefs->gfx_auto_crop;
		reconcile_auto_detected_slave();
	}
	else if (preserve_quickstart_hardware && std::filesystem::exists(uae_config))
	{
		write_log("WHDBooter - %s found; preserving Play Quickstart hardware override.\n", uae_config.c_str());
	}

	if (!whdload_prefs.selected_slave.filename.empty())
	{
		if (!whdload_host_writes_suppressed)
			create_startup_sequence();
	}
	else
	{
		write_log("WHDBooter - WARNING: No slave file found (not in XML database and no .slave in archive)\n");
		write_log("WHDBooter - The game may not boot correctly\n");
	}

	if (!whdload_host_writes_suppressed && std::filesystem::exists(whd_startup))
	{
		const char* boot_tool = amiberry_options.use_jst_instead_of_whd ? "JST" : "WHDLoad";
		if (!std::filesystem::exists(whdbooter_path / boot_tool))
		{
			// WHDLoad (Bert Jahn, whdload.de), JST (freeware, Aminet) and the
			// skick346 kickstart RTB files are not bundled with Amiberry: their
			// licences forbid redistribution. They are downloaded only on
			// request, so say what is missing, where it comes from and how to
			// get it - worded for the front end in use - instead of fetching
			// anything silently.
			const char* boot_tool_source = amiberry_options.use_jst_instead_of_whd
				? "JST (freeware) comes from Aminet (aminet.net/game/patch/jst.lha)"
				: "WHDLoad by Bert Jahn comes from whdload.de";
			char message[512];
#if defined(LIBRETRO)
			// The core cannot download anything: tell the user where the
			// missing tool belongs.
			snprintf(message, sizeof message, "%s is not installed. %s. Put it in '%s'.",
				boot_tool, boot_tool_source, (whdbooter_path / boot_tool).string().c_str());
			write_log("WHDBooter - %s\n", message);
			libretro_show_whdboot_message(message);
#elif defined(AMIBERRY_NATIVE_HOST)
			snprintf(message, sizeof message,
				"%s is not installed.\n%s.\nDownload it with App Settings \u2192 WHDLoad, "
				"or the Paths panel's 'Update WHDBooter files' button.",
				boot_tool, boot_tool_source);
			write_log("WHDBooter - %s\n", message);
			// Immediate where the main thread runs this (quick play, a
			// drop); otherwise it waits for the next settings window.
			if (is_mainthread())
				native_host_message(boot_tool, message);
			else
				native_host_message_deferred(message);
#elif defined(__ANDROID__)
			snprintf(message, sizeof message,
				"%s is not installed.\n%s.\nDownload it from App Settings \u2192 WHDLoad.",
				boot_tool, boot_tool_source);
			write_log("WHDBooter - %s\n", message);
			gui_message("%s", message);
#else
			snprintf(message, sizeof message,
				"%s is not installed.\n%s.\nUse the Paths panel's 'Update WHDBooter files' button "
				"or --download-whdboot to download it.", boot_tool, boot_tool_source);
			write_log("WHDBooter - %s\n", message);
			gui_message("%s", message);
#endif
		}
		if (amiberry_options.use_jst_instead_of_whd)
		{
			ensure_executable(whdbooter_path / "JST");
			create_link_or_copy(whdbooter_path / "JST", temp_base / "c" / "JST", "JST");
		}
		else
		{
			ensure_executable(whdbooter_path / "WHDLoad");
			create_link_or_copy(whdbooter_path / "WHDLoad", temp_base / "c" / "WHDLoad", "WHDLoad");
		}

		ensure_executable(whdbooter_path / "host-quit");
		create_link_or_copy(whdbooter_path / "host-quit", temp_base / "c" / "host-quit", "host-quit");
		create_link_or_copy(kickstart_path, temp_base / "devs" / "Kickstarts", "Kickstarts");
	}
#if DEBUG
	// debugging code!
	write_log("WHDBooter - Game: Port 0     : %s  \n", game_detail.port0.c_str());
	write_log("WHDBooter - Game: Port 1     : %s  \n", game_detail.port1.c_str());
	write_log("WHDBooter - Game: Control    : %s  \n", game_detail.control.c_str());
	write_log("WHDBooter - Game: CPU        : %s  \n", game_detail.cpu.c_str());
	write_log("WHDBooter - Game: Blitter    : %s  \n", game_detail.blitter.c_str());
	write_log("WHDBooter - Game: CPU Clock  : %s  \n", game_detail.clock.c_str());
	write_log("WHDBooter - Game: Chipset    : %s  \n", game_detail.chipset.c_str());
	write_log("WHDBooter - Game: JIT        : %s  \n", game_detail.jit.c_str());
	write_log("WHDBooter - Game: CPU Compat : %s  \n", game_detail.cpu_comp.c_str());
	write_log("WHDBooter - Game: Sprite Col : %s  \n", game_detail.sprites.c_str());
	write_log("WHDBooter - Game: Scr Height : %s  \n", game_detail.scr_height.c_str());
	write_log("WHDBooter - Game: Scr Width  : %s  \n", game_detail.scr_width.c_str());
	write_log("WHDBooter - Game: Scr AutoHgt: %s  \n", game_detail.scr_autoheight.c_str());
	write_log("WHDBooter - Game: Scr CentrH : %s  \n", game_detail.scr_centerh.c_str());
	write_log("WHDBooter - Game: Scr CentrV : %s  \n", game_detail.scr_centerv.c_str());
	write_log("WHDBooter - Game: Scr OffsetH: %s  \n", game_detail.scr_offseth.c_str());
	write_log("WHDBooter - Game: Scr OffsetV: %s  \n", game_detail.scr_offsetv.c_str());
	write_log("WHDBooter - Game: Scr LoresFl: %s  \n", game_detail.scr_lores_filtered.c_str());
	write_log("WHDBooter - Game: NTSC       : %s  \n", game_detail.ntsc.c_str());
	write_log("WHDBooter - Game: Fast Ram   : %s  \n", game_detail.fast.c_str());
	write_log("WHDBooter - Game: Z3 Ram     : %s  \n", game_detail.z3.c_str());
	write_log("WHDBooter - Game: CPU Exact  : %s  \n", game_detail.cpu_exact.c_str());

	write_log("WHDBooter - Host: Controller 1   : %s  \n", amiberry_options.default_controller1);
	write_log("WHDBooter - Host: Controller 2   : %s  \n", amiberry_options.default_controller2);
	write_log("WHDBooter - Host: Controller 3   : %s  \n", amiberry_options.default_controller3);
	write_log("WHDBooter - Host: Controller 4   : %s  \n", amiberry_options.default_controller4);
	write_log("WHDBooter - Host: Mouse 1        : %s  \n", amiberry_options.default_mouse1);
	write_log("WHDBooter - Host: Mouse 2        : %s  \n", amiberry_options.default_mouse2);
#endif

	// if we already loaded a .uae config, we don't need to do the below manual setup for hardware
	if (config_loaded)
	{
		write_log("WHDBooter - %s found; ignoring WHD Quickstart setup.\n", uae_config.c_str());
#ifdef __ANDROID__
		// target_cfgfile_load() above reset the preferences before applying the
		// sidecar, dropping the launcher's on-screen keyboard selection. Explicit
		// sidecar lines win (for vkbd_toggle: button name, empty = disabled, or
		// the "default" sentinel); absent keys restore the captured launcher
		// values so the selected keyboard access still applies.
		if (!loaded_config_has_option(prefs, _T("amiberry.vkbd_toggle")))
		{
			write_log("WHDBooter - Sidecar has no vkbd_toggle; restoring Android toggle '%s'\n", android_vkbd_toggle);
			_tcscpy(prefs->vkbd_toggle, android_vkbd_toggle);
		}
		if (!loaded_config_has_option(prefs, _T("amiberry.vkbd_enabled")))
			prefs->vkbd_enabled = android_vkbd_enabled;
		if (!loaded_config_has_option(prefs, _T("amiberry.vkbd_touch_button")))
			prefs->vkbd_touch_button = android_vkbd_touch_button;
#endif
		return;
	}

	//    *** EMULATED HARDWARE ***
	//    SET UNIVERSAL DEFAULTS
	prefs->start_gui = false;

	// DO CHECKS FOR AGA / CD32
	const auto is_aga = _tcsstr(filename, "AGA") != nullptr || strcmpi(game_detail.chipset.c_str(), "AGA") == 0;
	const auto is_cd32 = _tcsstr(filename, "CD32") != nullptr || strcmpi(game_detail.chipset.c_str(), "CD32") == 0;
	const auto is_mt32 = _tcsstr(filename, _T("MT32")) != nullptr || _tcsstr(filename, _T("mt32")) != nullptr;

	const auto chipset_unknown = strcmpi(game_detail.chipset.c_str(), "nul") == 0;
	const auto use_a1200_for_unknown = chipset_unknown && used_slave_auto_detect;

	if (preserve_quickstart_hardware)
	{
		write_log("WHDBooter - Host: preserving Play Quickstart hardware override\n");
	}
	else if (is_aga || is_cd32 || !a600_available || use_a1200_for_unknown)
	{
		write_log("WHDBooter - Host: A1200 ROM selected%s\n",
			use_a1200_for_unknown ? " (no database hardware info, using A1200 as default)" : "");
		built_in_prefs(prefs, 4, A1200_CONFIG, 0, 0);
		prefs->fastmem[0].size = 0x800000;
		_tcscpy(prefs->description, _T("AutoBoot Configuration [WHDLoad] [AGA]"));
	}
	else
	{
		write_log("WHDBooter - Host: A600 ROM selected\n");
		built_in_prefs(prefs, 2, A600_CONFIG, 0, 0);
		_tcscpy(prefs->description, _T("AutoBoot Configuration [WHDLoad]"));
	}

#ifdef __ANDROID__
	// The Android UI can write explicit touch-control preferences before
	// --autoload. built_in_prefs() reapplies target defaults, including the
	// Android fallback that disables touch controls when SDL reports a joystick.
	// Preserve the launcher's explicit choice across the WHDLoad hardware preset.
	prefs->onscreen_joystick = android_onscreen_joystick;
	_tcscpy(prefs->vkbd_toggle, android_vkbd_toggle);
	prefs->vkbd_enabled = android_vkbd_enabled;
	prefs->vkbd_touch_button = android_vkbd_touch_button;
	prefs->vkbd_numpad = android_vkbd_numpad;
	prefs->input_default_onscreen_keyboard = android_input_default_osk;
#endif

	if (is_mt32)
	{
		// Check if we have the MT32 ROMs
		auto mt32_available = midi_emu_available(_T("MT-32"));
		auto cm32_available = midi_emu_available(_T("CM-32L"));
		if (!mt32_available && !cm32_available)
		{
			write_log("MT32/CM32L MIDI Emulation not available (ROMs missing)\n");
		}
		else
		{
			// Enable MIDI output
			_tcscpy(prefs->midioutdev, mt32_available ? "Munt MT-32" : "Munt CM-32L");
		}
	}

	// SET THE WHD BOOTER AND GAME DATA
	write_log("WHDBooter - Host: setting up drives\n");
	set_booter_drives(prefs, filepath);

	// APPLY THE SETTINGS FOR MOUSE/JOYSTICK ETC
	write_log("WHDBooter - Host: setting up controllers\n");
	set_input_settings(prefs, game_detail, is_cd32);
	apply_database_custom_controls(prefs, custom_controls);

	//  SET THE GAME COMPATIBILITY SETTINGS
	// BLITTER, SPRITES, MEMORY, JIT, BIG CPU ETC
	if (preserve_quickstart_hardware)
	{
		write_log("WHDBooter - Host: preserving Play Quickstart compatibility settings\n");
	}
	else
	{
		write_log("WHDBooter - Host: setting up game compatibility settings\n");
		set_compatibility_settings(prefs, game_detail, a600_available, is_aga || is_cd32 || use_a1200_for_unknown);
	}

	write_log("WHDBooter - Host: settings applied\n\n");
}

// The WHDLoad splash phase: see amiberry_whd_splash.h.
static AmiberryWhdSplash whd_splash;

#ifndef LIBRETRO
static AmiberryWhdSplashCrop whd_splash_crop(const uae_prefs& p)
{
	return { p.gfx_auto_crop, p.gfx_manual_crop, p.gfx_manual_crop_width,
		p.gfx_manual_crop_height, p.gfx_horizontal_offset, p.gfx_vertical_offset };
}

// A WHDBooter machine, started by the booter or from a game's own saved
// configuration, boots from the booter's temporary directory.
static bool whd_splash_boots_whdbooter(const uae_prefs& p)
{
	const auto temp = get_whdboot_temp_path();
	for (int i = 0; i < p.mountitems; i++) {
		std::error_code ec;
		if (std::filesystem::equivalent(p.mountconfig[i].ci.rootdir, temp, ec) && !ec)
			return true;
	}
	return false;
}
#endif

void amiberry_whd_splash_reset(const bool restored)
{
	whd_splash.end();
	// libretro presents the crop its own option names, never a fixed one.
#ifndef LIBRETRO
	if (restored || !whdload_prefs.show_splash || !currprefs.gfx_manual_crop
		|| currprefs.gfx_auto_crop || !whd_splash_boots_whdbooter(currprefs))
		return;
	whd_splash.start(whd_splash_crop(changed_prefs));
	force_auto_crop = true;
	write_log("WHDBooter - Splash: auto crop until the machine is taken over\n");
#endif
}

void amiberry_whd_splash_end(const char* reason)
{
	if (whd_splash.end())
		write_log("WHDBooter - Splash over: %s\n", reason);
}

bool amiberry_whd_splash_active()
{
	return whd_splash.active();
}

void amiberry_whd_splash_vsync()
{
#ifndef LIBRETRO
	if (!whd_splash.active())
		return;
	switch (whd_splash.frame(whd_splash_crop(changed_prefs))) {
	case AmiberryWhdSplash::Exit::crop_changed:
		write_log("WHDBooter - Splash over: the crop was changed\n");
		break;
	case AmiberryWhdSplash::Exit::frame_limit:
		write_log("WHDBooter - Splash over: nothing took the machine over in %d frames\n",
			amiberry_whd_splash_frame_limit);
		break;
	case AmiberryWhdSplash::Exit::none:
		break;
	}
#endif
}

void amiberry_whd_splash_file_opened(const char* name)
{
	if (whd_splash.file_opened(name))
		write_log("WHDBooter - Splash: %s opened, waiting for the takeover\n", name);
}

void amiberry_whd_splash_chip_cleared()
{
	// The Kickstart clears both at reset and when it halts; only other code
	// takes the machine over.
	if (!whd_splash.armed() || memory_bank_holds_rom(&get_mem_bank(M68K_GETPC)))
		return;
	if (whd_splash.takeover())
		write_log("WHDBooter - Splash over: the machine was taken over at PC=%08x\n", M68K_GETPC);
}
