#include "../../src/gayle.cpp"
#include "checks.h"

void test_ide()
{
	currprefs.cs_ide = IDE_A600A1200;
	currprefs.mountitems = 1;
	auto& ci = currprefs.mountconfig[0].ci;
	uci_set_defaults(&ci, true);
	ci.type = UAEDEV_HDF;
	ci.controller_type = HD_CONTROLLER_TYPE_IDE_AUTO;
	ci.controller_unit = 0;
	ci.blocksize = 512;
	ci.readonly = false;
	_tcscpy(ci.rootdir, "media/drive.hdf");
	fullpath(ci.rootdir, MAX_DPATH, false);
	gayle_add_ide_unit(0, &ci, nullptr);
	initide();
	auto *disk = idedrive[0];
	CHECK(ide_isdrive(disk) && !disk->hdhfd.hfd.ci.readonly);
	disk->hdhfd.cyls = 128;
	disk->hdhfd.heads = 2;
	disk->hdhfd.secspertrack = 16;
	disk->regs.ide_nsector = 8;
	disk->regs.ide_nsector2 = 9;
	disk->regs.ide_sector = 10;
	disk->regs.ide_lcyl = 11;
	disk->regs.ide_hcyl2 = 12;
	size_t len;
	auto *data = save_gayle_ide(0, &len, nullptr);
	CHECK(data);
	uae_u8 *src = data;
	CHECK(restore_u32() == 0);
	restore_u64();
	auto *key = restore_string();
	CHECK(!strcmp(key, "./media/drive.hdf"));
	xfree(key);

	// No FSYC record to clear the live drive before this IDE record.
	savestate_state = STATE_RESTORE;
	const auto original = ci;
	_tcscpy(ci.rootdir, "media/other.hdf");
	fullpath(ci.rootdir, MAX_DPATH, false);
	CHECK(restore_gayle_ide(data) == data + len);
	initide();
	CHECK(!ide_isdrive(disk) && disk->pair == idedrive[1]);

	ci = original;
	ci.readonly = true;
	ci.bootpri = -3;
	CHECK(restore_gayle_ide(data) == data + len);
	initide();
	CHECK(ide_isdrive(disk) && disk->hdhfd.hfd.ci.readonly);
	CHECK(disk->hdhfd.hfd.ci.bootpri == -3);
	CHECK(disk->hdhfd.cyls == 128 && disk->hdhfd.heads == 2 && disk->hdhfd.secspertrack == 16);
	CHECK(disk->regs.ide_nsector == 8 && disk->regs.ide_nsector2 == 9);
	CHECK(disk->regs.ide_sector == 10 && disk->regs.ide_lcyl == 11 && disk->regs.ide_hcyl2 == 12);
	xfree(data);

	data = save_gayle_ide(0, &len, nullptr);
	ci.readonly = false;
	savestate_state = STATE_REWIND;
	CHECK(restore_gayle_ide(data) == data + len);
	initide();
	CHECK(ide_isdrive(disk) && disk->hdhfd.hfd.ci.readonly && !ci.readonly);
	xfree(data);
	gayle_free_units();
	currprefs.mountitems = 0;
	savestate_state = 0;
}
