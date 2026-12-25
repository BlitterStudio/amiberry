/*
 * UAE - The Un*x Amiga Emulator
 *
 * bsdsocket.library emulation - Unix
 *
 * Copyright 2000-2001 Carl Drougge <carl.drougge@home.se> <bearded@longhaired.org>
 * Copyright 2003-2005 Richard Drummond
 * Copyright 2004      Jeff Shepherd
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "sysconfig.h"
#include "sysdeps.h"

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include <iphlpapi.h>
#endif
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <map>
#include <string>
#include <vector>

#include "options.h"
#include "memory.h"
#include "newcpu.h"
#include "autoconf.h"
#include "traps.h"
#include "threaddep/thread.h"
#include "native2amiga.h"
#include "bsdsocket.h"
#include "bsdsocket_host.h"
#include "bsdsocket_wait.h"
#include "bsdsocket_netdb.h"
#ifdef PICASSO96
#include "picasso96.h"
#endif

// Verbose per-call tracing. Gated behind the shared bsdsocket log flag
// (log_bsd, off by default; see ISBSDTRACE/BSDTRACE in bsdsocket.h). Genuine
// errors and warnings keep using write_log() directly. Without this gate the
// host bsdsocket layer floods the log on every socket operation (issue #2122).
#define BSDLOG(...) do { if (log_bsd) { write_log(__VA_ARGS__); } } while (0)

#ifdef _WIN32
/*
 * WinUAE-derived native Windows bsdsocket implementation
 *
 * Uses WSAAsyncSelect + hidden HWND for async socket event notification,
 * worker threads for DNS lookups, a shared poll abstraction for WaitSelect
 * and blocking waits, and a recursive lock for the signal queue.
 *
 * Based on WinUAE od-win32/bsdsock.cpp
 * Copyright 1997,98 Mathias Ortmann
 * Copyright 1999,2000 Brian King
 */

struct bsdsock_host_data {
	unsigned int *messages;
};

/* Winsock retains terminal TCP errors even after SO_ERROR is read. BSD
 * consumes them. Keep this separate from asynchronous event delivery. */
static std::map<SOCKET, int> reported_stream_errors;

static void forget_windows_socket_error(SOCKET s)
{
	bsdsock_guard guard;
	reported_stream_errors.erase(s);
	bsdsock_forget_socket_error(s);
}

int rawsockets = 0;
static int hWndSelector = 0; /* Set this to zero to get hSockWnd */
static HWND hAmigaSockWnd;

struct threadargs {
	struct socketbase *sb;
	uae_u32 args1;
	uae_u32 args2;
	uae_u32 args3;
	int args3i;
	long args4;
	uae_char buf[MAXGETHOSTSTRUCT];
	int wscnt;
};

#define MAX_GET_THREADS 64

struct bsdsockdata {
	HWND hSockWnd;
	HANDLE hSockThread;
	HANDLE hSockReq;
	HANDLE hSockReqHandled;
	CRITICAL_SECTION SockThreadCS;
	unsigned int threadid;
	WSADATA wsbData;

	volatile HANDLE hGetThreads[MAX_GET_THREADS];
	volatile struct threadargs *threadGetargs[MAX_GET_THREADS];
	volatile int threadGetargs_inuse[MAX_GET_THREADS];
	volatile HANDLE hGetEvents[MAX_GET_THREADS];
	volatile HANDLE hGetEvents2[MAX_GET_THREADS];


	struct socketbase *asyncsb[MAXPENDINGASYNC];
	SOCKET asyncsock[MAXPENDINGASYNC];
	uae_u32 asyncsd[MAXPENDINGASYNC];
	int asyncindex;
};

static struct bsdsockdata *bsd;
static int threadindextable[MAX_GET_THREADS];

static unsigned int __stdcall sock_thread(void *);

#define THREAD(func,arg) (HANDLE)_beginthreadex(NULL, 0, func, arg, 0, &bsd->threadid)
#define THREADEND(result) _endthreadex(result)

#define SETERRNO bsdsocklib_seterrno(ctx, sb, WSAGetLastError() - WSABASEERR)
#define SETHERRNO bsdsocklib_setherrno(ctx, sb, WSAGetLastError() - WSABASEERR)
#define WAITSIGNAL waitsig(ctx, sb)

#define SETSIGNAL addtosigqueue(sb,0)
#define CANCELSIGNAL cancelsig(ctx, sb)

#define FIOSETOWN _IOW('f', 124, long)   /* set owner (struct Task *) */
#define FIOGETOWN _IOR('f', 123, long)   /* get owner (struct Task *) */

#define _IOWR(x,y,t)     (IOC_OUT|IOC_IN|(((long)(t)&IOCPARM_MASK)<<16)|((x)<<8)|(y))

#define SIOCGIFADDR		_IOWR('i', 33, 16)		/* get ifnet address */
#define SIOCGIFFLAGS	_IOWR('i', 17, 32)		/* get ifnet flags */
#define SIOCGIFBRDADDR	_IOWR('i', 35, 16)		/* get broadcast addr */
#define SIOCGIFCONF		_IOWR('i', 36, 8)		/* get ifnet list */
#define SIOCGIFNETMASK	_IOWR('i', 37, 16)		/* get net addr mask */
#define SIOCGIFMETRIC	_IOWR('i', 23, 32)		/* get IF metric */
#define SIOCGIFMTU		_IOWR('i', 51, 32)		/* get IF mtu */
#define SIOCGIFPHYS		_IOWR('i', 53, 32)		/* get IF wire */

#define BEGINBLOCKING if (sb->ftable[sd - 1] & SF_BLOCKING) sb->ftable[sd - 1] |= SF_BLOCKINGINPROGRESS
#define ENDBLOCKING sb->ftable[sd - 1] &= ~SF_BLOCKINGINPROGRESS

static LRESULT CALLBACK SocketWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

#define PREPARE_THREAD EnterCriticalSection(&bsd->SockThreadCS)
#define TRIGGER_THREAD { SetEvent(bsd->hSockReq); WaitForSingleObject(bsd->hSockReqHandled, INFINITE); LeaveCriticalSection(&bsd->SockThreadCS); }

#define SOCKVER_MAJOR 2
#define SOCKVER_MINOR 2

#define SF_RAW_RAW		0x10000000
#define SF_RAW_UDP		0x08000000
#define SF_RAW_RUDP		0x04000000
#define SF_RAW_RICMP	0x02000000
#define SF_RAW_HDR		0x01000000

#if 0
typedef	struct ip_option_information {
	u_char Ttl;		/* Time To Live (used for traceroute) */
	u_char Tos; 	/* Type Of Service (usually 0) */
	u_char Flags; 	/* IP header flags (usually 0) */
	u_char OptionsSize; /* Size of options data (usually 0, max 40) */
	u_char FAR *OptionsData;   /* Options data buffer */
} IPINFO, *PIPINFO, FAR *LPIPINFO;
#endif

static void bsdsetpriority (HANDLE thread)
{
	int pri = THREAD_PRIORITY_NORMAL;
	SetThreadPriority(thread, pri);
}

static int mySockStartup(void)
{
	int result = 0;
	SOCKET dummy;

	if (!bsd) {
		bsd = xcalloc (struct bsdsockdata, 1);
		if (!bsd) {
			return 0;
		}
		for (int i = 0; i < MAX_GET_THREADS; i++)
			threadindextable[i] = i;
	}
	if (WSAStartup (MAKEWORD (SOCKVER_MAJOR, SOCKVER_MINOR), &bsd->wsbData)) {
		DWORD lasterror = WSAGetLastError();
		if (lasterror == WSAVERNOTSUPPORTED)
			write_log(_T("BSDSOCK: ERROR - Winsock 2.2 or higher required\n"));
		else
			write_log (_T("BSDSOCK: ERROR - Unable to initialize Windows socket layer! Error code: %d\n"), lasterror);
		return 0;
	}

	write_log(_T("BSDSOCK: using %s\n"), bsd->wsbData.szDescription);
	if((dummy = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)) != INVALID_SOCKET)  {
		closesocket(dummy);
		result = 1;
	} else {
		write_log (_T("BSDSOCK: ERROR - WSPStartup/NSPStartup failed! Error code: %d\n"),
			WSAGetLastError());
		result = 0;
	}

	return result;
}

int init_socket_layer (void)
{
	int result = 0;

	if (bsd)
		return -1;
	deinit_socket_layer ();
	if (currprefs.socket_emu) {
		if((result = mySockStartup())) {
			if (!bsd)
				return 0;
			if(bsd->hSockThread == NULL) {
				WNDCLASS wc;    // Set up an invisible window and dummy wndproc

				InitializeCriticalSection(&bsd->SockThreadCS);
				bsd->hSockReq = CreateEvent(NULL, FALSE, FALSE, NULL);
				bsd->hSockReqHandled = CreateEvent(NULL, FALSE, FALSE, NULL);

				wc.style = CS_BYTEALIGNCLIENT | CS_BYTEALIGNWINDOW;
				wc.lpfnWndProc = SocketWindowProc;
				wc.cbClsExtra = 0;
				wc.cbWndExtra = 0;
				wc.hInstance = GetModuleHandle(NULL);
				wc.hIcon = NULL;
				wc.hCursor = LoadCursor (NULL, IDC_ARROW);
				wc.hbrBackground = (HBRUSH)GetStockObject (BLACK_BRUSH);
				wc.lpszMenuName = 0;
				wc.lpszClassName = _T("SocketFun");
				RegisterClass(&wc);
				bsd->hSockWnd = CreateWindowEx (0,
					_T("SocketFun"), _T("Amiberry Socket Window"),
					WS_POPUP,
					0, 0,
					1, 1,
					NULL, NULL, 0, NULL);
				bsd->hSockThread = THREAD(sock_thread, NULL);
				if (!bsd->hSockWnd) {
					write_log (_T("bsdsocket initialization failed\n"));
					deinit_socket_layer();
					return 0;
				}
			}
		}
	}
	return result;
}

static void close_selectget_threads(void)
{
	int i;

	for (i = 0; i < MAX_GET_THREADS; i++) {
		if (bsd->hGetThreads[i]) {
			HANDLE h = bsd->hGetThreads[i];
			bsd->hGetThreads[i] = NULL;
			CloseHandle (h);
		}
		if (bsd->hGetEvents[i]) {
			CloseHandle (bsd->hGetEvents[i]);
			bsd->hGetEvents[i] = NULL;
		}
		if (bsd->hGetEvents2[i]) {
			CloseHandle (bsd->hGetEvents2[i]);
			bsd->hGetEvents2[i] = NULL;
		}
		bsd->threadGetargs_inuse[i] = 0;
	}

}

void deinit_socket_layer(void)
{
	if (!bsd)
		return;
	if(bsd->hSockThread) {
		HANDLE t = bsd->hSockThread;
		DeleteCriticalSection(&bsd->SockThreadCS);
		bsd->hSockThread = NULL;
		SetEvent (bsd->hSockReq);
		WaitForSingleObject(t, INFINITE);
		CloseHandle(t);
		CloseHandle(bsd->hSockReq);
		CloseHandle(bsd->hSockReqHandled);
		bsd->hSockReq = NULL;
		bsd->hSockThread = NULL;
		bsd->hSockReqHandled = NULL;
		DestroyWindow (bsd->hSockWnd);
		bsd->hSockWnd = NULL;
		UnregisterClass(_T("SocketFun"), GetModuleHandle(NULL));
	}
	close_selectget_threads ();
	WSACleanup();
	xfree (bsd);
	bsd = NULL;
}

#ifdef BSDSOCKET

// Asynchronous completion notification

// We use window messages posted to hAmigaWnd in the range from 0xb000 to 0xb000+MAXPENDINGASYNC*2
// Socket events cause even-numbered messages, task events odd-numbered messages
// Message IDs are allocated on a round-robin basis and deallocated by the main thread.

// WinSock tends to choke on WSAAsyncCancelMessage(s,w,m,0,0) called too often with an event pending

// @@@ Enabling all socket event messages for every socket by default and basing things on that would
// be cleaner (and allow us to write a select() emulation that doesn't need to be kludge-aborted).
// However, the latency of the message queue is too high for that at the moment (setting up a dummy
// window from a separate thread would fix that).

// Blocking sockets with asynchronous event notification are currently not safe to use.

bool host_sbresize(SB, int size)
{
	unsigned int *messages = xcalloc(unsigned int, size);
	if (!messages)
		return false;
	if (sb->host->messages)
		memcpy(messages, sb->host->messages, sb->dtablesize * sizeof(*messages));
	xfree(sb->host->messages);
	sb->host->messages = messages;
	return true;
}

int host_sbinit(TrapContext *ctx, SB)
{
	sb->host = xcalloc(bsdsock_host_data, 1);
	if (!sb->host)
		return 0;
	if (!host_sbresize(sb, sb->dtablesize)) {
		xfree(sb->host);
		sb->host = NULL;
		return 0;
	}
	return 1;
}

void host_closesocketquick(SOCKET s)
{
	forget_windows_socket_error(s);
	BOOL b = 1;

	if(s) {
		setsockopt(s, SOL_SOCKET, SO_DONTLINGER, (uae_char*)&b, sizeof(b));
		shutdown(s, 1);
		closesocket(s);
	}
}

void host_sbcleanup(SB)
{
	int i;

	if (!sb) {
		close_selectget_threads ();
		return;
	}
	bsdsock_guard guard;

	for (i = 0; i < MAXPENDINGASYNC; i++) {
		if (bsd->asyncsb[i] == sb)
			bsd->asyncsb[i] = NULL;
	}

	xfree(sb->host->messages);
	xfree(sb->host);
	sb->host = NULL;

}

void host_sbreset(void)
{
	int i;
	for (i = 0; i < MAXPENDINGASYNC; i++) {
		bsd->asyncsb[i] = 0;
		bsd->asyncsock[i] = 0;
		bsd->asyncsd[i] = 0;
	}
}

static void sockmsg(unsigned int msg, WPARAM wParam, LPARAM lParam)
{
	bsdsock_guard guard;
	SB;
	unsigned int index;
	int sdi;
	TrapContext *ctx = NULL;

	index = (msg - 0xb000) / 2;
	sb = bsd->asyncsb[index];

	if (!(msg & 1))
	{
		// is this one really for us?
		if ((SOCKET)wParam != bsd->asyncsock[index])
		{
			// cancel socket event
			WSAAsyncSelect((SOCKET)wParam, hWndSelector ? hAmigaSockWnd : bsd->hSockWnd, 0, 0);
			BSDTRACE((_T("unknown sockmsg %d\n"), index));
			return;
		}

		sdi = bsd->asyncsd[index] - 1;

		// asynchronous socket event?
		if (sb && sdi >= 0 && sdi < sb->dtablesize && sb->host->messages[sdi])
		{
			long wsbevents = WSAGETSELECTEVENT(lParam);
			int fmask = 0;

			// regular socket event?
			if (wsbevents & FD_READ) fmask = REP_READ;
			else if (wsbevents & FD_WRITE) fmask = REP_WRITE;
			else if (wsbevents & FD_OOB) fmask = REP_OOB;
			else if (wsbevents & FD_ACCEPT) fmask = REP_ACCEPT;
			else if (wsbevents & FD_CONNECT) fmask = REP_CONNECT;
			else if (wsbevents & FD_CLOSE) fmask = REP_CLOSE;

			// error?
			if (WSAGETSELECTERROR(lParam)) {
				fmask |= REP_ERROR;
				int error = WSAGETSELECTERROR(lParam);
				auto reported = reported_stream_errors.find((SOCKET)wParam);
				if (reported == reported_stream_errors.end() || reported->second != error)
					bsdsock_save_socket_error((SOCKET)wParam, error - WSABASEERR);
			}

			bsdsock_post_event(sb, sdi, fmask);
			return;
		}
	}

	locksigqueue();

	if (sb != NULL) {

		bsd->asyncsb[index] = NULL;

		if (WSAGETASYNCERROR(lParam)) {
			bsdsocklib_seterrno(NULL, sb, WSAGETASYNCERROR(lParam) - WSABASEERR);
			if (sb->sb_errno >= 1001 && sb->sb_errno <= 1005) {
				TrapContext *ctx = alloc_host_thread_trap_context();
				bsdsocklib_setherrno(ctx, sb, sb->sb_errno - 1000);
				free_host_trap_context(ctx);
			} else if (sb->sb_errno == 55) { // ENOBUFS
				write_log (_T("BSDSOCK: ERROR - Buffer overflow - %d bytes requested\n"),
					WSAGETASYNCBUFLEN(lParam));
			}
		} else {

			TrapContext *ctx = alloc_host_thread_trap_context();
			bsdsocklib_seterrno(ctx, sb,0);
			free_host_trap_context(ctx);
		}

		SETSIGNAL;
	}

	unlocksigqueue();
}

static unsigned	int allocasyncmsg(TrapContext *ctx, SB,uae_u32 sd,SOCKET s)
{
	int i;

	locksigqueue();
	for (i = bsd->asyncindex + 1; i != bsd->asyncindex; i++) {
		if (i >= MAXPENDINGASYNC)
			i = 0;
		if (!bsd->asyncsb[i]) {
			bsd->asyncsb[i] = sb;
			if (++bsd->asyncindex >= MAXPENDINGASYNC)
				bsd->asyncindex = 0;
			if (s == INVALID_SOCKET) {
				unlocksigqueue();
				return i * 2 + 0xb001;
			} else {
				bsd->asyncsd[i] = sd;
				bsd->asyncsock[i] = s;
				unlocksigqueue();
				return i * 2 + 0xb000;
			}
		}
	}
	unlocksigqueue();

	bsdsocklib_seterrno(ctx, sb, 12); // ENOMEM
	write_log (_T("BSDSOCK: ERROR - Async operation completion table overflow\n"));

	return 0;
}

static void cancelasyncmsg(TrapContext *ctx, unsigned int wMsg)
{
	SB;

	wMsg = (wMsg-0xb000) / 2;

	sb = bsd->asyncsb[wMsg];

	if (sb != NULL) {
		bsd->asyncsb[wMsg] = NULL;
		CANCELSIGNAL;
	}
}

void sockabort(SB)
{
	locksigqueue();

	unlocksigqueue();
}

static void setWSAAsyncSelect(SB, uae_u32 sd, SOCKET s, long lEvent )
{
	if (sb->host->messages[sd - 1]) {
		long wsbevents = 0;
		long eventflags;
		int i;
		locksigqueue();


		eventflags = sb->ftable[sd - 1]  & REP_ALL;

		if (eventflags & REP_ACCEPT)
			wsbevents |= FD_ACCEPT;
		if (eventflags & REP_CONNECT)
			wsbevents |= FD_CONNECT;
		if (eventflags & REP_OOB)
			wsbevents |= FD_OOB;
		if (eventflags & REP_READ)
			wsbevents |= FD_READ;
		if (eventflags & REP_WRITE)
			wsbevents |= FD_WRITE;
		if (eventflags & REP_CLOSE)
			wsbevents |= FD_CLOSE;
		wsbevents |= lEvent;
		i = (sb->host->messages[sd - 1] - 0xb000) / 2;
		bsd->asyncsb[i] = sb;
		bsd->asyncsd[i] = sd;
		bsd->asyncsock[i] = s;
		WSAAsyncSelect(s, hWndSelector ? hAmigaSockWnd : bsd->hSockWnd, sb->host->messages[sd - 1], wsbevents);

		unlocksigqueue();
	}
}

// address cleaning
static void prephostaddr(SOCKADDR_IN *addr)
{
	addr->sin_family = AF_INET;
}

static void prepamigaaddr(struct sockaddr *realpt, int len)
{
	// little endian address family value to the byte sin_family member
	((uae_u8*)realpt)[1] = *((uae_u8*)realpt);

	// set size of address
	*((uae_u8*)realpt) = len;
}


