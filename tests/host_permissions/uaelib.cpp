#include "../../src/uaelib.cpp"
#include "checks.h"

#include <limits.h>

static const uaecptr TRAPS_GUEST_NAME = 0xc00000;
static const uaecptr TRAPS_GUEST_VIEW = 0xc00100;
static const uaecptr TRAPS_GUEST_DATA = 0xc00200;
static const uae_u32 TRAPS_HANDLE = 0x7ffffff0;

static void traps_set_native_code(bool active, bool pending)
{
	currprefs.native_code = active;
	changed_prefs.native_code = pending;
}

static uae_u32 traps_call(uae_u32 trap, uae_u32 arg1, uae_u32 arg2 = 0, uae_u32 arg3 = 0)
{
	return uaelib_demux_common(nullptr, trap, arg1, arg2, arg3, 0, 0);
}

static bool traps_insert_disk(const char *path)
{
	trap_put_string(nullptr, path, TRAPS_GUEST_NAME, 256);
	return traps_call(5, TRAPS_GUEST_NAME, 0) != 0;
}

static bool traps_df0_is(const TCHAR *path)
{
	return !_tcscmp(changed_prefs.floppyslots[0].df, path);
}

static const bool traps_denied[][2] = { { false, false }, { false, true }, { true, false } };

static void test_guest_disk_swap()
{
	TCHAR df0[MAX_DPATH], spare0[MAX_DPATH], spare1[MAX_DPATH];
	_tcscpy(df0, changed_prefs.floppyslots[0].df);
	_tcscpy(spare0, currprefs.dfxlist[0]);
	_tcscpy(spare1, currprefs.dfxlist[1]);
	_tcscpy(currprefs.dfxlist[0], _T("media/a.adf"));
	_tcscpy(currprefs.dfxlist[1], _T("media/b.adf"));

	for (const auto &state : traps_denied) {
		traps_set_native_code(state[0], state[1]);
		CHECK(traps_insert_disk("media/b.adf"));
		CHECK(traps_df0_is(_T("media/b.adf")));
		CHECK(traps_insert_disk(""));
		CHECK(traps_df0_is(_T("")));
		CHECK(traps_insert_disk("media/a.adf"));
		CHECK(!traps_insert_disk("media/drive.hdf"));
		CHECK(traps_df0_is(_T("media/a.adf")));
		CHECK(changed_prefs.native_code == state[1]);
	}
	traps_set_native_code(true, true);
	CHECK(traps_insert_disk("media/drive.hdf"));
	CHECK(traps_df0_is(_T("media/drive.hdf")));

	_tcscpy(changed_prefs.floppyslots[0].df, df0);
	_tcscpy(currprefs.dfxlist[0], spare0);
	_tcscpy(currprefs.dfxlist[1], spare1);
}

static void test_guest_host_sessions()
{
	// A pipe stands in for a host session, so nothing is spawned.
	CHECK(shell_sessions.empty());
	int fds[2];
#ifdef _WIN32
	CHECK(_pipe(fds, 256, _O_BINARY) == 0);
	CHECK(_write(fds[1], "x", 1) == 1);
#else
	CHECK(pipe(fds) == 0);
	CHECK(write(fds[1], "x", 1) == 1);
#endif
	ShellSession session{};
	session.pid = INT_MAX; // no such process
	session.infd = fds[1];
	session.outfd = fds[0];
	shell_sessions[TRAPS_HANDLE] = session;

	// If a guard is missing, "exit" ends at once and the result gives it away.
	trap_put_string(nullptr, "exit", TRAPS_GUEST_NAME, 256);
	trap_put_string(nullptr, "host-permissions-missing", TRAPS_GUEST_VIEW, 256);
	for (const auto &state : traps_denied) {
		traps_set_native_code(state[0], state[1]);
		CHECK(traps_call(88, TRAPS_GUEST_NAME) == 0);
		CHECK(traps_call(89, TRAPS_GUEST_VIEW) == 0);
		CHECK(traps_call(90, TRAPS_GUEST_NAME) == 0);
		CHECK(traps_call(91, TRAPS_HANDLE, TRAPS_GUEST_DATA, 1) == static_cast<uae_u32>(-1));
		CHECK(traps_call(92, TRAPS_HANDLE, TRAPS_GUEST_DATA, 1) == static_cast<uae_u32>(-1));
		CHECK(traps_call(94, TRAPS_HANDLE) == HOST_SHELL_STATUS_INVALID);
		CHECK(traps_call(95, TRAPS_GUEST_NAME) == 0);
		CHECK(traps_call(97, TRAPS_GUEST_NAME, 24, 80) == 0);
		CHECK(shell_sessions.size() == 1);
	}

	traps_set_native_code(true, true);
	CHECK(traps_call(91, TRAPS_HANDLE, TRAPS_GUEST_DATA, 1) == 1);
	CHECK(trap_get_byte(nullptr, TRAPS_GUEST_DATA) == 'x');
#ifdef _WIN32
	// Elsewhere a write first asks for the child's status, and there is none.
	CHECK(traps_call(92, TRAPS_HANDLE, TRAPS_GUEST_DATA, 1) == 1);
#endif

	// Closing stays allowed after a revoke.
	traps_set_native_code(true, false);
	CHECK(traps_call(93, TRAPS_HANDLE) == 1);
	CHECK(shell_sessions.empty());
	CHECK(traps_call(93, TRAPS_HANDLE) == 0);
}

void test_guest_traps()
{
	const bool active = currprefs.native_code;
	const bool pending = changed_prefs.native_code;
	uae_u8 memory[TRAPS_GUEST_DATA - TRAPS_GUEST_NAME + 1];
	trap_get_bytes(nullptr, memory, TRAPS_GUEST_NAME, sizeof memory);

	test_guest_disk_swap();
	test_guest_host_sessions();

	traps_set_native_code(active, pending);
	trap_put_bytes(nullptr, memory, TRAPS_GUEST_NAME, sizeof memory);
}
