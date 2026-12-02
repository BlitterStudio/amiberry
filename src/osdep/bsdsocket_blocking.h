#pragma once

/*
 * Waiting helpers for the POSIX bsdsocket emulation's blocking calls.
 *
 * bsdthr_blockingstuff() runs every blocking Amiga call on a non-blocking
 * host socket and waits in poll(), so the kernel never applies the
 * SO_RCVTIMEO/SO_SNDTIMEO the guest stored on the host socket. These helpers
 * apply those timeouts the way BSD stacks (and Roadshow) do: recv() obeys
 * SO_RCVTIMEO, send() obeys SO_SNDTIMEO, and connect()/accept() wait without
 * a limit. A zero timeout means wait forever.
 */

#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <cerrno>
#include <chrono>

namespace bsdsock_blocking {

using wait_clock = std::chrono::steady_clock;

enum class direction { none, receive, send };

enum class wait_result { ready, aborted, timed_out, error };

/* Returns true and sets deadline when fd carries a non-zero timeout for dir. */
inline bool socket_deadline(int fd, direction dir, wait_clock::time_point start, wait_clock::time_point& deadline)
{
	if (dir == direction::none)
		return false;
	timeval tv{};
	socklen_t len = sizeof(tv);
	const int option = dir == direction::receive ? SO_RCVTIMEO : SO_SNDTIMEO;
	if (getsockopt(fd, SOL_SOCKET, option, &tv, &len) != 0)
		return false;
	if (tv.tv_sec <= 0 && tv.tv_usec <= 0)
		return false;
	deadline = start + std::chrono::seconds(tv.tv_sec) + std::chrono::microseconds(tv.tv_usec);
	return true;
}

/*
 * Waits until fd is readable (want_read) or writable, abort_fd is readable,
 * or the deadline passes. Without a deadline the wait is unbounded. Signal
 * interruptions are retried with the time that is left. On error, errno holds
 * poll()'s error. poll() has no FD_SETSIZE limit, unlike select().
 */
inline wait_result wait_for_socket(int fd, int abort_fd, bool want_read, const wait_clock::time_point* deadline)
{
	for (;;) {
		pollfd fds[2] = {};
		fds[0].fd = fd;
		fds[0].events = want_read ? POLLIN : POLLOUT;
		fds[1].fd = abort_fd;
		fds[1].events = POLLIN;

		int timeout = -1;
		if (deadline) {
			auto left = std::chrono::duration_cast<std::chrono::microseconds>(*deadline - wait_clock::now());
			if (left.count() < 0)
				left = std::chrono::microseconds(0);
			/* round up so the wait never ends before the deadline */
			const long long ms = (left.count() + 999) / 1000;
			timeout = ms > 0x7fffffff ? 0x7fffffff : static_cast<int>(ms);
		}

		const int num = poll(fds, 2, timeout);
		if (num < 0) {
			if (errno == EINTR)
				continue;
			return wait_result::error;
		}
		if (num == 0)
			return wait_result::timed_out;
		if (fds[1].revents)
			return wait_result::aborted;
		if (fds[0].revents & POLLNVAL) {
			errno = EBADF;
			return wait_result::error;
		}
		/* A hangup or socket error is reported as ready: the retry sees it. */
		return wait_result::ready;
	}
}

} // namespace bsdsock_blocking
