/*
 * UAE - A4092 Zorro III SCSI board and W25X40 SPI flash
 */

#include "sysconfig.h"
#include "sysdeps.h"

#ifdef NCR

#include "options.h"
#include "memory.h"
#include "rommgr.h"
#include "ncr_scsi.h"
#include "a4092.h"
#include "zfile.h"
#include "events.h"
#include "uae.h"
#include "osdep/host_fs.h"

#include <cerrno>

#define A4092_IO_OFFSET 0x00800000
#define A4092_IO_END    0x00880000
#define A4092_SID_OFFSET 0x008c0003
#define A4092_FLASH_SIZE (512 * 1024)
#define A4092_SPI_PORTS 0x7fffc0
#define A4092_VECTOR_OFFSET 0x00880003
#define A4092_VECTOR_DEFAULT 24

struct a4092_state {
	struct ncr_state *ncr;
	int unit;
	uae_u8 sid, vector;
	bool vector_assigned;
	uae_u8 rom[A4092_FLASH_SIZE];
	TCHAR path[MAX_DPATH];
	FILE *file;
	bool readonly, wel, asleep;
	uae_u8 status, command, status_write;
	unsigned int pos;
	uae_u32 address;
	uae_u8 page[256];
	evt_t ready;
};

// AutoConfig comes from the CPLD even when the SPI flash is blank.
// The serial field encodes the CPLD revision (1.4.21).
const uae_u8 a4092_autoconfig[16] = {
	0x90, 0x01, 0x30, 0x00, 0xc0, 0xde, 0x01, 0x04,
	0x00, 0x15, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00
};

// Keep the configured ROM as a seed. A writable sidecar contains the entire
// chip followed by its nonvolatile status register. Create it on first WREN.
static bool a4092_open_flash(struct a4092_state *f, const TCHAR *seed)
{
	TCHAR blank[MAX_DPATH];
	if (!seed[0] || seed[0] == ':') {
		get_nvram_path(blank, MAX_DPATH);
		if (_tcslen(blank) + 6 >= MAX_DPATH)
			return false;
		_tcscat(blank, _T("a4092"));
		seed = blank;
	}
	int len = _sntprintf(f->path, MAX_DPATH, _T("%s.%d.flash"), seed, f->unit);
	if (len < 0 || len >= MAX_DPATH) {
		f->path[0] = 0;
		return false;
	}
	f->file = uae_tfopen(f->path, _T("rb+"));
	if (!f->file) {
		if (errno == ENOENT)
			return true;
		f->file = uae_tfopen(f->path, _T("rb"));
		f->readonly = true;
	}
	if (!f->file || fread(f->rom, 1, A4092_FLASH_SIZE, f->file) != A4092_FLASH_SIZE)
		return false;
	int status = fgetc(f->file);
	// A raw chip dump may omit the trailing status byte.
	if ((status != EOF && fgetc(f->file) != EOF) || ferror(f->file))
		return false;
	f->status = status == EOF ? 0 : status & 0xbc;
	return true;
}

static bool a4092_write_enable(struct a4092_state *f)
{
	if (f->readonly)
		return false;
	if (f->file)
		return true;
	#ifdef LIBRETRO
	// The VFS API has no exclusive-create flag. Don't truncate a sidecar
	// that appeared since we loaded the seed image.
	STAT st;
	if (host_stat(f->path, &st) == 0) {
		f->readonly = true;
		return false;
	}
	f->file = uae_tfopen(f->path, _T("w+b"));
#else
	f->file = uae_tfopen(f->path, _T("w+bx"));
#endif
	if (f->file) {
		if (fwrite(f->rom, 1, A4092_FLASH_SIZE, f->file) == A4092_FLASH_SIZE &&
			fputc(f->status, f->file) != EOF && !fflush(f->file))
			return true;
		fclose(f->file);
		f->file = NULL;
		host_remove(f->path);
	}
	write_log(_T("A4092: cannot initialize writable flash '%s'\n"), f->path);
	f->readonly = true;
	return false;
}

static bool a4092_store(struct a4092_state *f, unsigned int offset, const uae_u8 *data, size_t len)
{
	if (fseek(f->file, offset, SEEK_SET) || fwrite(data, 1, len, f->file) != len || fflush(f->file)) {
		write_log(_T("A4092: writing flash '%s' failed at %08x\n"), f->path, offset);
		f->readonly = true;
		return false;
	}
	return true;
}

static bool a4092_protected(const struct a4092_state *f, unsigned int start, unsigned int len)
{
	unsigned int bp = (f->status >> 2) & 7;
	if (!bp)
		return false;
	unsigned int size = bp >= 4 ? A4092_FLASH_SIZE : (0x10000u << (bp - 1));
	return (f->status & 0x20) ? start < size : start + len > A4092_FLASH_SIZE - size;
}

