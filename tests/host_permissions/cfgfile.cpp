#include "../../src/cfgfile.cpp"
#include "checks.h"

static const uaecptr CFG_GUEST_PARMS = 0xc00000;
static const uaecptr CFG_GUEST_OUT = 0xc00400;
static const uae_u32 CFG_GUEST_OUT_SIZE = 256;

static void cfg_set_native_code(bool active, bool pending)
{
	currprefs.native_code = active;
	changed_prefs.native_code = pending;
}

// Sends a line through the guest trap (uaelib 82).
static uae_u32 cfg_guest_modify(const char *line)
{
	trap_put_string(nullptr, line, CFG_GUEST_PARMS, CFG_GUEST_OUT - CFG_GUEST_PARMS);
	trap_put_byte(nullptr, CFG_GUEST_OUT, 0xaa);
	const uae_u32 result = cfgfile_uaelib_modify(nullptr, 0xffffffff, CFG_GUEST_PARMS, 0, CFG_GUEST_OUT, CFG_GUEST_OUT_SIZE);
	CHECK(trap_get_byte(nullptr, CFG_GUEST_OUT) == 0);
	return result;
}

static void test_cmdline_non_ascii()
{
	TCHAR *words[UAELIB_MAX_PARSE + 1];
	const int count = cmdlineparser("\xc3\xa9 \"caf\xe9 \xff\" \x80\x01z", words, UAELIB_MAX_PARSE);
	CHECK(count == 3);
	CHECK(!_tcscmp(words[0], "\xc3\xa9"));
	CHECK(!_tcscmp(words[1], "caf\xe9 \xff"));
	CHECK(!_tcscmp(words[2], "\x80z"));
	for (int i = 0; i < count; i++)
		xfree(words[i]);
}

static void test_cmdline_shellexec()
{
	const TCHAR *const words[] = { _T("OUT"), _T("other"), _T("res") };
	CHECK(shellexec_flags(0, words) == 0);
	CHECK(shellexec_flags(1, words) == 2);
	CHECK(shellexec_flags(3, words) == 3);

	// Trailing flags must not stall the host parser. It passes no request id,
	// so filesys_shellexecute2() starts nothing.
	TCHAR out[16];
	CHECK(cfgfile_modify(0xffffffff, _T("shellexec host-permissions-noop out res"), 0, out, 16) == 0);
}

static void test_guest_batches()
{
	const bool active = currprefs.native_code;
	const bool pending = changed_prefs.native_code;
	const int floppy_speed = changed_prefs.floppy_speed;
	TCHAR df0[MAX_DPATH];
	_tcscpy(df0, changed_prefs.floppyslots[0].df);
	uae_u8 memory[CFG_GUEST_OUT - CFG_GUEST_PARMS + CFG_GUEST_OUT_SIZE];
	trap_get_bytes(nullptr, memory, CFG_GUEST_PARMS, sizeof memory);

	changed_prefs.floppy_speed = 100;
	_tcscpy(changed_prefs.floppyslots[0].df, _T("media/a.adf"));
	const char *mixed = "floppy_speed 400 floppy0 media/b.adf";

	// No opt-in, a pending enable and a pending revoke all refuse the whole batch.
	const bool denied[][2] = { { false, false }, { false, true }, { true, false } };
	for (const auto &state : denied) {
		cfg_set_native_code(state[0], state[1]);
		CHECK(cfg_guest_modify(mixed) == 13);
		CHECK(changed_prefs.floppy_speed == 100);
		CHECK(!_tcscmp(changed_prefs.floppyslots[0].df, _T("media/a.adf")));
		CHECK(changed_prefs.native_code == state[1]);
	}

	// Emulation settings still apply and leave the pending revoke in place.
	cfg_set_native_code(true, false);
	CHECK(cfg_guest_modify("floppy_speed 200") == 0);
	CHECK(changed_prefs.floppy_speed == 200);
	CHECK(!changed_prefs.native_code);

	cfg_set_native_code(true, true);
	CHECK(cfg_guest_modify(mixed) == 0);
	CHECK(changed_prefs.floppy_speed == 400);
	CHECK(_tcsstr(changed_prefs.floppyslots[0].df, _T("b.adf")) != nullptr);

	// Console commands and the permission itself stay out of reach with opt-in.
	CHECK(cfg_guest_modify("floppy_speed 800 shellexec host-permissions-noop") == 13);
	CHECK(cfg_guest_modify("floppy_speed 800 native_code false") == 13);
	CHECK(changed_prefs.floppy_speed == 400);
	CHECK(changed_prefs.native_code);

	cfg_set_native_code(active, pending);
	changed_prefs.floppy_speed = floppy_speed;
	_tcscpy(changed_prefs.floppyslots[0].df, df0);
	trap_put_bytes(nullptr, memory, CFG_GUEST_PARMS, sizeof memory);
}

void test_guest_config()
{
	test_cmdline_non_ascii();
	test_cmdline_shellexec();
	test_guest_batches();
}
