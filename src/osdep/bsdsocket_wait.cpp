/*
 * Shared WaitSelect semantics. Workers only access host-owned snapshots.
 *
 * Derived from WinUAE od-generic/bsdsocket_wait.cpp (Stefan Reinauer).
 */
#include "sysconfig.h"
#include "sysdeps.h"

#ifdef BSDSOCKET
#include <algorithm>
#include <atomic>
#include <vector>
#include "options.h"
#include "memory.h"
#include "traps.h"
#include "bsdsocket_wait.h"

struct socket_wait_request {
	socketbase *base;
	bsdsock_wait *native;
	std::vector<bsdsock_pollfd> fds;
	bsdsock_deadline deadline;
	int result, error;
	std::atomic<bool> finished;	/* set before the worker signals the guest */
};

int bsdsock_wait_until(bsdsock_wait *wait, bsdsock_pollfd *fds,
	unsigned int count, const bsdsock_deadline &deadline, int *error)
{
	int result;
	do {
		result = host_wait_poll(wait, fds, count, deadline.remaining_ms(), error);
	} while (result == -3);
	return result;
}

static int wait_for_sockets(void *argument)
{
	socket_wait_request *request = (socket_wait_request*)argument;
	request->result = bsdsock_wait_until(request->native, request->fds.data(),
		(unsigned int)request->fds.size(), request->deadline, &request->error);
	request->finished = true;
	addtosigqueue(request->base, 0);
	return 0;
}

/* Wait() until the worker finishes, or a break or one of the wanted signals
 * arrives, then stop the worker. The socket signal says little by itself: when
 * another signal ends a call, the worker's own signal can still be on its way
 * and then arrives during a later call. Taking it for completion would cancel
 * that call and report EINTR without a break. */
static uae_u32 wait_for_worker(TrapContext *ctx, SB,
	socket_wait_request *request, uae_thread_id *thread, uae_u32 wanted)
{
	const uae_u32 others = sb->eintrsigs | wanted;
	uae_u32 signals;
	do {
		trap_call_add_dreg(ctx, 0, (1U << sb->signal) | others);
		signals = trap_call_lib(ctx, sb->sysbase, -0x13e); /* Wait */
	} while (!(signals & others) && !request->finished && !trap_cancelled(ctx));
	host_wait_cancel(request->native);
	uae_wait_thread(thread);
	host_wait_destroy(request->native);
	cancelsig(ctx, sb);
	return signals;
}

bool bsdsock_wait_io(TrapContext *ctx, SB, SOCKET_TYPE socket,
	unsigned int events, const bsdsock_deadline &deadline)
{
	socket_wait_request request = {};
	request.base = sb;
	request.deadline = deadline;
	request.fds.push_back({ socket, events, 0, 0 });
	request.native = host_wait_create();
	if (!request.native) {
		bsdsocklib_seterrno(ctx, sb, 12);
		return false;
	}
	uae_thread_id thread;
	if (!uae_start_thread("socket wait", wait_for_sockets, &request, &thread)) {
		host_wait_destroy(request.native);
		bsdsocklib_seterrno(ctx, sb, 12);
		return false;
	}
	uae_u32 signals = wait_for_worker(ctx, sb, &request, &thread, 0);
	sb->eintr = (signals & sb->eintrsigs) != 0;
	if (sb->eintr) {
		trap_call_add_dreg(ctx, 0, signals & sb->eintrsigs);
		trap_call_add_dreg(ctx, 1, signals & sb->eintrsigs);
		trap_call_lib(ctx, sb->sysbase, -0x132);
		bsdsocklib_seterrno(ctx, sb, 4);
		return false;
	}
	if (request.result <= 0) {
		bsdsocklib_seterrno(ctx, sb, request.result == 0 ? 35 :
			(request.error ? request.error : 4));
		return false;
	}
	return true;
}