// CS rising commits a complete instruction. The page latch wraps at 256
// bytes; only the last byte clocked into each latch location is programmed.
static void a4092_spi_end(struct a4092_state *f)
{
	unsigned int count = f->pos;
	f->pos = 0;
	if (!count || get_cycles() < f->ready)
		return;
	if (f->command == 0xab) {
		f->asleep = false;
		return;
	}
	if (f->asleep)
		return;
	switch (f->command) {
	case 0xb9:
		if (count == 1)
			f->asleep = true;
		return;
	case 0x06:
		if (count == 1)
			f->wel = a4092_write_enable(f);
		return;
	case 0x04:
		if (count == 1)
			f->wel = false;
		return;
	}
	if (!f->wel)
		return;

	unsigned int len, start;
	switch (f->command) {
	case 0x01:
		if (count != 2 && count != 3)
			return;
		f->status_write &= 0xbc;
		if (a4092_store(f, A4092_FLASH_SIZE, &f->status_write, 1))
			f->status = f->status_write;
		break;
	case 0x02:
		if (count <= 4)
			return;
		start = f->address & ~255u;
		if (a4092_protected(f, start, 256))
			return;
		for (int i = 0; i < 256; i++)
			f->page[i] &= f->rom[start + i];
		if (a4092_store(f, start, f->page, sizeof f->page))
			memcpy(f->rom + start, f->page, sizeof f->page);
		break;
	case 0x20:
	case 0x52:
	case 0xd8:
	case 0xc7:
	case 0x60: {
		if (f->command == 0xc7 || f->command == 0x60) {
			if (count != 1)
				return;
			len = A4092_FLASH_SIZE;
		} else {
			if (count != 4)
				return;
			len = f->command == 0x20 ? 4096 : f->command == 0x52 ? 32768 : 65536;
		}
		start = f->address & ~(len - 1);
		if (a4092_protected(f, start, len))
			return;
		uae_u8 erased[4096];
		memset(erased, 0xff, sizeof erased);
		for (unsigned int i = 0; i < len; i += sizeof erased) {
			if (!a4092_store(f, start + i, erased, sizeof erased))
				break;
			memcpy(f->rom + start + i, erased, sizeof erased);
		}
		break;
	}
	default:
		return;
	}
	f->wel = false;
	// Functional busy interval, in emulated cycles.
	f->ready = get_cycles() + 128 * CYCLE_UNIT;
}

static uae_u8 a4092_spi_byte(struct a4092_state *f, uae_u8 tx, bool end)
{
	static const uae_u8 jedec[] = { 0xef, 0x30, 0x13 };
	unsigned int pos = f->pos++;
	uae_u8 rx = 0xff;
	if (!pos) {
		f->command = (get_cycles() < f->ready && tx != 0x05) ? 0 : tx;
		f->address = 0;
		if (f->command == 0x02)
			memset(f->page, 0xff, sizeof f->page);
	} else if (!f->asleep || f->command == 0xab) {
		switch (f->command) {
		case 0x03: case 0x0b: case 0x02:
		case 0x20: case 0x52: case 0xd8: case 0x90:
			if (pos <= 3) {
				f->address = ((f->address << 8) | tx) & (A4092_FLASH_SIZE - 1);
			} else if (f->command == 0x02) {
				f->page[(f->address + pos - 4) & 255] = tx;
			} else if (f->command == 0x90) {
				rx = ((f->address + pos - 4) & 1) ? 0x12 : 0xef;
			} else if (f->command == 0x03 || (f->command == 0x0b && pos >= 5)) {
				rx = f->rom[f->address++ & (A4092_FLASH_SIZE - 1)];
			}
			break;
		case 0x9f:
			if (pos <= sizeof jedec)
				rx = jedec[pos - 1];
			break;
		case 0xab:
			if (pos >= 4)
				rx = 0x12;
			break;
		case 0x4b: // Deterministic emulated chip ID per board slot.
			if (pos >= 5 && pos < 13)
				rx = pos == 12 ? f->unit : jedec[(pos - 5) % 3];
			break;
		case 0x05:
			rx = f->status | (f->wel ? 2 : 0) | (get_cycles() < f->ready ? 1 : 0);
			break;
		case 0x01:
			if (pos == 1)
				f->status_write = tx;
			break;
		}
	}
	if (end)
		a4092_spi_end(f);
	return rx;
}

void a4092_free(struct a4092_state *f)
{
	if (f) {
		if (f->file)
			fclose(f->file);
		xfree(f);
	}
}

struct a4092_state *a4092_new(struct ncr_state *ncr, struct romconfig *rc)
{
	struct a4092_state *f = xcalloc(struct a4092_state, 1);
	f->ncr = ncr;
	f->unit = rc->back->device_num;
	memset(f->rom, 0xff, sizeof f->rom);