int host_socket(TrapContext *ctx, SB, int af, int type, int protocol)
{
	int sd;
	SOCKET s;
	unsigned long nonblocking = 1;
	int faketype;

	BSDTRACE((_T("socket(%s,%s,%d) -> "),
		af == AF_INET ? _T("AF_INET") : _T("AF_other"),
		type == SOCK_STREAM ? _T("SOCK_STREAM") : type == SOCK_DGRAM ? _T("SOCK_DGRAM ") : _T("SOCK_RAW"),protocol));

	faketype = type;
	if (protocol == IPPROTO_UDP && type == SOCK_RAW && !rawsockets)
		faketype = SOCK_DGRAM;

	if ((s = socket(af,faketype,protocol)) == INVALID_SOCKET) {
		SETERRNO;
		BSDTRACE((_T("failed (%d)\n"),sb->sb_errno));
		return -1;
	} else {
		sd = getsd(ctx, sb,s);
		if (sd < 0) {
			closesocket(s);
			return -1;
		}
	}

	sb->ftable[sd-1] = SF_BLOCKING;
	if (faketype == SOCK_DGRAM || protocol != IPPROTO_TCP)
		sb->ftable[sd-1] |= SF_DGRAM;

	ioctlsocket(s,FIONBIO,&nonblocking);
	BSDTRACE((_T(" -> Socket=%d %x\n"),sd,s));

	if (type == SOCK_RAW) {
		if (protocol==IPPROTO_UDP) {
			sb->ftable[sd-1] |= SF_RAW_UDP;
		} else if (protocol==IPPROTO_ICMP) {
			struct sockaddr_in sin = { 0 };

			sin.sin_family = AF_INET;
			sin.sin_addr.s_addr = INADDR_ANY;
			if (::bind(s,(struct sockaddr *)&sin,sizeof(sin)))
				write_log (_T("IPPROTO_ICMP socket bind() failed: %d\n"), WSAGetLastError ());
		} else if (protocol==IPPROTO_RAW) {
			sb->ftable[sd-1] |= SF_RAW_RAW;
		}
	}
	callfdcallback (ctx, sb, sd - 1, FDCB_ALLOC);
	return sd-1;
}

int host_socket_address(TrapContext *ctx, SB, SOCKET_TYPE s,
	bsdsock_address *value, bsdsock_address_operation operation)
{
	struct sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_port = htons(value->port);
	address.sin_addr.s_addr = htonl(value->address);
	int length = sizeof(address);
	int result;
	if (operation == BSDADDR_BIND)
		result = ::bind(s, (struct sockaddr*)&address, length);
	else if (operation == BSDADDR_LOCAL)
		result = getsockname(s, (struct sockaddr*)&address, &length);
	else
		result = getpeername(s, (struct sockaddr*)&address, &length);
	if (result < 0) {
		SETERRNO;
		return -1;
	}
	value->family = 2;
	value->port = ntohs(address.sin_port);
	value->address = ntohl(address.sin_addr.s_addr);
	return 0;
}

uae_u32 host_listen(TrapContext *ctx, SB, uae_u32 sd, uae_u32 backlog)
{
	SOCKET s;
	uae_u32 success = -1;

	sd++;
	BSDTRACE((_T("listen(%d,%d) -> "), sd, backlog));
	s = getsock(ctx, sb, sd);

	if (s != INVALID_SOCKET) {
		if ((success = listen(s,backlog)) != 0) {
			SETERRNO;
			BSDTRACE((_T("failed (%d)\n"),sb->sb_errno));
		} else
			BSDTRACE((_T("OK\n")));
	}
	return success;
}

static uae_s64 socket_timeout(SOCKET s, bool reading)
{
	DWORD milliseconds = 0;
	int length = sizeof(milliseconds);
	getsockopt(s, SOL_SOCKET, reading ? SO_RCVTIMEO : SO_SNDTIMEO,
		(char*)&milliseconds, &length);
	return milliseconds ? (uae_s64)milliseconds * 1000 : -1;
}

void host_accept(TrapContext *ctx, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
	sb->resultval = -1;
	SOCKET s = getsock(ctx, sb, sd + 1);
	if (s == INVALID_SOCKET)
		return;
	uae_u32 capacity = 0;
	if (!bsdsock_address_buffer(ctx, sb, name, namelen, &capacity))
		return;
	bsdsock_deadline deadline(socket_timeout(s, true));
	sockaddr_in address = {};
	int length = sizeof(address);
	SOCKET accepted;
	for (;;) {
		accepted = accept(s, (sockaddr*)&address, &length);
		if (accepted != INVALID_SOCKET)
			break;
		SETERRNO;
		if (sb->sb_errno != 35 || !(sb->ftable[sd] & SF_BLOCKING) ||
			!bsdsock_wait_io(ctx, sb, s, BSDPOLL_READ, deadline))
			return;
	}
	WSAAsyncSelect(accepted, hWndSelector ? hAmigaSockWnd : bsd->hSockWnd, 0, 0);
	unsigned long nonblocking = 1;
	ioctlsocket(accepted, FIONBIO, &nonblocking);
	int descriptor = getsd(ctx, sb, accepted);
	if (descriptor < 0) {
		closesocket(accepted);
		return;
	}
	sb->ftable[descriptor - 1] = sb->ftable[sd] & ~(REP_ALL | SET_ALL | SF_BLOCKINGINPROGRESS);
	callfdcallback(ctx, sb, descriptor - 1, FDCB_ALLOC);
	if (name) {
		bsdsock_address value = { ntohl(address.sin_addr.s_addr), ntohs(address.sin_port), 2 };
		bsdsock_write_address(ctx, sb, name, capacity, &value);
		trap_put_long(ctx, namelen, 16);
	}
	sb->resultval = descriptor - 1;
}

typedef enum
{
	connect_req,
	recvfrom_req,
	sendto_req,
#if 0
	abort_req,
#endif
	last_req
} threadsock_e;

struct threadsock_packet
{
	threadsock_e packet_type;
	union
	{
		struct sendto_params
		{
			uae_char *buf;
			uae_char *realpt;
			uae_u32 sd;
			uae_u32 len;
			uae_u32 flags;
			uae_u32 to;
			uae_u32 tolen;
		} sendto_s;
		struct recvfrom_params
		{
			uae_char *realpt;
			uae_u32 addr;
			uae_u32 len;
			uae_u32 flags;
			struct sockaddr *rp_addr;
			int *hlen;
		} recvfrom_s;
		struct connect_params
		{
			uae_char *buf;
			uae_u32 namelen;
		} connect_s;
		struct abort_params
		{
			SOCKET *newsock;
		} abort_s;
	} params;
	SOCKET s;
	SB;
	int wscnt;
} sockreq;

// sockreg.sb may be gone if thread dies at right time.. fixme.. */

static BOOL HandleStuff(void)
{
	BOOL quit = FALSE;
	SB = NULL;
	BOOL handled = TRUE;
	TrapContext *ctx = NULL;

	if (bsd->hSockReq) {
		// 100ms sleepiness might need some tuning...
		//if(WaitForSingleObject( hSockReq, 100 ) == WAIT_OBJECT_0 )
		{
			BSDTRACE((_T("sockreq start %d:%d\n"), sockreq.packet_type,sockreq.wscnt));
			switch(sockreq.packet_type)
			{
			case connect_req:
				sockreq.sb->resultval = connect(sockreq.s,(struct sockaddr *)(sockreq.params.connect_s.buf),sockreq.params.connect_s.namelen);
				break;
			case sendto_req:
				if(sockreq.params.sendto_s.to) {
					sockreq.sb->resultval = sendto(sockreq.s,sockreq.params.sendto_s.realpt,sockreq.params.sendto_s.len,sockreq.params.sendto_s.flags,(struct sockaddr *)(sockreq.params.sendto_s.buf),sockreq.params.sendto_s.tolen);
				} else {
					sockreq.sb->resultval = send(sockreq.s,sockreq.params.sendto_s.realpt,sockreq.params.sendto_s.len,sockreq.params.sendto_s.flags);
				}
				break;
			case recvfrom_req:
				if(sockreq.params.recvfrom_s.addr) {
					sockreq.sb->resultval = recvfrom(sockreq.s, sockreq.params.recvfrom_s.realpt, sockreq.params.recvfrom_s.len,
						sockreq.params.recvfrom_s.flags, sockreq.params.recvfrom_s.rp_addr,
						sockreq.params.recvfrom_s.hlen);

				} else {
					sockreq.sb->resultval = recv(sockreq.s, sockreq.params.recvfrom_s.realpt, sockreq.params.recvfrom_s.len,
						sockreq.params.recvfrom_s.flags);
				}
				//  WinSock UDP WSAEMSGSIZE workaround
				if (sockreq.sb->resultval == -1 && WSAGetLastError() == WSAEMSGSIZE) {
					int v = 0, len = sizeof(v);
					if (!getsockopt(sockreq.s, SOL_SOCKET, SO_TYPE, (char*)&v, &len)) {
						if (v == SOCK_DGRAM) {
							sockreq.sb->resultval = sockreq.params.recvfrom_s.len;
						}
					}
					if (sockreq.sb->resultval == -1) {
						WSASetLastError(WSAEMSGSIZE);
					}
				}
				break;

			case last_req:
			default:
				write_log (_T("BSDSOCK: Invalid sock-thread request!\n"));
				handled = FALSE;
				break;
			}
			if(handled) {
				if(sockreq.sb->resultval == SOCKET_ERROR) {
					sb = sockreq.sb;
					SETERRNO;
				}
			}
			BSDTRACE((_T("sockreq end %d,%d,%d:%d\n"), sockreq.packet_type,sockreq.sb->resultval,sockreq.sb->sb_errno,sockreq.wscnt));
			SetEvent(bsd->hSockReqHandled);
		}
	} else {
		quit = TRUE;
	}
	return quit;
}

static LRESULT CALLBACK SocketWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	if(message >= 0xB000 && message < 0xB000 + MAXPENDINGASYNC * 2) {
		BSDTRACE((_T("sockmsg(0x%x[%d], 0x%x, 0x%x)\n"), message, (message - 0xb000) / 2, wParam, lParam));
		sockmsg(message, wParam, lParam);
		return 0;
	}
	return DefWindowProc(hwnd, message, wParam, lParam);
}

static unsigned int sock_thread2(void *blah)
{
	unsigned int result = 0;
	HANDLE WaitHandle;
	MSG msg;

	if(bsd->hSockWnd) {
		// Make sure we're outrunning the wolves
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

		while(bsd->hSockThread && bsd->hSockWnd) {
			DWORD wait;
			WaitHandle = bsd->hSockReq;
			wait = MsgWaitForMultipleObjects (1, &WaitHandle, FALSE, INFINITE, QS_POSTMESSAGE);
			if (wait == WAIT_ABANDONED_0)
				break;
			if (wait == WAIT_OBJECT_0) {
				if (!bsd->hSockThread || !bsd->hSockWnd)
					break;
				if (HandleStuff()) // See if its time to quit...
					break;
			} else if (wait == WAIT_OBJECT_0 + 1) {
				if (!bsd->hSockThread || !bsd->hSockWnd)
					break;
				while(PeekMessage(&msg, NULL, WM_USER, 0xB000 + MAXPENDINGASYNC * 2, PM_REMOVE)) {
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
			}
		}
	}
	write_log (_T("BSDSOCK: We have exited our sock_thread()\n"));
	THREADEND(result);
	return result;
}

static unsigned int __stdcall sock_thread(void *p)
{
	return sock_thread2(p);
}

void host_connect(TrapContext *ctx, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
	sb->resultval = -1;
	SOCKET s = getsock(ctx, sb, sd + 1);
	bsdsock_address value;
	if (s == INVALID_SOCKET || !bsdsock_read_address(ctx, sb, name, namelen, &value))
		return;
	sockaddr_in address = {};
	address.sin_family = value.family == 0 ? AF_UNSPEC : AF_INET;
	address.sin_port = htons(value.port);
	address.sin_addr.s_addr = htonl(value.address);
	bsdsock_deadline deadline(socket_timeout(s, false));
	forget_windows_socket_error(s);
	sb->resultval = connect(s, (sockaddr*)&address, sizeof(address));
	if (sb->resultval == 0)
		return;
	SETERRNO;
	if (sb->sb_errno != 35)
		return;
	if (!(sb->ftable[sd] & SF_BLOCKING)) {
		bsdsocklib_seterrno(ctx, sb, 36); /* EINPROGRESS */
		return;
	}
	if (!bsdsock_wait_io(ctx, sb, s, BSDPOLL_WRITE, deadline))
		return;
	int error = bsdsock_get_socket_error(s);
	bsdsocklib_seterrno(ctx, sb, error);
	sb->resultval = error ? -1 : 0;
}


#if 0
struct ip {
	u_char	ip_v:4;			/*  0 version */
	u_char	ip_hl:4;		/*  0 header length */
	u_char	ip_tos;			/*  1 type of service */
	short	ip_len;			/*  2 total length */
	u_short	ip_id;			/*  4 identification */
	short	ip_off;			/*  6 fragment offset field */
	u_char	ip_ttl;			/*  8 time to live */
	u_char	ip_p;			/*  9 protocol */
	u_short	ip_sum;			/* 10 checksum */
	struct	in_addr ip_src,ip_dst;	/* 12 source and dest address */
};  /* 20 */
struct udphdr {
	u_short	uh_sport;		/* 20 source port */
	u_short	uh_dport;		/* 22 destination port */
	short	uh_ulen;		/* 24 udp length */
	u_short	uh_sum;			/* 26 udp checksum */
}; /* 28 */

#endif

void host_sendto (TrapContext *ctx, SB, uae_u32 sd, uae_u32 msg, uae_u8 *hmsg, uae_u32 len, uae_u32 flags, uae_u32 to, uae_u32 tolen)
{
	SOCKET s;
	char *realpt;
	uae_char buf[MAXADDRLEN];
	SOCKADDR_IN *sa = NULL;
	int iCut = 0;
	static int wscounter;
	int wscnt;

	wscnt = ++wscounter;


	if (to)
		BSDTRACE((_T("sendto(%d,0x%x,%p,%d,0x%x,0x%x,%d):%d-> "),sd,msg,hmsg,len,flags,to,tolen,wscnt));
	else
		BSDTRACE((_T("send(%d,0x%x,%p,%d,%d):%d -> "),sd,msg,hmsg,len,flags,wscnt));

	sd++;
	s = getsock(ctx, sb, sd);

	if (s != INVALID_SOCKET) {
		if (hmsg == NULL) {
			if (!addr_valid (_T("host_sendto1"), msg, 4))
				return;
			realpt = (char*)get_real_address (msg);
		} else {
			realpt = (char*)hmsg;
		}

		if (ISBSDTRACE) {
			write_log(_T("FT %08x "), sb->ftable[sd - 1]);
			for (int i = 0; i < 28; i++) {
				if (i > 0)
					write_log(_T("."));
				write_log(_T("%02X"), (uae_u8)realpt[i]);
			}
			write_log(_T(" -> "));
		}

		if (to) {
			if (tolen < 8 || tolen > sizeof buf) {
				write_log (_T("BSDSOCK: WARNING - Target address length in sendto() invalid (%d):%d!\n"), tolen,wscnt);
				sb->resultval = -1;
				bsdsocklib_seterrno(ctx, sb, 22); // EINVAL
				goto error;
			} else {
				if (!addr_valid (_T("host_sendto2"), to, tolen))
					return;
				memcpy(buf, get_real_address (to), tolen);
				// some Amiga software sets this field to bogus values
				sa = (SOCKADDR_IN*)buf;
				prephostaddr(sa);
			}
		}
		if (sb->ftable[sd-1] & SF_RAW_RAW) {
			if (realpt[9] == IPPROTO_ICMP) {
				struct sockaddr_in sin;

				shutdown(s,1);
				closesocket(s);
				s = socket(AF_INET,SOCK_RAW,IPPROTO_ICMP);

				sin.sin_family = AF_INET;
				sin.sin_addr.s_addr = INADDR_ANY;
				sin.sin_port = htons(realpt[20] * 256 + realpt[21]);
				::bind(s,(struct sockaddr *)&sin,sizeof(sin));

				sb->dtable[sd-1] = s;
				sb->ftable[sd-1]&= ~SF_RAW_RAW;
				sb->ftable[sd-1]|= SF_RAW_RICMP;
			} else if (realpt[9] == IPPROTO_UDP) {
				struct sockaddr_in sin;

				shutdown(s,1);
				closesocket(s);
				s = socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);

				sin.sin_family = AF_INET;
				sin.sin_addr.s_addr = INADDR_ANY;
				sin.sin_port = htons(realpt[20] * 256 + realpt[21]);
				::bind(s,(struct sockaddr *)&sin,sizeof(sin));

				sb->dtable[sd-1] = s;
				sb->ftable[sd-1]&= ~SF_RAW_RAW;
				sb->ftable[sd-1]|= SF_RAW_RUDP;
			} else {
				write_log(_T("Unknown RAW protocol %d\n"), realpt[9]);
				sb->resultval = -1;
				bsdsocklib_seterrno(ctx, sb, 22); // EINVAL
				goto error;
			}
		}

		bsdsock_deadline deadline(socket_timeout(s, false));
		BEGINBLOCKING;

		for (;;) {

			PREPARE_THREAD;

			if (sb->ftable[sd - 1] & SF_RAW_UDP) {
				// Copy DST-Port
				sa->sin_port = htons(realpt[2] * 256 + realpt[3]);
				iCut = 8;
			} else if (sb->ftable[sd - 1] & SF_RAW_RUDP) {
				int iTTL = realpt[8];
				setsockopt(s,IPPROTO_IP,IP_TTL,(char*) &iTTL,sizeof(iTTL));
				// Copy DST-Port
				sa->sin_port = htons(realpt[22] * 256 + realpt[23]);
				iCut = 28;
			} else if (sb->ftable[sd - 1] & SF_RAW_RICMP) {
				int iTTL = realpt[8];
				setsockopt(s,IPPROTO_IP,IP_TTL,(char*) &iTTL,sizeof(iTTL));
				iCut = 20;
			}

			sockreq.params.sendto_s.realpt = realpt + iCut;
			sockreq.params.sendto_s.len = len - iCut;
			sockreq.packet_type = sendto_req;
			sockreq.s = s;
			sockreq.sb = sb;
			sockreq.params.sendto_s.buf = buf;
			sockreq.params.sendto_s.sd = sd;
			sockreq.params.sendto_s.flags = flags;
			sockreq.params.sendto_s.to = to;
			sockreq.params.sendto_s.tolen = tolen;
			sockreq.wscnt = wscnt;

			TRIGGER_THREAD;

			if (sb->resultval >= 0)
				sb->resultval += iCut;

			if (sb->resultval == -1) {
				if (sb->sb_errno != WSAEWOULDBLOCK - WSABASEERR || !(sb->ftable[sd - 1] & SF_BLOCKING))
					break;
			} else {
				sb->bytestransmitted += sb->resultval;
				break;
			}

			if (!bsdsock_wait_io(ctx, sb, s, BSDPOLL_WRITE, deadline))
				break;
		}

		ENDBLOCKING;

	} else {
		sb->resultval = -1;
		bsdsocklib_seterrno(ctx, sb, 9); /* EBADF */
	}

error:
	if (sb->resultval == -1)
		BSDTRACE((_T("sendto failed (%d):%d\n"),sb->sb_errno,wscnt));
	else
		BSDTRACE((_T("sendto %d:%d\n"),sb->resultval,wscnt));
}

