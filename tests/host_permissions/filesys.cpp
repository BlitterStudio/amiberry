#include "../../src/filesys.cpp"
#include "checks.h"

static void test_cd_mount()
{
	uae_u8 buf[256] = {}, *dst = buf;
	save_u32(2); // FSYS version
	save_u32(0);
	save_u16(FILESYS_CD);
	save_string("/");
	save_string("CD0");
	save_string("CD");
	save_string("");
	save_u8(0);
	save_u8(1);
	save_u32(0);
	save_u32(0);
	// Empty virtual unit: five pointers, three 64-bit counters, two lock
	// fields and four empty lists.
	for (int i = 0; i < 17; i++)
		save_u32(0);
	cd_unit_offset = MAX_FILESYSTEM_UNITS;
	cd_unit_number = 0;
	currprefs.scsi = true;
	currprefs.automount_cddrives = false;
	restore_filesys(buf, nullptr);
	CHECK(!mountinfo.ui[0].open && !filesys_do_disk_change(0, true));
	currprefs.automount_cddrives = true;
	CHECK(restore_filesys(buf, nullptr) == dst);
	CHECK(is_hardfile(0) == FILESYS_CD && mountinfo.ui[0].readonly);
	CHECK(mountinfo.ui[0].volflags & MYVOLUMEINFO_CDFS);
}

void test_filesystem()
{
	Unit *u = xcalloc(Unit, 1);
	UnitInfo ui{};
	ui.rootdir = my_strdup("vol");
	ui.volname = my_strdup("TestVolume");
	u->rootnode.nname = ui.rootdir;
	u->rootnode.aname = ui.volname;
	u->rootnode.dir = 1;
	u->rootnode.next = u->rootnode.prev = &u->rootnode;
	constexpr uaecptr lockaddr = 0xc00000, nameaddr = 0xc00040;
	trap_put_long(nullptr, lockaddr + 4, 0);
	trap_put_byte(nullptr, nameaddr, 1);
	trap_put_byte(nullptr, nameaddr + 1, 'f');
	int err = 0;
	auto *file = find_aino(nullptr, u, 0, "f", &err);
	CHECK(file && !err && !file->dir);
	CHECK(find_aino(nullptr, u, lockaddr, "f", &err) == file && !err);
	auto *dir = find_aino(nullptr, u, 0, "d", &err);
	CHECK(dir && dir->dir && !err);
	trap_put_long(nullptr, lockaddr + 4, dir->uniq);
	auto *child = find_aino(nullptr, u, lockaddr, "g", &err);
	CHECK(child && !err && child->parent == dir && !child->dir);

	// A stale lock must not silently retarget operations to the root.
	trap_put_long(nullptr, lockaddr + 4, 0x7555);
	CHECK(!find_aino(nullptr, u, lockaddr, "f", &err) && err == ERROR_INVALID_LOCK);
	dpacket packet{};
	packet.packet_data = packet.packet_array;
	put_long_host(packet.packet_data + dp_Arg1, lockaddr >> 2);
	put_long_host(packet.packet_data + dp_Arg2, nameaddr >> 2);
	action_delete_object(nullptr, u, &packet);
	CHECK(GET_PCK_RES1(&packet) == DOS_FALSE && GET_PCK_RES2(&packet) == ERROR_INVALID_LOCK);

	auto reopen = [&](const char *name) {
		uae_u8 buf[256], *dst = buf;
		save_u64(100);
		save_u32(2);
		save_u32(0);
		save_u32(A_FIBF_READ | A_FIBF_WRITE);
		save_u32(5);
		save_u64(file->uniq);
		save_string(name);
		save_u64(2);
		save_u64(5);
		CHECK(restore_key(&ui, u, buf) == dst);
	};
	for (const char *name : { "missing", "d/missing", "missing/f", "d", "../media/a.adf" }) {
		reopen(name);
		CHECK(!u->keys);
	}
	u->ui.readonly = true;
	reopen("f");
	CHECK(u->keys && u->keys->fd && u->keys->file_pos == 2 && u->keys->aino == file);
	free_key(nullptr, u, u->keys);

	auto notify = [&](const char *path, const char *part, const char *full) {
		uae_u8 buf[64], *dst = buf;
		save_u32(123);
		save_string(path);
		CHECK(restore_notify(&ui, u, buf) == dst);
		auto *entry = u->notifyhash[notifyhash(part)];
		CHECK(entry && !strcmp(entry->partname, part) && !strcmp(entry->fullname, full));
	};
	notify("f", "f", "TestVolume:f");
	notify("d/g", "g", "TestVolume:d/g");
	test_cd_mount();
}