void host_WaitSelect(TrapContext *ctx, SB, uae_u32 nfds,
	uae_u32 readfds, uae_u32 writefds, uae_u32 exceptfds,
	uae_u32 timeout, uae_u32 signal_address)
{
	sb->resultval = -1;
	if ((uae_s32)nfds < 0) {
		bsdsocklib_seterrno(ctx, sb, 22);
		return;
	}
	nfds = (std::min)(nfds, (uae_u32)sb->dtablesize);
	uae_u32 addresses[] = { readfds, writefds, exceptfds };
	unsigned int words = (nfds + 31) / 32;
	std::vector<uae_u32> input[3], output[3];
	for (int set = 0; set < 3; set++) {
		if (!addresses[set])
			continue;
		if (words && !trap_valid_address(ctx, addresses[set], words * 4)) {
			bsdsocklib_seterrno(ctx, sb, 14);
			return;
		}
		input[set].resize(words);
		output[set].resize(words);
		for (unsigned int word = 0; word < words; word++)
			input[set][word] = trap_get_long(ctx, addresses[set] + word * 4);
	}
	if ((timeout && !trap_valid_address(ctx, timeout, 8)) ||
		(signal_address && !trap_valid_address(ctx, signal_address, 4))) {
		bsdsocklib_seterrno(ctx, sb, 14);
		return;
	}
	socket_wait_request request = {};
	request.base = sb;
	if (timeout) {
		uae_s32 seconds = trap_get_long(ctx, timeout);
		uae_u32 microseconds = trap_get_long(ctx, timeout + 4);
		if (seconds < 0 || microseconds >= 1000000) {
			bsdsocklib_seterrno(ctx, sb, 22);
			return;
		}
		request.deadline = bsdsock_deadline((uae_s64)seconds * 1000000 + microseconds);
	}
	uae_u32 wanted = signal_address ? trap_get_long(ctx, signal_address) : 0;
	uae_u32 signals = 0;
	if (wanted) {
		trap_call_add_dreg(ctx, 0, 0);
		trap_call_add_dreg(ctx, 1, wanted);
		signals = trap_call_lib(ctx, sb->sysbase, -0x132) & wanted;
	}
	if (!signals) {
		for (unsigned int fd = 0; fd < nfds; fd++) {
			unsigned int events = 0;
			for (int set = 0; set < 3; set++)
				if (addresses[set] && (input[set][fd / 32] & (1U << (fd % 32))))
					events |= 1U << set;
			if (events) {
				SOCKET_TYPE socket = getsock(ctx, sb, fd + 1);
				if (socket == INVALID_SOCKET || socket == (SOCKET_TYPE)-2) {
					bsdsocklib_seterrno(ctx, sb, 9);
					return;
				}
				request.fds.push_back({ socket, events, 0, (int)fd });
			}
		}
		/* Preserve the library's immediate no-work return: only a call with
		 * nothing at all to wait for (nfds, timeout and signals all zero)
		 * returns at once. Empty sets with a positive nfds, or a timeout
		 * alone, still wait. */
		if (nfds || timeout || wanted) {
			request.native = host_wait_create();
			if (!request.native) {
				bsdsocklib_seterrno(ctx, sb, 12);
				return;
			}
			uae_thread_id thread;
			if (uae_start_thread("socket select", wait_for_sockets, &request, &thread) == 0) {
				host_wait_destroy(request.native);
				bsdsocklib_seterrno(ctx, sb, 12);
				return;
			}
			signals = wait_for_worker(ctx, sb, &request, &thread, wanted);
		}
	}
	if (signal_address)
		trap_put_long(ctx, signal_address, signals & wanted);
	if (signals & wanted) {
		sb->resultval = 0;
		bsdsocklib_seterrno(ctx, sb, 0);
	} else if (signals & sb->eintrsigs) {
		bsdsocklib_seterrno(ctx, sb, 4);
		trap_call_add_dreg(ctx, 0, signals & sb->eintrsigs);
		trap_call_add_dreg(ctx, 1, signals & sb->eintrsigs);
		trap_call_lib(ctx, sb->sysbase, -0x132);
		return;
	} else if (request.result < 0) {
		bsdsocklib_seterrno(ctx, sb, request.error ? request.error : 4);
		return;
	} else {
		sb->resultval = 0;
		for (const bsdsock_pollfd &fd : request.fds) {
			for (int set = 0; set < 3; set++) {
				if (fd.ready & fd.events & (1U << set)) {
					output[set][fd.descriptor / 32] |= 1U << (fd.descriptor % 32);
					sb->resultval++;
				}
			}
		}
	}
	for (int set = 0; set < 3; set++)
		if (addresses[set])
			for (unsigned int word = 0; word < words; word++)
				trap_put_long(ctx, addresses[set] + word * 4, output[set][word]);
}
#endif
