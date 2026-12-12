/*
 * Copyright (c) 1995 Danny Gasparovski.
 * 
 * Please read the file COPYRIGHT for the 
 * terms and conditions of the copyright.
 */

#define WANT_SYS_IOCTL_H
#include <stdlib.h>
#include "slirp.h"
#include "ip_icmp.h"
#include "main.h"
#ifdef __sun__
#include <sys/filio.h>
#endif

#ifdef _WIN32
#define IS_EAGAIN(e) ((e) == WSAEINTR || (e) == EAGAIN)
#else
#define IS_EAGAIN(e) ((e) == EAGAIN)
#endif

bool slirp_ftp_active = false;

static constexpr int FTP_PORT_LINE_MAX = sizeof("PORT 255,255,255,255,255,255\r\n") - 1;

struct ftp_control {
	struct socket *listener;
	struct in_addr peer;
	int wait_bytes;
	int original_len;
	int line_len;
	int offset;
	bool passthrough;
	char line[FTP_PORT_LINE_MAX + 1];
};

static struct socket *solisten_on(u_int port, u_int32_t laddr, u_int lport,
	int flags, u_int32_t bind_addr);

void so_ftp_enable(struct socket *so)
{
	if (slirp_ftp_active && so->so_fport == htons(21))
		so->ftp = (struct ftp_control *)calloc(1, sizeof(struct ftp_control));
}

bool so_ftp_can_write(const struct socket *so)
{
	return so->so_rcv.sb_cc &&
		(!so->ftp || so->ftp->wait_bytes != so->so_rcv.sb_cc ||
		 so->so_urgc || (so->so_state & SS_FWDRAIN));
}

bool so_ftp_accept(struct socket *listener, struct in_addr peer)
{
	struct ftp_control *ftp = listener->ftp;
	if (!ftp)
		return true;
	if (ftp->peer.s_addr != peer.s_addr)
		return false;
	ftp->listener = NULL;
	listener->ftp = NULL;
	return true;
}

void so_init()
{
	/* Nothing yet */
}


struct socket *solookup(struct socket *head, struct in_addr laddr, u_int lport, struct in_addr faddr, u_int fport)
{
	struct socket *so;
	
	for (so = head->so_next; so != head; so = so->so_next) {
		if (so->so_lport == lport && 
		    so->so_laddr.s_addr == laddr.s_addr &&
		    so->so_faddr.s_addr == faddr.s_addr &&
		    so->so_fport == fport)
		   break;
	}
	
	if (so == head)
	   return (struct socket *)NULL;
	return so;
	
}

/*
 * Create a new socket, initialise the fields
 * It is the responsibility of the caller to
 * insque() it into the correct linked-list
 */
struct socket *socreate(void)
{
  struct socket *so;
	
  so = (struct socket *)malloc(sizeof(struct socket));
  if(so) {
    memset(so, 0, sizeof(struct socket));
    so->so_state = SS_NOFDREF;
    so->s = -1;
  }
  return(so);
}
/*
 * Remove references to so from the given output queue.
 */
static void soqfree(struct socket *so, struct mbuf *qh)
{
	struct mbuf *ifq, *ifm;

	for (ifq = qh->ifq_next; ifq != qh; ifq = ifq->ifq_next) {
		if (ifq->ifq_so == so) {
			ifq->ifq_so = NULL;
			for (ifm = ifq->ifs_next; ifm != ifq; ifm = ifm->ifs_next) {
				ifm->ifq_so = NULL;
			}
		}
	}
}

/*
 * remque and free a socket, clobber cache
 */
void sofree(struct socket *so)
{
  if (so->so_emu==EMU_RSH && so->extra) {
	sofree((struct socket*)so->extra);
	so->extra=NULL;
  }
  if (struct ftp_control *ftp = so->ftp) {
	if (ftp->listener == so) {
		ftp->listener = NULL;
	} else {
		// The listener was inserted after this control socket and precedes it in tcb.
		if (ftp->listener)
			tcp_close(sototcpcb(ftp->listener));
		free(ftp);
	}
  }
  soqfree(so, &if_fastq);
  soqfree(so, &if_batchq);
  if (so == tcp_last_so)
    tcp_last_so = &tcb;
  else if (so == udp_last_so)
    udp_last_so = &udb;
	
  m_free(so->so_m);
	
  if(so->so_next && so->so_prev) 
    remque(so);  /* crashes if so is not in a queue */

  free(so);
}