	struct zfile *z = read_device_from_romconfig(rc, ROMTYPE_A4092);
	if (z) {
		uae_s64 size = zfile_size(z);
		bool valid = size > 0 && size <= A4092_FLASH_SIZE &&
			zfile_fread(f->rom, 1, (size_t)size, z) == (size_t)size;
		zfile_fclose(z);
		if (!valid) {
			write_log(_T("A4092: invalid flash image '%s'\n"), rc->romfile);
			a4092_free(f);
			return NULL;
		}
	}
	if (!a4092_open_flash(f, rc->romfile)) {
		write_log(_T("A4092: invalid flash backing '%s'\n"), f->path);
		a4092_free(f);
		return NULL;
	}
	return f;
}

void a4092_reset(struct a4092_state *f)
{
	f->sid = 0xff;
	f->vector = A4092_VECTOR_DEFAULT;
	f->vector_assigned = false;
	a4092_spi_end(f); // IORST releases CS.
	f->ready = 0;
}

int a4092_assigned_vector(const struct a4092_state *f)
{
	return f->vector_assigned ? f->vector : -1;
}

static uae_u8 a4092_io_read(struct a4092_state *f, uaecptr addr)
{
	addr &= 0x8fffff;
	if ((addr & 0x8c0003) == A4092_VECTOR_OFFSET)
		return f->vector;
	if ((addr & 0x8c0003) == A4092_SID_OFFSET)
		return f->sid;
	if (addr >= A4092_IO_OFFSET && addr < A4092_IO_END)
		return ncr710_io_bget(f->ncr, addr);
	return 0;
}

static void a4092_io_write(struct a4092_state *f, uaecptr addr, uae_u8 value)
{
	addr &= 0x8fffff;
	if ((addr & 0x8c0003) == A4092_VECTOR_OFFSET) {
		f->vector = value;
		f->vector_assigned = !(addr & 0x20000);
	} else if ((addr & 0x8c0003) == A4092_SID_OFFSET) {
		f->sid = value;
	} else if (addr >= A4092_IO_OFFSET && addr < A4092_IO_END) {
		ncr710_io_bput(f->ncr, addr, value);
	}
}

// Parallel reads mirror the 512 KiB chip. Only the last 64 bytes of
// the entire 8 MiB window decode as raw SPI ports.
// Only the matching access direction clocks a byte. END releases CS.
static uae_u8 a4092_flash_cycle(struct a4092_state *f, uaecptr addr, bool write, uae_u32 bus)
{
	uae_u32 offset = addr & (A4092_IO_OFFSET - 1);
	if (offset < A4092_SPI_PORTS) {
		a4092_spi_end(f);
		return write || f->asleep || get_cycles() < f->ready ?
			0xff : f->rom[(offset >> 2) & (A4092_FLASH_SIZE - 1)];
	}
	int port = offset & 0x3c;
	if (write && (port == 0x00 || port == 0x10)) {
		uae_u8 tx = ((bus >> 24) & 0xf0) | ((bus >> 12) & 0x0f);
		return a4092_spi_byte(f, tx, port == 0x10);
	}
	if (!write && (port == 0x20 || port == 0x30))
		return a4092_spi_byte(f, 0, port == 0x30);
	a4092_spi_end(f);
	return 0xff;
}

uae_u32 a4092_access(struct a4092_state *f, uaecptr addr, int size, bool write, uae_u32 value)
{
	const uaecptr io = addr & 0x8fffff;
	if (write && size == 4 && io >= A4092_IO_OFFSET && io <= A4092_IO_END - 4) {
		// NCR starts SCRIPTS when the high byte of DSP is written.
		// Match ncr_lput(): put the other address bytes on the bus first.
		for (int byte = 3; byte >= 0; --byte)
			a4092_io_write(f, addr + byte, value >> ((3 - byte) * 8));
		return 0;
	}
	// A flash longword clocks only one SPI byte. Split unaligned accesses at
	// bus-word boundaries and preserve the lanes of partial transfers.
	uae_u32 result = 0;
	while (size) {
		if (addr & A4092_IO_OFFSET) {
			// NCR and CPLD registers are byte-wide.
			size--;
			if (write)
				a4092_io_write(f, addr, value >> (size * 8));
			else
				result |= (uae_u32)a4092_io_read(f, addr) << (size * 8);
			addr++;
			continue;
		}
		int lane = addr & 3;
		int bytes = size < 4 - lane ? size : 4 - lane;
		int shift = (4 - lane - bytes) * 8;
		uae_u32 mask = 0xffffffffu >> ((4 - bytes) * 8);
		size -= bytes;
		uae_u32 bus = (((value >> (size * 8)) & mask) << shift) | ~(mask << shift);
		uae_u8 rx = a4092_flash_cycle(f, addr, write, bus);
		bus = 0x0fff0fffu | ((uae_u32)(rx & 0xf0) << 24) | ((uae_u32)(rx & 0x0f) << 12);
		result |= ((bus >> shift) & mask) << (size * 8);
		addr += bytes;
	}
	return result;
}

#endif /* NCR */
