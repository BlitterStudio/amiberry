/*
 * Shared Amiga socket ABI conversion. Native layouts stay in the host adapter
 * (osdep/bsdsocket_host.cpp).
 *
 * Derived from WinUAE od-generic/bsdsocket_host.cpp (Stefan Reinauer).
 */
#include "sysconfig.h"
#include "sysdeps.h"

#ifdef BSDSOCKET
#include <algorithm>
#include "options.h"
#include "memory.h"
#include "traps.h"
#include "bsdsocket_host.h"

static int socket_error(TrapContext *ctx, SB, int error)
{
	bsdsocklib_seterrno(ctx, sb, error);
	return -1;
}

static bsdsock_option socket_option(uae_u32 level, uae_u32 name)
{
	bsdsock_option option = {};
	option.kind = BSDOPT_INTEGER;
	option.length = 4;
	if (level == 0xffff && name == 0x80) {
		option.kind = BSDOPT_LINGER;
		option.length = 8;
	} else if (level == 0xffff && (name == 0x1005 || name == 0x1006)) {
		option.kind = BSDOPT_TIMEVAL;
		option.length = 8;
	} else if (level == 0 && (name == 10 || name == 11)) {
		option.kind = BSDOPT_BYTE;
		option.length = 1;
	} else if (level == 0 && (name == 1 || name == 8 || name == 9 ||
		name == 12 || name == 13)) {
		option.kind = BSDOPT_BYTES;
		option.length = name == 9 ? 4 : (name == 12 || name == 13 ? 8 : 0);
	}
	return option;
}

static int set_event_mask(TrapContext *ctx, SB, int sd, SOCKET_TYPE socket, int events)
{
	locksigqueue();
	int previous = sb->ftable[sd] & (REP_ALL | SET_ALL);
	sb->ftable[sd] = (sb->ftable[sd] & ~(REP_ALL | SET_ALL)) |
		events | (previous & (events << 8));
	unlocksigqueue();
	int result = host_socket_events(ctx, sb, sd, socket, events);
	if (result < 0) {
		bsdsock_guard guard;
		sb->ftable[sd] = (sb->ftable[sd] & ~(REP_ALL | SET_ALL)) | previous;
	}
	return result;
}

uae_u32 host_IoctlSocket(TrapContext *ctx, SB, uae_u32 sd, uae_u32 request, uae_u32 arg)
{
	SOCKET_TYPE socket = getsock(ctx, sb, sd + 1);
	if (socket == INVALID_SOCKET)
		return socket_error(ctx, sb, 9); /* EBADF */
	if (request == 0x4004667b || request == 0x8004667c || request == 0x8004667d ||
		request == 0x8004667e || request == 0x4004667f) {
		if (!arg || !trap_valid_address(ctx, arg, 4))
			return socket_error(ctx, sb, 14);
	}
	switch (request) {
	case 0x4004667b: /* FIOGETOWN */
		trap_put_long(ctx, arg, sb->ownertask);
		return 0;
	case 0x8004667c: /* FIOSETOWN */
		sb->ownertask = trap_get_long(ctx, arg);
		return 0;
	case 0x8004667d: /* FIOASYNC */
		return set_event_mask(ctx, sb, sd, socket, trap_get_long(ctx, arg) ? REP_ALL : 0);
	case 0x8004667e: { /* FIONBIO */
		bool blocking = !trap_get_long(ctx, arg);
		if (host_socket_blocking(ctx, sb, socket, blocking) < 0)
			return -1;
		bsdsock_guard guard;
		if (blocking) sb->ftable[sd] |= SF_BLOCKING;
		else sb->ftable[sd] &= ~SF_BLOCKING;
		return 0;
	}
	default:
		return host_socket_ioctl(ctx, sb, sd, request, arg);
	}
}

void host_setsockopt(TrapContext *ctx, SB, uae_u32 sd, uae_u32 level,
	uae_u32 name, uae_u32 address, uae_u32 length)
{
	sb->resultval = -1;
	SOCKET_TYPE socket = getsock(ctx, sb, sd + 1);
	if (socket == INVALID_SOCKET) {
		socket_error(ctx, sb, 9); /* EBADF */
		return;
	}
	bsdsock_option option = socket_option(level, name);
	if (length > MAXADDRLEN || length < option.length) {
		socket_error(ctx, sb, 22); /* EINVAL */
		return;
	}
	if (length && (!address || !trap_valid_address(ctx, address, length))) {
		socket_error(ctx, sb, 14); /* EFAULT */
		return;
	}
	if (option.kind == BSDOPT_BYTES) {
		option.length = length;
		trap_get_bytes(ctx, option.bytes, address, length);
	} else if (option.kind == BSDOPT_BYTE && length < 4) {
		option.value[0] = trap_get_byte(ctx, address);
	} else {
		option.value[0] = trap_get_long(ctx, address);
		if (option.length == 8)
			option.value[1] = trap_get_long(ctx, address + 4);
	}
	if (option.kind == BSDOPT_TIMEVAL &&
		((uae_s32)option.value[0] < 0 || option.value[1] >= 1000000)) {
		socket_error(ctx, sb, 22);
		return;
	}
	if (level == 0xffff && name == 0x2001) {
		sb->resultval = set_event_mask(ctx, sb, sd, socket, option.value[0] & REP_ALL);
	} else {
		sb->resultval = host_socket_option(ctx, sb, socket, level, name, &option, false);
	}
}