/*
 * Read from so's socket into sb_snd, updating all relevant sbuf fields
 * NOTE: This will only be called if it is select()ed for reading, so
 * a read() of 0 (or less) means it's disconnected
 */
int soread(struct socket *so)
{
	int n, nn;
	u_int lss, total;
	struct sbuf *sb = &so->so_snd;
	u_int len = sb->sb_datalen - sb->sb_cc;
	struct iovec iov[2];
	u_int mss = so->so_tcpcb->t_maxseg;
	
	DEBUG_CALL("soread");
	DEBUG_ARG("so = %p", so);
	
	/* 
	 * No need to check if there's enough room to read.
	 * soread wouldn't have been called if there weren't
	 */
	
	len = sb->sb_datalen - sb->sb_cc;
	
	iov[0].iov_base = sb->sb_wptr;
	if (sb->sb_wptr < sb->sb_rptr) {
		iov[0].iov_len = sb->sb_rptr - sb->sb_wptr;
		/* Should never succeed, but... */
		if (iov[0].iov_len > len)
		   iov[0].iov_len = len;
		if (iov[0].iov_len > mss)
		   iov[0].iov_len -= iov[0].iov_len%mss;
		n = 1;
	} else {
		iov[0].iov_len = (sb->sb_data + sb->sb_datalen) - sb->sb_wptr;
		/* Should never succeed, but... */
		if (iov[0].iov_len > len) iov[0].iov_len = len;
		len -= (int)iov[0].iov_len;
		if (len) {
			iov[1].iov_base = sb->sb_data;
			iov[1].iov_len = sb->sb_rptr - sb->sb_data;
			if(iov[1].iov_len > len)
			   iov[1].iov_len = len;
			total = (int)(iov[0].iov_len + iov[1].iov_len);
			if (total > mss) {
				lss = total%mss;
				if (iov[1].iov_len > lss) {
					iov[1].iov_len -= lss;
					n = 2;
				} else {
					lss -= (int)iov[1].iov_len;
					iov[0].iov_len -= lss;
					n = 1;
				}
			} else
				n = 2;
		} else {
			if (iov[0].iov_len > mss)
			   iov[0].iov_len -= iov[0].iov_len%mss;
			n = 1;
		}
	}
	
#ifdef HAVE_READV
	nn = readv(so->s, (struct iovec *)iov, n);
	DEBUG_MISC((" ... read nn = %d bytes\n", nn));
#else
	nn = recv(so->s, iov[0].iov_base, (int)iov[0].iov_len,0);
#endif	
	if (nn <= 0) {
		int error = WSAGetLastError();
		if (nn < 0 && IS_EAGAIN(error))
			return 0;
		else {
			DEBUG_MISC((" --- soread() disconnected, nn = %d, errno = %d-%s\n", nn, error,strerror(error)));
			sofcantrcvmore(so);
			tcp_sockclosed(sototcpcb(so));
			return -1;
		}
	}
	
#ifndef HAVE_READV
	/*
	 * If there was no error, try and read the second time round
	 * We read again if n = 2 (ie, there's another part of the buffer)
	 * and we read as much as we could in the first read
	 * We don't test for <= 0 this time, because there legitimately
	 * might not be any more data (since the socket is non-blocking),
	 * a close will be detected on next iteration.
	 * A return of -1 wont (shouldn't) happen, since it didn't happen above
	 */
	if (n == 2 && nn == iov[0].iov_len) {
            int ret;
            ret = recv(so->s, iov[1].iov_base, (int)iov[1].iov_len,0);
            if (ret > 0)
                nn += ret;
        }
	
	DEBUG_MISC((" ... read nn = %d bytes\n", nn));
#endif
	
	/* Update fields */
	sb->sb_cc += nn;
	sb->sb_wptr += nn;
	if (sb->sb_wptr >= (sb->sb_data + sb->sb_datalen))
		sb->sb_wptr -= sb->sb_datalen;
	return nn;
}
	