void host_recvfrom(TrapContext *ctx, SB, uae_u32 sd, uae_u32 msg, uae_u8 *hmsg, uae_u32 len, uae_u32 flags, uae_u32 addr, uae_u32 addrlen)
{
	SOCKET s;
	uae_char *realpt;
	struct sockaddr *rp_addr = NULL;
	int hlen = sizeof(sockaddr_in);
	uae_u32 capacity = 0;
	sockaddr_in native_address = {};
	int waitall, waitallgot;
	static int wscounter;
	int wscnt;

	wscnt = ++wscounter;

	if (addr)
		BSDTRACE((_T("recvfrom(%d,0x%x,%p,%d,0x%x,0x%x,0x%x):%d -> "),sd,msg,hmsg,len,flags,addr,addrlen,wscnt));
	else
		BSDTRACE((_T("recv(%d,0x%x,%p,%d,0x%x):%d -> "),sd,msg,hmsg,len,flags,wscnt));

	sd++;
	s = getsock(ctx, sb,sd);

	if (s != INVALID_SOCKET) {
		if (hmsg == NULL) {
			if (!addr_valid (_T("host_recvfrom1"), msg, 4))
				return;
			realpt = (char*)get_real_address (msg);
		} else {
			realpt = (char*)hmsg;
		}
		char *const orig_realpt = realpt;

		if (addr) {
			if (!bsdsock_address_buffer(ctx, sb, addr, addrlen, &capacity)) {
				sb->resultval = -1;
				return;
			}
			rp_addr = (struct sockaddr *)&native_address;
		}

		bsdsock_deadline deadline(socket_timeout(s, true));
		BEGINBLOCKING;

		waitall = (flags & 0x40) && !(sb->ftable[sd - 1] & SF_DGRAM);
		flags &= ~0x40;
		waitallgot = 0;

		for (;;) {

			PREPARE_THREAD;

			sockreq.packet_type = recvfrom_req;
			sockreq.s = s;
			sockreq.sb = sb;
			sockreq.params.recvfrom_s.addr = addr;
			sockreq.params.recvfrom_s.flags = flags;
			sockreq.params.recvfrom_s.hlen = &hlen;
			sockreq.params.recvfrom_s.len = len;
			sockreq.params.recvfrom_s.realpt = realpt;
			sockreq.params.recvfrom_s.rp_addr = rp_addr;
			sockreq.wscnt = wscnt;

			TRIGGER_THREAD;

			if (waitall) {
				if (sb->resultval > 0) {
					int l = sb->resultval;
					realpt += l;
					len -= l;
					sb->bytesreceived += l;
					waitallgot += l;
					if (len <= 0) {
						sb->resultval = waitallgot;
						break;
					} else {
						sb->sb_errno = WSAEWOULDBLOCK - WSABASEERR;
						sb->resultval = -1;
					}
				} else if (sb->resultval == 0) {
					sb->resultval = waitallgot;
				}
			}


			if (sb->resultval == -1) {
				if (sb->sb_errno == WSAEWOULDBLOCK - WSABASEERR && (sb->ftable[sd-1] & SF_BLOCKING)) {
					if (!bsdsock_wait_io(ctx, sb, s, BSDPOLL_READ, deadline)) {
						if (waitallgot)
							sb->resultval = waitallgot;
						break;
					}
				} else
					break;
			} else
				break;
		}

		ENDBLOCKING;

#ifdef PICASSO96
		if (hmsg == NULL && static_cast<int>(sb->resultval) > 0) {
			picasso_mark_host_write(reinterpret_cast<const uae_u8*>(orig_realpt), sb->resultval);
		}
#endif

		if (addr && sb->resultval >= 0) {
			bsdsock_address value = { ntohl(native_address.sin_addr.s_addr),
				ntohs(native_address.sin_port), 2 };
			bsdsock_write_address(ctx, sb, addr, capacity, &value);
			trap_put_long(ctx, addrlen, 16);
		}
	} else {
		sb->resultval = -1;
		bsdsocklib_seterrno(ctx, sb, 9); /* EBADF */
	}

	if (sb->resultval == -1)
		BSDTRACE((_T("recv failed (%d):%d\n"),sb->sb_errno,wscnt));
	else
		BSDTRACE((_T("recv %d:%d\n"),sb->resultval,wscnt));
}

uae_u32 host_shutdown(TrapContext *ctx, SB, uae_u32 sd, uae_u32 how)
{
	SOCKET s;

	BSDTRACE((_T("shutdown(%d,%d) -> "),sd,how));
	sd++;
	s = getsock(ctx, sb,sd);

	if (s == INVALID_SOCKET) {
		bsdsocklib_seterrno(ctx, sb, 9); /* EBADF */
		return -1;
	}
	if (shutdown(s,how)) {
		SETERRNO;
		BSDTRACE((_T("failed (%d)\n"),sb->sb_errno));
		return -1;
	}
	BSDTRACE((_T("OK\n")));
	return 0;
}

int host_socket_events(TrapContext *ctx, SB, int sd, SOCKET_TYPE s, int events)
{
	bsdsock_guard guard;
	long nativeevents = 0;
	if (events & REP_ACCEPT) nativeevents |= FD_ACCEPT;
	if (events & REP_CONNECT) nativeevents |= FD_CONNECT;
	if (events & REP_OOB) nativeevents |= FD_OOB;
	if (events & REP_READ) nativeevents |= FD_READ;
	if (events & REP_WRITE) nativeevents |= FD_WRITE;
	if (events & REP_CLOSE) nativeevents |= FD_CLOSE;
	if (!sb->host->messages[sd] && !events)
		return 0;
	if (!sb->host->messages[sd])
		sb->host->messages[sd] = allocasyncmsg(ctx, sb, sd + 1, s);
	if (!sb->host->messages[sd])
		return -1;
	if (WSAAsyncSelect(s, hWndSelector ? hAmigaSockWnd : bsd->hSockWnd,
		sb->host->messages[sd], nativeevents) == SOCKET_ERROR) {
		SETERRNO;
		return -1;
	}
	return 0;
}

int host_socket_error(SOCKET_TYPE s)
{
	bsdsock_guard guard;
	int error = 0;
	int length = sizeof(error);
	if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&error, &length) < 0)
		return WSAGetLastError() - WSABASEERR;
	int type = 0;
	length = sizeof(type);
	if (!getsockopt(s, SOL_SOCKET, SO_TYPE, (char*)&type, &length) && type == SOCK_STREAM) {
		if (!error) {
			reported_stream_errors.erase(s);
		} else {
			auto reported = reported_stream_errors.find(s);
			if (reported != reported_stream_errors.end() && reported->second == error)
				return 0;
			reported_stream_errors[s] = error;
		}
	}
	return error ? error - WSABASEERR : 0;
}

int host_socket_option(TrapContext *ctx, SB, SOCKET_TYPE s,
	uae_u32 level, uae_u32 name, bsdsock_option *option, bool get)
{
	if (get && level == 0xffff && name == 0x1007) {
		option->value[0] = bsdsock_get_socket_error(s);
		return 0;
	}
	/* Raw ICMP headers are supplied by the existing Windows raw adapter. */
	if (!get && level == IPPROTO_IP && name == IP_HDRINCL)
		return 0;
	uae_u32 value = option->value[0];
	struct linger linger = { (u_short)option->value[0], (u_short)option->value[1] };
	void *data = &value;
	int length = sizeof(value);
	if (option->kind == BSDOPT_BYTES) {
		data = option->bytes;
		length = option->length;
	} else if (option->kind == BSDOPT_LINGER) {
		if (!get && (option->value[0] > 65535 || option->value[1] > 65535)) {
			bsdsocklib_seterrno(ctx, sb, 22);
			return -1;
		}
		data = &linger;
		length = sizeof(linger);
	} else if (option->kind == BSDOPT_TIMEVAL) {
		uae_u64 milliseconds = (uae_u64)option->value[0] * 1000 +
			(option->value[1] + 999) / 1000;
		if (!get && milliseconds > 0xffffffffU) {
			bsdsocklib_seterrno(ctx, sb, 22);
			return -1;
		}
		value = (uae_u32)milliseconds;
	}
	int result = get ? getsockopt(s, level, name, (char*)data, &length) :
		setsockopt(s, level, name, (const char*)data, length);
	if (result == SOCKET_ERROR) {
		SETERRNO;
		return -1;
	}
	if (get) {
		switch (option->kind) {
		case BSDOPT_BYTES: option->length = length; break;
		case BSDOPT_LINGER:
			option->value[0] = linger.l_onoff;
			option->value[1] = linger.l_linger;
			break;
		case BSDOPT_TIMEVAL:
			option->value[0] = value / 1000;
			option->value[1] = (value % 1000) * 1000;
			break;
		default:
			option->value[0] = level == SOL_SOCKET && name == SO_ERROR && value ?
				value - WSABASEERR : value;
			break;
		}
	}
	return 0;
}

#define MAX_NET_INTERFACES 30
struct bsdsock_interface_info {
	bool inuse;
	int mtu;
	int metric;
	uae_u8 mac[6];
	bool hasmac;
};
static INTERFACE_INFO *net_interfaces;
static bsdsock_interface_info *net_interfaces2;
static int net_interfaces_num;

static void get_net_if_extra(void)
{
	xfree(net_interfaces2);
	net_interfaces2 = NULL;
	DWORD ret = 16 * 1024;
	DWORD gaaFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_FRIENDLY_NAME | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
	IP_ADAPTER_ADDRESSES *ipaa = (IP_ADAPTER_ADDRESSES*)malloc(ret);
	if (GetAdaptersAddresses(AF_INET, gaaFlags, NULL, ipaa, &ret) == ERROR_BUFFER_OVERFLOW) {
		xfree(ipaa);
		ipaa = (IP_ADAPTER_ADDRESSES*)malloc(ret);
		if (GetAdaptersAddresses(AF_INET, gaaFlags, NULL, ipaa, &ret) != ERROR_SUCCESS) {
			xfree(ipaa);
			ipaa = NULL;
		}
	}
	if (ipaa) {
		net_interfaces2 = xcalloc(struct bsdsock_interface_info, MAX_NET_INTERFACES);
		if (net_interfaces2) {
			for (int i = 0; i < net_interfaces_num; i++) {
				INTERFACE_INFO* ii = &net_interfaces[i];
				struct bsdsock_interface_info *ii2 = &net_interfaces2[i];
				IP_ADAPTER_ADDRESSES *ipa = ipaa;
				while (ipa && ii2->inuse == false) {
					if (ipa->Ipv4Enabled && (ipa->IfType == IF_TYPE_ETHERNET_CSMACD || ipa->IfType == IF_TYPE_IEEE80211)) {
						PIP_ADAPTER_UNICAST_ADDRESS pua = ipa->FirstUnicastAddress;
						while (pua) {
							if (pua->Address.iSockaddrLength == 16 && !memcmp(pua->Address.lpSockaddr, &ii->iiAddress.Address, 16)) {
								ii2->mtu = ipa->Mtu;
								if (ipa->PhysicalAddressLength == 6) {
									memcpy(ii2->mac, ipa->PhysicalAddress, 6);
									ii2->hasmac = true;
								}
								ii2->metric = ipa->Ipv4Metric;
								ii2->inuse = true;
							}
							pua = pua->Next;
						}
					}
					ipa = ipa->Next;
				}
			}
		}
		xfree(ipaa);
	}
}

static int get_net_if(TrapContext *ctx, uaecptr addr, bool extra)
{
	char name[17];
	trap_get_bytes(ctx, name, addr, 16);
	name[16] = 0;
	if (name[0] == 'l' && name[1] == 'o' && name[2] == 0) {
		for (int i = 0; i < net_interfaces_num; i++) {
			if (net_interfaces[i].iiFlags & IFF_LOOPBACK) {
				return i;
			}
		}
	}
	if (name[0] == 'e' && name[1] == 't' && name[2] == 'h') {
		int num = atoi(name + 3);
		if (num == 0 && name[3] != '0') {
			return -1;
		}
		if (num >= net_interfaces_num) {
			return -1;
		}
		// query extra information only if needed (MTU, Metric, MAC)
		if (extra && !net_interfaces2) {
			get_net_if_extra();
		}
		return num;
	}
	return -1;
}

int host_socket_blocking(TrapContext *ctx, SB, SOCKET_TYPE s, bool blocking)
{
	/* Native sockets stay nonblocking; the common wait implements blocking. */
	return 0;
}

uae_u32 host_socket_ioctl(TrapContext *ctx, SB, uae_u32 sd, uae_u32 request, uae_u32 arg)
{
	SOCKET s;
	uae_u32 data;
	int success = SOCKET_ERROR;

	BSDTRACE((_T("IoctlSocket(%d,0x%x,0x%x) "),sd,request,arg));
	sd++;
	s = getsock(ctx, sb,sd);

	if (s != INVALID_SOCKET) {
		switch (request)
		{
		case FIONREAD:
			ioctlsocket(s,request,(u_long *)&data);
			BSDTRACE((_T("[FIONREAD] -> %d\n"),data));
			trap_put_long(ctx, arg, data);
			success = 0;
			break;
		case SIOCGIFFLAGS:
			{
				int idx = get_net_if(ctx, arg, false);
				if (idx >= 0) {
					INTERFACE_INFO *ii = &net_interfaces[idx];
					if (ii) {
						uae_u16 flags = 0;
						if (ii->iiFlags & IFF_UP) {
							flags |= 1;
							flags |= 0x40; // IFF_RUNNING
						}
						if (ii->iiFlags & IFF_BROADCAST) {
							flags |= 2;
						}
						if (ii->iiFlags & IFF_LOOPBACK) {
							flags |= 8;
						}
						if (ii->iiFlags & IFF_POINTTOPOINT) {
							flags |= 0x10;
						}
						if (ii->iiFlags & IFF_MULTICAST) {
							flags |= 0x8000;
						}
						trap_put_word(ctx, arg + 16, flags);
						success = 0;
					}
				}
			}
		break;
		case SIOCGIFMTU:
		case SIOCGIFMETRIC:
		case SIOCGIFPHYS:
			{
				int idx = get_net_if(ctx, arg, true);
				if (idx >= 0 && net_interfaces2) {
					struct bsdsock_interface_info *ii2 = &net_interfaces2[idx];
					if (ii2 && ii2->inuse) {
						if (request == SIOCGIFMETRIC) {
							trap_put_long(ctx, arg + 16, ii2->metric);
							success = 0;
						} else if (request == SIOCGIFMTU) {
							trap_put_long(ctx, arg + 16, ii2->mtu);
							success = 0;
						} else if (request == SIOCGIFPHYS) {
							if (ii2->hasmac) {
								trap_put_bytes(ctx, ii2->mac, arg + 16, 6);
								success = 0;
							}
						}
					}
				}
			}
		break;
		case SIOCGIFADDR:
		case SIOCGIFNETMASK:
		case SIOCGIFBRDADDR:
			{
				int idx = get_net_if(ctx, arg, false);
				if (idx >= 0) {
					INTERFACE_INFO *ii = &net_interfaces[idx];
					if (ii) {
						sockaddr_gen *sa = &ii->iiAddress;
						if (request == SIOCGIFNETMASK) {
							sa = &ii->iiNetmask;
						} else if (request == SIOCGIFBRDADDR) {
							sa = &ii->iiBroadcastAddress;
						}
						trap_put_byte(ctx, arg + 16, 16);
						trap_put_byte(ctx, arg + 17, (uae_u8)sa->Address.sa_family);
						trap_put_bytes(ctx, sa->Address.sa_data, arg + 16 + 2, 14);
						success = 0;
					}
				}
			}
		break;
		case SIOCGIFCONF:
			{
				xfree(net_interfaces);
				xfree(net_interfaces2);
				net_interfaces2 = NULL;
				net_interfaces_num = 0;
				net_interfaces = xcalloc(INTERFACE_INFO, MAX_NET_INTERFACES);
				if (net_interfaces) {
					DWORD ret;
					if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, NULL, 0, (LPVOID*)net_interfaces, MAX_NET_INTERFACES * sizeof(INTERFACE_INFO), &ret, NULL, NULL) != SOCKET_ERROR) {
						net_interfaces_num = ret / sizeof(INTERFACE_INFO);
						int cnt = 0;
						int bytes = trap_get_long(ctx, arg);
						uaecptr ptr = trap_get_long(ctx, arg + 4);
						int ethcnt = 0;
						int bytecnt = 0;
						for (int i = 0; i < net_interfaces_num; i++) {
							INTERFACE_INFO *ii = &net_interfaces[i];
							if (bytes < 32) {
								break;
							}
							// fake names
							if (ii->iiFlags & IFF_LOOPBACK) {
								trap_put_string(ctx, "lo", ptr, 16);
							} else {
								char tmp[10];
								sprintf(tmp, "eth%d", ethcnt++);
								trap_put_string(ctx, tmp, ptr, 16);
							}
							trap_put_byte(ctx, ptr + 16, 16);
							trap_put_byte(ctx, ptr + 17, (uae_u8)ii->iiAddress.Address.sa_family);
							trap_put_bytes(ctx, ii->iiAddress.Address.sa_data, ptr + 16 + 2, 14);
							ptr += 32;
							bytes -= 32;
							bytecnt += 32;
						}
						trap_put_long(ctx, arg, bytecnt);
						success = 0;
					}
				}
			}
			break;

		default:
			write_log (_T("BSDSOCK: WARNING - Unknown IoctlSocket request: 0x%08lx\n"), request);
			bsdsocklib_seterrno(ctx, sb, 22); // EINVAL
			break;
		}
	}

	return success;
}

int host_CloseSocket(TrapContext *ctx, SB, int sd)
{
	unsigned int wMsg;
	SOCKET s;

	BSDTRACE((_T("CloseSocket(%d) -> "),sd));
	sd++;

	s = getsock(ctx, sb,sd);
	if (s != INVALID_SOCKET) {

		if (sb->host->messages[sd-1]) {
			bsd->asyncsb[(sb->host->messages[sd-1]-0xb000)/2] = NULL;
			sb->host->messages[sd-1] = 0;
		}

		if (checksd(ctx, sb ,sd) == true)
			return 0;

		BEGINBLOCKING;

		for (;;) {

			shutdown(s,1);
			if (!closesocket(s)) {
				forget_windows_socket_error(s);
				releasesock(ctx, sb, sd);
				BSDTRACE((_T("OK\n")));
				return 0;
			}

			SETERRNO;

			if (sb->sb_errno != WSAEWOULDBLOCK-WSABASEERR || !(sb->ftable[sd-1] & SF_BLOCKING))
				break;

			if ((wMsg = allocasyncmsg(ctx, sb, sd, s)) != 0) {
				WSAAsyncSelect(s,hWndSelector ? hAmigaSockWnd : bsd->hSockWnd,wMsg,FD_CLOSE);

				WAITSIGNAL;

				cancelasyncmsg(ctx, wMsg);

				if (sb->eintr) {
					BSDTRACE((_T("[interrupted]\n")));
					break;
				}
			} else
				break;
		}

		ENDBLOCKING;
	}

	BSDTRACE((_T("failed (%d)\n"),sb->sb_errno));

	return -1;
}

struct bsdsock_wait {
	SOCKET reader, writer;
};

bsdsock_wait *host_wait_create()
{
	SOCKET reader = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	SOCKET writer = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	int length = sizeof(address);
	unsigned long nonblocking = 1;
	if (reader == INVALID_SOCKET || writer == INVALID_SOCKET ||
		::bind(reader, (sockaddr*)&address, length) == SOCKET_ERROR ||
		getsockname(reader, (sockaddr*)&address, &length) == SOCKET_ERROR ||
		connect(writer, (sockaddr*)&address, length) == SOCKET_ERROR ||
		ioctlsocket(reader, FIONBIO, &nonblocking) == SOCKET_ERROR ||
		ioctlsocket(writer, FIONBIO, &nonblocking) == SOCKET_ERROR) {
		if (reader != INVALID_SOCKET) closesocket(reader);
		if (writer != INVALID_SOCKET) closesocket(writer);
		return NULL;
	}
	bsdsock_wait *wait = new bsdsock_wait;
	wait->reader = reader;
	wait->writer = writer;
	return wait;
}

void host_wait_destroy(bsdsock_wait *wait)
{
	closesocket(wait->reader);
	closesocket(wait->writer);
	delete wait;
}

void host_wait_cancel(bsdsock_wait *wait)
{
	char byte = 1;
	send(wait->writer, &byte, 1, 0);
}

/* Winsock permits caller-sized fd_set arrays. Keep the count and handles
 * in aligned storage so the Windows header's default limit is irrelevant. */
class native_socket_set {
	std::vector<SOCKET> storage;
public:
	explicit native_socket_set(unsigned int capacity)
		: storage((sizeof(fd_set) + sizeof(SOCKET) - 1) / sizeof(SOCKET) + capacity) {}
	fd_set *get() { return reinterpret_cast<fd_set*>(storage.data()); }
	fd_set *optional() { return get()->fd_count ? get() : NULL; }
	SOCKET *handles() {
		return reinterpret_cast<SOCKET*>(reinterpret_cast<char*>(storage.data()) + offsetof(fd_set, fd_array));
	}
	void add(SOCKET socket) {
		if (!contains(socket))
			handles()[get()->fd_count++] = socket;
	}
	bool contains(SOCKET socket) {
		for (unsigned int i = 0; i < get()->fd_count; i++)
			if (handles()[i] == socket) return true;
		return false;
	}
};

