// Run from the repository root on Linux with a linkable static Libretro core
// (build-essential, zlib1g-dev, nlohmann-json3-dev):
//   tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
//   make -C libretro -j8 STATIC_LINKING=1 NO_JIT=1 \
//     OBJDIR="$tmp/obj" NLOHMANN_JSON_INCLUDE=/usr/include \
//     EXTRA_SOURCES=../tests/libretro_controller_content_test.cpp \
//     TARGET="$tmp/core.a" "$tmp/core.a"
//   c++ -Wl,--gc-sections -o "$tmp/test" "$tmp/core.a" -lz -ldl -lm -pthread -lutil
//   mkdir "$tmp/run"
//   (cd "$tmp/run" && env -u AMIBERRY_CONFIG_DIR AMIBERRY_HOME_DIR="$PWD" \
//     HOME="$PWD" XDG_CONFIG_HOME="$PWD" XDG_DATA_HOME="$PWD" ../test)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <libretro.h>
#include "sysdeps.h"
#include "options.h"
#include "memory.h"

namespace {

std::string work_dir;
retro_disk_control_ext_callback disk_control{};
unsigned cd32_device;
unsigned joystick_device;
const char* deadzone = "33";
bool options_updated;
unsigned pad;

void expect(unsigned actual, unsigned expected, const char* message)
{
	if (actual != expected) {
		std::fprintf(stderr, "%s: expected %#x, got %#x\n", message, expected, actual);
		std::exit(EXIT_FAILURE);
	}
}

void expect_image_path(unsigned index, const std::string& expected)
{
	char path[MAX_DPATH];
	expect(disk_control.get_image_path(index, path, sizeof path), true, "disk image path available");
	if (path != expected) {
		std::fprintf(stderr, "disk image %u: expected %s, got %s\n", index, expected.c_str(), path);
		std::exit(EXIT_FAILURE);
	}
}

void write_disk_archive(const std::string& path)
{
	// A stored ZIP with two one-byte members. Disk control lists them by
	// filename; this test does not boot or mount them.
	constexpr char zip[] =
		// Local headers and member data.
		"\x50\x4b\x03\x04\x14\x00\x00\x00\x00\x00\x00\x00\x21\x00\x8d\xef"
		"\x02\xd2\x01\x00\x00\x00\x01\x00\x00\x00\x09\x00\x00\x00"
		"Disk1.adf\0"
		"\x50\x4b\x03\x04\x14\x00\x00\x00\x00\x00\x00\x00\x21\x00\x8d\xef"
		"\x02\xd2\x01\x00\x00\x00\x01\x00\x00\x00\x0a\x00\x00\x00"
		"Disk2#.adf\0"
		// Central directory.
		"\x50\x4b\x01\x02\x14\x00\x14\x00\x00\x00\x00\x00\x00\x00\x21\x00"
		"\x8d\xef\x02\xd2\x01\x00\x00\x00\x01\x00\x00\x00\x09\x00\x00\x00"
		"\x00\x00\x00\x00\x00\x00\x20\x00\x00\x00\x00\x00\x00\x00"
		"Disk1.adf"
		"\x50\x4b\x01\x02\x14\x00\x14\x00\x00\x00\x00\x00\x00\x00\x21\x00"
		"\x8d\xef\x02\xd2\x01\x00\x00\x00\x01\x00\x00\x00\x0a\x00\x00\x00"
		"\x00\x00\x00\x00\x00\x00\x20\x00\x00\x00\x28\x00\x00\x00"
		"Disk2#.adf"
		"\x50\x4b\x05\x06\x00\x00\x00\x00\x02\x00\x02\x00\x6f\x00\x00\x00"
		"\x51\x00\x00\x00\x00\x00";
	std::ofstream out(path, std::ios::binary);
	out.write(zip, sizeof zip - 1);
	out.close();
	expect(out.good(), true, "write disk archive fixture");
}

bool environment(unsigned cmd, void* data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_CONTENT_DIRECTORY:
		*static_cast<const char**>(data) = work_dir.c_str();
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *static_cast<const retro_pixel_format*>(data) == RETRO_PIXEL_FORMAT_XRGB8888;
	case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
		disk_control = *static_cast<const retro_disk_control_ext_callback*>(data);
		return true;
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO: {
		const auto& port = *static_cast<const retro_controller_info*>(data);
		for (unsigned i = 0; i < port.num_types; ++i) {
			const auto& device = port.types[i];
			if (std::strcmp(device.desc, "CD32 Pad") == 0)
				cd32_device = device.id;
			else if (std::strcmp(device.desc, "Joystick") == 0)
				joystick_device = device.id;
		}
		return true;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		auto& var = *static_cast<retro_variable*>(data);
		var.value = nullptr;
		if (std::strcmp(var.key, "amiberry_model") == 0)
			var.value = "CD32";
		else if (std::strcmp(var.key, "amiberry_port0_device") == 0)
			var.value = "mouse";
		else if (std::strcmp(var.key, "amiberry_port1_device") == 0)
			var.value = "joystick";
		else if (std::strcmp(var.key, "amiberry_joyport_order") == 0)
			var.value = "auto";
		else if (std::strcmp(var.key, "amiberry_joy_deadzone") == 0)
			var.value = deadzone;
		return var.value != nullptr;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*static_cast<bool*>(data) = options_updated;
		options_updated = false;
		return true;
	default:
		return false;
	}
}

constexpr uaecptr ciaa_pra = 0xbfe001;
constexpr uaecptr ciaa_ddra = 0xbfe201;
constexpr uaecptr potgor = 0xdff016;
constexpr uaecptr potgo = 0xdff034;

unsigned port1_serial()
{
	// Same register sequence as ipc_joystick_live_test.py: charging P5
	// resets the shifter; then pull P5 low and clock the active-low bits.
	put_word(potgo, 0xff00);
	for (int i = 0; i < 8; ++i)
		get_word(potgor);
	put_byte(ciaa_pra, 0x02);
	put_byte(ciaa_ddra, 0x80);
	put_word(potgo, 0x2f00);
	for (int i = 0; i < 8; ++i)
		get_word(potgor);
	unsigned packet = 0;
	for (unsigned bit = 0; bit < 9; ++bit) {
		if (get_word(potgor) & 0x4000)
			packet |= 1U << bit;
		put_byte(ciaa_pra, 0x82);
		put_byte(ciaa_pra, 0x02);
	}
	put_byte(ciaa_ddra, 0);
	return packet;
}

void expect_cd32_play(const char* message)
{
	pad = 1U << RETRO_DEVICE_ID_JOYPAD_START;
	retro_run();
	expect(port1_serial(), 0xbf, message); // Play is bit 6; CD32 ID is bits 7–8.
	pad = 0;
	retro_run();
	expect(port1_serial(), 0xff, "released CD32 Play and unchanged pad ID");
}

void check_savestate_preflight()
{
	constexpr unsigned address = 0x1000;
	// The idle ROM leaves the boot ROM mapped over low addresses.
	auto* chip_ram = static_cast<uint8_t*>(retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
	expect(chip_ram && retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) > address, true,
		"the frontend can access the guest's chip RAM");
	chip_ram[address] = 0x5a;
	std::vector<uint8_t> state(retro_serialize_size());
	expect(retro_serialize(state.data(), state.size()), true, "serialize a running guest");

	// Strip the optional CONF and LOG chunks and keep the first END, as
	// older tools did; a frontend can still hand back a padded buffer.
	constexpr uint8_t end[] = {'E', 'N', 'D', ' ', 0, 0, 0, 8};
	size_t first_end = 0;
	for (size_t pos = 0; state.size() - pos >= sizeof end;) {
		if (!std::memcmp(state.data() + pos, end, sizeof end)) {
			first_end = pos + sizeof end;
			break;
		}
		const auto* len = state.data() + pos + 4;
		const auto size = (uint32_t(len[0]) << 24) | (uint32_t(len[1]) << 16)
			| (uint32_t(len[2]) << 8) | uint32_t(len[3]);
		const size_t chunk = size_t(size) + 4 - (size & 3);
		if (size <= 12 || chunk > state.size() - pos)
			break;
		pos += chunk;
	}
	expect(first_end != 0, true, "find the first END in the saved state");
	std::vector<uint8_t> stripped(state.begin(), state.begin() + first_end);
	stripped.resize(first_end + 257);
	chip_ram[address] = 0x83;
	expect(retro_unserialize(stripped.data(), stripped.size()), true, "accept a padded first-END state");

	constexpr char malformed[] = "ASF ";
	expect(retro_unserialize(malformed, sizeof malformed - 1), false, "refuse an incomplete state");
	std::vector<uint8_t> external(state.begin(), state.begin() + first_end);
	constexpr char conf[] = "hardfile2=rw,DH0:/amiberry-ios-hdf/test/disk.hdf,32,1,2,512,0,,uae0\n";
	constexpr uint8_t chunk_header[] = {'C', 'O', 'N', 'F', 0, 0, 0, 12 + sizeof conf, 0, 0, 0, 0};
	external.insert(external.end(), chunk_header, chunk_header + sizeof chunk_header);
	external.insert(external.end(), conf, conf + sizeof conf);
	external.resize(external.size() + 257);
	expect(retro_unserialize(external.data(), external.size()), false, "refuse external HDF metadata after the first END");

	std::vector<uint8_t> pending(stripped.size());
	expect(retro_serialize(pending.data(), pending.size()), true, "serialize the queued restore");
	expect(pending == stripped, true, "both rejected loads left the original state queued");
	for (int i = 0; i < 3; ++i)
		retro_run();
	chip_ram = static_cast<uint8_t*>(retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
	expect(chip_ram != nullptr, true, "the guest still exposes chip RAM after restore");
	expect(chip_ram[address], 0x5a, "apply the original queued state to the guest");
}

} // namespace

int main()
{
	work_dir = std::filesystem::current_path().string();
	const auto rom_path = work_dir + "/idle.rom";
	const auto config_path = work_dir + "/game.UAE";
	{
		// Reset vectors, then MOVE #$2700,SR; BRA * in ROM. No guest program
		// touches the joystick registers between frontend frames.
		constexpr unsigned char boot[] = {
			0x00, 0x07, 0xf0, 0x00, 0x00, 0xf8, 0x00, 0x08,
			0x46, 0xfc, 0x27, 0x00, 0x60, 0xfe
		};
		std::ofstream rom(rom_path, std::ios::binary);
		rom.write(reinterpret_cast<const char*>(boot), sizeof boot);
		rom.seekp(512 * 1024 - 1);
		rom.put('\0');
		rom.close();
		expect(rom.good(), true, "write synthetic idle ROM");
	}
	{
		std::ofstream config(config_path);
		config << "config_version=8.5.0\nconfig_hardware=true\nconfig_host=true\n"
			"chipset_compatible=A500\nchipset=ocs\ncpu_model=68000\n"
			"cd32cd=false\ncd32c2p=false\ncd32nvram=false\n"
			"ntsc=true\nuse_gui=yes\njoyport1mode=djoy\nkickstart_rom_file=" << rom_path << '\n';
		config.close();
		expect(config.good(), true, "write uppercase .UAE fixture");
	}

	retro_set_environment(environment);
	retro_set_video_refresh([](const void*, unsigned, unsigned, size_t) {});
	retro_set_audio_sample_batch([](const int16_t*, size_t frames) { return frames; });
	retro_set_input_poll([] {});
	retro_set_input_state([](unsigned port, unsigned device, unsigned, unsigned id) -> int16_t {
		return port == 0 && device == RETRO_DEVICE_JOYPAD && ((pad >> id) & 1);
	});
	retro_init();
	expect(disk_control.get_num_images != nullptr, true, "disk-control interface advertised");
	expect(cd32_device != 0 && joystick_device != 0 && cd32_device != joystick_device,
		true, "frontend port 0 advertises both controller subtypes");
	retro_set_controller_port_device(0, cd32_device);
	const retro_game_info content{config_path.c_str(), nullptr, 0, nullptr};
	expect(retro_load_game(&content), true, "load .UAE with CD32 selected in core options");
	expect(disk_control.get_num_images(), 0, "configuration is not a disk-control image");
	for (int i = 0; i < 3; ++i)
		retro_run();
	expect(retro_get_region(), RETRO_REGION_NTSC, "configuration applied its NTSC preference");
	expect(currprefs.start_gui, false, "core stays headless even when configuration requests GUI");
	expect(currprefs.cdslots[0].name[0], 0, "configuration was not mounted as a CD image");
	expect(disk_control.get_num_images(), 0, "no configuration image after boot");
	expect_cd32_play("saved frontend CD32 selection reaches the Amiga port at boot");

	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	retro_run();
	expect(port1_serial(), 0x1ff, "generic RetroPad uses the standard joystick from the configuration");

	put_byte(ciaa_ddra, 0);
	pad = 1U << RETRO_DEVICE_ID_JOYPAD_B;
	retro_run();
	expect(get_byte(ciaa_pra) & 0xc0, 0x40, "frontend 0 fire goes to Amiga 1, not Amiga 0");
	pad = 0;
	retro_run();

	retro_set_controller_port_device(0, cd32_device);
	expect_cd32_play("frontend 0 CD32 Play reaches Amiga 1's serial pad after live change");
	deadzone = "40";
	options_updated = true;
	expect_cd32_play("CD32 subtype survives dirty core options");
	expect(currprefs.input_joystick_deadzone, 40, "dirty joystick deadzone was applied");

	retro_set_controller_port_device(0, joystick_device);
	retro_run();
	expect(port1_serial(), 0x1ff, "explicit Joystick removes the CD32 serial pad");

	retro_unload_game();

	{
		std::ofstream config(config_path, std::ios::app);
		config << "joyport1mode=cd32joy\n";
		config.close();
		expect(config.good(), true, "configure the Amiga joystick port for CD32");
	}
	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	expect(retro_load_game(&content), true, "load a configuration that requests a CD32 pad");
	for (int i = 0; i < 3; ++i)
		retro_run();
	expect_cd32_play("generic RetroPad uses the configured CD32 pad");
	retro_set_controller_port_device(0, joystick_device);
	retro_run();
	expect(port1_serial(), 0x1ff, "explicit Joystick overrides the configured CD32 pad");
	check_savestate_preflight();
	retro_unload_game();

	const auto archive_path = work_dir + "/A1200.rar#favorites.zip";
	write_disk_archive(archive_path);
	const auto selected_path = archive_path + "#Disk2#.adf";
	const retro_game_info selected_member{selected_path.c_str(), nullptr, 0, nullptr};
	expect(retro_load_game(&selected_member), true, "load selected member from ZIP with .rar# in its name");
	expect(disk_control.get_num_images(), 2, "ZIP with .rar# in its name lists both disks");
	expect(disk_control.get_image_index(), 1, "select the browsed second disk");
	expect_image_path(0, archive_path + "/Disk1.adf");
	expect_image_path(1, archive_path + "/Disk2#.adf");
	retro_unload_game();

	const auto plain_archive_path = work_dir + "/favorites.ZIP";
	write_disk_archive(plain_archive_path);
	const retro_game_info plain_archive{plain_archive_path.c_str(), nullptr, 0, nullptr};
	expect(retro_load_game(&plain_archive), true, "load plain uppercase .ZIP");
	expect(disk_control.get_num_images(), 2, "plain ZIP lists both disks");
	expect(disk_control.get_image_index(), 0, "plain ZIP defaults to the first disk");
	expect_image_path(1, plain_archive_path + "/Disk2#.adf");
	expect(disk_control.replace_image_index(1, &selected_member), true, "replace disk with a browsed archive member");
	expect_image_path(1, archive_path + "/Disk2#.adf");
	retro_unload_game();

	retro_deinit();
	std::puts("Libretro controller, .UAE and ZIP content regressions passed");
}