/*
 * Get urgent data
 * 
 * When the socket is created, we set it SO_OOBINLINE,
 * so when OOB data arrives, we soread() it and everything
 * in the send buffer is sent as urgent data
 */
int sorecvoob(struct socket *so)
{
	struct tcpcb *tp = sototcpcb(so);
	int ret;

	DEBUG_CALL("sorecvoob");
	DEBUG_ARG("so = %p", so);

	/*
	 * No need to check if there's any data in the socket,
	 * soread() will do that for us
	 *
	 * XXX This is actually incorrect, but works...
	 * Most servers send one byte of urgent data, and
	 * the read() will finish at that byte.
	 * Most clients send the urgent data followed by
	 * normal data... then who knows happens.
	 *
	 * NOTE: soread() is what actually sets the urgent data
	 * flags
	 *
	 * XXX The following is an ugly hack, but it works for
	 * me.. problem is, tcp_output need to know the urgent data
	 * count, but when only the urgent byte was read, sb_cc
	 * hasn't been set yet, so tcp_output will send nothing
	 * urgent data, or the read() doesn't return all the 
	 * urgent data.
	 */
	ret = soread(so);
	if (ret > 0) {
		tp->snd_up = tp->snd_una + so->so_snd.sb_cc;
		tp->t_force = 1;
		tcp_output(tp);
		tp->t_force = 0;
	}
	return ret;
}

/*
 * Send urgent data
 * There's a lot duplicated code here, but...
 */
int sosendoob(struct socket *so)
{
	struct sbuf *sb = &so->so_rcv;
	char buff[2048]; /* XXX Shouldn't be sending more oob data than this */
	u_int urgc = so->so_urgc;
	
	int n, len;
	
	DEBUG_CALL("sosendoob");
	DEBUG_ARG("so = %p", so);
	DEBUG_ARG("sb->sb_cc = %d", sb->sb_cc);
	
	/*
	 * so_urgc is derived from the urgent pointer sent by the guest,
	 * it can be far beyond the data we actually have.
	 */
	if (urgc > sizeof(buff)) {
		urgc = sizeof(buff);
	}
	if (urgc > sb->sb_cc) {
		urgc = sb->sb_cc;
	}
	
	if (sb->sb_rptr < sb->sb_wptr) {
		/* We can send it directly */
		n = slirp_send(so->s, sb->sb_rptr, urgc, MSG_OOB);
	} else {
		/* 
		 * Since there's no sendv or sendtov like writev,
		 * we must copy all data to a linear buffer then
		 * send it all
		 */
		len = (int)((sb->sb_data + sb->sb_datalen) - sb->sb_rptr);
		if (len > (int)urgc) len = urgc;
		memcpy(buff, sb->sb_rptr, len);
		urgc -= len;
		if (urgc) {
			n = (int)(sb->sb_wptr - sb->sb_data);
			if (n > (int)urgc) n = urgc;
			memcpy((buff + len), sb->sb_data, n);
			len += n;
		}
		n = slirp_send(so->s, buff, len, MSG_OOB);
#ifdef DEBUG
		if (n != len)
		   DEBUG_ERROR(("Didn't send all data urgently XXXXX\n"));
#endif		
		DEBUG_MISC((" ---2 sent %d bytes urgent data, %d urgent bytes left\n", n, so->so_urgc));
	}
	
	if (n < 0) {
		return n;
	}
	so->so_urgc -= n;
	DEBUG_MISC((" --- sent %d bytes urgent data, %d urgent bytes left\n", n, so->so_urgc));
	
	sb->sb_cc -= n;
	sb->sb_rptr += n;
	if (sb->sb_rptr >= (sb->sb_data + sb->sb_datalen))
		sb->sb_rptr -= sb->sb_datalen;
	
	return n;
}