int host_wait_poll(bsdsock_wait *wait, bsdsock_pollfd *fds,
	unsigned int count, int milliseconds, int *error)
{
	native_socket_set reads(count + 1), writes(count), exceptions(count);
	std::vector<SOCKET> ignored_exceptions;
	bsdsock_deadline deadline(milliseconds < 0 ? -1 : (uae_s64)milliseconds * 1000);
	for (;;) {
		reads.get()->fd_count = writes.get()->fd_count = exceptions.get()->fd_count = 0;
		reads.add(wait->reader);
		for (unsigned int i = 0; i < count; i++) {
			fds[i].ready = 0;
			if (fds[i].events & BSDPOLL_READ) reads.add(fds[i].socket);
			if (fds[i].events & BSDPOLL_WRITE) writes.add(fds[i].socket);
			/* Failed nonblocking connects are exceptional on Winsock. */
			if ((fds[i].events & (BSDPOLL_EXCEPT | BSDPOLL_WRITE)) &&
				std::find(ignored_exceptions.begin(), ignored_exceptions.end(), fds[i].socket) == ignored_exceptions.end())
				exceptions.add(fds[i].socket);
		}
		int remaining = deadline.remaining_ms();
		timeval timeout = { remaining / 1000, (remaining % 1000) * 1000 };
		int result = select(0, reads.get(), writes.optional(), exceptions.optional(),
			remaining < 0 ? NULL : &timeout);
		if (result == SOCKET_ERROR) {
			*error = WSAGetLastError() - WSABASEERR;
			return *error == 4 ? -3 : -1;
		}
		if (reads.contains(wait->reader))
			return -2;
		int ready = 0;
		for (unsigned int i = 0; i < count; i++) {
			SOCKET socket = fds[i].socket;
			if (reads.contains(socket)) fds[i].ready |= BSDPOLL_READ;
			if (writes.contains(socket)) fds[i].ready |= BSDPOLL_WRITE;
			if (exceptions.contains(socket)) {
				int pending = bsdsock_poll_socket_error(socket);
				if (pending && (fds[i].events & BSDPOLL_WRITE))
					fds[i].ready |= BSDPOLL_WRITE;
				else if (!pending && (fds[i].events & BSDPOLL_EXCEPT))
					fds[i].ready |= BSDPOLL_EXCEPT;
				else
					/* This native exception is not in the guest's requested sets.
					 * Don't repeatedly wake on it while waiting for other sockets. */
					ignored_exceptions.push_back(socket);
			}
			if (fds[i].ready)
				ready++;
		}
		if (ready || result == 0)
			return ready;
	}
}


#define GET_STATE_FREE 0
#define GET_STATE_ACTIVE 1
#define GET_STATE_CANCEL 2
#define GET_STATE_FINISHED 3
#define GET_STATE_DONE 4
#define GET_STATE_REALLY_DONE 5

static unsigned int thread_get2(void *indexp)
{
	int index = *((int*)indexp);
	int wscnt;
	unsigned int result = 0;
	volatile struct threadargs *args;
	uae_u32 name;
	uae_u32 namelen;
	long addrtype;
	const char *name_rp;
	SB;
	TrapContext *ctx = NULL;

	while (bsd->hGetEvents[index]) {
		if (WaitForSingleObject(bsd->hGetEvents[index], INFINITE) == WAIT_ABANDONED)
			break;
		if (bsd->hGetEvents[index] == NULL)
			break;

		args = bsd->threadGetargs[index];

		if (bsd->threadGetargs_inuse[index] == GET_STATE_ACTIVE) {
			wscnt = args->wscnt;
			sb = args->sb;

			if (args->args1 == 0) {
				struct hostent *host;
				name = args->args2;
				namelen = args->args3;
				addrtype = args->args4;
				if (addr_valid(_T("thread_get1"), name, 1))
					name_rp = (const char*)get_real_address(name);
				else
					name_rp = "";

				if (addrtype == -1) {
					host = gethostbyname(name_rp);
				} else {
					host = gethostbyaddr(name_rp, namelen, addrtype);
				}
				if (bsd->threadGetargs_inuse[index] != GET_STATE_CANCEL) {
					if (host == 0) {
						SETERRNO;
					} else {
						bsdsocklib_seterrno(ctx, sb, 0);
						memcpy((void*)args->buf, host, sizeof(HOSTENT));
					}
				}

			} else if (args->args1 == 1) {
				struct protoent *proto;
				name = args->args2;
				if (addr_valid(_T("thread_get2"), name, 1))
					name_rp = (const char*)get_real_address(name);
				else
					name_rp = "";
				proto = getprotobyname(name_rp);
				if (bsd->threadGetargs_inuse[index] != GET_STATE_CANCEL) {
					if (proto == 0) {
						SETERRNO;
					} else {
						bsdsocklib_seterrno(ctx, sb, 0);
						memcpy((void*)args->buf, proto, sizeof(struct protoent));
					}
				}

			} else if (args->args1 == 2) {
				uae_u32 nameport;
				uae_u32 proto;
				uae_u32 type;
				char *proto_rp = 0;
				struct servent *serv = NULL;

				nameport = args->args2;
				proto = args->args3;
				type = args->args4;

				if (proto) {
					if (addr_valid(_T("thread_get3"), proto, 1))
						proto_rp = (char*)get_real_address(proto);
				}

				if (type) {
					serv = getservbyport(htons((unsigned short)nameport), proto_rp);
				} else {
					if (addr_valid(_T("thread_get4"), nameport, 1)) {
						name_rp = (char*)get_real_address(nameport);
						serv = getservbyname(name_rp, proto_rp);
					}
				}
				if (bsd->threadGetargs_inuse[index] != GET_STATE_CANCEL) {
					if (serv == 0) {
						SETERRNO;
					} else {
						bsdsocklib_seterrno(ctx, sb, 0);
						memcpy((void*)args->buf, serv, sizeof(struct servent));
					}
				}
			}

			locksigqueue();
			bsd->threadGetargs_inuse[index] = GET_STATE_FINISHED;
			unlocksigqueue();

			SETSIGNAL;

			locksigqueue();
			bsd->threadGetargs_inuse[index] = GET_STATE_DONE;
			unlocksigqueue();

			SetEvent(bsd->hGetEvents2[index]);
		}
	}
	write_log(_T("BSDSOCK: thread_get2 terminated\n"));
	THREADEND(result);
	return result;
}

static unsigned int __stdcall thread_get(void *p)
{
	return thread_get2(p);
}

static int run_get_thread(TrapContext *ctx, SB, struct threadargs *args)
{
	int i;

	sb->eintr = 0;

	locksigqueue();

	for (i = 0; i < MAX_GET_THREADS; i++) {
		if (bsd->threadGetargs_inuse[i] == GET_STATE_REALLY_DONE) {
			bsd->threadGetargs_inuse[i] = GET_STATE_FREE;
		}
		if (bsd->hGetThreads[i] && bsd->threadGetargs_inuse[i] == GET_STATE_FREE) {
			break;
		}
	}

	if (i >= MAX_GET_THREADS) {
		for (i = 0; i < MAX_GET_THREADS; i++) {
			if (bsd->hGetThreads[i] == NULL) {
				bsd->threadGetargs_inuse[i] = GET_STATE_FREE;
				bsd->hGetEvents[i] = CreateEvent(NULL, FALSE, FALSE, NULL);
				bsd->hGetEvents2[i] = CreateEvent(NULL, FALSE, FALSE, NULL);
				if (bsd->hGetEvents[i] && bsd->hGetEvents2[i])
					bsd->hGetThreads[i] = THREAD(thread_get, &threadindextable[i]);
				if (bsd->hGetEvents[i] == NULL || bsd->hGetEvents2[i] == NULL || bsd->hGetThreads[i] == NULL) {
					if (bsd->hGetEvents[i])
						CloseHandle(bsd->hGetEvents[i]);
					bsd->hGetEvents[i] = NULL;
					if (bsd->hGetEvents2[i])
						CloseHandle(bsd->hGetEvents2[i]);
					bsd->hGetEvents2[i] = NULL;
					write_log(_T("BSDSOCK: ERROR - Thread/Event creation failed - error code: %d:%d\n"),
						GetLastError(), args->wscnt);
					bsdsocklib_seterrno(ctx, sb, 12);
					sb->resultval = -1;
					unlocksigqueue();
					return -1;
				}
				bsdsetpriority(bsd->hGetThreads[i]);
				break;
			}
		}
	}

	if (i >= MAX_GET_THREADS) {
		write_log(_T("BSDSOCK: ERROR - Too many gethostbyname()s:%d\n"), args->wscnt);
		bsdsocklib_seterrno(ctx, sb, 12);
		sb->resultval = -1;
		unlocksigqueue();
		return -1;
	} else {
		bsd->threadGetargs[i] = args;
		bsd->threadGetargs_inuse[i] = GET_STATE_ACTIVE;
		ResetEvent(bsd->hGetEvents2[i]);
		SetEvent(bsd->hGetEvents[i]);
	}

	unlocksigqueue();

	while (bsd->threadGetargs_inuse[i] != GET_STATE_FINISHED && bsd->threadGetargs_inuse[i] != GET_STATE_DONE) {
		WAITSIGNAL;
		locksigqueue();
		int inuse = bsd->threadGetargs_inuse[i];
		if (sb->eintr == 1 && inuse != GET_STATE_FINISHED && inuse != GET_STATE_DONE)
			bsd->threadGetargs_inuse[i] = GET_STATE_CANCEL;
		unlocksigqueue();
		/* Wait() no longer blocks: do not spin until the worker is done. */
		if (trap_cancelled(ctx))
			break;
	}

	/* The worker uses args and sb until it sets this event. */
	WaitForSingleObject(bsd->hGetEvents2[i], INFINITE);

	CANCELSIGNAL;

	return i;
}

static void release_get_thread(int index)
{
	if (index < 0)
		return;
	bsd->threadGetargs_inuse[index] = GET_STATE_REALLY_DONE;
}

void host_gethostbynameaddr(TrapContext *ctx, SB, uae_u32 name, uae_u32 namelen, long addrtype)
{
	HOSTENT *h;
	int size, numaliases = 0, numaddr = 0;
	uae_u32 aptr;
	const char *name_rp;
	int i, tindex;
	struct threadargs args;
	volatile struct threadargs *argsp;
	uae_u32 addr;
	uae_u32 *addr_list[2];
	volatile uae_char *buf;
	static int wscounter;

	tindex = -1;
	memset(&args, 0, sizeof(args));
	argsp = &args;
	argsp->wscnt = ++wscounter;
	buf = argsp->buf;

	name_rp = "";

	if (addr_valid(_T("host_gethostbynameaddr"), name, 1))
		name_rp = (const char*)get_real_address(name);

	if (addrtype == -1) {
		BSDTRACE((_T("gethostbyname(%s) -> "), name_rp));
		if ((addr = inet_addr(name_rp)) != INADDR_NONE) {
			bsdsocklib_seterrno(ctx, sb, 0);
			((HOSTENT *)buf)->h_name = (char*)name_rp;
			((HOSTENT *)buf)->h_aliases = NULL;
			((HOSTENT *)buf)->h_addrtype = AF_INET;
			((HOSTENT *)buf)->h_length = 4;
			((HOSTENT *)buf)->h_addr_list = (char**)&addr_list;
			addr_list[0] = &addr;
			addr_list[1] = NULL;

			goto kludge;
		}
	} else {
		BSDTRACE((_T("gethostbyaddr(0x%x,0x%x,%ld):%d -> "), name, namelen, addrtype, argsp->wscnt));
	}

	argsp->sb = sb;
	argsp->args1 = 0;
	argsp->args2 = name;
	argsp->args3 = namelen;
	argsp->args4 = addrtype;

	tindex = run_get_thread(ctx, sb, &args);
	if (tindex < 0)
		return;
	buf = argsp->buf;

	if (!sb->sb_errno) {
kludge:
		h = (HOSTENT *)buf;

		size = 28;
		if (h->h_name != NULL)
			size += uaestrlen(h->h_name) + 1;

		if (h->h_aliases != NULL)
			while (h->h_aliases[numaliases])
				size += uaestrlen(h->h_aliases[numaliases++]) + 5;

		if (h->h_addr_list != NULL) {
			while (h->h_addr_list[numaddr]) numaddr++;
			size += numaddr * (h->h_length + 4);
		}

		if (sb->hostent) {
			uae_FreeMem(ctx, sb->hostent, sb->hostentsize, sb->sysbase);
		}

		sb->hostent = uae_AllocMem(ctx, size, 0, sb->sysbase);

		if (!sb->hostent) {
			write_log(_T("BSDSOCK: WARNING - gethostby%s() ran out of Amiga memory (couldn't allocate %ld bytes):%d\n"),
				addrtype == -1 ? _T("name") : _T("addr"), size, argsp->wscnt);
			bsdsocklib_seterrno(ctx, sb, 12);
			release_get_thread(tindex);
			return;
		}

		sb->hostentsize = size;

		aptr = sb->hostent + 28 + numaliases * 4 + numaddr * 4;

		put_long(sb->hostent + 4, sb->hostent + 20);
		put_long(sb->hostent + 8, h->h_addrtype);
		put_long(sb->hostent + 12, h->h_length);
		put_long(sb->hostent + 16, sb->hostent + 24 + numaliases * 4);

		for (i = 0; i < numaliases; i++)
			put_long(sb->hostent + 20 + i * 4, addstr_ansi(ctx, &aptr, h->h_aliases[i]));
		put_long(sb->hostent + 20 + numaliases * 4, 0);
		for (i = 0; i < numaddr; i++)
			put_long(sb->hostent + 24 + (numaliases + i) * 4, addmem(ctx, &aptr, h->h_addr_list[i], h->h_length));
		put_long(sb->hostent + 24 + numaliases * 4 + numaddr * 4, 0);
		put_long(sb->hostent, aptr);
		addstr_ansi(ctx, &aptr, h->h_name);

		BSDTRACE((_T("OK (%s):%d\n"), h->h_name, argsp->wscnt));

		bsdsocklib_seterrno(ctx, sb, 0);
		bsdsocklib_setherrno(ctx, sb, 0);

	} else {
		BSDTRACE((_T("failed (%d/%d):%d\n"), sb->sb_errno, sb->sb_herrno, argsp->wscnt));
	}

	release_get_thread(tindex);
}

FILE *host_networks_file()
{
	/* Winsock has no getnetbyname/getnetbyaddr. Use the native TCP/IP
	 * networks file and the shared BSD database parser. */
	wchar_t directory[MAX_PATH];
	UINT length = GetSystemDirectoryW(directory, MAX_PATH);
	if (!length || length >= MAX_PATH)
		return NULL;
	std::wstring path = std::wstring(directory) + L"\\drivers\\etc\\networks";
	return _wfopen(path.c_str(), L"r");
}

void host_getprotobyname(TrapContext *ctx, SB, uae_u32 name)
{
	static int wscounter;
	PROTOENT *p;
	int size, numaliases = 0;
	uae_u32 aptr;
	char *name_rp;
	int i, tindex;
	struct threadargs args;
	volatile struct threadargs *argsp;

	memset(&args, 0, sizeof(args));
	argsp = &args;
	argsp->sb = sb;
	argsp->wscnt = ++wscounter;

	name_rp = NULL;
	if (trap_valid_address(ctx, name, 1)) {
		name_rp = trap_get_alloc_string(ctx, name, 256);
	}

	BSDTRACE((_T("getprotobyname(%s):%d -> "), name_rp ? name_rp : "", argsp->wscnt));

	argsp->args1 = 1;
	argsp->args2 = name;

	tindex = run_get_thread(ctx, sb, &args);
	if (tindex < 0)
		return;

	if (!sb->sb_errno) {
		p = (PROTOENT *)argsp->buf;

		size = 16;
		if (p->p_name != NULL)
			size += uaestrlen(p->p_name) + 1;

		if (p->p_aliases != NULL)
			while (p->p_aliases[numaliases])
				size += uaestrlen(p->p_aliases[numaliases++]) + 5;

		if (sb->protoent) {
			uae_FreeMem(ctx, sb->protoent, sb->protoentsize, sb->sysbase);
		}

		sb->protoent = uae_AllocMem(ctx, size, 0, sb->sysbase);

		if (!sb->protoent) {
			write_log(_T("BSDSOCK: WARNING - getprotobyname() ran out of Amiga memory (couldn't allocate %ld bytes):%d\n"),
				size, argsp->wscnt);
			bsdsocklib_seterrno(ctx, sb, 12);
			release_get_thread(tindex);
			return;
		}

		sb->protoentsize = size;

		aptr = sb->protoent + 16 + numaliases * 4;

		trap_put_long(ctx, sb->protoent + 4, sb->protoent + 12);
		trap_put_long(ctx, sb->protoent + 8, p->p_proto);

		for (i = 0; i < numaliases; i++)
			trap_put_long(ctx, sb->protoent + 12 + i * 4, addstr_ansi(ctx, &aptr, p->p_aliases[i]));
		trap_put_long(ctx, sb->protoent + 12 + numaliases * 4, 0);
		trap_put_long(ctx, sb->protoent, aptr);
		addstr_ansi(ctx, &aptr, p->p_name);
		BSDTRACE((_T("OK (%s, %d):%d\n"), p->p_name, p->p_proto, argsp->wscnt));
		bsdsocklib_seterrno(ctx, sb, 0);

	} else {
		BSDTRACE((_T("failed (%d):%d\n"), sb->sb_errno, argsp->wscnt));
	}

	xfree(name_rp);
	release_get_thread(tindex);
}

void host_getprotobynumber(TrapContext *ctx, SB, uae_u32 name)
{
	bsdsocklib_seterrno(ctx, sb, 1);
}

void host_getservbynameport(TrapContext *ctx, SB, uae_u32 nameport, uae_u32 proto, uae_u32 type)
{
	static int wscounter;
	SERVENT *s;
	int size, numaliases = 0;
	uae_u32 aptr;
	int i, tindex;
	struct threadargs args;
	volatile struct threadargs *argsp;

	memset(&args, 0, sizeof(args));
	argsp = &args;
	argsp->sb = sb;
	argsp->wscnt = ++wscounter;

	argsp->args1 = 2;
	argsp->args2 = nameport;
	argsp->args3 = proto;
	argsp->args4 = type;

	tindex = run_get_thread(ctx, sb, &args);
	if (tindex < 0)
		return;

	if (!sb->sb_errno) {
		s = (SERVENT *)argsp->buf;

		size = 20;
		if (s->s_name != NULL)
			size += uaestrlen(s->s_name) + 1;
		if (s->s_proto != NULL)
			size += uaestrlen(s->s_proto) + 1;

		if (s->s_aliases != NULL)
			while (s->s_aliases[numaliases])
				size += uaestrlen(s->s_aliases[numaliases++]) + 5;

		if (sb->servent) {
			uae_FreeMem(ctx, sb->servent, sb->serventsize, sb->sysbase);
		}

		sb->servent = uae_AllocMem(ctx, size, 0, sb->sysbase);

		if (!sb->servent) {
			write_log(_T("BSDSOCK: WARNING - getservby%s() ran out of Amiga memory (couldn't allocate %ld bytes):%d\n"), type ? _T("port") : _T("name"), size, argsp->wscnt);
			bsdsocklib_seterrno(ctx, sb, 12);
			release_get_thread(tindex);
			return;
		}

		sb->serventsize = size;

		aptr = sb->servent + 20 + numaliases * 4;

		trap_put_long(ctx, sb->servent + 4, sb->servent + 16);
		trap_put_long(ctx, sb->servent + 8, (unsigned short)htons(s->s_port));

		for (i = 0; i < numaliases; i++)
			trap_put_long(ctx, sb->servent + 16 + i * 4, addstr_ansi(ctx, &aptr, s->s_aliases[i]));
		trap_put_long(ctx, sb->servent + 16 + numaliases * 4, 0);
		trap_put_long(ctx, sb->servent, aptr);
		addstr_ansi(ctx, &aptr, s->s_name);
		trap_put_long(ctx, sb->servent + 12, aptr);
		addstr_ansi(ctx, &aptr, s->s_proto);

		BSDTRACE((_T("OK (%s, %d):%d\n"), s->s_name, (unsigned short)htons(s->s_port), argsp->wscnt));

		bsdsocklib_seterrno(ctx, sb, 0);

	} else {
		BSDTRACE((_T("failed (%d):%d\n"), sb->sb_errno, argsp->wscnt));
	}

	release_get_thread(tindex);
}

