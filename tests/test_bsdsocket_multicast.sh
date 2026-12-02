#!/usr/bin/env bash
set -euo pipefail

# bsdsocket IPv4 multicast socket options: compiles the production shared
# setsockopt/getsockopt conversion (src/osdep/bsdsocket_common.cpp) together
# with the POSIX host_socket_option() (src/osdep/bsdsocket_host.cpp) and runs
# them against real loopback sockets. It checks the bytes that reach the host
# for struct ip_mreq, struct in_addr and the u_char/int TTL and loop flags, in
# both directions, and that short or unmapped requests are rejected.

if command -v python3 >/dev/null 2>&1; then
	PYTHON=python3
elif command -v python >/dev/null 2>&1; then
	PYTHON=python
elif command -v py >/dev/null 2>&1; then
	PYTHON="py -3"
else
	echo "python3, python, or py is required" >&2
	exit 1
fi

$PYTHON - <<'PY'
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(".")  # run_tests.sh runs from the repository root


def between(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def main():
    source = (ROOT / "src/osdep/bsdsocket_host.cpp").read_text(encoding="utf-8")
    posix = source.split("#else /* !_WIN32 */", 1)[1]
    common = (ROOT / "src/osdep/bsdsocket_common.cpp").read_text(encoding="utf-8")
    header = (ROOT / "src/include/bsdsocket_host.h").read_text(encoding="utf-8")
    contract = between(header, "enum bsdsock_option_kind", "int host_socket_option(")
    bsd_header = (ROOT / "src/include/bsdsocket.h").read_text(encoding="utf-8")
    rep_all = [line for line in bsd_header.splitlines() if line.startswith("#define REP_ALL")][0]
    mapping = between(posix, "static int mapsockoptlevel", "static void printSockAddr")
    # The adapter's option conversion, from the Amiga option tables up to its blocking helper.
    option = between(posix, "int host_socket_option(", "int host_socket_blocking(")
    shared = between(common, "static int socket_error(", "static int set_event_mask")
    options = between(common, "void host_setsockopt(", "bool bsdsock_read_address(")
    fixture = r"""
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
using uae_u8 = uint8_t;
using uae_u16 = uint16_t;
using uae_u32 = uint32_t;
using uae_s32 = int32_t;
using SOCKET_TYPE = int;
#define INVALID_SOCKET (-1)
#define MAXADDRLEN 256
#define SB struct socketbase *sb
typedef struct TrapContext TrapContext;
struct socketbase { int sb_errno; int resultval; int ftable[4]; };
static uae_u8 ram[512];
static int native_socket = -1;
bool trap_valid_address(TrapContext *, uae_u32 a, uae_u32 n) { return a + n <= sizeof ram; }
uae_u32 trap_get_long(TrapContext *, uae_u32 a) { return uae_u32(ram[a]) << 24 | uae_u32(ram[a + 1]) << 16 | uae_u32(ram[a + 2]) << 8 | ram[a + 3]; }
uae_u8 trap_get_byte(TrapContext *, uae_u32 a) { return ram[a]; }
void trap_put_long(TrapContext *, uae_u32 a, uae_u32 v) { for (int i = 3; i >= 0; i--, v >>= 8) ram[a + i] = uae_u8(v); }
void trap_get_bytes(TrapContext *, void *p, uae_u32 a, int n) { memcpy(p, ram + a, n); }
void trap_put_bytes(TrapContext *, const void *p, uae_u32 a, int n) { memcpy(ram + a, p, n); }
SOCKET_TYPE getsock(TrapContext *, SB, int) { return native_socket; }
void bsdsocklib_seterrno(TrapContext *, SB, int e) { sb->sb_errno = e; }
void locksigqueue() {}
void unlocksigqueue() {}
class bsdsock_guard {};
int mapErrno(int e) { return e; }
void write_log(const char *, ...) {}
#define BSDLOG(...) ((void)0)
#define SETERRNO bsdsocklib_seterrno(ctx, sb, mapErrno(errno))
static bool is_listener(SOCKET_TYPE) { return false; }
int bsdsock_get_socket_error(SOCKET_TYPE) { return 0; }
int host_socket_events(TrapContext *, SB, int, SOCKET_TYPE, int) { return 0; }
static int set_event_mask(TrapContext *, SB, int, SOCKET_TYPE, int) { return 0; }
""" + rep_all + "\n" + contract + mapping + option + shared + options + r"""
static int failures;
static void expect(bool ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static struct socketbase base;
static int set(uae_u32 level, uae_u32 name, const uae_u8 *bytes, uae_u32 length)
{
    memcpy(ram + 16, bytes, length);
    base.sb_errno = 0;
    host_setsockopt(nullptr, &base, 0, level, name, 16, length);
    return base.resultval;
}

static int get(uae_u32 level, uae_u32 name, uae_u32 capacity, uae_u32 *length)
{
    memset(ram + 64, 0xaa, 64);
    trap_put_long(nullptr, 40, capacity);
    base.sb_errno = 0;
    int result = (int)host_getsockopt(nullptr, &base, 0, level, name, 64, 40);
    *length = trap_get_long(nullptr, 40);
    return result;
}

int main()
{
    native_socket = socket(AF_INET, SOCK_DGRAM, 0);
    expect(native_socket >= 0, "a UDP socket can be created");

    // IP_MULTICAST_IF is a struct in_addr: 127.0.0.1 reaches the host unchanged.
    const uae_u8 loopback[4] = { 127, 0, 0, 1 };
    expect(set(0, 9, loopback, 4) == 0, "IP_MULTICAST_IF is accepted");
    struct in_addr current {};
    socklen_t size = sizeof current;
    getsockopt(native_socket, IPPROTO_IP, IP_MULTICAST_IF, &current, &size);
    expect(current.s_addr == inet_addr("127.0.0.1"), "multicast interface reaches the host unchanged");
    uae_u32 length = 0;
    expect(get(0, 9, 8, &length) == 0 && length == 4, "IP_MULTICAST_IF reads back four bytes");
    expect(!memcmp(ram + 64, loopback, 4) && ram[68] == 0xaa, "multicast interface returns as in_addr");
    expect(set(0, 9, loopback, 3) == -1 && base.sb_errno == 22, "a short in_addr is rejected");

    // IP_ADD_MEMBERSHIP is a struct ip_mreq of two network-order addresses.
    const uae_u8 mreq[8] = { 224, 0, 0, 251, 127, 0, 0, 1 };
    // Not every host lets a socket join a group on the loopback interface.
    if (set(0, 12, mreq, 8) == 0) {
        expect(set(0, 13, mreq, 8) == 0, "IP_DROP_MEMBERSHIP leaves the group again");
    } else {
        printf("SKIP: this host cannot join a multicast group on 127.0.0.1 (Amiga errno %d)\n", base.sb_errno);
    }
    expect(set(0, 12, mreq, 7) == -1 && base.sb_errno == 22, "a short ip_mreq is rejected");

    // TTL and loop are a u_char on the wire when the guest passes one byte, an int for four.
    const uae_u8 ttl_byte[1] = { 7 };
    expect(set(0, 10, ttl_byte, 1) == 0, "a u_char TTL is accepted");
    unsigned char native_ttl = 0;
    size = sizeof native_ttl;
    getsockopt(native_socket, IPPROTO_IP, IP_MULTICAST_TTL, &native_ttl, &size);
    expect(native_ttl == 7, "u_char TTL reaches the host");
    const uae_u8 ttl_int[4] = { 0, 0, 0, 9 };
    expect(set(0, 10, ttl_int, 4) == 0, "an int TTL is accepted");
    getsockopt(native_socket, IPPROTO_IP, IP_MULTICAST_TTL, &native_ttl, &size);
    expect(native_ttl == 9, "a big-endian int TTL reaches the host as its value");
    expect(get(0, 10, 4, &length) == 0 && length == 1 && ram[64] == 9 && ram[65] == 0xaa,
        "the TTL returns as one byte, never past it");
    const uae_u8 loop_on[1] = { 1 };
    expect(set(0, 11, loop_on, 1) == 0, "a u_char loop flag is accepted");
    expect(get(0, 11, 1, &length) == 0 && length == 1 && ram[64] == 1, "the loop flag reads back");

    // A buffer shorter than the result gets a truncated result and its own length back.
    expect(get(0, 9, 2, &length) == 0 && length == 2 && !memcmp(ram + 64, loopback, 2) && ram[66] == 0xaa,
        "a short result buffer is filled only as far as it goes");

    // Plain integer options keep their 32-bit big-endian layout.
    const uae_u8 ip_ttl[4] = { 0, 0, 0, 32 };
    expect(set(0, 4, ip_ttl, 4) == 0, "IP_TTL is accepted");
    int native_ip_ttl = 0;
    size = sizeof native_ip_ttl;
    getsockopt(native_socket, IPPROTO_IP, IP_TTL, &native_ip_ttl, &size);
    expect(native_ip_ttl == 32, "IP_TTL is a 32-bit value");
    expect(get(0, 4, 4, &length) == 0 && length == 4 && trap_get_long(nullptr, 64) == 32, "IP_TTL reads back");

    // An option the Amiga table does not map is refused instead of reaching the host.
    const uae_u8 any[4] = {};
    expect(set(0, 99, any, 4) == -1 && base.sb_errno == 42, "an unmapped option is rejected as ENOPROTOOPT");

    close(native_socket);
    if (!failures)
        printf("bsdsocket multicast options: all tests passed\n");
    return failures ? 1 : 0;
}
"""
    with tempfile.TemporaryDirectory(prefix="amiberry-bsdsocket-mcast-") as tmp:
        cpp = Path(tmp) / "test.cpp"
        exe = Path(tmp) / "test"
        cpp.write_text(fixture, encoding="utf-8")
        subprocess.run(shlex.split(os.environ.get("CXX", "c++"))
                       + ["-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                          "-Wno-unused-function", str(cpp), "-o", str(exe)],
                       check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
PY