static int sowrite_buffer(struct socket *so)
{
	struct sbuf *sb = &so->so_rcv;
	u_int len = sb->sb_cc;
	int n = 1;
	struct iovec iov[2];
	iov[0].iov_base = sb->sb_rptr;
	iov[0].iov_len = sb->sb_rptr < sb->sb_wptr
		? sb->sb_wptr - sb->sb_rptr : sb->sb_data + sb->sb_datalen - sb->sb_rptr;
	if (iov[0].iov_len > len)
		iov[0].iov_len = len;
	len -= (int)iov[0].iov_len;
	if (len) {
		iov[1].iov_base = sb->sb_data;
		iov[1].iov_len = sb->sb_wptr - sb->sb_data;
		if (iov[1].iov_len > len)
			iov[1].iov_len = len;
		n = 2;
	}

#ifdef HAVE_READV
	struct msghdr msg = {};
	msg.msg_iov = iov;
	msg.msg_iovlen = n;
#ifdef MSG_NOSIGNAL
	return sendmsg(so->s, &msg, MSG_NOSIGNAL);
#else
	return sendmsg(so->s, &msg, 0);
#endif
#else
	int nn = slirp_send(so->s, iov[0].iov_base, (int)iov[0].iov_len, 0);
	if (n == 2 && nn == iov[0].iov_len) {
		int ret = slirp_send(so->s, iov[1].iov_base, (int)iov[1].iov_len, 0);
		if (ret > 0)
			nn += ret;
	}
	return nn;
#endif
}

static bool ftp_stage_port(struct socket *so, const char *args, const char *end)
{
	if (end - args < 2 || end[-2] != '\r')
		return false;
	end -= 2; // The command must end in CRLF.
	unsigned tuple[6];
	for (int i = 0; i < 6; ++i) {
		unsigned value = 0;
		int digits = 0;
		while (args != end && *args >= '0' && *args <= '9') {
			value = value * 10 + (*args++ - '0');
			if (++digits > 3 || value > 255)
				return false;
		}
		if (!digits)
			return false;
		tuple[i] = value;
		if (i < 5 && (args == end || *args++ != ','))
			return false;
	}
	if (args != end)
		return false;
	const u_int32_t guest_addr = htonl(
		(tuple[0] << 24) | (tuple[1] << 16) | (tuple[2] << 8) | tuple[3]);
	const u_int guest_port = (tuple[4] << 8) | tuple[5];
	if (guest_addr != so->so_laddr.s_addr || !guest_port)
		return false;

	struct sockaddr_in local, peer;
	socklen_t local_len = sizeof(local), peer_len = sizeof(peer);
	if (getsockname(so->s, (struct sockaddr *)&local, &local_len) < 0 ||
	    getpeername(so->s, (struct sockaddr *)&peer, &peer_len) < 0)
		return false;

	struct ftp_control *ftp = so->ftp;
	if (ftp->listener)
		tcp_close(sototcpcb(ftp->listener));
	struct socket *listener = solisten_on(0, guest_addr, htons(guest_port),
		SS_FACCEPTONCE, local.sin_addr.s_addr);
	if (!listener)
		return false;
	ftp->listener = listener;
	ftp->peer = peer.sin_addr;
	listener->ftp = ftp;

	// Advertise the address the server sees, including loopback for 10.0.2.2.
	const u_int32_t addr = ntohl(local.sin_addr.s_addr);
	const unsigned port = ntohs(listener->so_fport);
	ftp->line_len = snprintf(ftp->line, sizeof(ftp->line), "PORT %u,%u,%u,%u,%u,%u\r\n",
		(unsigned)(addr >> 24), (unsigned)((addr >> 16) & 255),
		(unsigned)((addr >> 8) & 255), (unsigned)(addr & 255), port >> 8, port & 255);
	ftp->offset = 0;
	return true;
}