#endif /* BSDSOCKET */

#else /* !_WIN32 */
/* =========================================================================
 * POSIX implementation (Linux, macOS, FreeBSD, etc.) — original Amiberry code
 * ========================================================================= */

#ifndef _WIN32
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#ifdef HAVE_SYS_FILIO_H
# include <sys/filio.h>
#endif
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <csignal>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <string>
#include <unordered_map>
#include <mutex>
#include <set>
#endif /* _WIN32 */

#if defined(__HAIKU__)
/* Haiku does not define these obsolete/rare constants */
#ifndef ESOCKTNOSUPPORT
#define ESOCKTNOSUPPORT 44
#endif
#ifndef ETOOMANYREFS
#define ETOOMANYREFS    59
#endif
#ifndef IPPROTO_EGP
#define IPPROTO_EGP     8
#endif
#ifndef IPPROTO_PUP
#define IPPROTO_PUP     12
#endif
#ifndef IPPROTO_IDP
#define IPPROTO_IDP     22
#endif
#ifndef IPPROTO_ENCAP
#define IPPROTO_ENCAP   98
#endif
#ifndef SIOCGIFCONF
#include <sys/sockio.h>
#endif
#endif /* __HAIKU__ */

#include <cstddef>
#include <cstring>
#include <vector>
#include "bsdsocket_blocking.h"
#include "bsdsocket_ifinfo.h"
#include <SDL3/SDL.h>
#if defined(_WIN32)
#include <mutex>
static std::mutex bsdsock_mutex;
#elif defined(__linux__)
#include <pthread.h>
#elif defined(__APPLE__)
#include <mutex>
static std::mutex bsdsock_mutex;
#else
#include <mutex>
static std::mutex bsdsock_mutex;
#endif

#ifdef _WIN32
/* Winsock compatibility shims */
#define close_socket closesocket
#define SOCK_ERRNO WSAGetLastError()
#ifndef MSG_DONTWAIT
#define MSG_DONTWAIT 0
#endif
static int winsock_initialized = 0;
static void ensure_winsock()
{
	if (!winsock_initialized) {
		WSADATA wsaData;
		WSAStartup(MAKEWORD(2, 2), &wsaData);
		winsock_initialized = 1;
	}
}
/* pipe() replacement using loopback sockets for select()-compatibility */
static int socketpair_pipe(int fds[2])
{
	struct sockaddr_in addr;
	SOCKET listener, client, server;
	int addrlen = sizeof(addr);
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0;
	listener = socket(AF_INET, SOCK_STREAM, 0);
	if (listener == INVALID_SOCKET) return -1;
	if (bind(listener, (struct sockaddr*)&addr, sizeof(addr)) < 0) { closesocket(listener); return -1; }
	if (listen(listener, 1) < 0) { closesocket(listener); return -1; }
	if (getsockname(listener, (struct sockaddr*)&addr, &addrlen) < 0) { closesocket(listener); return -1; }
	client = socket(AF_INET, SOCK_STREAM, 0);
	if (client == INVALID_SOCKET) { closesocket(listener); return -1; }
	if (connect(client, (struct sockaddr*)&addr, sizeof(addr)) < 0) { closesocket(client); closesocket(listener); return -1; }
	server = accept(listener, NULL, NULL);
	closesocket(listener);
	if (server == INVALID_SOCKET) { closesocket(client); return -1; }
	fds[0] = (int)server;
	fds[1] = (int)client;
	return 0;
}
#define pipe(fds) socketpair_pipe(fds)
/* On Windows, pipe fds are actually sockets, so use closesocket and send/recv */
#define close_pipe(fd) closesocket(fd)
#define write_pipe(fd, buf, len) send(fd, (const char*)(buf), (int)(len), 0)
#define read_pipe(fd, buf, len) recv(fd, (char*)(buf), (int)(len), 0)

/* POSIX errno values not available on Windows - map to Winsock equivalents */
#ifndef ESOCKTNOSUPPORT
#define ESOCKTNOSUPPORT WSAESOCKTNOSUPPORT
#endif
#ifndef EPFNOSUPPORT
#define EPFNOSUPPORT WSAEPFNOSUPPORT
#endif
#ifndef ESHUTDOWN
#define ESHUTDOWN WSAESHUTDOWN
#endif
#ifndef ETOOMANYREFS
#define ETOOMANYREFS WSAETOOMANYREFS
#endif

/* POSIX socket options not available on Windows */
#ifndef IPPROTO_ENCAP
#define IPPROTO_ENCAP 98
#endif
#ifndef IP_RECVOPTS
#define IP_RECVOPTS 6
#endif
#ifndef IP_RECVRETOPTS
#define IP_RECVRETOPTS 7
#endif
#ifndef IP_RETOPTS
#define IP_RETOPTS 8
#endif
#ifndef TCP_MAXSEG
#define TCP_MAXSEG 4
#endif

/* fcntl emulation for Winsock sockets.
   Only F_GETFL and F_SETFL with O_NONBLOCK are meaningfully supported.
   O_ASYNC is ignored (Windows uses WSAAsyncSelect/WSAEventSelect instead). */
#ifndef F_GETFL
#define F_GETFL 3
#endif
#ifndef F_SETFL
#define F_SETFL 4
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0x0004
#endif
#ifndef O_ASYNC
#define O_ASYNC 0x2000
#endif
static int fcntl(int fd, int cmd, ...)
{
	if (cmd == F_GETFL) {
		return 0; /* Cannot query flags on Windows; assume default */
	} else if (cmd == F_SETFL) {
		va_list ap;
		va_start(ap, cmd);
		int flags = va_arg(ap, int);
		va_end(ap);
		u_long mode = (flags & O_NONBLOCK) ? 1 : 0;
		return ioctlsocket((SOCKET)fd, FIONBIO, &mode);
	}
	return -1;
}
/* ssize_t is not defined by Winsock */
#ifndef _SSIZE_T_DEFINED
typedef intptr_t ssize_t;
#define _SSIZE_T_DEFINED
#endif
#else
#define close_socket close
#define SOCK_ERRNO errno
#define ensure_winsock() ((void)0)
#define close_pipe(fd) close(fd)
#define write_pipe(fd, buf, len) write(fd, buf, len)
#define read_pipe(fd, buf, len) read(fd, buf, len)
#endif

struct bsdsock_wait {
	int reader, writer;
};

static std::mutex socket_metadata_mutex;
static std::set<SOCKET_TYPE> listening_sockets;
#ifdef __APPLE__
static std::set<SOCKET_TYPE> icmp_datagram_sockets;
#endif

static void set_listener(SOCKET_TYPE socket, bool listening)
{
	std::lock_guard<std::mutex> guard(socket_metadata_mutex);
	if (listening) listening_sockets.insert(socket);
	else listening_sockets.erase(socket);
}

static bool is_listener(SOCKET_TYPE socket)
{
	std::lock_guard<std::mutex> guard(socket_metadata_mutex);
	return listening_sockets.count(socket) != 0;
}

/* Drops what the adapter remembers about a native handle that is closing. */
static void forget_socket_metadata(SOCKET_TYPE socket)
{
	std::lock_guard<std::mutex> guard(socket_metadata_mutex);
	listening_sockets.erase(socket);
#ifdef __APPLE__
	icmp_datagram_sockets.erase(socket);
#endif
}

void clearsockabort (SB);

static void unix_wait_signal(TrapContext *ctx, SB)
{
	/* The signal says little by itself. When a break ends this wait, the
	 * worker's signal can still be on its way and then arrives during a later
	 * call. Wait again unless the worker says that it has finished: blocking
	 * on the semaphore instead would stop the emulation until it has. */
	do {
		waitsig(ctx, sb);
	} while (!sb->eintr && !atomic_read(&sb->finished));
	/* A guest signal may arrive before the worker has finished writing its
	 * result. Do not let the guest reuse its buffers until completion. */
	uae_sem_wait(&sb->completion);
	atomic_set(&sb->finished, 0);
	/* An interrupt that found no blocked call leaves its abort byte behind. */
	if (sb->eintr)
		clearsockabort(sb);
	cancelsig(ctx, sb);
	/* The worker leaves guest memory alone, so report its error here. This
	 * also replaces the EINTR that waitsig() set for a call that finished. */
	if (sb->error >= 0)
		bsdsocklib_seterrno(ctx, sb, sb->error);
}

#define WAITSIGNAL unix_wait_signal(ctx, sb)

#define SETSIGNAL addtosigqueue(sb, 0)

#define SETERRNO    bsdsocklib_seterrno (ctx, sb,mapErrno (errno))
#define SETHERRNO   bsdsocklib_setherrno (ctx, sb, h_errno)


/* BSD-systems don't seem to have MSG_NOSIGNAL..
   @@@ We need to catch SIGPIPE on those systems! (?) */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define S_GL_result(res) sb->resultval = (res)

uae_u32 bsdthr_Accept_2 (SB);
uae_u32 bsdthr_Recv_2 (SB);
uae_u32 bsdthr_blockingstuff (uae_u32 (*tryfunc)(SB), SB);
uae_u32 bsdthr_SendRecvAcceptConnect (uae_u32 (*tryfunc)(SB), SB);
uae_u32 bsdthr_Send_2 (SB);
uae_u32 bsdthr_Connect_2 (SB);
uae_u32 bsdthr_Wait (SB);
void clearsockabort (SB);

/**
 ** Socket Event Monitoring System
 ** Monitors sockets with SO_EVENTMASK set and posts Amiga signals when events occur
 **/

// Entry for a socket being monitored for events
struct socket_event_entry {
	struct socketbase* sb;
	int sd;                    // Amiga socket descriptor (0-based)
	SOCKET_TYPE s;             // Host socket
	int eventmask;             // REP_* flags to monitor
	bool datagram, listening;  // datagrams have no EOF; only listeners can accept
	bool connecting;           // True if connect() is in progress
	bool connected;            // True if socket is connected (or connectionless/listener)
	int fired_mask;            // Events that have fired and need re-enabling
};

// Event monitor thread state
struct event_monitor {
	uae_thread_id thread;      // Monitor thread
	std::mutex mutex;          // Protects socket_list
	int wake_pipe[2];          // Pipe to wake thread on changes
	std::atomic<bool> running; // Thread running flag
	std::vector<socket_event_entry> socket_list;  // Sockets to monitor
};

static struct event_monitor* g_event_monitor = nullptr;

static bool valid_amiga_socket_descriptor(struct socketbase* sb, int sd)
{
	return sb && sd >= 0 && sd < sb->dtablesize;
}

/**
 ** Helper functions
 **/

/*
 * Map host errno to amiga errno
 */
static int mapErrno (int e)
{
	switch (e) {
	case EINTR:     e = 4;  break;
	case EDEADLK:       e = 11; break;
	case EAGAIN:        e = 35; break;
	case EINPROGRESS:   e = 36; break;
	case EALREADY:      e = 37; break;
	case ENOTSOCK:      e = 38; break;
	case EDESTADDRREQ:  e = 39; break;
	case EMSGSIZE:      e = 40; break;
	case EPROTOTYPE:    e = 41; break;
	case ENOPROTOOPT:   e = 42; break;
	case EPROTONOSUPPORT:   e = 43; break;
	case ESOCKTNOSUPPORT:   e = 44; break;
	case EOPNOTSUPP:    e = 45; break;
	case EPFNOSUPPORT:  e = 46; break;
	case EAFNOSUPPORT:  e = 47; break;
	case EADDRINUSE:    e = 48; break;
	case EADDRNOTAVAIL: e = 49; break;
	case ENETDOWN:      e = 50; break;
	case ENETUNREACH:   e = 51; break;
	case ENETRESET:     e = 52; break;
	case ECONNABORTED:  e = 53; break;
	case ECONNRESET:    e = 54; break;
	case ENOBUFS:       e = 55; break;
	case EISCONN:       e = 56; break;
	case ENOTCONN:      e = 57; break;
	case ESHUTDOWN:     e = 58; break;
	case ETOOMANYREFS:  e = 59; break;
	case ETIMEDOUT:     e = 60; break;
	case ECONNREFUSED:  e = 61; break;
	case ELOOP:     e = 62; break;
	case ENAMETOOLONG:  e = 63; break;
	default: break;
	}
	return e;
}

/*
 * Map amiga (s|g)etsockopt level into native one
 */
static int mapsockoptlevel (int level)
{
	switch (level) {
	case 0xffff:
		return SOL_SOCKET;
	case 0:
		return IPPROTO_IP;
	case 1:
		return IPPROTO_ICMP;
	case 2:
		return IPPROTO_IGMP;
#ifdef IPPROTO_IPIP
	case 4:
		return IPPROTO_IPIP;
#endif
	case 6:
		return IPPROTO_TCP;
	case 8:
		return IPPROTO_EGP;
	case 12:
		return IPPROTO_PUP;
	case 17:
		return IPPROTO_UDP;
	case 22:
		return IPPROTO_IDP;
#ifdef IPPROTO_TP
	case 29:
		return IPPROTO_TP;
#endif
	case 98:
		return IPPROTO_ENCAP;
	default:
		write_log ("Unknown sockopt level %d\n", level);
		return level;
	}
}

/*
 * Map amiga (s|g)etsockopt optname into native one
 */
static int mapsockoptname (int level, int optname)
{
	switch (level) {

	case SOL_SOCKET:
		switch (optname) {
		case 0x0001:
			return SO_DEBUG;
		case 0x0002:
			return SO_ACCEPTCONN;
		case 0x0004:
			return SO_REUSEADDR;
		case 0x0008:
			return SO_KEEPALIVE;
		case 0x0010:
			return SO_DONTROUTE;
		case 0x0020:
			return SO_BROADCAST;
#ifdef SO_USELOOPBACK
		case 0x0040:
			return SO_USELOOPBACK;
#endif
		case 0x0080:
			return SO_LINGER;
		case 0x0100:
			return SO_OOBINLINE;
#ifdef SO_REUSEPORT
		case 0x0200:
			return SO_REUSEPORT;
#endif
		case 0x1001:
			return SO_SNDBUF;
		case 0x1002:
			return SO_RCVBUF;
		case 0x1003:
			return SO_SNDLOWAT;
		case 0x1004:
			return SO_RCVLOWAT;
		case 0x1005:
			return SO_SNDTIMEO;
		case 0x1006:
			return SO_RCVTIMEO;
		case 0x1007:
			return SO_ERROR;
		case 0x1008:
			return SO_TYPE;

		default:
			write_log("Invalid setsockopt option 0x%x for level %d\n",
					  optname, level);
			return -1;
		}
		break;

	case IPPROTO_IP:
		switch (optname) {
		case 1:
			return IP_OPTIONS;
		case 2:
			return IP_HDRINCL;
		case 3:
			return IP_TOS;
		case 4:
			return IP_TTL;
		case 5:
			return IP_RECVOPTS;
		case 6:
			return IP_RECVRETOPTS;
		case 8:
			return IP_RETOPTS;
		case 9:
			return IP_MULTICAST_IF;
		case 10:
			return IP_MULTICAST_TTL;
		case 11:
			return IP_MULTICAST_LOOP;
		case 12:
			return IP_ADD_MEMBERSHIP;
		case 13:
			return IP_DROP_MEMBERSHIP;

		default:
			write_log("Invalid setsockopt option 0x%x for level %d\n",
					  optname, level);
			return -1;
		}
		break;

	case IPPROTO_TCP:
		switch (optname) {
		case 1:
			return TCP_NODELAY;
		case 2:
			return TCP_MAXSEG;

		default:
			write_log("Invalid setsockopt option 0x%x for level %d\n",
					  optname, level);
			return -1;
		}
		break;

	default:
		write_log("Unknown level %d\n", level);
		return -1;
	}
}

static void printSockAddr(struct sockaddr_in* in)
{
	BSDLOG("Family %d, ", in->sin_family);
	BSDLOG("Port %d,", ntohs(in->sin_port));
	BSDLOG("Address %s,", inet_ntoa(in->sin_addr));
}

/**
 ** Socket Event Monitoring Functions
 **/

static void refresh_socket_state(socket_event_entry &entry)
{
	int type = 0;
	socklen_t size = sizeof(type);
	getsockopt(entry.s, SOL_SOCKET, SO_TYPE, (char*)&type, &size);
	entry.datagram = type == SOCK_DGRAM;
	/* Darwin does not implement SO_ACCEPTCONN. Track successful listen calls. */
	entry.listening = is_listener(entry.s);
	sockaddr_in peer = {};
	size = sizeof(peer);
	entry.connected = getpeername(entry.s, (sockaddr*)&peer, &size) == 0;
}

