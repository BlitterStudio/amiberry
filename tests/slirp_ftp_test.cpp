#include <poll.h>
#include <string>
#include <string_view>

#include "slirp.h"

static unsigned guest_frames;

// Emulator boundaries; the rest of the test links the actual Slirp stack.
int slirp_can_output() { return 1; }
void slirp_output(const uint8_t *, int) { ++guest_frames; }
void write_log(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
}

static void require(bool condition, const char *message)
{
	if (!condition) {
		fprintf(stderr, "FAIL: %s\n", message);
		exit(1);
	}
}

static const in_addr_t host_ip = htonl(INADDR_LOOPBACK);
static const in_addr_t server_ip = inet_addr("127.0.0.2");
static const in_addr_t guest_ip = inet_addr(CTL_LOCAL);
static constexpr unsigned guest_data_port = 12 * 256 + 34;
static constexpr char port_command[] = "PORT 10,0,2,15,12,34\r\n";

static sockaddr_in endpoint(in_addr_t ip, in_port_t port = 0)
{
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = ip;
	address.sin_port = port;
	return address;
}

static void set_receive_timeout(int fd)
{
	const timeval timeout{1, 0};
	require(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0,
		"set loopback receive timeout");
}

static int bind_ephemeral(in_addr_t ip)
{
	const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
	require(fd >= 0, "create loopback socket");
	const auto address = endpoint(ip);
	require(::bind(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0,
		"bind loopback socket to an ephemeral port");
	set_receive_timeout(fd);
	return fd;
}

static int connect_from(in_addr_t source, const sockaddr_in &destination)
{
	const int fd = bind_ephemeral(source);
	require(connect(fd, reinterpret_cast<const sockaddr *>(&destination), sizeof(destination)) == 0,
		"connect to loopback listener");
	return fd;
}

struct Control {
	struct socket *guest;
	int server;
};

static Control open_control(unsigned logical_port)
{
	const int listener = bind_ephemeral(server_ip);
	require(listen(listener, 1) == 0, "listen for FTP control");
	sockaddr_in address{};
	socklen_t length = sizeof(address);
	require(getsockname(listener, reinterpret_cast<sockaddr *>(&address), &length) == 0,
		"get ephemeral FTP server address");
	const int client = connect_from(host_ip, address);
	const int server = accept(listener, nullptr, nullptr);
	require(server >= 0, "accept FTP control connection");
	close(listener);
	set_receive_timeout(server);
	fd_nonblock(client);

	struct socket *so = socreate();
	require(so && tcp_attach(so) == 0, "attach Slirp TCP control block");
	so->s = client;
	so->so_laddr.s_addr = guest_ip;
	so->so_lport = htons(40000);
	so->so_faddr.s_addr = server_ip;
	// The guest targets FTP port 21, but the fixture needs no privileged bind.
	so->so_fport = htons(logical_port);
	soisfconnected(so);
	sbreserve(&so->so_rcv, 4096);
	require(so->so_rcv.sb_data != nullptr, "allocate guest stream buffer");
	so_ftp_enable(so);
	return {so, server};
}

static void guest_queue(struct socket *so, std::string_view bytes)
{
	struct mbuf *m = m_get();
	require(m && bytes.size() <= M_FREEROOM(m), "allocate guest TCP payload");
	memcpy(m->m_data, bytes.data(), bytes.size());
	m->m_len = bytes.size();
	sbappend(so, m);
}

static void guest_write(struct socket *so, std::string_view bytes)
{
	guest_queue(so, bytes);
	for (unsigned i = 0; so_ftp_can_write(so); ++i) {
		require(i < 64, "Slirp must stop requesting writes when waiting for input");
		require(sowrite(so) >= 0, "write guest stream to the host socket");
	}
}

static std::string read_line(int fd)
{
	std::string line;
	for (char c; line.size() < 128;) {
		require(recv(fd, &c, 1, 0) == 1, "receive complete FTP line");
		line += c;
		if (c == '\n')
			return line;
	}
	require(false, "FTP line exceeded fixture limit");
	return line;
}

static unsigned read_rewritten_port(int fd)
{
	const auto line = read_line(fd);
	unsigned high, low;
	require(sscanf(line.c_str(), "PORT 127,0,0,1,%u,%u", &high, &low) == 2 &&
		high <= 255 && low <= 255 && (high || low) &&
		line == "PORT 127,0,0,1," + std::to_string(high) + "," + std::to_string(low) + "\r\n",
		"PORT must advertise the control socket's local IP and a nonzero port");
	return high * 256 + low;
}

static void expect_closed(int fd, const char *message)
{
	char c;
	const ssize_t received = recv(fd, &c, 1, 0);
	require(received == 0 || (received < 0 && errno == ECONNRESET), message);
}

static void close_control(Control control)
{
	tcp_close(sototcpcb(control.guest));
	expect_closed(control.server, "control peer should see EOF without extra bytes");
	close(control.server);
}

static struct socket *find_listener(unsigned port)
{
	for (struct socket *so = tcb.so_next; so != &tcb; so = so->so_next) {
		if ((so->so_state & SS_FACCEPTCONN) && so->so_fport == htons(port))
			return so;
	}
	return nullptr;
}

static void test_passthrough(unsigned port)
{
	const auto control = open_control(port);
	guest_write(control.guest, port_command);
	require(read_line(control.server) == port_command, "PORT should pass through without active FTP");
	close_control(control);
	require(tcb.so_next == &tcb, "unmodified PORT should not leave a listener");
}

static void verify_data_io(struct socket *data, int peer)
{
	// The fixture starts at the socket layer; no guest Ethernet handshake is
	// needed to exercise the accepted socket's normal stream I/O.
	const std::string_view from_guest{"\0\xff\x04", 3};
	guest_write(data, from_guest);
	char guest_bytes[3];
	require(recv(peer, guest_bytes, sizeof(guest_bytes), MSG_WAITALL) == sizeof(guest_bytes) &&
		std::string_view(guest_bytes, sizeof(guest_bytes)) == from_guest,
		"guest binary data must arrive at the callback peer");

	const std::string_view from_peer{"\x01\0\xfe\x02", 4};
	require(send(peer, from_peer.data(), from_peer.size(), MSG_NOSIGNAL) == (ssize_t)from_peer.size(),
		"send binary data from the callback peer");
	while (data->so_snd.sb_cc < from_peer.size()) {
		pollfd readable{data->s, POLLIN, 0};
		require(poll(&readable, 1, 1000) == 1 && soread(data) > 0,
			"read binary data into the guest stream buffer");
	}
	char peer_bytes[4];
	sbcopy(&data->so_snd, 0, sizeof(peer_bytes), peer_bytes);
	require(data->so_snd.sb_cc == from_peer.size() &&
		std::string_view(peer_bytes, sizeof(peer_bytes)) == from_peer,
		"callback peer binary data must arrive unchanged in the guest stream buffer");
}

static void test_active_ftp()
{
	const auto control = open_control(21);
	constexpr char wrong_guest[] = "PORT 10,0,2,16,12,34\r\n";
	constexpr char malformed[] = "PORT 10,0,2,256,12,34\r\n";
	guest_write(control.guest, wrong_guest);
	guest_write(control.guest, malformed);
	guest_write(control.guest, "PASV\r\n");
	require(read_line(control.server) == wrong_guest, "PORT for a different guest must pass through");
	require(read_line(control.server) == malformed, "PORT with an invalid address must pass through");
	require(read_line(control.server) == "PASV\r\n", "PASV must pass through");
	require(tcb.so_next == control.guest, "unsupported commands must not open a data listener");

	guest_write(control.guest, "NOOP\r\nPO");
	guest_write(control.guest, "RT 10,0,2,15,12,34\r");
	guest_write(control.guest, "\nTYPE I\r\n");
	require(read_line(control.server) == "NOOP\r\n", "command before split PORT must survive unchanged");
	const auto port = read_rewritten_port(control.server);
	require(read_line(control.server) == "TYPE I\r\n", "command after split PORT must survive unchanged");
	auto *listener = find_listener(port);
	require(listener != nullptr, "rewritten port must have a Slirp listener");
	const int listener_fd = listener->s;
	const auto destination = endpoint(host_ip, htons(port));
	const unsigned before = guest_frames;

	const int rejected = connect_from(host_ip, destination);
	tcp_connect(listener);
	expect_closed(rejected, "callback from the wrong control-peer IP should close");
	close(rejected);
	listener = find_listener(port);
	require(listener && listener->s == listener_fd && guest_frames == before,
		"rejecting a callback must preserve the listener and send nothing to the guest");

	const int approved = connect_from(server_ip, destination);
	tcp_connect(listener);
	// The outgoing control server uses a different port, so this also proves
	// callback approval is based on the control peer's IP, not its port.
	auto *data = tcb.so_next;
	sockaddr_in peer{}, approved_local{};
	socklen_t peer_len = sizeof(peer), local_len = sizeof(approved_local);
	require(getsockname(approved, reinterpret_cast<sockaddr *>(&approved_local), &local_len) == 0,
		"get approved callback's source endpoint");
	require(data != &tcb && data != control.guest && data->so_tcpcb->t_state == TCPS_SYN_SENT &&
		data->so_laddr.s_addr == guest_ip && data->so_lport == htons(guest_data_port) &&
		getpeername(data->s, reinterpret_cast<sockaddr *>(&peer), &peer_len) == 0 &&
		peer.sin_addr.s_addr == server_ip && peer.sin_port == approved_local.sin_port && guest_frames == before + 1,
		"callback from the control peer must establish the guest-side TCP connection");
	require(fcntl(listener_fd, F_GETFD) == -1 && errno == EBADF, "accepted callback must close the one-shot listener");

	guest_write(control.guest, port_command);
	const auto *pending = find_listener(read_rewritten_port(control.server));
	require(pending != nullptr, "second PORT must open another data listener");
	const int pending_fd = pending->s;
	close_control(control);
	require(fcntl(pending_fd, F_GETFD) == -1 && errno == EBADF, "control close must close the pending listener");
	require(tcb.so_next == data && data->so_next == &tcb, "control close must leave the accepted data socket alive");
	verify_data_io(data, approved);
	tcp_close(sototcpcb(data));
	expect_closed(approved, "closing accepted data must close its host socket");
	close(approved);
	require(tcb.so_next == &tcb, "closing data must leave no Slirp sockets");
}

static void test_urgent_fin()
{
	const auto control = open_control(21);
	int inline_urgent = 1;
	require(setsockopt(control.server, SOL_SOCKET, SO_OOBINLINE,
		&inline_urgent, sizeof(inline_urgent)) == 0, "receive urgent bytes inline");
	control.guest->so_urgc = 1;
	guest_queue(control.guest, "x");
	sofwdrain(control.guest); // Guest sent FIN along with the queued urgent byte.
	require(sowrite(control.guest) == 1, "write the last urgent byte before FIN");
	char byte;
	require(recv(control.server, &byte, 1, 0) == 1 && byte == 'x',
		"host must receive the urgent byte");
	expect_closed(control.server, "draining the last urgent byte must send FIN");
	close_control(control);
}

static volatile sig_atomic_t saw_sigpipe;

static void record_sigpipe(int)
{
	saw_sigpipe = 1;
}

static void test_closed_peer_send()
{
	int pair[2];
	require(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0, "open a local stream pair");
	require(close(pair[1]) == 0, "close the peer");

	struct sigaction handler{}, original{};
	handler.sa_handler = record_sigpipe;
	require(sigemptyset(&handler.sa_mask) == 0 &&
		sigaction(SIGPIPE, &handler, &original) == 0, "install SIGPIPE observer");
	const int sent = slirp_send(pair[0], "x", 1, 0);
	const int error = errno;
	require(sigaction(SIGPIPE, &original, nullptr) == 0, "restore SIGPIPE handler");
	require(close(pair[0]) == 0, "close the sender");
	require(sent == -1 && error == EPIPE && !saw_sigpipe,
		"a closed stream must return EPIPE without raising SIGPIPE");
}

int main()
{
	test_closed_peer_send();
	require(slirp_init() == 0, "initialize Slirp");
	test_passthrough(21);
	slirp_ftp_active = true;
	test_passthrough(2121);
	test_active_ftp();
	test_urgent_fin();
	slirp_cleanup();
}