// Inspect the ordered receive stream, not individual guest TCP segments.
// Retire the original bytes only once the entire replacement has been sent.
static int sowrite_ftp(struct socket *so)
{
	struct ftp_control *ftp = so->ftp;
	struct sbuf *sb = &so->so_rcv;
	ftp->wait_bytes = 0;
	if (!ftp->original_len && !ftp->passthrough &&
	    (*sb->sb_rptr == 'P' || *sb->sb_rptr == 'p')) {
		const char prefix[] = "PORT ";
		const int prefix_len = sizeof(prefix) - 1;
		char line[FTP_PORT_LINE_MAX];
		const int len = sb->sb_cc < FTP_PORT_LINE_MAX ? sb->sb_cc : FTP_PORT_LINE_MAX;
		sbcopy(sb, 0, len, line);
		int i = 0;
		for (; i < len && i < prefix_len; ++i) {
			const char c = line[i] >= 'a' && line[i] <= 'z'
				? line[i] - 'a' + 'A' : line[i];
			if (c != prefix[i])
				break;
		}
		if (i == len || i == prefix_len) {
			const char *nl = (const char *)memchr(line, '\n', len);
			if (nl) {
				if (i == prefix_len && ftp_stage_port(so, line + i, nl + 1))
					ftp->original_len = (int)(nl + 1 - line);
			} else if (len < FTP_PORT_LINE_MAX && !(so->so_state & SS_FWDRAIN)) {
				ftp->wait_bytes = sb->sb_cc;
				return 0;
			}
		}
	}
	if (ftp->original_len) {
		const int n = slirp_send(so->s, ftp->line + ftp->offset, ftp->line_len - ftp->offset, 0);
		if (n <= 0)
			return n;
		ftp->offset += n;
		if (ftp->offset != ftp->line_len)
			return 0;
		const int consumed = ftp->original_len;
		ftp->original_len = 0;
		so->so_urgc -= so->so_urgc < consumed ? so->so_urgc : consumed;
		return consumed;
	}

	int len = (int)(sb->sb_data + sb->sb_datalen - sb->sb_rptr);
	if (len > sb->sb_cc)
		len = sb->sb_cc;
	const char *nl = (const char *)memchr(sb->sb_rptr, '\n', len);
	if (nl)
		len = (int)(nl + 1 - sb->sb_rptr);
	const int n = slirp_send(so->s, sb->sb_rptr, len, 0);
	if (n > 0)
		ftp->passthrough = !nl || n != len;
	return n;
}

/*
 * Write data from so_rcv to so's socket, updating its read pointer.
 */
int sowrite(struct socket *so)
{
	int noob = 0;
	struct sbuf *sb = &so->so_rcv;

	DEBUG_CALL("sowrite");
	DEBUG_ARG("so = %p", so);

	if (so->so_urgc && (!so->ftp || !so->ftp->original_len)) {
		if (so->ftp) {
			so->ftp->wait_bytes = 0;
			so->ftp->passthrough = true;
		}
		int expected = so->so_urgc;
		noob = sosendoob(so);
		if (noob < 0) {
			/* let the normal write below deal with the error */
			noob = 0;
		} else if (sb->sb_cc == 0) {
			if (so->so_state & SS_FWDRAIN)
				sofcantsendmore(so);
			return noob;
		} else if (noob < expected) {
			/* Let the remaining urgent bytes drain before normal data. */
			return noob;
		}
	}

	const int nn = so->ftp ? sowrite_ftp(so) : sowrite_buffer(so);
	if (nn == 0 && so->ftp)
		return noob; // Waiting for the rest of the line or a short write.
	if (nn < 0) {
		int error = WSAGetLastError();
		if (IS_EAGAIN(error) || (so->ftp && error == WSAEWOULDBLOCK))
			return noob;
	}

	if (nn <= 0) {
		DEBUG_MISC((" --- sowrite disconnected, so->so_state = %x, errno = %d\n",
			so->so_state, errno));
		sofcantsendmore(so);
		tcp_sockclosed(sototcpcb(so));
		return -1;
	}

	sbdrop(sb, nn);
	if ((so->so_state & SS_FWDRAIN) && sb->sb_cc == 0)
		sofcantsendmore(so);
	return noob + nn;
}

