/*
 * bsdsocket.library regression test for the Amiga side of the emulation.
 *
 * Build: m68k-amigaos-gcc -noixemul -O1 -o bsdsocket-regression bsdsocket-regression.c
 * (for example in the amigadev/crosstools:m68k-amigaos image).
 *
 * Run it in an emulated Amiga with bsdsocket_emu=true, from its shell or from
 * S:Startup-Sequence of a directory-mounted boot volume with the output
 * redirected to a file; the exit code is 0 when no check failed. The
 * getnetbyname()/getnetbyaddr() checks need a loopback entry ("loopback 127")
 * in the host's networks file and are skipped without one.
 * The reverse host lookup also needs a host mapping for 127.0.0.1.
 */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/bsdsocket.h>
#include <sys/socket.h>
#include <sys/filio.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>

struct Library *SocketBase;
static LONG socket_errno;
static int failures;
#define REPORT(test, text) do { \
    int ok = !!(test); \
    printf("%s: %s (errno %ld)\n", ok ? "ok" : "FAIL", text, socket_errno); \
    if (!ok) failures++; \
} while (0)
#define CHECK(test) REPORT(test, #test)
/* Clear errno first, so that a call which leaves it alone cannot pass. */
#define CHECK_EBADF(call) do { \
    socket_errno = 0; \
    REPORT((call) == -1 && socket_errno == 9, #call " fails with EBADF"); \
} while (0)

static ULONG timer_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return ((ULONG)stamp.ds_Days * 24 * 60 + stamp.ds_Minute) *
        60 * TICKS_PER_SECOND + stamp.ds_Tick;
}

