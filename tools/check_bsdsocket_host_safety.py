#!/usr/bin/env python3
from pathlib import Path
import sys


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src/osdep/bsdsocket_host.cpp"
CORE = ROOT / "src/bsdsocket.cpp"
COMMON = ROOT / "src/osdep/bsdsocket_common.cpp"


def extract_body(text, signature):
	start = text.find(signature)
	if start == -1:
		raise AssertionError(f"missing {signature}")
	brace = text.find("{", start)
	if brace == -1:
		raise AssertionError(f"missing body for {signature}")
	depth = 0
	for pos in range(brace, len(text)):
		if text[pos] == "{":
			depth += 1
		elif text[pos] == "}":
			depth -= 1
			if depth == 0:
				return text[brace + 1:pos]
	raise AssertionError(f"unterminated body for {signature}")


def require(condition, message, failures):
	if not condition:
		failures.append(message)


def main():
	text = SOURCE.read_text()
	posix = text[text.index("#else /* !_WIN32 */"):]
	core = CORE.read_text()
	common = COMMON.read_text()
	failures = []

	cleanup = extract_body(posix, "void host_sbcleanup (SB)")
	wait_pos = cleanup.find("uae_wait_thread")
	close_pipe_pos = cleanup.find("close_pipe")
	require(wait_pos != -1, "POSIX host_sbcleanup must join the worker thread", failures)
	require(close_pipe_pos != -1, "POSIX host_sbcleanup must close the abort pipe", failures)
	require(wait_pos < close_pipe_pos, "POSIX host_sbcleanup must join before closing the abort pipe", failures)
	require("uae_sem_destroy" in cleanup and cleanup.find("uae_sem_destroy") > wait_pos,
		"POSIX host_sbcleanup must destroy the semaphores after joining", failures)
	require("close_socket" not in cleanup,
		"host_sbcleanup must leave closing sockets to the core, which knows which handles are shared", failures)

	# The core closes native handles only after the worker is gone.
	for signature in ("static void free_socketbase", "void bsdlib_reset"):
		body = extract_body(core, signature)
		require(body.find("host_sbcleanup") != -1 and body.find("host_sbcleanup") < body.find("host_closesocketquick"),
			f"{signature} must stop the host workers before closing sockets", failures)

	threadfunc = extract_body(posix, "static int bsdlib_threadfunc")
	case0 = threadfunc[threadfunc.find("case 0:"):threadfunc.find("case 1:")]
	require("uae_sem_destroy(&sb->sem)" not in case0,
		"socket worker must not destroy the semaphore it is waiting on", failures)
	require("uae_sem_post(&sb->completion)" in threadfunc,
		"socket worker must report completion so the guest never reuses buffers it still writes", failures)

	wait_signal = extract_body(posix, "static void unix_wait_signal")
	require("uae_sem_wait(&sb->completion)" in wait_signal,
		"the trap thread must wait for worker completion after a guest signal", failures)

	post_event = extract_body(core, "void bsdsock_post_event")
	require("sd >= sb->dtablesize" in post_event,
		"bsdsock_post_event must bounds-check the Amiga descriptor", failures)

	setsockopt = extract_body(common, "void host_setsockopt")
	require("length < option.length" in setsockopt,
		"host_setsockopt must reject short option buffers before reading them", failures)
	require("trap_valid_address" in setsockopt,
		"host_setsockopt must validate the guest option buffer before reading it", failures)

	getsockopt = extract_body(common, "uae_u32 host_getsockopt")
	require("trap_valid_address" in getsockopt,
		"host_getsockopt must validate the guest result buffer before writing it", failures)
	require("std::min" in getsockopt and "capacity" in getsockopt,
		"host_getsockopt must bound its output by the guest buffer length", failures)

	option = extract_body(posix, "int host_socket_option")
	require("nativeopt < 0" in option,
		"host_socket_option must reject unmapped options before calling the host", failures)

	require("static bool register_socket_events" in posix,
		"register_socket_events must return success/failure to SO_EVENTMASK callers", failures)
	set_event_mask = extract_body(common, "static int set_event_mask")
	require("host_socket_events" in set_event_mask and "previous" in set_event_mask,
		"SO_EVENTMASK registration failures must be reported and roll back the stored mask", failures)

	if failures:
		for failure in failures:
			print(f"FAIL: {failure}")
		return 1

	print("bsdsocket host safety checks passed")
	return 0


if __name__ == "__main__":
	sys.exit(main())