/*
 * recvfrom() a UDP socket
 */
void sorecvfrom(struct socket *so)
{
	struct sockaddr_in addr;
	socklen_t addrlen = sizeof(struct sockaddr_in);
	
	DEBUG_CALL("sorecvfrom");
	DEBUG_ARG("so = %p", so);
	
	if (so->so_type == IPPROTO_ICMP) {   /* This is a "ping" reply */
	  char buff[256];
	  int len;
		
	  len = recvfrom(so->s, buff, 256, 0, 
			 (struct sockaddr *)&addr, &addrlen);
	  /* XXX Check if reply is "correct"? */
	  
	  if(len == -1 || len == 0) {
	    u_char code=ICMP_UNREACH_PORT;

		int error = WSAGetLastError();
	    if(len == -1 && IS_EAGAIN(error))
	      return;
	    if(error  == WSAEHOSTUNREACH) code=ICMP_UNREACH_HOST;
	    else if(error  == WSAENETUNREACH) code=ICMP_UNREACH_NET;
	    
	    DEBUG_MISC((" udp icmp rx errno = %d-%s\n",
			error,strerror(error)));
	    icmp_error(so->so_m, ICMP_UNREACH,code, 0,strerror(error));
	  } else {
	    icmp_reflect(so->so_m);
	    so->so_m = 0; /* Don't m_free() it again! */
	  }
	  /* No need for this socket anymore, udp_detach it */
	  udp_detach(so);
	} else {                            	/* A "normal" UDP packet */
	  struct mbuf *m;
	  int len;
	  ioctlsockopt_t n;

	  if (!(m = m_get())) return;
	  m->m_data += if_maxlinkhdr;
		
	  /* 
	   * XXX Shouldn't FIONREAD packets destined for port 53,
	   * but I don't know the max packet size for DNS lookups
	   */
	  len = (int)M_FREEROOM(m);
	  /* if (so->so_fport != htons(53)) { */
	  ioctlsocket(so->s, FIONREAD, &n);
	  
	  if (n > len) {
	    n = (int)((m->m_data - m->m_dat) + m->m_len + n + 1);
	    m_inc(m, n);
	    len = (int)M_FREEROOM(m);
	  }
	  /* } */
		
	  m->m_len = recvfrom(so->s, m->m_data, len, 0,
			      (struct sockaddr *)&addr, &addrlen);
	  DEBUG_MISC((" did recvfrom %zu, errno = %d-%s\n",
		      m->m_len, errno,strerror(errno)));
	  if(m->m_len<0) {
	    u_char code=ICMP_UNREACH_PORT;
		int error = WSAGetLastError();

	    if (IS_EAGAIN(error)) {
	      m_free(m);
	      return;
	    }
	    if(error == WSAEHOSTUNREACH) code=ICMP_UNREACH_HOST;
	    else if(error == WSAENETUNREACH) code=ICMP_UNREACH_NET;
	    
	    DEBUG_MISC((" rx error, tx icmp ICMP_UNREACH:%i\n", code));
	    icmp_error(so->so_m, ICMP_UNREACH,code, 0,strerror(error ));
	    m_free(m);
	  } else {
	  /*
	   * Hack: domain name lookup will be used the most for UDP,
	   * and since they'll only be used once there's no need
	   * for the 4 minute (or whatever) timeout... So we time them
	   * out much quicker (10 seconds  for now...)
	   */
	    if (so->so_expire) {
	      if (so->so_fport == htons(53))
		so->so_expire = curtime + SO_EXPIREFAST;
	      else
		so->so_expire = curtime + SO_EXPIRE;
	    }

	    /*		if (m->m_len == len) {
	     *			m_inc(m, MINCSIZE);
	     *			m->m_len = 0;
	     *		}
	     */
	    
	    /* 
	     * If this packet was destined for CTL_ADDR,
	     * make it look like that's where it came from, done by udp_output
	     */
	    udp_output(so, m, &addr);
	  } /* rx error */
	} /* if ping packet */
}

