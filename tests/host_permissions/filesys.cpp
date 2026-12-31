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

// The guest does not boot again after a restore, so RDB geometry has to come
// from the configured image, not from the state.
static void test_rdb_mount()
{
	uae_u8 block[512] = { 'R', 'D', 'S', 'K' };
	auto put = [&](int offset, uae_u32 value) {
		uae_u8 *dst = block + offset;
		save_u32(value);
	};
	put(4, 64); // checksummed longs
	put(16, 512); // block size
	for (int offset : { 24, 28, 32, 36 })
		put(offset, 0xffffffff); // no bad block, partition, filesystem or init lists
	put(64, 64); // cylinders
	put(68, 16); // sectors
	put(72, 4); // heads
	uae_u32 sum = 0;
	for (int offset = 0; offset < 64 * 4; offset += 4)
		sum += rl(block + offset);
	put(8, 0 - sum);
	FILE *image = fopen("media/rdb.hdf", "wb");
	CHECK(image && fwrite(block, 1, sizeof block, image) == sizeof block);
	CHECK(!fseek(image, 64 * 16 * 4 * 512 - 1, SEEK_SET) && fputc(0, image) == 0);
	CHECK(!fclose(image));

	currprefs.mountitems = 1;
	auto &ci = currprefs.mountconfig[0].ci;
	uci_set_defaults(&ci, true);
	ci.type = UAEDEV_HDF;
	ci.controller_type = HD_CONTROLLER_TYPE_UAE;
	_tcscpy(ci.devname, "DH1");
	_tcscpy(ci.rootdir, "media/rdb.hdf");
	fullpath(ci.rootdir, MAX_DPATH, false);

	UnitInfo saved{};
	saved.hf.ci.blocksize = 512;
	saved.hf.rdbcylinders = 128;
	saved.hf.rdbsectors = 8;
	saved.hf.rdbheads = 2;
	uae_u8 buf[MAX_DPATH + 256] = {}, *dst = buf;
	save_u32(2); // FSYS version
	save_u32(1);
	save_u16(FILESYS_HARDFILE_RDB);
	save_string(ci.rootdir);
	save_string(ci.devname);
	save_string("");
	save_string("");
	save_u8(0);
	save_u8(0);
	save_u32(0);
	save_u32(0);
	dst = save_filesys_hardfile(&saved, dst);
	CHECK(restore_filesys(buf, nullptr) == dst);
	const auto &hfd = mountinfo.ui[1].hf;
	CHECK(mountinfo.ui[1].open && is_hardfile(1) == FILESYS_HARDFILE_RDB);
	CHECK(hfd.rdbcylinders == 64 && hfd.rdbsectors == 16 && hfd.rdbheads == 4);
	currprefs.mountitems = 0;
}

static void drain_native_messages()
{
	while (comm_pipe_has_data(&native2amiga_pending))
		read_comm_pipe_u32_blocking(&native2amiga_pending);
}

// A queued or late message is only accepted by the registration it was sent for.
static void test_notify_registrations(UnitInfo *ui, Unit *u)
{
	constexpr uaecptr nr = 0xc01000;
	dpacket packet{};
	packet.packet_data = packet.packet_array;
	put_long_host(packet.packet_data + dp_Arg1, nr);
	put_long_host(packet.packet_data + dp_Type, ACTION_REMOVE_NOTIFY);
	const uae_u32 first = new_notify(u, my_strdup("TestVolume:n"), nr)->id;
	CHECK(notify_active(u, nr, first));
	u->inhibited = true;
	handle_packet(nullptr, u, &packet, 0, true);
	u->inhibited = false;
	CHECK(GET_PCK_RES1(&packet) == DOS_TRUE);
	CHECK(!notify_active(u, nr, first));

	// The same request memory registered again
	Notify *n = new_notify(u, my_strdup("TestVolume:n"), nr);
	const uae_u32 second = n->id;
	uae_u8 buf[64];
	auto *end = save_notify(ui, buf, n);
	handle_packet(nullptr, u, &packet, 0, false);
	CHECK(GET_PCK_RES1(&packet) == DOS_TRUE && !notify_active(u, nr, second));
	CHECK(restore_notify(ui, u, buf, true) == end);
	CHECK(notify_active(u, nr, second) && !notify_active(u, nr, first));
	action_remove_notify(nullptr, u, &packet);
}

// Freeing one record grants every queued request that no longer collides.
static void test_record_waiters(Unit *u, a_inode *file)
{
	constexpr uaecptr low = 0xc02000, high = 0xc02100;
	Key holder{}, waiter{}, other{};
	holder.aino = waiter.aino = other.aino = file;
	holder.uniq = 1;
	waiter.uniq = 2;
	other.uniq = 3;
	dpacket packet{};
	packet.packet_data = packet.packet_array;
	CHECK(record_lock(u, &packet, &holder, 0, 30, REC_EXCLUSIVE, 0, 0) == 1);
	packet.packet_addr = low;
	CHECK(record_lock(u, &packet, &waiter, 0, 10, REC_EXCLUSIVE, 500, low + 64) == -1);
	packet.packet_addr = high;
	CHECK(record_lock(u, &packet, &other, 20, 10, REC_EXCLUSIVE, 500, high + 64) == -1);
	record_free(nullptr, u, &packet, &holder, 0, 30);
	CHECK(GET_PCK_RES1(&packet) == DOS_TRUE);
	for (uaecptr addr : { low, high }) {
		CHECK(trap_get_long(nullptr, addr + dp_Res1) == DOS_TRUE);
		CHECK(trap_get_long(nullptr, addr + 64 + 4) == 0xfffffffe);
	}
	record_release_key(nullptr, u, &waiter);
	record_release_key(nullptr, u, &other);
	CHECK(!u->lockrecords);
	drain_native_messages();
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
		CHECK(restore_notify(&ui, u, buf, false) == dst);
		CHECK(notify_active(u, 123, 0) && !notify_active(u, 123, 1));
		auto *entry = u->notifyhash[notifyhash(part)];
		CHECK(entry && !strcmp(entry->partname, part) && !strcmp(entry->fullname, full));
	};
	notify("f", "f", "TestVolume:f");
	notify("d/g", "g", "TestVolume:d/g");
	test_notify_registrations(&ui, u);
	test_record_waiters(u, file);
	test_cd_mount();
	test_rdb_mount();
}
