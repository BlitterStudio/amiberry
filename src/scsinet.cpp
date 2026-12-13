/*
* UAE - The Un*x Amiga Emulator
*
* SCSI network adapter emulation: DaynaPORT SCSI/Link and the AmigaNET
* extensions of the BlueSCSI and ZuluSCSI Wi-Fi firmware.
*
* The guest sees a SCSI processor device that answers INQUIRY as
* "AmigaNET SCSI/Link". Ethernet frames go to and come from one of the
* ethernet.cpp backends (slirp, pcap, tap). The Wi-Fi commands report a
* network that is always connected.
*
* Copyright 2026 Stefan Reinauer
*
*/

#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "threaddep/thread.h"
#include "scsi.h"
#include "ethernet.h"

#define SCSINET_DEBUG 0

// DaynaPORT commands
#define NETCMD_READ 0x08
#define NETCMD_STATS 0x09
#define NETCMD_WRITE 0x0a
#define NETCMD_SETMODE 0x0c
#define NETCMD_MULTICAST 0x0d
#define NETCMD_ENABLE 0x0e
#define NETCMD_WIFI 0x1c
#define NETCMD_SETMODE2 0x80

// The MAC address is fixed when the host backend and its filters open.
#define NET_SETMODE_MAC 0x40

// Wi-Fi sub-commands (cdb[1])
#define NETWIFI_SCAN 0x01
#define NETWIFI_COMPLETE 0x02
#define NETWIFI_SCAN_RESULTS 0x03
#define NETWIFI_INFO 0x04
#define NETWIFI_JOIN 0x05
#define NETWIFI_ALTREAD 0x08
#define NETWIFI_GETMAC 0x09
#define NETWIFI_AMIGANET_INFO 0x0b

// cdb[2] of a read or write
#define NET_PATCH_24BYTE 0xa8 // pad the reply to 90 + n * 24 bytes (A590/A2091 scsi.device)
#define NET_PATCH_ONEBLOCK 0xa9 // one data transfer (gvpscsi.device), the default here anyway
#define NET_BATCH 0x40

#define NET_FRAME_MAX 1514
#define NET_QUEUE_SIZE 64
#define NET_MAX_TRANSFER 0xfffc
#define NET_WIFI_ENTRY_SIZE 74

struct scsi_data_net
{
	int unit;
	struct netdriverdata ndd;
	void *sysdata;
	bool opened;
	bool enabled;
	uae_u8 mac[6];
	uae_sem_t sem;

	uae_u8 rx[NET_QUEUE_SIZE][NET_FRAME_MAX];
	int rx_len[NET_QUEUE_SIZE];
	int rx_read, rx_write;

	uae_u8 tx[NET_QUEUE_SIZE][NET_FRAME_MAX];
	int tx_len[NET_QUEUE_SIZE];
	int tx_read, tx_write;
};

static bool net_rx_empty(struct scsi_data_net *sn)
{
	return sn->rx_read == sn->rx_write;
}

static void net_rx_next(struct scsi_data_net *sn)
{
	sn->rx_read = (sn->rx_read + 1) % NET_QUEUE_SIZE;
}

static bool net_accept(struct scsi_data_net *sn, const uae_u8 *frame, int len)
{
	if (len < 14 || len > NET_FRAME_MAX) {
		return false;
	}
	// Our own address, broadcast and multicast. A real adapter filters
	// multicast groups; the SANA-II driver does that as well.
	if (frame[0] & 1) {
		return true;
	}
	return !memcmp(frame, sn->mac, 6);
}

static void net_gotfunc(void *dev, const uae_u8 *data, int len)
{
	struct scsi_data_net *sn = (struct scsi_data_net*)dev;

	uae_sem_wait(&sn->sem);
	if (!sn->enabled || !net_accept(sn, data, len)) {
		uae_sem_post(&sn->sem);
		return;
	}
	int next = (sn->rx_write + 1) % NET_QUEUE_SIZE;
	if (next != sn->rx_read) {
		memcpy(sn->rx[sn->rx_write], data, len);
		sn->rx_len[sn->rx_write] = len;
		sn->rx_write = next;
	} else if (SCSINET_DEBUG) {
		write_log(_T("SCSINET%d: receive queue full\n"), sn->unit);
	}
	uae_sem_post(&sn->sem);
}