/*
 * sendto() a socket
 */
int sosendto(struct socket *so, struct mbuf *m)
{
	int ret;
	struct sockaddr_in addr;

	DEBUG_CALL("sosendto");
	DEBUG_ARG("so = %p", so);
	DEBUG_ARG("m = %p", m);
	
        addr.sin_family = AF_INET;
	if ((so->so_faddr.s_addr & htonl(0xffffff00)) == special_addr.s_addr) {
	  /* It's an alias */
	  switch(ntohl(so->so_faddr.s_addr) & 0xff) {
	  case CTL_DNS:
	    if (!dns_addr_valid)
	      return -1;
	    addr.sin_addr = dns_addr;
	    break;
	  case CTL_ALIAS:
	  default:
	    addr.sin_addr = loopback_addr;
	    break;
	  }
	} else
	  addr.sin_addr = so->so_faddr;
	addr.sin_port = so->so_fport;

	//char addrstr[INET_ADDRSTRLEN];
	DEBUG_MISC((" sendto()ing, addr.sin_port=%d, addr.sin_addr.s_addr=%.16s\n",
		ntohs(addr.sin_port), inet_ntop(AF_INET, &addr.sin_addr, addrstr, sizeof(addrstr))));
	
	/* Don't care what port we get */
	ret = sendto(so->s, m->m_data, (int)m->m_len, 0,
		     (struct sockaddr *)&addr, sizeof (struct sockaddr));
	if (ret < 0)
		return -1;
	
	/*
	 * Kill the socket if there's no reply in 4 minutes,
	 * but only if it's an expirable socket
	 */
	if (so->so_expire)
		so->so_expire = curtime + SO_EXPIRE;
	so->so_state = SS_ISFCONNECTED; /* So that it gets select()ed */
	return 0;
}

/*
 * XXX This should really be tcp_listen
 */
static struct socket *solisten_on(u_int port, u_int32_t laddr, u_int lport,
	int flags, u_int32_t bind_addr)
{
	struct sockaddr_in addr;
	struct socket *so;
	SLIRP_SOCKET s;
	socklen_t addrlen = sizeof(addr);
	int opt = 1;
	int reuse_opt = SO_REUSEADDR;
#ifdef _WIN32
	if (bind_addr != htonl(INADDR_ANY))
		reuse_opt = SO_EXCLUSIVEADDRUSE;
#endif

	DEBUG_CALL("solisten");
	DEBUG_ARG("port = %d", port);
	DEBUG_ARG("laddr = %x", laddr);
	DEBUG_ARG("lport = %d", lport);
	DEBUG_ARG("flags = %x", flags);
	
	if ((so = socreate()) == NULL) {
	  /* free(so);      Not sofree() ??? free(NULL) == NOP */
	  return NULL;
	}
	
	/* Don't tcp_attach... we don't need so_snd nor so_rcv */
	if ((so->so_tcpcb = tcp_newtcpcb(so)) == NULL) {
		free(so);
		return NULL;
	}
	insque(so,&tcb);
	
	/* 
	 * SS_FACCEPTONCE sockets must time out.
	 */
	if (flags & SS_FACCEPTONCE)
	   so->so_tcpcb->t_timer[TCPT_KEEP] = TCPTV_KEEP_INIT*2;
	
	so->so_state = (SS_FACCEPTCONN|flags);
	so->so_lport = lport; /* Kept in network format */
	so->so_laddr.s_addr = laddr; /* Ditto */
	
	memset(&addr, 0, sizeof(struct sockaddr_in));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = bind_addr;
	addr.sin_port = port;
	
	if (((s = socket(AF_INET,SOCK_STREAM,0)) < 0) ||
#ifndef _WIN32
	    (bind_addr != htonl(INADDR_ANY) && s >= FD_SETSIZE) ||
#endif
	    (setsockopt(s,SOL_SOCKET,reuse_opt,(char *)&opt,sizeof(opt)) < 0) ||
	    (::bind(s,(struct sockaddr *)&addr, sizeof(addr)) < 0) ||
	    (listen(s,1) < 0) ||
	    (getsockname(s,(struct sockaddr *)&addr,&addrlen) < 0)) {
		int error = WSAGetLastError(); /* Don't clobber the real reason we failed */
		
		closesocket(s);
		sofree(so);
		/* Restore the real errno */
		WSASetLastError(error);
		return NULL;
	}
	setsockopt(s,SOL_SOCKET,SO_OOBINLINE,(char *)&opt,sizeof(int));
	
	if (bind_addr != htonl(INADDR_ANY))
		fd_nonblock(s);
	so->so_fport = addr.sin_port;
	if (addr.sin_addr.s_addr == 0 || addr.sin_addr.s_addr == loopback_addr.s_addr)
	   so->so_faddr = alias_addr;
	else
	   so->so_faddr = addr.sin_addr;

	so->s = s;
	return so;
}

