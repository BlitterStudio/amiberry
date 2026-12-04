#ifndef UAE_BSDSOCKET_WAIT_H
#define UAE_BSDSOCKET_WAIT_H

/*
 * Waiting primitives shared by WaitSelect and the blocking socket calls.
 * Deadlines use a monotonic clock, so a retry after EINTR or a spurious wakeup
 * only waits for the time that is left.
 */

#include <chrono>
#include <climits>
#include "bsdsocket.h"

/* A negative duration means no deadline. Zero means a nonblocking poll. */
class bsdsock_deadline {
	bool infinite;
	std::chrono::steady_clock::time_point end;
public:
	bsdsock_deadline() : bsdsock_deadline(-1) {}
	explicit bsdsock_deadline(uae_s64 microseconds)
		: infinite(microseconds < 0),
		end(std::chrono::steady_clock::now() +
			std::chrono::microseconds(microseconds < 0 ? 0 : microseconds)) {}
	int remaining_ms() const
	{
		if (infinite)
			return -1;
		auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
			end - std::chrono::steady_clock::now()).count();
		if (remaining <= 0)
			return 0;
		return remaining / 1000 >= INT_MAX ? INT_MAX : (int)((remaining + 999) / 1000);
	}
};

enum { BSDPOLL_READ = 1, BSDPOLL_WRITE = 2, BSDPOLL_EXCEPT = 4 };
struct bsdsock_pollfd {
	SOCKET_TYPE socket;
	unsigned int events, ready;
	int descriptor;
};

struct bsdsock_wait;
bsdsock_wait *host_wait_create();
void host_wait_destroy(bsdsock_wait *wait);
void host_wait_cancel(bsdsock_wait *wait);
/* Returns readiness, 0 on timeout, -1 on error, -2 on cancellation,
 * or -3 for a native EINTR. Error numbers use the Amiga ABI. */
int host_wait_poll(bsdsock_wait *wait, bsdsock_pollfd *fds, unsigned int count,
	int milliseconds, int *error);
int bsdsock_wait_until(bsdsock_wait *wait, bsdsock_pollfd *fds,
	unsigned int count, const bsdsock_deadline &deadline, int *error);
bool bsdsock_wait_io(TrapContext *ctx, SB, SOCKET_TYPE socket,
	unsigned int events, const bsdsock_deadline &deadline);

#endif