static int net_getfunc(void *dev, uae_u8 *d, int *len)
{
	struct scsi_data_net *sn = (struct scsi_data_net*)dev;
	int ret = 0;

	uae_sem_wait(&sn->sem);
	if (sn->tx_read != sn->tx_write) {
		int l = sn->tx_len[sn->tx_read];
		if (l <= *len) {
			memcpy(d, sn->tx[sn->tx_read], l);
			*len = l;
			ret = 1;
		}
		sn->tx_read = (sn->tx_read + 1) % NET_QUEUE_SIZE;
	}
	uae_sem_post(&sn->sem);
	return ret;
}

static void net_send(struct scsi_data_net *sn, const uae_u8 *data, int len)
{
	if (len < 14 || len > NET_FRAME_MAX || !sn->opened) {
		return;
	}
	uae_sem_wait(&sn->sem);
	int next = (sn->tx_write + 1) % NET_QUEUE_SIZE;
	bool queued = next != sn->tx_read;
	if (queued) {
		memcpy(sn->tx[sn->tx_write], data, len);
		sn->tx_len[sn->tx_write] = len;
		sn->tx_write = next;
	}
	uae_sem_post(&sn->sem);
	if (queued) {
		ethernet_trigger(&sn->ndd, sn->sysdata);
	}
}

struct scsi_data_net *net_alloc(int unitnum, const TCHAR *name)
{
	struct scsi_data_net *sn = xcalloc(struct scsi_data_net, 1);

	sn->unit = unitnum;
	if (!name[0]) {
		name = _T("slirp");
	}
	uae_sem_init(&sn->sem, 0, 1);
	auto *driver = ethernet_find_driver(name);
	// Dayna Communications OUI, the rest from the host backend
	sn->mac[0] = 0x00;
	sn->mac[1] = 0x80;
	sn->mac[2] = 0x19;
	if (driver) {
		memcpy(sn->mac + 3, driver->mac + 3, 3);
	} else {
		sn->mac[3] = 0x50;
		sn->mac[4] = 0x51;
		sn->mac[5] = 0x52;
	}
	sn->mac[5] += unitnum;
	if (!driver) {
		write_log(_T("SCSINET%d: network '%s' not found\n"), unitnum, name);
		return sn;
	}
	// Enumeration refreshes can clear the shared descriptor; the open backend
	// owns this copy and keeps its type until close.
	sn->ndd = *driver;
	sn->sysdata = xcalloc(uae_u8, ethernet_getdatalength(&sn->ndd));
	if (ethernet_open(&sn->ndd, sn->sysdata, sn, net_gotfunc, net_getfunc, 0, sn->mac)) {
		sn->opened = true;
	}
	write_log(_T("SCSINET%d: '%s' %02X:%02X:%02X:%02X:%02X:%02X %s\n"), unitnum, name,
		sn->mac[0], sn->mac[1], sn->mac[2], sn->mac[3], sn->mac[4], sn->mac[5],
		sn->opened ? _T("opened") : _T("failed to open"));
	return sn;
}

void net_free(struct scsi_data_net *sn)
{
	if (!sn) {
		return;
	}
	if (sn->opened) {
		ethernet_close(&sn->ndd, sn->sysdata);
	}
	xfree(sn->sysdata);
	uae_sem_destroy(&sn->sem);
	xfree(sn);
}

// Data phase direction and length of a command, for scsi_emulate_analyze().
// Returns false for commands the adapter does not know.
bool scsi_net_analyze(const uae_u8 *cmd, int *data_len, int *direction)
{
	int size = (cmd[3] << 8) | cmd[4];

	*data_len = 0;
	*direction = 0;
	switch (cmd[0])
	{
	case 0x00: // TEST UNIT READY
	case NETCMD_ENABLE:
	case NETCMD_SETMODE2:
		return true;
	case NETCMD_SETMODE:
		return cmd[5] != NET_SETMODE_MAC;
	case 0x03: // REQUEST SENSE
	case 0x12: // INQUIRY
	case 0x1a: // MODE SENSE
	case NETCMD_STATS:
		*data_len = cmd[4];
		*direction = -1;
		return true;
	case NETCMD_READ:
		*data_len = size;
		*direction = -1;
		return true;
	case NETCMD_WRITE:
	case NETCMD_MULTICAST:
		*data_len = size;
		*direction = 1;
		return true;
	case NETCMD_WIFI:
		switch (cmd[1])
		{
		case NETWIFI_SCAN:
		case NETWIFI_COMPLETE:
			*data_len = 1;
			*direction = -1;
			return true;
		case NETWIFI_SCAN_RESULTS:
		case NETWIFI_INFO:
			*data_len = 2 + NET_WIFI_ENTRY_SIZE;
			*direction = -1;
			return true;
		case NETWIFI_JOIN:
			*data_len = size;
			*direction = 1;
			return true;
		case NETWIFI_ALTREAD:
			*data_len = size;
			*direction = -1;
			return true;
		case NETWIFI_GETMAC:
			*data_len = 6;
			*direction = -1;
			return true;
		case NETWIFI_AMIGANET_INFO:
			*data_len = 12;
			*direction = -1;
			return true;
		}
		break;
	}
	return false;
}