static int event_monitor_thread(void *data)
{
	event_monitor *monitor = (event_monitor*)data;
	bsdsock_wait wait = { monitor->wake_pipe[0], monitor->wake_pipe[1] };

	BSDLOG("BSDSOCK: Event monitor thread started\n");

	while (monitor->running) {
		std::vector<bsdsock_pollfd> fds;
		std::vector<socket_event_entry> watched;
		{
			std::lock_guard<std::mutex> guard(monitor->mutex);
			for (const socket_event_entry &entry : monitor->socket_list) {
				int active = entry.eventmask & ~entry.fired_mask;
				unsigned int events = 0;
				if (entry.listening) {
					// REP_ACCEPT is monitored only on listening stream sockets
					if (active & REP_ACCEPT) events |= BSDPOLL_READ;
				} else if (!entry.connecting && (entry.connected || entry.datagram)) {
					// Stream EOF (REP_CLOSE) needs a readable socket; a queued
					// datagram would keep a close-only poll readable forever
					if ((active & REP_READ) || (!entry.datagram && (active & REP_CLOSE)))
						events |= BSDPOLL_READ;
					if (active & REP_WRITE) events |= BSDPOLL_WRITE;
				}
				if (entry.connecting && (active & (REP_CONNECT | REP_ERROR | REP_WRITE)))
					events |= BSDPOLL_WRITE;
				if (active & REP_OOB) events |= BSDPOLL_EXCEPT;
				if (events) {
					fds.push_back({ entry.s, events, 0, entry.sd });
					watched.push_back(entry);
				}
			}
		}
		int error = 0;
		int result = host_wait_poll(&wait, fds.data(), (unsigned int)fds.size(), 1000, &error);
		if (result == -2) {
			char bytes[256];
			while (read_pipe(monitor->wake_pipe[0], bytes, sizeof(bytes)) > 0) {}
			continue;
		}
		if (result <= 0)
			continue;
		std::unique_lock<std::mutex> guard(monitor->mutex);
		for (unsigned int i = 0; i < watched.size(); i++) {
			for (socket_event_entry &entry : monitor->socket_list) {
				if (entry.sb != watched[i].sb || entry.sd != watched[i].sd || entry.s != watched[i].s)
					continue;
				int active = entry.eventmask & ~entry.fired_mask;
				int events = 0;
				if (fds[i].ready & BSDPOLL_READ) {
					if (entry.listening) {
						events |= REP_ACCEPT;
					} else if (entry.datagram) {
						/* An empty datagram is readable, not a stream EOF. */
						events |= REP_READ;
					} else {
						char byte;
						int peek = recv(entry.s, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
						if (peek >= 0) events |= REP_READ;
						if (peek == 0) events |= REP_CLOSE;
					}
				}
				if (fds[i].ready & BSDPOLL_WRITE) {
					if (entry.connecting) {
						/* Keep the failure for SO_ERROR: the guest reads it
						 * after the event, and a plain getsockopt() here
						 * would consume it. */
						int connect_error = bsdsock_poll_socket_error(entry.s);
						entry.connecting = false;
						entry.connected = !connect_error;
						events |= REP_CONNECT;
						if (connect_error) events |= REP_ERROR;
					}
					if (entry.connected || entry.datagram) events |= REP_WRITE;
				}
				if (fds[i].ready & BSDPOLL_EXCEPT) events |= REP_OOB;
				events &= active;
				if (events) {
					bsdsock_post_event(entry.sb, entry.sd, events);
					entry.fired_mask |= events;
					BSDTRACE((_T("BSDSOCK: Fired events 0x%x for socket %d, fired_mask now 0x%x\n"),
					          events, entry.sd, entry.fired_mask));
				}
				break;
			}
		}
		guard.unlock();

		// Throttle the loop to prevent lock starvation of the Amiga Task
		// If we spin freely, addtosigqueue() locks can starve GetSocketEvents().
		SDL_Delay(10);
	}

	BSDLOG("BSDSOCK: Event monitor thread exiting\n");
	return 0;
}

static void wake_event_monitor()
{
	char wake = 1;
	if (write_pipe(g_event_monitor->wake_pipe[1], &wake, 1) < 0) {
		/* The pipe is non-blocking: a full pipe already has a wakeup pending. */
	}
}

// Start the event monitor thread
static bool start_event_monitor()
{
	if (g_event_monitor) {
		return true; // Already running
	}

	g_event_monitor = new event_monitor();
	if (!g_event_monitor) {
		write_log("BSDSOCK: Failed to allocate event monitor\n");
		return false;
	}

	// Create wake pipe
	if (pipe(g_event_monitor->wake_pipe) < 0) {
		write_log("BSDSOCK: Failed to create wake pipe: %d\n", errno);
		delete g_event_monitor;
		g_event_monitor = nullptr;
		return false;
	}

	fcntl(g_event_monitor->wake_pipe[0], F_SETFL, O_NONBLOCK);
	fcntl(g_event_monitor->wake_pipe[1], F_SETFL, O_NONBLOCK);

	// Initialize state
	g_event_monitor->running = true;
	g_event_monitor->socket_list.clear();

	// Start thread
	if (!uae_start_thread("bsdsock_event_monitor", event_monitor_thread, g_event_monitor, &g_event_monitor->thread)) {
		write_log("BSDSOCK: Failed to start event monitor thread\n");
		close_pipe(g_event_monitor->wake_pipe[0]);
		close_pipe(g_event_monitor->wake_pipe[1]);
		delete g_event_monitor;
		g_event_monitor = nullptr;
		return false;
	}

	BSDLOG("BSDSOCK: Event monitor started\n");
	return true;
}

// Stop the event monitor thread
static void stop_event_monitor()
{
	if (!g_event_monitor) {
		return;
	}

	BSDLOG("BSDSOCK: Stopping event monitor\n");

	// Signal thread to stop
	g_event_monitor->running = false;

	// Wake up the thread
	wake_event_monitor();

	// Wait for thread to exit
	uae_wait_thread(&g_event_monitor->thread);

	// Cleanup
	close_pipe(g_event_monitor->wake_pipe[0]);
	close_pipe(g_event_monitor->wake_pipe[1]);
	delete g_event_monitor;
	g_event_monitor = nullptr;

	BSDLOG("BSDSOCK: Event monitor stopped\n");
}

// Register a socket for event monitoring
static bool register_socket_events(struct socketbase* sb, int sd, SOCKET_TYPE s, int eventmask)
{
	if (!valid_amiga_socket_descriptor(sb, sd)) {
		errno = EBADF;
		return false;
	}

	if (!g_event_monitor) {
		if (!start_event_monitor()) {
			write_log("BSDSOCK: Failed to start event monitor for socket %d\n", sd);
			errno = ENOMEM;
			return false;
		}
	}

	std::lock_guard<std::mutex> guard(g_event_monitor->mutex);

	// Check if socket already registered
	bool found = false;
	for (auto& entry : g_event_monitor->socket_list) {
		if (entry.sb == sb && entry.sd == sd) {
			// Update existing entry
			entry.eventmask = eventmask;
			entry.fired_mask &= eventmask;
			refresh_socket_state(entry);
			found = true;
			BSDTRACE((_T("BSDSOCK: Updated event mask 0x%x for socket %d\n"), eventmask, sd));
			break;
		}
	}

	if (!found) {
		// Add new entry. `connected` stays the real getpeername() result:
		// REP_CONNECT semantics must not fire for unconnected datagram sockets.
		socket_event_entry entry;
		entry.sb = sb;
		entry.sd = sd;
		entry.s = s;
		entry.eventmask = eventmask;
		entry.connecting = false;
		refresh_socket_state(entry);
		entry.fired_mask = 0;
		g_event_monitor->socket_list.push_back(entry);

		BSDTRACE((_T("BSDSOCK: Registered socket %d (native %d) for event monitoring (mask 0x%x)\n"), sd, s, eventmask));
	}

	// Wake up monitor thread to rebuild its poll set
	wake_event_monitor();
	return true;
}

// Unregister a socket from event monitoring
static void unregister_socket_events(struct socketbase* sb, int sd)
{
	if (!g_event_monitor) {
		return;
	}

	std::lock_guard<std::mutex> guard(g_event_monitor->mutex);

	// Remove socket from list
	auto it = g_event_monitor->socket_list.begin();
	while (it != g_event_monitor->socket_list.end()) {
		if (it->sb == sb && it->sd == sd) {
			it = g_event_monitor->socket_list.erase(it);
			BSDTRACE((_T("BSDSOCK: Unregistered socket %d from event monitoring\n"), sd));
		} else {
			++it;
		}
	}

	// Wake up monitor thread
	wake_event_monitor();
}

// Unregister all sockets for a socketbase (called during cleanup)
static void unregister_all_socket_events(struct socketbase* sb)
{
	if (!g_event_monitor) {
		return;
	}

	std::lock_guard<std::mutex> guard(g_event_monitor->mutex);

	bool removed = false;
	auto it = g_event_monitor->socket_list.begin();
	while (it != g_event_monitor->socket_list.end()) {
		if (it->sb == sb) {
			it = g_event_monitor->socket_list.erase(it);
			removed = true;
		} else {
			++it;
		}
	}

	if (removed)
		wake_event_monitor();
}

// Set the connecting state for a socket
static void set_socket_connecting(struct socketbase* sb, int sd, bool connecting)
{
	if (!g_event_monitor || !valid_amiga_socket_descriptor(sb, sd)) return;

	std::lock_guard<std::mutex> guard(g_event_monitor->mutex);
	for (auto& entry : g_event_monitor->socket_list) {
		if (entry.sb == sb && entry.sd == sd) {
			entry.connecting = connecting;
			BSDTRACE((_T("BSDSOCK: Socket %d connecting state set to %d\n"), sd, connecting));
			break;
		}
	}
	// Wake up monitor to update handling
	wake_event_monitor();
}

// Re-enable specific events for a socket (called by IO functions)
static void socket_reenable_events(struct socketbase* sb, int sd, int events)
{
	if (!g_event_monitor || !valid_amiga_socket_descriptor(sb, sd)) return;

	std::lock_guard<std::mutex> guard(g_event_monitor->mutex);
	for (auto& entry : g_event_monitor->socket_list) {
		if (entry.sb == sb && entry.sd == sd) {
			if (entry.fired_mask & events) {
				entry.fired_mask &= ~events;
				BSDTRACE((_T("BSDSOCK: Re-enabled events 0x%x for socket %d\n"), events, sd));
				// Wake up monitor to check this socket again
				wake_event_monitor();
			}
			break;
		}
	}
}

static void copysockaddr_a2n(struct sockaddr_in *addr, const struct socketbase *sb)
{
	addr->sin_family = sb->peer_family == 2 ? AF_INET : sb->peer_family;
	addr->sin_port = htons(sb->peer_port);
	addr->sin_addr.s_addr = htonl(sb->peer_address);
}

/*
 * Reads and validates a guest sockaddr on the trap thread, so a worker never
 * has to fail on guest memory. The result goes to the socketbase for it.
 */
static bool read_guest_address(TrapContext *ctx, SB, uae_u32 address, uae_u32 length)
{
	bsdsock_address value;
	if (!bsdsock_read_address(ctx, sb, address, length, &value))
		return false;
	sb->peer_family = value.family;
	sb->peer_port = value.port;
	sb->peer_address = value.address;
	return true;
}

/* Remembers the native peer address a worker received, in Amiga byte order. */
static void save_native_address(SB, const struct sockaddr_in *addr, socklen_t length)
{
	sb->has_peer = length != 0;
	sb->peer_family = addr->sin_family == AF_INET ? 2 : addr->sin_family;
	sb->peer_port = ntohs(addr->sin_port);
	sb->peer_address = ntohl(addr->sin_addr.s_addr);
}

/*
 * Writes the saved peer address to the guest and reports its Amiga length.
 * The capacity is the one that accept() or recvfrom() checked before the call.
 */
static void write_guest_address(TrapContext *ctx, SB, uae_u32 address, uae_u32 length_address,
	uae_u32 capacity)
{
	if (!sb->has_peer) {
		/* The host reported none, as for a connected stream socket. */
		trap_put_long(ctx, length_address, 0);
		return;
	}
	bsdsock_address value = { sb->peer_address, sb->peer_port, sb->peer_family };
	if (bsdsock_write_address(ctx, sb, address, capacity, &value))
		trap_put_long(ctx, length_address, 16);
}

/*
 * Copy a hostent object from native space to amiga space
 */
/*
 * Host-side copy of a gethostby*() result. The socket thread does the
 * lookup and saves the result here; host_gethostbynameaddr() then builds
 * the Amiga hostent in the trap context, because allocating Amiga memory
 * needs a trap context.
 */
struct unix_hostent_copy {
	int addrtype;
	int length;
	std::string name;
	std::vector<std::string> aliases;
	std::vector<std::string> addrs;
};

static std::mutex hostent_copy_mutex;
static std::unordered_map<struct socketbase*, unix_hostent_copy> hostent_copies;

static void save_hostent(SB, const struct hostent* hostent)
{
	unix_hostent_copy h;
	int i;

	h.addrtype = hostent->h_addrtype;
	h.length = hostent->h_length;
	if (hostent->h_name != nullptr)
		h.name = hostent->h_name;
	if (hostent->h_aliases != nullptr) {
		for (i = 0; hostent->h_aliases[i]; i++)
			h.aliases.emplace_back(hostent->h_aliases[i]);
	}
	if (hostent->h_addr_list != nullptr) {
		for (i = 0; hostent->h_addr_list[i]; i++)
			h.addrs.emplace_back(hostent->h_addr_list[i], hostent->h_length);
	}

	std::lock_guard<std::mutex> lock(hostent_copy_mutex);
	hostent_copies[sb] = std::move(h);
}

static bool take_hostent(SB, unix_hostent_copy* h)
{
	std::lock_guard<std::mutex> lock(hostent_copy_mutex);
	auto it = hostent_copies.find(sb);
	if (it == hostent_copies.end())
		return false;
	*h = std::move(it->second);
	hostent_copies.erase(it);
	return true;
}

static void drop_hostent(SB)
{
	std::lock_guard<std::mutex> lock(hostent_copy_mutex);
	hostent_copies.erase(sb);
}

/*
 * Copy a hostent object from native space to amiga space
 */
static void copyHostent(TrapContext* ctx, const unix_hostent_copy* hostent, SB)
{
	int size = 28;
	int i;
	int numaddr = static_cast<int>(hostent->addrs.size());
	int numaliases = static_cast<int>(hostent->aliases.size());
	uae_u32 aptr;

	size += static_cast<int>(hostent->name.size()) + 1;
	for (i = 0; i < numaliases; i++)
		size += static_cast<int>(hostent->aliases[i].size()) + 5;
	size += numaddr * (hostent->length + 4);

	// The buffer starts at 1024 bytes; grow it for larger results
	if (sb->hostent && sb->hostentsize < size) {
		uae_FreeMem(ctx, sb->hostent, sb->hostentsize, sb->sysbase);
		sb->hostent = 0;
		sb->hostentsize = 0;
	}

	if (!sb->hostent) {
		sb->hostent = uae_AllocMem(ctx, size, 0, sb->sysbase);
		if (!sb->hostent) {
			write_log("BSDSOCK: WARNING - copyHostent() ran out of Amiga memory (couldn't allocate %d bytes)\n", size);
			bsdsocklib_seterrno(ctx, sb, 12); // ENOMEM
			return;
		}
		sb->hostentsize = size;
	}

	aptr = sb->hostent + 28 + numaliases * 4 + numaddr * 4;

	// transfer hostent to Amiga memory
	trap_put_long(ctx, sb->hostent + 4, sb->hostent + 20);
	trap_put_long(ctx, sb->hostent + 8, hostent->addrtype);
	trap_put_long(ctx, sb->hostent + 12, hostent->length);
	trap_put_long(ctx, sb->hostent + 16, sb->hostent + 24 + numaliases * 4);

	for (i = 0; i < numaliases; i++)
		trap_put_long(ctx, sb->hostent + 20 + i * 4, addstr(ctx, &aptr, hostent->aliases[i].c_str()));
	trap_put_long(ctx, sb->hostent + 20 + numaliases * 4, 0);

	for (i = 0; i < numaddr; i++) {
		trap_put_long(ctx, sb->hostent + 24 + (numaliases + i) * 4, addmem(ctx, &aptr, hostent->addrs[i].data(), hostent->length));
	}
	trap_put_long(ctx, sb->hostent + 24 + numaliases * 4 + numaddr * 4, 0);
	trap_put_long(ctx, sb->hostent, aptr);
	addstr(ctx, &aptr, hostent->name.c_str());

	bsdsocklib_seterrno(ctx, sb, 0);
}

/*
 * Copy a protoent object from native space to Amiga space
 */
static void copyProtoent(TrapContext* ctx, SB, const struct protoent* p)
{
	int size = 16;
	int numaliases = 0;
	int i;
	uae_u32 aptr;

	// compute total size of protoent
	if (p->p_name != NULL)
		size += strlen(p->p_name) + 1;

	if (p->p_aliases != NULL)
		while (p->p_aliases[numaliases])
			size += strlen(p->p_aliases[numaliases++]) + 5;

	if (sb->protoent) {
		uae_FreeMem(ctx, sb->protoent, sb->protoentsize, sb->sysbase);
	}

	sb->protoent = uae_AllocMem(ctx, size, 0, sb->sysbase);

	if (!sb->protoent) {
		write_log("BSDSOCK: WARNING - copyProtoent() ran out of Amiga memory (couldn't allocate %d bytes)\n", size);
		bsdsocklib_seterrno(ctx, sb, 12); // ENOMEM
		return;
	}

	sb->protoentsize = size;

	aptr = sb->protoent + 16 + numaliases * 4;

	// transfer protoent to Amiga memory
	trap_put_long(ctx, sb->protoent + 4, sb->protoent + 12);
	trap_put_long(ctx, sb->protoent + 8, p->p_proto);

	for (i = 0; i < numaliases; i++)
		trap_put_long(ctx, sb->protoent + 12 + i * 4, addstr(ctx, &aptr, p->p_aliases[i]));
	trap_put_long(ctx, sb->protoent + 12 + numaliases * 4, 0);
	trap_put_long(ctx, sb->protoent, aptr);
	addstr(ctx, &aptr, p->p_name);
	bsdsocklib_seterrno(ctx, sb, 0);
}

uae_u32 bsdthr_Accept_2 (SB)
{
	struct sockaddr_in addr{};
	socklen_t hlen = sizeof (struct sockaddr_in);
	int s = accept (sb->s, (struct sockaddr *)&addr, &hlen);

	if (s < 0)
		return -1;
	/* The descriptor and the guest address are set up on the trap thread. */
	save_native_address(sb, &addr, hlen);
	BSDLOG ("Accept: NativeSide %d, len %d", s, hlen);
	printSockAddr (&addr);
	return s;
}

uae_u32 bsdthr_Recv_2 (SB)
{
	int foo;
	int socktype = 0;
	socklen_t optlen = sizeof(socktype);
	getsockopt(sb->s, SOL_SOCKET, SO_TYPE, (char*)&socktype, &optlen);
	int retries = (socktype == SOCK_RAW) ? 5 : 1;
	if (!sb->want_peer) {
		ssize_t n;
		do {
			if (sb->s != -1 && socktype == SOCK_RAW) {
				BSDLOG("[RAW RECV] fd=%d, buf=%p, len=%d, flags=0x%x\n", sb->s, sb->buf, sb->len, sb->flags);
			}
			n = recv(sb->s, (char*)sb->buf, sb->len, sb->flags /*| MSG_NOSIGNAL*/);
			foo = (int)n;
			{ int _e = errno; BSDLOG("recv2, recv returns %d, errno is %d\n", foo, _e); errno = _e; }
			if (foo >= 0) break;
		} while (errno == EINTR && --retries > 0);
	} else {
		struct sockaddr_in addr{};
		socklen_t l = sizeof(struct sockaddr_in);
		ssize_t n;
		do {
			if (sb->s != -1 && socktype == SOCK_RAW) {
				BSDLOG("[RAW RECVFROM] fd=%d, buf=%p, len=%d, flags=0x%x\n", sb->s, sb->buf, sb->len, sb->flags);
			}
			n = recvfrom(sb->s, (char*)sb->buf, sb->len, sb->flags | MSG_NOSIGNAL, (struct sockaddr *)&addr, &l);
			foo = (int)n;
			{ int _e = errno; BSDLOG("recv2, recvfrom returns %d, errno is %d\n", foo, _e); errno = _e; }
			if (foo >= 0) {
				save_native_address(sb, &addr, l);
				break;
			}
		} while (errno == EINTR && --retries > 0);
	}
	return foo;
}

uae_u32 bsdthr_Send_2 (SB)
{
    if (!sb->has_peer) {
        ssize_t n;
        if (sb->s != -1) {
            int socktype = 0;
            socklen_t optlen = sizeof(socktype);
            getsockopt(sb->s, SOL_SOCKET, SO_TYPE, (char*)&socktype, &optlen);
            if (socktype == SOCK_RAW) {
                BSDLOG("[RAW SEND] fd=%d, buf=%p, len=%d, flags=0x%x\n", sb->s, sb->buf, sb->len, sb->flags);
            }
        }
        n = send (sb->s, (const char*)sb->buf, sb->len, sb->flags | MSG_NOSIGNAL);
        return (int)n;
    } else {
        struct sockaddr_in addr{};
        int l = sizeof (struct sockaddr_in);
        ssize_t n;
        copysockaddr_a2n (&addr, sb);
        if (sb->s != -1) {
            int socktype = 0;
            socklen_t optlen = sizeof(socktype);
            getsockopt(sb->s, SOL_SOCKET, SO_TYPE, (char*)&socktype, &optlen);
            if (socktype == SOCK_RAW) {
                BSDLOG("[RAW SENDTO] fd=%d, buf=%p, len=%d, flags=0x%x\n", sb->s, sb->buf, sb->len, sb->flags);
            }
        }
        n = sendto (sb->s, (const char*)sb->buf, sb->len, sb->flags | MSG_NOSIGNAL, (struct sockaddr *)&addr, l);
        return (int)n;
    }
}

uae_u32 bsdthr_Connect_2 (SB)
{
	if (sb->action == 1) {
		struct sockaddr_in addr{};
		int len = sizeof (struct sockaddr_in);
		int retval;
		copysockaddr_a2n (&addr, sb);
		retval = connect (sb->s, (struct sockaddr *)&addr, len);
		{ int _e = errno; BSDLOG ("Connect returns %d, errno is %d\n", retval, _e); errno = _e; }
		/* Hack: I need to set the action to something other than
		 * 1 but I know action == 2 does the correct thing
		 */
		sb->action = 2;
		if (retval == 0) {
			 errno = 0;
		}
		return retval;
	} else {
		int foo;
		socklen_t bar;
		bar = sizeof (foo);
		if (getsockopt (sb->s, SOL_SOCKET, SO_ERROR, (char*)&foo, &bar) == 0) {
			errno = foo;
			BSDLOG("Connect status is %d\n", foo); /* write_log may clobber errno */
			errno = foo; /* restore after write_log */
			return (foo == 0) ? 0 : -1;
		}
		return -1;
	}
}

uae_u32 bsdthr_SendRecvAcceptConnect (uae_u32 (*tryfunc)(SB), SB)
{
	return bsdthr_blockingstuff (tryfunc, sb);
}

uae_u32 bsdthr_blockingstuff(uae_u32(*tryfunc)(SB), SB)
{
    int done = 0, foo = 0;
    long flags;
    int nonblock;
    int saved_errno = 0;
    int interrupted = 0; /* sockabort fired: caller must see EINTR, not saved_errno */
    int socktype = 0;
    socklen_t optlen = sizeof(socktype);
    int is_raw = 0;
    struct timeval orig_timeout = {0}, timeout = {0};
    socklen_t tvlen = sizeof(orig_timeout);
    int timeout_set = 0;
    if ((flags = fcntl(sb->s, F_GETFL)) == -1)
        flags = 0;
    /* Read the guest's timeout before the raw-socket override below replaces
     * SO_RCVTIMEO. Connect (1) and accept (6) wait without a limit, as on BSD. */
    const auto direction = sb->action == 3 ? bsdsock_blocking::direction::receive
        : sb->action == 2 ? bsdsock_blocking::direction::send
        : bsdsock_blocking::direction::none;
    bsdsock_blocking::wait_clock::time_point deadline;
    const bool has_deadline = bsdsock_blocking::socket_deadline(sb->s, direction,
        bsdsock_blocking::wait_clock::now(), deadline);
    // Check if this is a raw socket
    if (getsockopt(sb->s, SOL_SOCKET, SO_TYPE, (char*)&socktype, &optlen) == 0 && socktype == SOCK_RAW) {
        is_raw = 1;
        // Save original timeout
        if (getsockopt(sb->s, SOL_SOCKET, SO_RCVTIMEO, (char*)&orig_timeout, &tvlen) == 0) {
            timeout_set = 1;
        }
        // Set a 1 second timeout for raw sockets, or the guest's receive
        // timeout when it is shorter, so recv() cannot outlast the deadline
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;
        if (timeout_set && direction == bsdsock_blocking::direction::receive && has_deadline
            && orig_timeout.tv_sec == 0)
            timeout = orig_timeout;
        setsockopt(sb->s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
    }
    nonblock = (flags & O_NONBLOCK);
    // Only set non-blocking for non-raw sockets
    if (!is_raw) {
        fcntl(sb->s, F_SETFL, flags | O_NONBLOCK);
    }
    while (!done) {
        done = 1;
        do {
            foo = tryfunc(sb);
        } while (foo < 0 && errno == EINTR); // retry on EINTR
        /* Save errno immediately after tryfunc() — any intervening call (write_log,
         * getsockopt, etc.) can clobber it. Use saved_errno for all checks below,
         * and restore it so code inside the block that reads errno directly is consistent. */
        saved_errno = errno;
        if (foo < 0 && !nonblock) {
            errno = saved_errno;
            if ((saved_errno == EAGAIN) || (saved_errno == EWOULDBLOCK) || (saved_errno == EINPROGRESS)) {
                const bool want_read = sb->action == 3 || sb->action == 6;
                const auto wait = bsdsock_blocking::wait_for_socket(sb->s, sb->sockabort[0], want_read,
                    has_deadline ? &deadline : nullptr);
                if (wait == bsdsock_blocking::wait_result::error) {
                    int _select_err = errno; /* save before write_log/fcntl/setsockopt clobber it */
                    BSDLOG("Blocking wait(%d) returns -1,errno is %d\n", sb->sockabort[0], _select_err);
                    if (!is_raw) fcntl(sb->s, F_SETFL, flags);
                    if (is_raw && timeout_set) setsockopt(sb->s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&orig_timeout, sizeof(orig_timeout));
                    errno = _select_err; /* restore after cleanup calls */
                    return -1;
                }

                if (wait == bsdsock_blocking::wait_result::aborted) {
                    /* reset sock abort pipe */
                    /* read from the pipe to reset it */
                    BSDLOG("select aborted from signal\n");

                    clearsockabort(sb);
                    BSDLOG("Done read\n");
                    errno = EINTR;
                    interrupted = 1;
                    done = 1;
                }
                else if (wait == bsdsock_blocking::wait_result::timed_out) {
                    /* SO_RCVTIMEO/SO_SNDTIMEO expired with nothing transferred:
                     * BSD reports EWOULDBLOCK, which mapErrno turns into Amiga 35. */
                    BSDLOG("Blocking call on fd %d timed out\n", sb->s);
                    saved_errno = EAGAIN;
                    done = 1;
                }
                else {
                    done = 0;
                }
            }
            else if (errno == EINTR)
                done = 1;
        }
    }
    if (!is_raw) fcntl(sb->s, F_SETFL, flags);
    if (is_raw && timeout_set) setsockopt(sb->s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&orig_timeout, sizeof(orig_timeout));
    /* Restore errno after fcntl/setsockopt cleanup — caller (bsdlib_threadfunc) reads
     * errno via SETERRNO immediately after we return. An aborted blocking call must
     * keep EINTR; restoring saved_errno here would report EAGAIN/EINPROGRESS instead. */
    errno = interrupted ? EINTR : saved_errno;
    return foo;
}

static int bsdlib_threadfunc(void* arg)
{
	auto* sb = (struct socketbase*)arg;

	BSDLOG("THREAD_START\n");

	while (1) {
		uae_sem_wait(&sb->sem);

		BSDLOG("Socket thread got action %d\n", sb->action);

		/* The trap handler that waits for this reports the errors. */
		sb->error = -1;
		sb->herror = 0;

		switch (sb->action) {
		case 0:       /* kill thread (CloseLibrary) */

			BSDLOG("THREAD_END\n");

			return 0;

		case 1:       /* Connect */
			sb->resultval = bsdthr_SendRecvAcceptConnect(bsdthr_Connect_2, sb);
			sb->error = (int)sb->resultval < 0 ? mapErrno(errno) : 0;
			break;

		case 2:       /* Send[to] */
			sb->resultval = bsdthr_SendRecvAcceptConnect(bsdthr_Send_2, sb);
			sb->error = (int)sb->resultval < 0 ? mapErrno(errno) : 0;
			break;

		case 3:       /* Recv[from] */
			sb->resultval = bsdthr_SendRecvAcceptConnect(bsdthr_Recv_2, sb);
			sb->error = (int)sb->resultval < 0 ? mapErrno(errno) : 0;
			break;

		case 6:       /* Accept */
			sb->resultval = bsdthr_SendRecvAcceptConnect(bsdthr_Accept_2, sb);
			sb->error = (int)sb->resultval < 0 ? mapErrno(errno) : 0;
			break;

		case 4:      /* Gethostbyname */
		case 7: {    /* Gethostbyaddr */
#if defined(__linux__)
			struct hostent hent, *result = nullptr;
			char buf[1024];
			int herr = 0;
			const int error = sb->action == 4
				? gethostbyname_r(sb->lookup_arg, &hent, buf, sizeof(buf), &result, &herr)
				: gethostbyaddr_r(sb->lookup_arg, sb->a_addrlen, sb->flags,
					&hent, buf, sizeof(buf), &result, &herr);
			if (!error && result) {
				save_hostent(sb, result);
			} else {
				sb->herror = herr > 0 ? herr : NO_RECOVERY;
				sb->error = mapErrno(error);
			}
#else
			std::lock_guard<std::mutex> lock(bsdsock_mutex);
			errno = 0;
			struct hostent* result = sb->action == 4
				? gethostbyname(sb->lookup_arg)
				: gethostbyaddr(sb->lookup_arg, sb->a_addrlen, sb->flags);
			if (result) {
				save_hostent(sb, result);
			} else {
				sb->herror = h_errno > 0 ? h_errno : NO_RECOVERY;
				sb->error = mapErrno(errno);
			}
#endif
			break;
		}
		}
		atomic_set(&sb->finished, 1);
		SETSIGNAL;
		uae_sem_post(&sb->completion);
	}
	return 0;        /* Just to keep GCC happy.. */
}

/* SIOCGIFFLAGS, SIOCGIF{ADDR,DSTADDR,BRDADDR,NETMASK} and SIOCGIFCONF. */
static int host_interface_ioctl(TrapContext *ctx, SB, bsdsock_ifinfo::request req, uae_u32 arg)
{
	using namespace bsdsock_ifinfo;

	struct ifaddrs *list;
	if (getifaddrs(&list) != 0) {
		SETERRNO;
		return -1;
	}

	int err = 0;
	if (req == request::conf) {
		const uae_s32 len = trap_get_long(ctx, arg);
		const uae_u32 bufptr = trap_get_long(ctx, arg + 4);
		if (len > 0 && !bufptr) {
			err = 14; /* EFAULT */
		} else {
			const size_t needed = conf_size(list);
			const size_t capacity = len > 0 ? static_cast<size_t>(len) : 0;
			std::vector<uint8_t> buf(capacity < needed ? capacity : needed);
			const size_t used = conf(list, buf.data(), buf.size());
			if (used)
				trap_put_bytes(ctx, buf.data(), bufptr, static_cast<int>(used));
			trap_put_long(ctx, arg, static_cast<uae_u32>(used));
		}
	} else {
		char name[name_size + 1];
		trap_get_bytes(ctx, name, arg, name_size);
		name[name_size] = 0;
		uint8_t value[value_size];
		err = query(list, name, req, value);
		if (!err)
			trap_put_bytes(ctx, value, arg + name_size, value_size);
	}
	freeifaddrs(list);

	if (err) {
		bsdsocklib_seterrno(ctx, sb, err);
		return -1;
	}
	return 0;
}

void clearsockabort(SB)
{
	int chr;
	int num;

	while ((num = read_pipe(sb->sockabort[0], &chr, sizeof(chr))) >= 0) {
		BSDLOG("Sockabort got %d bytes\n", num);
	}
}

int init_socket_layer(void)
{
	int result = 0;
	ensure_winsock();

	if (currprefs.socket_emu) {
		return 1;
	}

	return result;
}

void deinit_socket_layer(void)
{
	stop_event_monitor();
}

bool host_sbresize(SB, int size)
{
	return true;
}

int host_sbinit (TrapContext *ctx, SB)
{
	if (pipe (sb->sockabort) < 0) {
		return 0;
	}

	if (fcntl (sb->sockabort[0], F_SETFL, O_NONBLOCK) < 0) {
		write_log ("Set nonblock failed %d\n", errno);
	}

	if (uae_sem_init (&sb->sem, 0, 0)) {
		write_log ("BSDSOCK: Failed to create semaphore.\n");
		close_pipe (sb->sockabort[0]);
		close_pipe (sb->sockabort[1]);
		return 0;
	}
	if (uae_sem_init (&sb->completion, 0, 0)) {
		write_log ("BSDSOCK: Failed to create semaphore.\n");
		uae_sem_destroy (&sb->sem);
		close_pipe (sb->sockabort[0]);
		close_pipe (sb->sockabort[1]);
		return 0;
	}

	/* Alloc hostent buffer */
	sb->hostent = uae_AllocMem (ctx, 1024, 0, sb->sysbase);
	sb->hostentsize = 1024;

	/* @@@ The thread should be PTHREAD_CREATE_DETACHED */
	if (uae_start_thread ("bsdsocket", bsdlib_threadfunc, (void *)sb, &sb->thread) == BAD_THREAD) {
		write_log ("BSDSOCK: Failed to create thread.\n");
		uae_sem_destroy (&sb->sem);
		uae_sem_destroy (&sb->completion);
		close_pipe (sb->sockabort[0]);
		close_pipe (sb->sockabort[1]);
		return 0;
	}
	return 1;
}

void host_closesocketquick (int s)
{
	bsdsock_forget_socket_error(s);
	forget_socket_metadata(s);
	struct linger l{};
	l.l_onoff = 0;
	l.l_linger = 0;
	if(s != -1) {
		setsockopt (s, SOL_SOCKET, SO_LINGER, (const char*)&l, sizeof(l));
		close_socket (s);
	}
}

void host_sbcleanup (SB)
{
	if (!sb) {
		return;
	}

	unregister_all_socket_events(sb);

	uae_thread_id thread = sb->thread;
	/* Abort any pending blocking operation BEFORE closing the pipe.
	 * Without this, a connect() blocked in select() inside bsdthr_blockingstuff
	 * will never see the wakeup and the thread hangs forever. */
	if (thread) {
		sb->action = 0;
		sockabort(sb);           /* unblocks any select() waiting on sockabort[0] */
		if (sb->sem) {
			uae_sem_post(&sb->sem);  /* wakes thread if blocked on semaphore instead */
		}

		/* We need to join with the socket thread to allow the thread to die
		 * and clean up resources when the underlying thread layer is pthreads.
		 * Ideally, this shouldn't be necessary, but, for example, when SDL uses
		 * pthreads, it always creates joinable threads - and we can't do anything
		 * about that. */
		uae_wait_thread (&thread);
		sb->thread = nullptr;
		drop_hostent(sb);
	}

	if (sb->sem) {
		uae_sem_destroy(&sb->sem);
	}
	if (sb->completion) {
		uae_sem_destroy(&sb->completion);
	}

	close_pipe (sb->sockabort[0]);
	close_pipe (sb->sockabort[1]);
	/* The native sockets are closed by the caller, which knows which handles
	 * other descriptors, tasks or the public socket pool still share. */
}

void host_sbreset (void)
{
	stop_event_monitor();
}

void sockabort (SB)
{
	int chr = 1;
	if (!sb || sb->sockabort[1] < 0) {
		return;
	}
	BSDLOG ("Sock abort!!\n");
	if (write_pipe (sb->sockabort[1], &chr, sizeof (chr)) != sizeof (chr)) {
		write_log("sockabort - did not write %zd bytes\n", sizeof(chr));
	}
}

int host_socket(TrapContext *ctx, SB, int af, int type, int protocol)
{
    int sd;
    int s;
#if defined(__HAIKU__)
    /* On Haiku AF_INET=1, but Amiga/BSD use AF_INET=2. Translate. */
    if (af == 2) af = AF_INET;
#endif

    BSDLOG("socket(%s,%s,%d) -> ",af == AF_INET ? "AF_INET" : "AF_other",
           type == SOCK_STREAM ? "SOCK_STREAM" : type == SOCK_DGRAM ?
           "SOCK_DGRAM " : type == SOCK_RAW ? "SOCK_RAW" : "SOCK_other", protocol);
    if (type == SOCK_RAW) {
        BSDLOG("[RAW SOCKET] af=%d, type=%d, protocol=%d\n", af, type, protocol);
    }

    s = socket (af, type, protocol);
#ifdef __APPLE__
    /* Darwin permits unprivileged ICMP datagram sockets. Their received
     * packets include the IPv4 header expected by Amiga raw ICMP clients. */
    bool icmp_datagram = false;
    if (s == -1 && (errno == EPERM || errno == EACCES) &&
        af == AF_INET && type == SOCK_RAW && protocol == IPPROTO_ICMP) {
        s = socket (af, SOCK_DGRAM, protocol);
        icmp_datagram = s != -1;
    }
#endif
    if (s == -1)  {
        SETERRNO;
        write_log("failed (%d)\n", sb->sb_errno);
        return -1;
    } else {
        int arg = 1;
        sd = getsd (ctx, sb, s);
        if (sd == -1) {
            write_log("host_socket: descriptor table full, closing socket %d\n", s);
            close(s);
            return -1;
        }
        setsockopt (s, SOL_SOCKET, SO_REUSEADDR, (const char*)&arg, sizeof(arg));
    }
#ifdef __APPLE__
    if (icmp_datagram) {
        std::lock_guard<std::mutex> guard(socket_metadata_mutex);
        icmp_datagram_sockets.insert(s);
    }
#endif

    sb->ftable[sd-1] = SF_BLOCKING | (type == SOCK_DGRAM ? SF_DGRAM : 0);
    BSDLOG("socket returns Amiga %d, NativeSide %d\n", sd - 1, s);
    return sd - 1;
}

int host_socket_address(TrapContext *ctx, SB, SOCKET_TYPE s,
	bsdsock_address *value, bsdsock_address_operation operation)
{
	struct sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_port = htons(value->port);
	address.sin_addr.s_addr = htonl(value->address);
	socklen_t length = sizeof(address);
	int result;
	BSDLOG("%s(%d) -> ", operation == BSDADDR_BIND ? "bind" :
		operation == BSDADDR_LOCAL ? "getsockname" : "getpeername", s);
	if (operation == BSDADDR_BIND) {
		printSockAddr (&address);
		result = ::bind(s, (struct sockaddr*)&address, length);
	} else if (operation == BSDADDR_LOCAL)
		result = getsockname(s, (struct sockaddr*)&address, &length);
	else
		result = getpeername(s, (struct sockaddr*)&address, &length);
	if (result < 0) {
		SETERRNO;
		write_log("failed (%d: %s)\n", sb->sb_errno, strerror(errno));
		// Special message for privileged ports
		if (operation == BSDADDR_BIND && errno == EACCES && value->port < 1024)
			write_log("bind() failed: Port %d is privileged (<1024), requires root privileges.\n", value->port);
		return -1;
	}
	BSDLOG("OK\n");
	value->family = 2;
	value->port = ntohs(address.sin_port);
	value->address = ntohl(address.sin_addr.s_addr);
	return 0;
}

uae_u32 host_listen(TrapContext *ctx, SB, uae_u32 sd, uae_u32 backlog)
{
	int s;
	uae_u32 success = -1;

	BSDLOG("listen(%d,%d) -> ", sd, backlog);
	s = getsock(ctx, sb, sd + 1);

	if (s == -1) {
		bsdsocklib_seterrno (ctx, sb, 9);
		return -1;
	}

	if ((success = listen (s, backlog)) != 0) {
		SETERRNO;
		write_log("failed (%d)\n", sb->sb_errno);
	} else {
		BSDLOG("OK\n");
		set_listener(s, true);
		/* REP_ACCEPT gating snapshots the listener state at registration;
		 * refresh the monitor entry so event masks armed before listen()
		 * report accept-ready. */
		if (sb->ftable[sd] & REP_ALL)
			register_socket_events(sb, sd, s, sb->ftable[sd] & REP_ALL);
	}
	return success;
}

void host_accept(TrapContext *ctx, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
	uae_u32 capacity = 0;

	sb->resultval = -1;
	sb->s = getsock(ctx, sb, sd + 1);
	if (sb->s == -1) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return;
	}
	if (!bsdsock_address_buffer(ctx, sb, name, namelen, &capacity)) {
		return;
	}

	BSDLOG("accept(%d, %x, %x)\n", sb->s, name, namelen);
	sb->action    = 6;

	uae_sem_post (&sb->sem);

	WAITSIGNAL;
	BSDLOG("Accept returns %d\n", sb->resultval);

	if (sb->resultval >= 0) {
		int native = sb->resultval;
		int sdnew = getsd (ctx, sb, native);
		if (sdnew == -1) {
			write_log("host_accept: descriptor table full, closing accepted socket %d\n", native);
			close(native);
			sb->resultval = -1;
			bsdsocklib_seterrno (ctx, sb, 24); /* EMFILE */
			return;
		}
		/* the new socket inherits the old socket's properties */
		sb->ftable[sdnew - 1] = sb->ftable[sd] & ~(REP_ALL | SET_ALL | SF_BLOCKINGINPROGRESS);
		int flags = fcntl (native, F_GETFL);
		if (flags != -1)
			fcntl (native, F_SETFL, (sb->ftable[sd] & SF_BLOCKING) ? flags & ~O_NONBLOCK : flags | O_NONBLOCK);
		if (name)
			write_guest_address (ctx, sb, name, namelen, capacity);
		sb->resultval = sdnew - 1;
		// Implicitly re-enable REP_ACCEPT
		socket_reenable_events(sb, sd, REP_ACCEPT);
	}
}

// FIXME: PUT THREAD CODE AT THIS POINT?

void host_connect(TrapContext *ctx, SB, uae_u32 sd, uae_u32 name, uae_u32 namelen)
{
	SOCKET s;

	sb->resultval = -1;
	s = getsock(ctx, sb, sd + 1);
	if (s == INVALID_SOCKET) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return;
	}
	if (!read_guest_address(ctx, sb, name, namelen))
		return;

	sb->s         = s;
	sb->action    = 1;

	/* A fresh Linux TCP socket already polls as hung up. Do not monitor
	 * completion until the worker has started connect(). */
	set_socket_connecting(sb, sd, false);
	socket_reenable_events(sb, sd, REP_CONNECT | REP_WRITE | REP_ERROR);

	uae_sem_post (&sb->sem);

	WAITSIGNAL;

	if (sb->resultval < 0 && sb->sb_errno == 36) { /* EINPROGRESS */
		set_socket_connecting(sb, sd, true);
	} else if (sb->resultval == 0 && (sb->ftable[sd] & REP_ALL)) {
		register_socket_events(sb, sd, s, sb->ftable[sd] & REP_ALL);
		bsdsock_post_event(sb, sd, REP_CONNECT);
	}
}