uae_u32 host_getsockopt(TrapContext *ctx, SB, uae_u32 sd, uae_u32 level,
	uae_u32 name, uae_u32 address, uae_u32 length_address)
{
	SOCKET_TYPE socket = getsock(ctx, sb, sd + 1);
	if (socket == INVALID_SOCKET)
		return socket_error(ctx, sb, 9); /* EBADF */
	if (!length_address || !trap_valid_address(ctx, length_address, 4))
		return socket_error(ctx, sb, 14);
	uae_u32 capacity = trap_get_long(ctx, length_address);
	if ((uae_s32)capacity < 0)
		return socket_error(ctx, sb, 22);
	bsdsock_option option = socket_option(level, name);
	if (option.kind == BSDOPT_BYTES && !option.length)
		option.length = MAXADDRLEN;
	unsigned int count = (std::min)(capacity, option.length);
	if (count && (!address || !trap_valid_address(ctx, address, count)))
		return socket_error(ctx, sb, 14);
	if (level == 0xffff && name == 0x2001) {
		locksigqueue();
		option.value[0] = sb->ftable[sd] & REP_ALL;
		unlocksigqueue();
	} else if (host_socket_option(ctx, sb, socket, level, name, &option, true) < 0) {
		return -1;
	}
	uae_u8 output[MAXADDRLEN] = {};
	if (option.kind == BSDOPT_BYTES) {
		memcpy(output, option.bytes, option.length);
	} else if (option.kind == BSDOPT_BYTE) {
		output[0] = option.value[0];
	} else {
		for (unsigned int i = 0; i < option.length; i++)
			output[i] = option.value[i / 4] >> (24 - 8 * (i % 4));
	}
	count = (std::min)(capacity, option.length);
	if (count)
		trap_put_bytes(ctx, output, address, count);
	trap_put_long(ctx, length_address, count);
	return 0;
}

bool bsdsock_read_address(TrapContext *ctx, SB, uaecptr address,
	uae_u32 length, bsdsock_address *value)
{
	if (length < 8 || length > MAXADDRLEN) {
		socket_error(ctx, sb, 22);
		return false;
	}
	if (!address || !trap_valid_address(ctx, address, length)) {
		socket_error(ctx, sb, 14);
		return false;
	}
	value->family = trap_get_byte(ctx, address + 1);
	value->port = trap_get_word(ctx, address + 2);
	value->address = trap_get_long(ctx, address + 4);
	return true;
}

bool bsdsock_write_address(TrapContext *ctx, SB, uaecptr address,
	uae_u32 capacity, const bsdsock_address *value)
{
	unsigned int length = (std::min)(capacity, 16U);
	if (length && (!address || !trap_valid_address(ctx, address, length))) {
		socket_error(ctx, sb, 14);
		return false;
	}
	uae_u8 bytes[16] = { 16, value->family,
		(uae_u8)(value->port >> 8), (uae_u8)value->port,
		(uae_u8)(value->address >> 24), (uae_u8)(value->address >> 16),
		(uae_u8)(value->address >> 8), (uae_u8)value->address };
	if (length)
		trap_put_bytes(ctx, bytes, address, length);
	return true;
}

bool bsdsock_address_buffer(TrapContext *ctx, SB, uaecptr address,
	uaecptr length_address, uae_u32 *capacity)
{
	*capacity = 0;
	if (!address)
		return true;
	if (!length_address || !trap_valid_address(ctx, length_address, 4)) {
		socket_error(ctx, sb, 14); /* EFAULT */
		return false;
	}
	*capacity = trap_get_long(ctx, length_address);
	if ((uae_s32)*capacity < 0) {
		socket_error(ctx, sb, 22); /* EINVAL */
		return false;
	}
	const unsigned int length = (std::min)(*capacity, 16U);
	if (length && !trap_valid_address(ctx, address, length)) {
		socket_error(ctx, sb, 14); /* EFAULT */
		return false;
	}
	return true;
}

uae_u32 host_bind(TrapContext *ctx, SB, uae_u32 sd, uae_u32 address,
	uae_u32 length)
{
	SOCKET_TYPE socket = getsock(ctx, sb, sd + 1);
	bsdsock_address value = {};
	if (socket == INVALID_SOCKET)
		return socket_error(ctx, sb, 9); /* EBADF */
	if (!bsdsock_read_address(ctx, sb, address, length, &value))
		return -1;
	return host_socket_address(ctx, sb, socket, &value, BSDADDR_BIND);
}

static uae_u32 socket_name(TrapContext *ctx, SB, uae_u32 sd, uae_u32 address,
	uae_u32 length_address, bsdsock_address_operation operation)
{
	SOCKET_TYPE socket = getsock(ctx, sb, sd + 1);
	if (socket == INVALID_SOCKET)
		return socket_error(ctx, sb, 9); /* EBADF */
	if (!length_address || !trap_valid_address(ctx, length_address, 4))
		return socket_error(ctx, sb, 14);
	uae_u32 capacity = trap_get_long(ctx, length_address);
	if ((uae_s32)capacity < 0)
		return socket_error(ctx, sb, 22);
	bsdsock_address value = {};
	if (host_socket_address(ctx, sb, socket, &value, operation) < 0 ||
		!bsdsock_write_address(ctx, sb, address, capacity, &value))
		return -1;
	trap_put_long(ctx, length_address, 16);
	return 0;
}

uae_u32 host_getsockname(TrapContext *ctx, SB, uae_u32 sd, uae_u32 address,
	uae_u32 length_address)
{
	return socket_name(ctx, sb, sd, address, length_address, BSDADDR_LOCAL);
}

uae_u32 host_getpeername(TrapContext *ctx, SB, uae_u32 sd, uae_u32 address,
	uae_u32 length_address)
{
	return socket_name(ctx, sb, sd, address, length_address, BSDADDR_PEER);
}
#endif