static int net_read(struct scsi_data_net *sn, const uae_u8 *cmd, uae_u8 *d)
{
	int size = (cmd[3] << 8) | cmd[4];
	int len;

	if (sn->opened) {
		ethernet_receive_poll(&sn->ndd, sn->sysdata);
	}
	uae_sem_wait(&sn->sem);
	if (cmd[2] & NET_BATCH) {
		// AmigaNET: count, more flag, reserved, then length + frame pairs
		int packets = 0;
		len = 4;
		while (!net_rx_empty(sn)) {
			int plen = sn->rx_len[sn->rx_read];
			if (size - len < plen + 2) {
				break;
			}
			d[len + 0] = plen >> 8;
			d[len + 1] = plen;
			memcpy(d + len + 2, sn->rx[sn->rx_read], plen);
			len += plen + 2;
			packets++;
			net_rx_next(sn);
		}
		d[0] = packets >> 8;
		d[1] = packets;
		d[2] = net_rx_empty(sn) ? 0 : 1;
		d[3] = 0;
	} else if (net_rx_empty(sn)) {
		memset(d, 0, 6);
		len = 6;
	} else {
		// DaynaPORT: the length includes a 4-byte frame check sequence
		// that the driver drops. Runt frames are padded to 64 bytes.
		int flen = sn->rx_len[sn->rx_read];
		int plen = flen + 4;
		if (plen < 64) {
			plen = 64;
		}
		if (plen + 6 > size) {
			plen = size - 6;
		}
		memset(d, 0, plen + 6);
		memcpy(d + 6, sn->rx[sn->rx_read], flen < plen ? flen : plen);
		d[0] = plen >> 8;
		d[1] = plen;
		net_rx_next(sn);
		d[5] = net_rx_empty(sn) ? 0 : 0x10;
		len = plen + 6;
	}
	uae_sem_post(&sn->sem);

	if (cmd[0] == NETCMD_WIFI && (cmd[2] & ~NET_BATCH) == NET_PATCH_24BYTE) {
		int padded = len < 90 ? 90 : len;
		int missing = (padded - 90) % 24;
		if (missing) {
			padded += 24 - missing;
		}
		if (padded > size) {
			padded = size;
		}
		if (padded > len) {
			memset(d + len, 0, padded - len);
			len = padded;
		}
	}
	return len;
}

static void net_write(struct scsi_data_net *sn, const uae_u8 *cmd, const uae_u8 *d, int size)
{
	if (cmd[2] & NET_BATCH) {
		// AmigaNET: count, then length + frame pairs
		if (size < 2) {
			return;
		}
		int packets = (d[0] << 8) | d[1];
		int offset = 2;
		while (packets-- > 0 && offset + 2 <= size) {
			int plen = (d[offset] << 8) | d[offset + 1];
			offset += 2;
			if (plen > size - offset) {
				break;
			}
			net_send(sn, d + offset, plen);
			offset += plen;
		}
	} else if (cmd[5] != 0) {
		// DaynaPORT: 4-byte header with the length before every frame
		int offset = 0;
		while (offset + 4 <= size) {
			int plen = (d[offset] << 8) | d[offset + 1];
			offset += 4;
			if (plen == 0 || plen > size - offset) {
				break;
			}
			net_send(sn, d + offset, plen);
			offset += plen;
		}
	} else {
		net_send(sn, d, size);
	}
}

static int net_wifi_entry(uae_u8 *d)
{
	// struct wifi_network_entry: ssid[64], bssid[6], rssi, channel, flags, pad
	memset(d, 0, NET_WIFI_ENTRY_SIZE);
	memcpy(d, "Amiberry", sizeof "Amiberry" - 1);
	d[64 + 6] = (uae_u8)-40;
	d[64 + 7] = 1;
	return NET_WIFI_ENTRY_SIZE;
}

static int net_illegal(uae_u8 *s, int *sense_len, int *data_len, uae_u8 asc)
{
	s[0] = 0x70;
	s[2] = 5; // ILLEGAL REQUEST
	s[7] = 10;
	s[12] = asc;
	*sense_len = 0x12;
	*data_len = 0;
	return 2; // CHECK CONDITION
}