struct socket *solisten(u_int port, u_int32_t laddr, u_int lport, int flags)
{
	return solisten_on(port, laddr, lport, flags, htonl(INADDR_ANY));
}

/* 
 * Data is available in so_rcv
 * Just write() the data to the socket
 * XXX not yet...
 */
void sorwakeup(struct socket *so)
{
/*	sowrite(so); */
/*	FD_CLR(so->s,&writefds); */
}
	
/*
 * Data has been freed in so_snd
 * We have room for a read() if we want to
 * For now, don't read, it'll be done in the main loop
 */
void sowwakeup(struct socket *so)
{
	/* Nothing, yet */
}

/*
 * Various session state calls
 * XXX Should be #define's
 * The socket state stuff needs work, these often get call 2 or 3
 * times each when only 1 was needed
 */
void soisfconnecting(struct socket *so)
{
	so->so_state &= ~(SS_NOFDREF|SS_ISFCONNECTED|SS_FCANTRCVMORE|
			  SS_FCANTSENDMORE|SS_FWDRAIN);
	so->so_state |= SS_ISFCONNECTING; /* Clobber other states */
}

void soisfconnected(struct socket *so)
{
	so->so_state &= ~(SS_ISFCONNECTING|SS_FWDRAIN|SS_NOFDREF);
	so->so_state |= SS_ISFCONNECTED; /* Clobber other states */
}

void sofcantrcvmore(struct  socket *so)
{
	if ((so->so_state & SS_NOFDREF) == 0) {
		shutdown(so->s,0);
		if(global_writefds) {
		  FD_CLR(so->s,global_writefds);
		}
	}
	so->so_state &= ~(SS_ISFCONNECTING);
	if (so->so_state & SS_FCANTSENDMORE)
	   so->so_state = SS_NOFDREF; /* Don't select it */ /* XXX close() here as well? */
	else
	   so->so_state |= SS_FCANTRCVMORE;
}

void sofcantsendmore(struct socket *so)
{
	if ((so->so_state & SS_NOFDREF) == 0) {
            shutdown(so->s,1);           /* send FIN to fhost */
            if (global_readfds) {
                FD_CLR(so->s,global_readfds);
            }
            if (global_xfds) {
                FD_CLR(so->s,global_xfds);
            }
	}
	so->so_state &= ~(SS_ISFCONNECTING);
	if (so->so_state & SS_FCANTRCVMORE)
	   so->so_state = SS_NOFDREF; /* as above */
	else
	   so->so_state |= SS_FCANTSENDMORE;
}

void soisfdisconnected(struct socket *so)
{
/*	so->so_state &= ~(SS_ISFCONNECTING|SS_ISFCONNECTED); */
/*	close(so->s); */
/*	so->so_state = SS_ISFDISCONNECTED; */
	/*
	 * XXX Do nothing ... ?
	 */
}

/*
 * Set write drain mode
 * Set CANTSENDMORE once all data has been write()n
 */
void sofwdrain(struct socket *so)
{
	if (so->so_rcv.sb_cc)
		so->so_state |= SS_FWDRAIN;
	else
		sofcantsendmore(so);
}

