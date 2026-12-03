#ifndef UAE_BSDSOCKET_HOST_H
#define UAE_BSDSOCKET_HOST_H

/*
 * Interface between the host-independent bsdsocket code (bsdsocket.cpp,
 * bsdsocket_common.cpp, bsdsocket_wait.cpp) and the host adapter in
 * osdep/bsdsocket_host.cpp. The common code owns the guest ABI: option,
 * address and descriptor-set layouts, bounds checks, event masks and
 * WaitSelect. An adapter converts between those and native sockets.
 */

#include "bsdsocket.h"

class bsdsock_guard {
public:
	bsdsock_guard() { locksigqueue(); }
	~bsdsock_guard() { unlocksigqueue(); }
	bsdsock_guard(const bsdsock_guard&) = delete;
	bsdsock_guard &operator=(const bsdsock_guard&) = delete;
};

/* Values here are native integers, except for opaque network-order bytes. */
enum bsdsock_option_kind {
	BSDOPT_INTEGER, BSDOPT_BYTE, BSDOPT_BYTES, BSDOPT_LINGER, BSDOPT_TIMEVAL
};

struct bsdsock_option {
	bsdsock_option_kind kind;
	uae_u32 value[2];
	uae_u8 bytes[MAXADDRLEN];
	unsigned int length;
};

int host_socket_option(TrapContext *ctx, SB, SOCKET_TYPE socket,
	uae_u32 level, uae_u32 name, bsdsock_option *option, bool get);
int host_socket_events(TrapContext *ctx, SB, int sd, SOCKET_TYPE socket,
	int events);

struct bsdsock_address {
	uae_u32 address;
	uae_u16 port;
	uae_u8 family;
};
enum bsdsock_address_operation { BSDADDR_BIND, BSDADDR_LOCAL, BSDADDR_PEER };
bool bsdsock_read_address(TrapContext *ctx, SB, uaecptr address,
	uae_u32 length, bsdsock_address *value);
bool bsdsock_write_address(TrapContext *ctx, SB, uaecptr address,
	uae_u32 capacity, const bsdsock_address *value);
/* Checks the buffer that accept() or recvfrom() return an address in, before
 * the call takes a connection or a datagram. */
bool bsdsock_address_buffer(TrapContext *ctx, SB, uaecptr address,
	uaecptr length_address, uae_u32 *capacity);
int host_socket_address(TrapContext *ctx, SB, SOCKET_TYPE socket,
	bsdsock_address *value, bsdsock_address_operation operation);
int host_socket_error(SOCKET_TYPE socket);
int bsdsock_get_socket_error(SOCKET_TYPE socket);
int bsdsock_poll_socket_error(SOCKET_TYPE socket);
void bsdsock_save_socket_error(SOCKET_TYPE socket, int error);
void bsdsock_forget_socket_error(SOCKET_TYPE socket);

int host_socket_blocking(TrapContext *ctx, SB, SOCKET_TYPE socket, bool blocking);
uae_u32 host_socket_ioctl(TrapContext *ctx, SB, uae_u32 sd, uae_u32 request, uae_u32 arg);

#endif