static bool net_read_size_ok(const uae_u8 *cmd)
{
	int size = (cmd[3] << 8) | cmd[4];

	// room for the batch header, or for the DaynaPORT header and a runt frame
	return (cmd[2] & NET_BATCH) ? size >= 4 : size >= 6 + 64;
}

int scsi_net_emulate(struct scsi_data_net *sn, const uae_u8 *cmd,
	uae_u8 *d, int *data_len, uae_u8 *r, int *reply_len, uae_u8 *s, int *sense_len)
{
	int len = 0;
	int size = (cmd[3] << 8) | cmd[4];

	*reply_len = *sense_len = 0;
	memset(r, 0, 256);
	memset(s, 0, 256);

#if SCSINET_DEBUG
	write_log(_T("SCSINET%d: %02X.%02X.%02X.%02X.%02X.%02X %d\n"), sn->unit,
		cmd[0], cmd[1], cmd[2], cmd[3], cmd[4], cmd[5], size);
#endif

	switch (cmd[0])
	{
	case 0x00: // TEST UNIT READY
	case 0x1a: // MODE SENSE
	case NETCMD_SETMODE2:
		break;
	case NETCMD_SETMODE:
		if (cmd[5] == NET_SETMODE_MAC)
			return net_illegal(s, sense_len, data_len, SCSI_INVALID_FIELD);
		break;
	case 0x12: // INQUIRY
		r[0] = 0x03; // processor device
		r[2] = 0x01; // SCSI-1
		r[3] = 0x01;
		r[4] = 36 - 5;
		memcpy(r + 8, "AmigaNET", 8);
		memcpy(r + 16, "SCSI/Link       ", 16);
		memcpy(r + 32, "1.0f", 4);
		*reply_len = 36 < cmd[4] ? 36 : cmd[4];
		break;
	case NETCMD_STATS:
		// MAC address and three 32-bit counters
		memset(d, 0, 18);
		memcpy(d, sn->mac, 6);
		len = 18 < cmd[4] ? 18 : cmd[4];
		break;
	case NETCMD_READ:
		if (!net_read_size_ok(cmd)) {
			return net_illegal(s, sense_len, data_len, 0x24);
		}
		len = net_read(sn, cmd, d);
		break;
	case NETCMD_WRITE:
		// The 53C710 clears *data_len; derive the outgoing size from the CDB.
		net_write(sn, cmd, d, size);
		break;
	case NETCMD_MULTICAST:
		// The guest driver filters multicast groups itself
		break;
	case NETCMD_ENABLE:
		uae_sem_wait(&sn->sem);
		sn->enabled = false;
		sn->rx_read = sn->rx_write = 0;
		uae_sem_post(&sn->sem);
		if (cmd[5] & 0x80) {
			// PCAP and TAP defer delivery; discard packets queued while offline.
			if (sn->opened)
				ethernet_receive_poll(&sn->ndd, sn->sysdata);
			uae_sem_wait(&sn->sem);
			sn->enabled = true;
			uae_sem_post(&sn->sem);
		}
		break;
	case NETCMD_WIFI:
		switch (cmd[1])
		{
		case NETWIFI_SCAN:
		case NETWIFI_COMPLETE:
			d[0] = 1;
			len = 1;
			break;
		case NETWIFI_SCAN_RESULTS:
			d[0] = 0;
			d[1] = NET_WIFI_ENTRY_SIZE;
			len = 2 + net_wifi_entry(d + 2);
			break;
		case NETWIFI_INFO:
			d[0] = 0;
			d[1] = NET_WIFI_ENTRY_SIZE;
			len = 2 + net_wifi_entry(d + 2);
			break;
		case NETWIFI_JOIN:
			// Always connected
			break;
		case NETWIFI_ALTREAD:
			if (!net_read_size_ok(cmd)) {
				return net_illegal(s, sense_len, data_len, 0x24);
			}
			len = net_read(sn, cmd, d);
			break;
		case NETWIFI_GETMAC:
			memcpy(d, sn->mac, 6);
			len = 6;
			break;
		case NETWIFI_AMIGANET_INFO:
			d[0] = NET_MAX_TRANSFER >> 8;
			d[1] = NET_MAX_TRANSFER & 0xff;
			d[2] = (NET_QUEUE_SIZE - 4) >> 8;
			d[3] = (NET_QUEUE_SIZE - 4) & 0xff;
			d[4] = 0;
			d[5] = 0;
			memcpy(d + 6, sn->mac, 6);
			len = 12;
			break;
		default:
			return net_illegal(s, sense_len, data_len, 0x20);
		}
		break;
	default:
		return net_illegal(s, sense_len, data_len, 0x20);
	}
	*data_len = len;
	return 0;
}