void host_sendto (TrapContext *ctx, SB, uae_u32 sd, uae_u32 msg, uae_u8 *hmsg, uae_u32 len, uae_u32 flags, uae_u32 to, uae_u32 tolen)
{
	static char empty;
	SOCKET s;
	char *realpt;

	sb->resultval = -1;
	s = getsock(ctx, sb, sd + 1);
	if (s == INVALID_SOCKET) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return;
	}

	if (hmsg == NULL) {
		if (len && !trap_valid_address(ctx, msg, len)) {
			bsdsocklib_seterrno (ctx, sb, 14); /* EFAULT */
			return;
		}
		realpt = len ? (char*)get_real_address (msg) : &empty;
	} else {
		realpt = (char*)hmsg;
	}
	if (to && !read_guest_address(ctx, sb, to, tolen))
		return;

	sb->s = s;
	sb->buf    = realpt;
	sb->len    = len;
	sb->flags  = flags;
	sb->has_peer = to != 0;
	sb->action = 2;

	BSDLOG("BSDSOCK: host_sendto %d called\n", sd);

	uae_sem_post (&sb->sem);

	WAITSIGNAL;

	// Implicitly re-enable REP_WRITE
	socket_reenable_events(sb, sd, REP_WRITE);
}

void host_recvfrom(TrapContext *ctx, SB, uae_u32 sd, uae_u32 msg, uae_u8 *hmsg, uae_u32 len, uae_u32 flags, uae_u32 addr, uae_u32 addrlen)
{
	static char empty;
	int s;
	uae_char *realpt;
	uae_u32 capacity = 0;

	sb->resultval = -1;
	s = getsock(ctx, sb, sd + 1);
	if (s == -1) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return;
	}

	if (hmsg == NULL) {
		if (len && !trap_valid_address(ctx, msg, len)) {
			bsdsocklib_seterrno (ctx, sb, 14); /* EFAULT */
			return;
		}
		realpt = len ? (char*)get_real_address (msg) : &empty;
	} else {
		realpt = (char*)hmsg;
	}
	if (!bsdsock_address_buffer(ctx, sb, addr, addrlen, &capacity))
		return;

	sb->s      = s;
	sb->buf    = realpt;
	sb->len    = len;
	sb->flags  = flags;
	sb->want_peer = addr != 0;
	sb->has_peer = false;
	sb->action = 3;

	BSDLOG("BSDSOCK: host_recvfrom %d called\n", sd);

	uae_sem_post (&sb->sem);

	WAITSIGNAL;

