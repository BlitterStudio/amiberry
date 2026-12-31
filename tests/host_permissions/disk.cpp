// Run once at the first vertical blank, with guest RAM and devices initialized.
#define DISK_vsync normal_disk_vsync
#include "../../src/disk.cpp"
#undef DISK_vsync
#include "checks.h"

void DISK_vsync()
{
	CHECK(getenv("AMIBERRY_TEST_HOME") != nullptr);
	test_guest_config();
	test_guest_traps();
	test_floppy();
	test_cd();
	test_ide();
	test_filesystem();
	FILE *done = fopen("passed", "w");
	CHECK(done);
	fclose(done);
	std::_Exit(0);
}

void test_floppy()
{
	TCHAR first[MAX_DPATH] = "media/a.adf", second[MAX_DPATH] = "media/b.adf";
	fullpath(first, MAX_DPATH, false);
	fullpath(second, MAX_DPATH, false);
	auto *d = &floppy[0];
	CHECK(drive_insert(d, &currprefs, 0, first, false, false));
	const auto initial = d->crc32;
	size_t len;
	auto *data = save_disk(0, &len, nullptr, true);
	CHECK(drive_insert(d, &currprefs, 0, second, false, false) && d->crc32 != initial);
	savestate_state = STATE_REWIND;
	CHECK(restore_disk(0, data) == data + len);
	CHECK(d->diskfile && d->crc32 == initial);

	CHECK(drive_insert(d, &currprefs, 0, second, false, false));
	savestate_state = STATE_RESTORE;
	currprefs.native_code = changed_prefs.native_code = true;
	CHECK(restore_test_disk(data, len) == data + len);
	CHECK(!d->diskfile && disk_empty(0) && d->dskchange);
	CHECK(!d->newname[0] && !d->dskchange_time && !changed_prefs.floppyslots[0].df[0]);

	// A swapper entry allows A, but cannot override host or saved protection.
	_tcscpy(currprefs.dfxlist[0], first);
	currprefs.floppyslots[0].forcedwriteprotect = true;
	CHECK(restore_test_disk(data, len) == data + len);
	CHECK(d->diskfile && d->crc32 == initial && d->forcedwrprot);
	xfree(data);
	data = save_disk(0, &len, nullptr, true);
	CHECK(drive_insert(d, &currprefs, 0, second, false, false));
	CHECK(restore_test_disk(data, len) == data + len);
	CHECK(d->diskfile && d->crc32 == initial && d->forcedwrprot);
	xfree(data);
	disk_eject(0);
	currprefs.dfxlist[0][0] = 0;
	currprefs.native_code = changed_prefs.native_code = false;
	savestate_state = 0;
}
