#include "guest_permissions.h"

#include <cassert>
#include <initializer_list>

int main()
{
	using guest_permissions::can_modify;
	const char* tuning[] = { "cachesize", "8192", "compfpu", "true", "cpu_speed", "max" };
	using guest_permissions::native_access;
	assert(!native_access(false, false));
	assert(!native_access(false, true));
	assert(!native_access(true, false));
	assert(native_access(true, true));
	for (bool native : {false, true}) {
		assert(can_modify(tuning, 6, native));
		assert(!can_modify(tuning, 3, native));
		for (const char* key : { "native_code", "NaTiVe_CoDe", "amiberry.NATIVE_CODE", "dbg", "ShellExec" }) {
			const char* batch[] = { "cpu_speed", "max", key, native ? "false" : "true" };
			assert(!can_modify(batch + 2, 2, native));
			assert(!can_modify(batch, 4, native));
		}
	}
	for (const char* setting : { "filesystem", "filesystem2", "hardfile", "hardfile2", "uaehf0",
		"floppy0", "diskimage0", "statefile_save", "AKS_WARP", "unknown" }) {
		const char* batch[] = { "cpu_speed", "max", setting, "true" };
		assert(!can_modify(batch, 4, false));
		assert(can_modify(batch, 4, true));
	}
	const char* paths[] = { "kickstart_rom_file", "/roms/my kick.rom", "floppy0", "/games/disk.adf" };
	assert(!can_modify(paths, 4, false));
	assert(can_modify(paths, 4, true));
	const char* formula[] = { "cpu_speed", "[cpu_speed]" };
	assert(!can_modify(formula, 2, false));

	using guest_permissions::can_insert;
	const char spares[][32] = { "games/disk2.adf", "" };
	const char* slot = "games/disk1.adf";
	assert(can_insert("", slot, spares)); // eject
	assert(can_insert("games/disk1.adf", slot, spares));
	assert(can_insert("games/disk2.adf", slot, spares));
	assert(!can_insert("other/disk1.adf", slot, spares));
	assert(!can_insert("games/DISK2.adf", slot, spares));
	assert(!can_insert("games/disk3.adf", "", spares));
	assert(can_insert("games/disk3.adf", "", spares, true));
	assert(!can_insert("games/disk3.adf", "", spares, native_access(true, false)));
}