#ifdef PICASSO96
	if (hmsg == NULL && static_cast<int>(sb->resultval) > 0) {
		picasso_mark_host_write(reinterpret_cast<const uae_u8*>(realpt), sb->resultval);
	}
#endif

	if (addr && (int)sb->resultval >= 0)
		write_guest_address(ctx, sb, addr, addrlen, capacity);

	// Implicitly re-enable REP_READ and REP_OOB
	socket_reenable_events(sb, sd, REP_READ | REP_OOB);
}

uae_u32 host_shutdown(TrapContext *ctx, SB, uae_u32 sd, uae_u32 how)
{
	SOCKET s;

	BSDLOG("shutdown(%d,%d) -> ", sd, how);
	s = getsock(ctx, sb, sd + 1);

	if (s == INVALID_SOCKET) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return -1;
	}
	if (shutdown (s, how)) {
		SETERRNO;
		write_log("failed (%d)\n", sb->sb_errno);
		return -1;
	}
	BSDLOG("OK\n");
	return 0;
}

int host_socket_events(TrapContext *ctx, SB, int sd, SOCKET_TYPE s, int events)
{
	if (!events) {
		unregister_socket_events(sb, sd);
		/* Clear pending SET_* flags to prevent stale events on fd reuse */
		bsdsock_guard guard;
		sb->ftable[sd] &= ~SET_ALL;
		return 0;
	}

	// Fix for dynAMIte and other apps that rely on implicit Writability after Connect:
	// stream sockets only — a datagram socket has no connect-completion writability,
	// and the forced bit would fire an unrequested REP_WRITE notification
	if (events & REP_CONNECT) {
		int socktype = 0;
		socklen_t stlen = sizeof(socktype);
		if (!(getsockopt(s, SOL_SOCKET, SO_TYPE, (char*)&socktype, &stlen) == 0 && socktype == SOCK_DGRAM)) {
			events |= REP_WRITE;
			bsdsock_guard guard;
			sb->ftable[sd] |= REP_WRITE;
			write_log("BSDSOCK: Force-enabled REP_WRITE for socket %d (mask 0x%x)\n", sd, events);
		}
	}

	if (!register_socket_events(sb, sd, s, events)) {
		SETERRNO;
		return -1;
	}
	return 0;
}

int host_socket_error(SOCKET_TYPE s)
{
	int error = 0;
	socklen_t length = sizeof(error);
	if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&error, &length) < 0)
		return mapErrno(errno);
	return mapErrno(error);
}

int host_socket_option(TrapContext *ctx, SB, SOCKET_TYPE s,
	uae_u32 level, uae_u32 name, bsdsock_option *option, bool get)
{
#ifdef __APPLE__
	if (get && level == 0xffff && name == 0x1008) { /* SO_TYPE */
		std::lock_guard<std::mutex> guard(socket_metadata_mutex);
		if (icmp_datagram_sockets.count(s)) {
			option->value[0] = SOCK_RAW;
			return 0;
		}
	}
#endif
	if (get && level == 0xffff && name == 2) { /* SO_ACCEPTCONN */
		option->value[0] = is_listener(s);
		return 0;
	}
	if (get && level == 0xffff && name == 0x1007) { /* SO_ERROR */
		option->value[0] = bsdsock_get_socket_error(s);
		return 0;
	}
	int nativelevel = mapsockoptlevel(level);
	int nativeopt = mapsockoptname(nativelevel, name);
	if (nativeopt < 0) {
		write_log("host_socket_option: Invalid option 0x%x for level %d (native level %d)\n", name, level, nativelevel);
		bsdsocklib_seterrno(ctx, sb, 42); /* ENOPROTOOPT */
		return -1;
	}
	int value = option->value[0];
	unsigned char byte = value;
	struct linger linger = { (int)option->value[0], (int)option->value[1] };
	struct timeval timeout = { (time_t)option->value[0], (suseconds_t)option->value[1] };
	void *data = &value;
	socklen_t length = sizeof(value);
	switch (option->kind) {
	case BSDOPT_BYTE: data = &byte; length = sizeof(byte); break;
	case BSDOPT_BYTES: data = option->bytes; length = option->length; break;
	case BSDOPT_LINGER: data = &linger; length = sizeof(linger); break;
	case BSDOPT_TIMEVAL: data = &timeout; length = sizeof(timeout); break;
	default: break;
	}
	int result = get ? getsockopt(s, nativelevel, nativeopt, data, &length) :
		setsockopt(s, nativelevel, nativeopt, data, length);
	if (result < 0) {
		SETERRNO;
		return -1;
	}
	bsdsocklib_seterrno(ctx, sb, 0);
	if (get) {
		switch (option->kind) {
		case BSDOPT_BYTE: option->value[0] = byte; break;
		case BSDOPT_BYTES: option->length = length; break;
		case BSDOPT_LINGER:
			option->value[0] = linger.l_onoff;
			option->value[1] = linger.l_linger;
			break;
		case BSDOPT_TIMEVAL:
			option->value[0] = timeout.tv_sec;
			option->value[1] = timeout.tv_usec;
			break;
		default:
			option->value[0] = value;
			break;
		}
	}
	return 0;
}

int host_socket_blocking(TrapContext *ctx, SB, SOCKET_TYPE s, bool blocking)
{
	int flags = fcntl(s, F_GETFL);
	if (flags < 0 || fcntl(s, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK) < 0) {
		SETERRNO;
		return -1;
	}
	return 0;
}

uae_u32 host_socket_ioctl(TrapContext *ctx, SB, uae_u32 sd, uae_u32 request, uae_u32 arg)
{
	int sock = getsock(ctx, sb, sd + 1);

	if (sock == INVALID_SOCKET) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return -1;
	}

	if (request == 0x4004667F) { /* FIONREAD */
		int nbytes = 0;
		if (ioctl(sock, FIONREAD, &nbytes) < 0) {
			SETERRNO;
			return -1;
		}
		trap_put_long(ctx, arg, nbytes);
		return 0;
	}

	const auto iface_req = bsdsock_ifinfo::decode(request);
	if (iface_req != bsdsock_ifinfo::request::none)
		return host_interface_ioctl(ctx, sb, iface_req, arg);

	bsdsocklib_seterrno (ctx, sb, EINVAL);
	return -1;
}

int host_CloseSocket(TrapContext *ctx, SB, int sd)
{
	int s = getsock(ctx, sb, sd + 1);
	int retval;

	if (s == INVALID_SOCKET) {
		bsdsocklib_seterrno (ctx, sb, 9); /* EBADF */
		return -1;
	}

	BSDLOG("CloseSocket Amiga: %d, NativeSide %d\n", sd, s);

	// Unregister from event monitoring if registered
	unregister_socket_events(sb, sd);
	// Clear pending event flags to prevent stale GetSocketEvents on fd reuse
	{
		bsdsock_guard guard;
		if (valid_amiga_socket_descriptor(sb, sd))
			sb->ftable[sd] &= ~SET_ALL;
	}
	/* Other descriptors, tasks or the public socket pool may still use the
	 * native handle: only the last one closes it. */
	if (checksd(ctx, sb, sd + 1))
		return 0;

	bsdsock_forget_socket_error(s);
	forget_socket_metadata(s);
	retval = close_socket (s);
	if (retval < 0)
		SETERRNO;
	else
		bsdsocklib_seterrno (ctx, sb, 0);
	releasesock (ctx, sb, sd + 1);
	return retval;
}

bsdsock_wait *host_wait_create()
{
	int descriptors[2];
	if (pipe(descriptors) < 0)
		return NULL;
	if (fcntl(descriptors[0], F_SETFL, O_NONBLOCK) < 0 ||
		fcntl(descriptors[1], F_SETFL, O_NONBLOCK) < 0) {
		close(descriptors[0]);
		close(descriptors[1]);
		return NULL;
	}
	bsdsock_wait *wait = new bsdsock_wait;
	wait->reader = descriptors[0];
	wait->writer = descriptors[1];
	return wait;
}

void host_wait_destroy(bsdsock_wait *wait)
{
	close(wait->reader);
	close(wait->writer);
	delete wait;
}

void host_wait_cancel(bsdsock_wait *wait)
{
	char byte = 1;
	while (write(wait->writer, &byte, 1) < 0 && errno == EINTR) {}
}

int host_wait_poll(bsdsock_wait *wait, bsdsock_pollfd *fds,
	unsigned int count, int milliseconds, int *error)
{
#ifdef __APPLE__
	/* Darwin poll() misses TCP urgent data. Use its unbounded select ABI
	 * with dynamically sized native bitmaps, rather than FD_SET macros. */
	int highest = wait->reader;
	for (unsigned int i = 0; i < count; i++)
		highest = std::max(highest, fds[i].socket);
	std::vector<uae_u32> sets[3];
	for (int set = 0; set < 3; set++)
		sets[set].resize((highest + 32) / 32);
	sets[0][wait->reader / 32] |= 1U << (wait->reader % 32);
	for (unsigned int i = 0; i < count; i++) {
		fds[i].ready = 0;
		for (int set = 0; set < 3; set++)
			if (fds[i].events & (1U << set))
				sets[set][fds[i].socket / 32] |= 1U << (fds[i].socket % 32);
	}
	timeval timeout = { milliseconds / 1000, (milliseconds % 1000) * 1000 };
	int result = select(highest + 1, (fd_set*)sets[0].data(),
		(fd_set*)sets[1].data(), (fd_set*)sets[2].data(),
		milliseconds < 0 ? NULL : &timeout);
	if (result < 0) {
		*error = mapErrno(errno);
		return *error == 4 ? -3 : -1;
	}
	if (sets[0][wait->reader / 32] & (1U << (wait->reader % 32)))
		return -2;
	for (unsigned int i = 0; i < count; i++)
		for (int set = 0; set < 3; set++)
			if (sets[set][fds[i].socket / 32] & (1U << (fds[i].socket % 32)))
				fds[i].ready |= 1U << set;
	return result;
#else
	std::vector<struct pollfd> native(count + 1);
	native[0].fd = wait->reader;
	native[0].events = POLLIN;
	for (unsigned int i = 0; i < count; i++) {
		fds[i].ready = 0;
		native[i + 1].fd = fds[i].socket;
		if (fds[i].events & BSDPOLL_READ) native[i + 1].events |= POLLIN;
		if (fds[i].events & BSDPOLL_WRITE) native[i + 1].events |= POLLOUT;
		if (fds[i].events & BSDPOLL_EXCEPT) native[i + 1].events |= POLLPRI | POLLRDBAND;
	}
	bsdsock_deadline deadline(milliseconds < 0 ? -1 : (uae_s64)milliseconds * 1000);
	for (;;) {
		int result = poll(native.data(), (unsigned int)native.size(), deadline.remaining_ms());
		if (result < 0) {
			*error = mapErrno(errno);
			return *error == 4 ? -3 : -1;
		}
		if (native[0].revents)
			return -2;
		int ready = 0;
		for (unsigned int i = 0; i < count; i++) {
			int events = native[i + 1].revents;
			if (events & POLLNVAL) {
				*error = 9;
				return -1;
			}
			fds[i].ready = 0;
			if (events & (POLLIN | POLLHUP | POLLERR)) fds[i].ready |= BSDPOLL_READ;
			if (events & (POLLOUT | POLLHUP | POLLERR)) fds[i].ready |= BSDPOLL_WRITE;
			if (events & (POLLPRI | POLLRDBAND)) fds[i].ready |= BSDPOLL_EXCEPT;
			fds[i].ready &= fds[i].events;
			if (fds[i].ready)
				ready++;
			else if (events & (POLLHUP | POLLERR))
				/* A hangup is not urgent data. Keep waiting on the other
				 * sockets and cancellation pipe without spinning on it. */
				native[i + 1].fd = -1;
		}
		if (ready || result == 0)
			return ready;
	}
#endif
}

FILE *host_networks_file()
{
	return fopen("/etc/networks", "r");
}

// --- Wrap getservbyname, getservbyport, getprotobyname, getprotobynumber with mutex ---

void host_getprotobyname (TrapContext *ctx, SB, uae_u32 name)
{
#if defined(__linux__)
	struct protoent *p = getprotobyname ((char *)get_real_address (name));
#else
	// Thread safety: protect non-reentrant getprotobyname
	std::lock_guard<std::mutex> lock(bsdsock_mutex);
	struct protoent *p = getprotobyname ((char *)get_real_address (name));
#endif
	BSDLOG("Getprotobyname(%s) = %p\n", get_real_address (name), p);
	if (p == NULL) {
		SETHERRNO;
		SETERRNO;
		return;
	}
	copyProtoent(ctx, sb, p);
}

void host_getprotobynumber(TrapContext *ctx, SB, uae_u32 number)
{
#if defined(__linux__)
	struct protoent *p = getprotobynumber(number);
#else
	// Thread safety: protect non-reentrant getprotobynumber
	std::lock_guard<std::mutex> lock(bsdsock_mutex);
	struct protoent *p = getprotobynumber(number);
#endif
	BSDLOG("getprotobynumber(%d) = %p\n", number, p);
	if (p == NULL) {
		SETHERRNO;
		SETERRNO;
		return;
	}
	copyProtoent(ctx, sb, p);
}

void host_getservbynameport(TrapContext *ctx, SB, uae_u32 nameport, uae_u32 proto, uae_u32 type)
{
	struct servent *s;
#if defined(__linux__)
	s = (type) ?
		getservbyport (htons((unsigned short)nameport), (char *)get_real_address (proto)) :
		getservbyname ((char *)get_real_address (nameport), (char *)get_real_address (proto));
#else
	// Thread safety: protect non-reentrant getservby* functions
	std::lock_guard<std::mutex> lock(bsdsock_mutex);
	s = (type) ?
		getservbyport (htons((unsigned short)nameport), (char *)get_real_address (proto)) :
		getservbyname ((char *)get_real_address (nameport), (char *)get_real_address (proto));
#endif
	int size;
	int numaliases = 0;
	uae_u32 aptr;
	int i;
	if (type) {
		BSDLOG("Getservbyport(%d, %s) = %p\n", nameport, get_real_address (proto), s);
	} else {
		BSDLOG("Getservbyname(%s, %s) = %p\n", get_real_address (nameport), get_real_address (proto), s);
	}
	if (s != NULL) {
		// compute total size of servent
		size = 20;
		if (s->s_name != NULL)
			size += strlen (s->s_name) + 1;
		if (s->s_proto != NULL)
			size += strlen (s->s_proto) + 1;

		if (s->s_aliases != NULL)
			while (s->s_aliases[numaliases])
				size += strlen (s->s_aliases[numaliases++]) + 5;

		if (sb->servent) {
			uae_FreeMem(ctx, sb->servent, sb->serventsize, sb->sysbase);
		}

		sb->servent = uae_AllocMem (ctx, size, 0, sb->sysbase);

		if (!sb->servent) {
			write_log ("BSDSOCK: WARNING - getservby%s() ran out of Amiga memory (couldn't allocate %d bytes)\n",type ? "port" : "name", size);
			bsdsocklib_seterrno (ctx, sb, 12); // ENOMEM
			return;
		}

		sb->serventsize = size;

		aptr = sb->servent + 20 + numaliases * 4;

		// transfer servent to Amiga memory
		trap_put_long(ctx, sb->servent + 4, sb->servent + 16);
		trap_put_long(ctx, sb->servent + 8, (unsigned short)htons (s->s_port));

		for (i = 0; i < numaliases; i++)
			trap_put_long(ctx, sb->servent + 16 + i * 4, addstr_ansi(ctx, &aptr, s->s_aliases[i]));
		trap_put_long(ctx, sb->servent + 16 + numaliases * 4, 0);
		trap_put_long(ctx, sb->servent, aptr);
		addstr_ansi(ctx, &aptr, s->s_name);
		trap_put_long(ctx, sb->servent + 12, aptr);
		addstr_ansi(ctx, &aptr, s->s_proto);

		bsdsocklib_seterrno (ctx, sb,0);
	} else {
		// Free previous allocation and clear so Amiga side returns NULL
		if (sb->servent) {
			uae_FreeMem(ctx, sb->servent, sb->serventsize, sb->sysbase);
		}
		sb->servent = 0;
		SETHERRNO;
		SETERRNO;
		return;
	}
}

void host_gethostbynameaddr (TrapContext *ctx, SB, uae_u32 name, uae_u32 namelen, long addrtype)
{
	char input[256];
	int error = 0;
	if (addrtype == -1) {
		unsigned int i = 0;
		for (; i < sizeof input; i++) {
			if (!name || name > 0xffffffffU - i || !trap_valid_address(ctx, name + i, 1)) {
				error = 14; /* EFAULT */
				break;
			}
			input[i] = trap_get_byte(ctx, name + i);
			if (!input[i])
				break;
		}
		if (i == sizeof input)
			error = 63; /* ENAMETOOLONG */
	} else if (namelen > sizeof input) {
		error = 22; /* EINVAL */
	} else if (namelen && (!name || !trap_valid_address(ctx, name, namelen))) {
		error = 14; /* EFAULT */
	} else if (namelen) {
		trap_get_bytes(ctx, reinterpret_cast<uae_u8*>(input), name, namelen);
	}
	if (error) {
		bsdsocklib_seterrno(ctx, sb, error);
		bsdsocklib_setherrno(ctx, sb, 3); /* NO_RECOVERY */
		return;
	}

	sb->lookup_arg = input;
	sb->a_addrlen = namelen;
	sb->flags = addrtype;
	sb->action = addrtype == -1 ? 4 : 7;

	drop_hostent(sb);
	uae_sem_post (&sb->sem);

	WAITSIGNAL;

	unix_hostent_copy hostent;
	if (sb->eintr) {
		take_hostent(sb, &hostent);
		bsdsocklib_seterrno(ctx, sb, 4); /* EINTR */
		bsdsocklib_setherrno(ctx, sb, 2); /* TRY_AGAIN */
	} else {
		bsdsocklib_setherrno(ctx, sb, sb->herror);
		if (take_hostent(sb, &hostent))
			copyHostent(ctx, &hostent, sb);
	}
}

#endif /* _WIN32 */