int main(void)
{
    int sockets[130], i, duplicate, result;
    LONG size = 130, length, mask = 8, value;
    unsigned char buffer[24];
    struct sockaddr_in address;
    struct timeval timeout = { 0, 200000 };
    struct linger linger = { 1, 7 };
    ULONG reads[5];
    ULONG started, elapsed;
    char byte;
    setbuf(stdout, NULL);
    SocketBase = OpenLibrary("bsdsocket.library", 4);
    if (!SocketBase) return 20;
    SocketBaseTags(SBTM_SETVAL(SBTC_ERRNOLONGPTR), (ULONG)&socket_errno, TAG_DONE);
    for (i = 0; i < 130; i++) sockets[i] = -1;
    {
        ULONG loopback = htonl(0x7f000001UL);
        struct hostent *host = gethostbyname((STRPTR)"127.0.0.1");
        CHECK(host && host->h_addrtype == AF_INET && host->h_length == sizeof(loopback) &&
            host->h_addr_list && host->h_addr_list[0] &&
            memcmp(host->h_addr_list[0], &loopback, sizeof(loopback)) == 0);
        host = gethostbyaddr((char *)&loopback, sizeof(loopback), AF_INET);
        if (host) {
            CHECK(host->h_addrtype == AF_INET && host->h_length == sizeof(loopback) &&
                host->h_addr_list && host->h_addr_list[0] &&
                memcmp(host->h_addr_list[0], &loopback, sizeof(loopback)) == 0);
        } else {
            printf("SKIP: host did not resolve 127.0.0.1 in reverse\n");
        }
    }
    {
        struct netent *entry = getnetbyname((STRPTR)"loopback");
        if (entry) {
            CHECK(entry->n_addrtype == AF_INET && entry->n_net == 127);
            CHECK(entry->n_name && entry->n_aliases);
            if (entry->n_aliases && entry->n_aliases[0]) {
                char alias[256];
                strncpy(alias, (char *)entry->n_aliases[0], sizeof(alias));
                alias[255] = 0;
                entry = getnetbyname((STRPTR)alias);
                CHECK(entry && entry->n_net == 127);
            }
            entry = getnetbyaddr(127, AF_INET);
            CHECK(entry && entry->n_addrtype == AF_INET && entry->n_net == 127);
        } else {
            printf("SKIP: host has no loopback network entry\n");
        }
        CHECK(getnetbyname((STRPTR)"bsdsocket-regression-nonexistent") == NULL);
        CHECK(getnetbyaddr(127, -1) == NULL && socket_errno == 47);
        CHECK(getnetbyname(NULL) == NULL && socket_errno == 14);
    }
    {
        int raw = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        if (raw >= 0) {
            int alias = Dup2Socket(raw, -1);
            CHECK(alias >= 0);
            length = 4; value = 0;
            CHECK(getsockopt(raw, SOL_SOCKET, SO_TYPE, &value, &length) == 0 && value == SOCK_RAW);
            CHECK(CloseSocket(raw) == 0);
            if (alias >= 0) {
                length = 4; value = 0;
                CHECK(getsockopt(alias, SOL_SOCKET, SO_TYPE, &value, &length) == 0 && value == SOCK_RAW);
                CloseSocket(alias);
            }
            raw = socket(AF_INET, SOCK_DGRAM, 0);
            CHECK(raw >= 0);
            length = 4; value = 0;
            CHECK(getsockopt(raw, SOL_SOCKET, SO_TYPE, &value, &length) == 0 && value == SOCK_DGRAM);
            CloseSocket(raw);
        } else {
            printf("SKIP: host denies raw ICMP sockets\n");
        }
    }
    {
        /* Peer addresses reach the guest's buffers, bounded by their length. */
        struct sockaddr_in server, peer, from;
        LONG listener, client, accepted, udp1, udp2;
        LONG peerlen;
        memset(&server, 0, sizeof(server));
        server.sin_family = AF_INET;
        server.sin_addr.s_addr = htonl(0x7f000001UL);
        listener = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&server, 16) == 0 && listen(listener, 1) == 0);
        length = 16;
        CHECK(getsockname(listener, (struct sockaddr *)&server, &length) == 0);
        client = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(connect(client, (struct sockaddr *)&server, 4) == -1 && socket_errno == 22);
        CHECK(connect(client, (struct sockaddr *)&server, 16) == 0);
        memset(&peer, 0xa5, sizeof(peer));
        peerlen = 16;
        accepted = accept(listener, (struct sockaddr *)&peer, &peerlen);
        CHECK(accepted >= 0 && peerlen == 16);
        CHECK(peer.sin_family == AF_INET && peer.sin_addr.s_addr == htonl(0x7f000001UL));
        CHECK(((UBYTE *)&peer)[0] == 16);
        CHECK(accepted != listener && accepted != client);
        if (accepted >= 0) CloseSocket(accepted);
        CloseSocket(client);
        client = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(connect(client, (struct sockaddr *)&server, 16) == 0);
        memset(&peer, 0xa5, sizeof(peer));
        peerlen = 2;
        accepted = accept(listener, (struct sockaddr *)&peer, &peerlen);
        CHECK(accepted >= 0 && peerlen == 16);
        CHECK(((UBYTE *)&peer)[1] == AF_INET && ((UBYTE *)&peer)[2] == 0xa5);
        if (accepted >= 0) CloseSocket(accepted);
        CloseSocket(client);
        CloseSocket(listener);
        /* Every call on a closed descriptor fails with EBADF. */
        {
            struct msghdr message;
            memset(&message, 0, sizeof(message));
            CHECK_EBADF(send(listener, (UBYTE *)"x", 1, 0));
            CHECK_EBADF(recv(listener, (UBYTE *)&byte, 1, 0));
            CHECK_EBADF(sendmsg(listener, &message, 0));
            CHECK_EBADF(recvmsg(listener, &message, 0));
            CHECK_EBADF(connect(listener, (struct sockaddr *)&server, 16));
            CHECK_EBADF(bind(listener, (struct sockaddr *)&server, 16));
            CHECK_EBADF(listen(listener, 1));
            CHECK_EBADF(accept(listener, NULL, NULL));
            CHECK_EBADF(shutdown(listener, 2));
            length = 16;
            CHECK_EBADF(getsockname(listener, (struct sockaddr *)&peer, &length));
            length = 16;
            CHECK_EBADF(getpeername(listener, (struct sockaddr *)&peer, &length));
            length = 4; value = 0;
            CHECK_EBADF(getsockopt(listener, SOL_SOCKET, SO_TYPE, &value, &length));
            CHECK_EBADF(setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &value, 4));
            CHECK_EBADF(IoctlSocket(listener, FIONBIO, (char *)&value));
            CHECK_EBADF(CloseSocket(listener));
        }
        udp1 = socket(AF_INET, SOCK_DGRAM, 0);
        udp2 = socket(AF_INET, SOCK_DGRAM, 0);
        server.sin_port = 0;
        CHECK(bind(udp1, (struct sockaddr *)&server, 16) == 0);
        CHECK(bind(udp2, (struct sockaddr *)&server, 16) == 0);
        length = 16;
        CHECK(getsockname(udp1, (struct sockaddr *)&server, &length) == 0);
        CHECK(sendto(udp2, (UBYTE *)"z", 1, 0, (struct sockaddr *)&server, 16) == 1);
        memset(&from, 0xa5, sizeof(from));
        peerlen = 16;
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)&from, &peerlen) == 1 && byte == 'z');
        CHECK(peerlen == 16 && from.sin_family == AF_INET && from.sin_addr.s_addr == htonl(0x7f000001UL));
        length = 16;
        CHECK(getsockname(udp2, (struct sockaddr *)&server, &length) == 0 && from.sin_port == server.sin_port);
        CHECK(sendto(udp2, (UBYTE *)"y", 1, 0, (struct sockaddr *)&server, 4) == -1 && socket_errno == 22);
        CloseSocket(udp1);
        CloseSocket(udp2);
    }
    {
        /* accept() and recvfrom() refuse a missing length pointer before they
         * take the connection or the datagram, and recvfrom() truncates the
         * address to a short buffer. A socket accepted from a nonblocking
         * listener does not block. The timeouts only keep a failure from
         * blocking the test. */
        struct sockaddr_in server, local, peer;
        struct timeval second = { 1, 0 };
        LONG listener = socket(AF_INET, SOCK_STREAM, 0);
        LONG client = socket(AF_INET, SOCK_STREAM, 0);
        LONG accepted, udp1 = socket(AF_INET, SOCK_DGRAM, 0), udp2 = socket(AF_INET, SOCK_DGRAM, 0);
        CHECK(listener >= 0 && client >= 0 && udp1 >= 0 && udp2 >= 0);
        memset(&server, 0, sizeof(server));
        server.sin_family = AF_INET;
        server.sin_addr.s_addr = htonl(0x7f000001UL);
        CHECK(bind(listener, (struct sockaddr *)&server, 16) == 0);
        CHECK(listen(listener, 1) == 0);
        value = 1;
        result = IoctlSocket(listener, FIONBIO, (char *)&value);
        REPORT(result == 0, "make listener nonblocking");
        if (result != 0) {
            CloseSocket(client); CloseSocket(listener);
            CloseSocket(udp1); CloseSocket(udp2);
            goto out;
        }
        length = 16;
        CHECK(getsockname(listener, (struct sockaddr *)&server, &length) == 0);
        CHECK(connect(client, (struct sockaddr *)&server, 16) == 0);
        length = 16;
        CHECK(getsockname(client, (struct sockaddr *)&local, &length) == 0);
        memset(reads, 0, sizeof(reads));
        reads[listener / 32] |= 1UL << (listener % 32);
        CHECK(WaitSelect(listener + 1, (fd_set *)reads, NULL, NULL, &second, NULL) == 1);
        CHECK(accept(listener, (struct sockaddr *)&peer, NULL) == -1 && socket_errno == 14);
        memset(&peer, 0, sizeof(peer));
        length = 16;
        accepted = accept(listener, (struct sockaddr *)&peer, &length);
        CHECK(accepted >= 0 && length == 16);
        CHECK(peer.sin_family == AF_INET && peer.sin_port == local.sin_port &&
            peer.sin_addr.s_addr == local.sin_addr.s_addr);
        if (accepted >= 0) {
            CHECK(setsockopt(accepted, SOL_SOCKET, SO_RCVTIMEO, &second, sizeof(second)) == 0);
            started = timer_ticks();
            CHECK(recv(accepted, (UBYTE *)&byte, 1, 0) == -1 && socket_errno == 35);
            elapsed = timer_ticks() - started;
            CHECK(elapsed < TICKS_PER_SECOND / 2);
            CloseSocket(accepted);
        }
        CloseSocket(client); CloseSocket(listener);

        server.sin_port = 0;
        CHECK(bind(udp1, (struct sockaddr *)&server, 16) == 0);
        CHECK(bind(udp2, (struct sockaddr *)&server, 16) == 0);
        CHECK(setsockopt(udp1, SOL_SOCKET, SO_RCVTIMEO, &second, sizeof(second)) == 0);
        length = 16;
        CHECK(getsockname(udp1, (struct sockaddr *)&server, &length) == 0);
        length = 16;
        CHECK(getsockname(udp2, (struct sockaddr *)&local, &length) == 0);
        CHECK(sendto(udp2, (UBYTE *)"r", 1, 0, (struct sockaddr *)&server, 16) == 1);
        CHECK(sendto(udp2, (UBYTE *)"s", 1, 0, (struct sockaddr *)&server, 16) == 1);
        CHECK(sendto(udp2, (UBYTE *)"t", 1, 0, (struct sockaddr *)&server, 16) == 1);
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)&peer, NULL) == -1 && socket_errno == 14);
        length = -1;
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)&peer, &length) == -1 && socket_errno == 22);
        memset(buffer, 0xa5, sizeof(buffer));
        length = 2;
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)buffer, &length) == 1 && byte == 'r');
        CHECK(length == 16 && buffer[0] == 16 && buffer[1] == AF_INET && buffer[2] == 0xa5);
        memset(&peer, 0, sizeof(peer));
        length = 16;
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)&peer, &length) == 1 && byte == 's');
        CHECK(length == 16 && peer.sin_family == AF_INET &&
            peer.sin_port == local.sin_port && peer.sin_addr.s_addr == local.sin_addr.s_addr);
        memset(buffer, 0xa5, sizeof(buffer));
        length = 0;
        CHECK(recvfrom(udp1, (UBYTE *)&byte, 1, 0, (struct sockaddr *)buffer, &length) == 1 && byte == 't');
        CHECK(length == 16 && buffer[0] == 0xa5);
        CloseSocket(udp1);
        CloseSocket(udp2);
    }
    CHECK(SocketBaseTags(SBTM_SETREF(SBTC_DTABLESIZE), (ULONG)&size, TAG_DONE) == 0);
    size = 0;
    CHECK(SocketBaseTags(SBTM_GETREF(SBTC_DTABLESIZE), (ULONG)&size, TAG_DONE) == 0);
    CHECK(size >= 130);
    for (i = 0; i < 130; i++) {
        sockets[i] = socket(AF_INET, SOCK_DGRAM, 0);
        if (sockets[i] < 0) break;
    }
    CHECK(i == 130);
    if (i != 130) goto out;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(0x7f000001UL);
    for (i = 0; i < 130; i++)
        if (bind(sockets[i], (struct sockaddr *)&address, sizeof(address)) != 0) break;
    CHECK(i == 130);
    if (i != 130) goto out;
    length = sizeof(address);
    CHECK(getsockname(sockets[127], (struct sockaddr *)&address, &length) == 0);
    CHECK(length == 16);
    CHECK(sendto(sockets[0], (UBYTE *)"x", 1, 0, (struct sockaddr *)&address, length) == 1);
    memset(reads, 0, sizeof(reads));
    reads[sockets[127] / 32] |= 1UL << (sockets[127] % 32);
    CHECK(WaitSelect(sockets[127] + 1, (fd_set *)reads, NULL, NULL, &timeout, NULL) == 1);
    CHECK(reads[sockets[127] / 32] == (1UL << (sockets[127] % 32)));
    CHECK(recv(sockets[127], (UBYTE *)&byte, 1, 0) == 1 && byte == 'x');
    /* Exercise more than Winsock's default 64 native handles at once. */
    CHECK(sendto(sockets[0], (UBYTE *)"y", 1, 0, (struct sockaddr *)&address, length) == 1);
    memset(reads, 0, sizeof(reads));
    for (i = 0; i < 130; i++) reads[sockets[i] / 32] |= 1UL << (sockets[i] % 32);
    timeout.tv_secs = 0; timeout.tv_micro = 200000;
    CHECK(WaitSelect(130, (fd_set *)reads, NULL, NULL, &timeout, NULL) == 1);
    for (i = 0; i < 130; i++)
        if (!!(reads[sockets[i] / 32] & (1UL << (sockets[i] % 32))) != (i == 127)) break;
    CHECK(i == 130);
    CHECK(recv(sockets[127], (UBYTE *)&byte, 1, 0) == 1 && byte == 'y');
    CHECK(Dup2Socket(sockets[127], sockets[127]) == sockets[127]);
    duplicate = Dup2Socket(sockets[127], sockets[1]);
    CHECK(duplicate == sockets[1]);
    CHECK(CloseSocket(sockets[127]) == 0);
    sockets[127] = -1;
    length = sizeof(address);
    CHECK(getsockname(duplicate, (struct sockaddr *)&address, &length) == 0);
    CHECK(setsockopt(duplicate, SOL_SOCKET, SO_EVENTMASK, &mask, 4) == 0);
    for (i = 0; i <= 9; i++) {
        memset(buffer, 0xa5, sizeof(buffer));
        length = i;
        CHECK(getsockopt(duplicate, SOL_SOCKET, SO_EVENTMASK, buffer, &length) == 0);
        CHECK(length == (i < 4 ? i : 4));
        CHECK(buffer[i] == 0xa5);
    }
    CHECK(setsockopt(duplicate, SOL_SOCKET, SO_RCVTIMEO, &timeout, 4) == -1);
    CHECK(socket_errno == 22);
    CHECK(setsockopt(duplicate, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
    for (i = 0; i <= 9; i++) {
        memset(buffer, 0xa5, sizeof(buffer));
        length = i;
        CHECK(getsockopt(duplicate, SOL_SOCKET, SO_RCVTIMEO, buffer, &length) == 0);
        CHECK(length == (i < 8 ? i : 8));
        CHECK(buffer[i] == 0xa5);
        memset(buffer, 0xa5, sizeof(buffer));
        length = i;
        CHECK(getsockname(duplicate, (struct sockaddr *)buffer, &length) == 0);
        CHECK(length == 16 && buffer[i] == 0xa5);
    }
    value = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(value >= 0);
    CHECK(setsockopt(value, SOL_SOCKET, SO_LINGER, &linger, sizeof(linger)) == 0);
    memset(&linger, 0, sizeof(linger));
    length = sizeof(linger);
    CHECK(getsockopt(value, SOL_SOCKET, SO_LINGER, &linger, &length) == 0);
    CHECK(length == 8 && linger.l_onoff == 1 && linger.l_linger == 7);
    memset(reads, 0, sizeof(reads));
    reads[value / 32] |= 1UL << (value % 32);
    timeout.tv_secs = 0; timeout.tv_micro = 200000;
    started = timer_ticks();
    CHECK(WaitSelect(value + 1, NULL, NULL, (fd_set *)reads, &timeout, NULL) == 0);
    elapsed = timer_ticks() - started;
    CHECK(elapsed >= TICKS_PER_SECOND / 10 && elapsed < 3 * TICKS_PER_SECOND);
    CloseSocket(value);
    {
        LONG signal = AllocSignal(-1), eventfd;
        ULONG received = 0, events = 0;
        struct timeval wait = { 1, 0 };
        CHECK(signal >= 0);
        if (signal >= 0) {
            SocketBaseTags(SBTM_SETVAL(SBTC_SIGEVENTMASK), 1UL << signal, TAG_DONE);
            mask = 0x48; /* READ and CLOSE */
            CHECK(setsockopt(duplicate, SOL_SOCKET, SO_EVENTMASK, &mask, 4) == 0);
            CHECK(sendto(sockets[0], (UBYTE *)"", 0, 0, (struct sockaddr *)&address, 16) == 0);
            received = 1UL << signal;
            CHECK(WaitSelect(0, NULL, NULL, NULL, &wait, &received) == 0);
            CHECK(received == (1UL << signal));
            eventfd = GetSocketEvents(&events);
            CHECK(eventfd == duplicate && (events & 8) && !(events & 0x40));
            CHECK(recv(duplicate, (UBYTE *)&byte, 1, 0) == 0);
            value = 1;
            CHECK(IoctlSocket(duplicate, FIOASYNC, (char *)&value) == 0);
            value = 0;
            CHECK(IoctlSocket(duplicate, FIOASYNC, (char *)&value) == 0);
            mask = -1; length = 4;
            CHECK(getsockopt(duplicate, SOL_SOCKET, SO_EVENTMASK, &mask, &length) == 0);
            CHECK(mask == 0);
            {
                struct sockaddr_in endpoint;
                LONG listener, client, accepted, pending;
                CloseSocket(sockets[2]); sockets[2] = -1;
                CloseSocket(sockets[3]); sockets[3] = -1;
                listener = socket(AF_INET, SOCK_STREAM, 0);
                memset(&endpoint, 0, sizeof(endpoint));
                endpoint.sin_family = AF_INET;
                endpoint.sin_addr.s_addr = htonl(0x7f000001UL);
                CHECK(bind(listener, (struct sockaddr *)&endpoint, 16) == 0);
                mask = 1; /* Subscribe before listen. */
                CHECK(setsockopt(listener, SOL_SOCKET, SO_EVENTMASK, &mask, 4) == 0);
                CHECK(listen(listener, 1) == 0);
                length = 4; value = 0;
                CHECK(getsockopt(listener, SOL_SOCKET, SO_ACCEPTCONN, &value, &length) == 0 && value);
                length = 16;
                CHECK(getsockname(listener, (struct sockaddr *)&endpoint, &length) == 0);
                client = socket(AF_INET, SOCK_STREAM, 0);
                CHECK(connect(client, (struct sockaddr *)&endpoint, 16) == 0);
                wait.tv_secs = 1; wait.tv_micro = 0;
                received = 1UL << signal;
                CHECK(WaitSelect(0, NULL, NULL, NULL, &wait, &received) == 0 && received);
                events = 0; eventfd = GetSocketEvents(&events);
                CHECK(eventfd == listener && (events & 1));
                accepted = accept(listener, NULL, NULL);
                CHECK(accepted >= 0);
                if (accepted >= 0) CloseSocket(accepted);
                CloseSocket(client); CloseSocket(listener);
                client = socket(AF_INET, SOCK_STREAM, 0);
                value = 1;
                CHECK(IoctlSocket(client, FIONBIO, (char *)&value) == 0);
                mask = 0x22; /* CONNECT and ERROR */
                CHECK(setsockopt(client, SOL_SOCKET, SO_EVENTMASK, &mask, 4) == 0);
                SetSignal(0, 1UL << signal);
                CHECK(connect(client, (struct sockaddr *)&endpoint, 16) == -1);
                /* Windows retries a refused loopback connect for about two seconds. */
                wait.tv_secs = 6; wait.tv_micro = 0;
                received = 1UL << signal;
                CHECK(WaitSelect(0, NULL, NULL, NULL, &wait, &received) == 0 && received);
                length = 4; pending = 0;
                CHECK(getsockopt(client, SOL_SOCKET, SO_ERROR, &pending, &length) == 0);
                CHECK(pending == 61); /* ECONNREFUSED survives event delivery. */
                pending = -1; length = 4;
                CHECK(getsockopt(client, SOL_SOCKET, SO_ERROR, &pending, &length) == 0 && pending == 0);
                CloseSocket(client);
            }
            SocketBaseTags(SBTM_SETVAL(SBTC_SIGEVENTMASK), 0, TAG_DONE);
            SetSignal(0, 1UL << signal);
            FreeSignal(signal);
        }
    }
    {
        struct msghdr message;
        struct iovec vectors[2];
        char output[2] = { 0, 0 };
        memset(&message, 0, sizeof(message));
        vectors[0].iov_base = (char *)"a"; vectors[0].iov_len = 1;
        vectors[1].iov_base = (char *)"b"; vectors[1].iov_len = 1;
        message.msg_name = (char *)&address;
        message.msg_namelen = 16;
        message.msg_iov = vectors; message.msg_iovlen = 2;
        CHECK(sendmsg(sockets[0], &message, 0) == 2);
        vectors[0].iov_base = output; vectors[1].iov_base = output + 1;
        memset(buffer, 0xa5, sizeof(buffer));
        message.msg_name = (char *)buffer; message.msg_namelen = 1;
        CHECK(recvmsg(duplicate, &message, 0) == 2);
        CHECK(output[0] == 'a' && output[1] == 'b');
        CHECK(message.msg_namelen == 16 && buffer[1] == 0xa5);
    }
    {
        /* A pending break interrupts a receive that has nothing to read.
         * Nothing is printed while the break is set, as the C library may
         * act on it. */
        LONG received, error;
        ULONG pending;
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
        received = recv(duplicate, (UBYTE *)&byte, 1, 0);
        error = socket_errno;
        pending = SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C;
        CHECK(received == -1 && error == 4);
        CHECK(pending);
        /* It must not discard data that has already arrived, nor interrupt
         * the call after that one. */
        CHECK(sendto(sockets[0], (UBYTE *)"q", 1, 0, (struct sockaddr *)&address, 16) == 1);
        memset(reads, 0, sizeof(reads));
        reads[duplicate / 32] |= 1UL << (duplicate % 32);
        timeout.tv_secs = 1; timeout.tv_micro = 0;
        CHECK(WaitSelect(duplicate + 1, (fd_set *)reads, NULL, NULL, &timeout, NULL) == 1);
        byte = 0;
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
        received = recv(duplicate, (UBYTE *)&byte, 1, 0);
        pending = SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C;
        CHECK(received == 1 && byte == 'q');
        CHECK(pending);
        /* With descriptors but none selected WaitSelect() waits like
         * select() does, so only the break ends it. */
        memset(reads, 0, sizeof(reads));
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
        received = WaitSelect(1, (fd_set *)reads, NULL, NULL, NULL, NULL);
        error = socket_errno;
        pending = SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C;
        CHECK(received == -1 && error == 4);
        CHECK(pending);
    }
    printf("Entering empty receive with a 200ms timeout\n");
    started = timer_ticks();
    result = recv(duplicate, (UBYTE *)&byte, 1, 0);
    elapsed = timer_ticks() - started;
    CHECK(result == -1 && socket_errno == 35);
    CHECK(elapsed >= TICKS_PER_SECOND / 10 && elapsed < 3 * TICKS_PER_SECOND);
    timeout.tv_secs = 0;
    timeout.tv_micro = 200000;
    started = timer_ticks();
    CHECK(WaitSelect(0, NULL, NULL, NULL, &timeout, NULL) == 0);
    elapsed = timer_ticks() - started;
    CHECK(elapsed >= TICKS_PER_SECOND / 10 && elapsed < 3 * TICKS_PER_SECOND);
    printf("Timeout-only WaitSelect completed\n");
out:
    for (i = 0; i < 130; i++) if (sockets[i] >= 0) CloseSocket(sockets[i]);
    CloseLibrary(SocketBase);
    printf("Failures: %d\n", failures);
    return failures ? 20 : 0;
}
