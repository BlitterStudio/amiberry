#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "filesys.h"
#include "zfile.h"
#include "uae.h"

#include <dirent.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <fcntl.h>
#include <errno.h>
#include <cstdio>
#include <vector>
#include <string>
#include <map>
#include <algorithm>
#include <cctype>

#include "android_shared_media.h"
#include "ios_external_hdf.h"
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
#include <SDL3/SDL_atomic.h>
#include "native_ui_host.h"
#endif

#ifdef AMIBERRY_MACOS
#include <sys/stat.h>
#include <sys/disk.h>
#include <sys/mount.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/storage/IOMedia.h>
#include "macos_authopen.h"

// kIOMainPortDefault arrived in the macOS 12 SDK; before that the same port is
// called kIOMasterPortDefault, and it is still what an older SDK declares - the
// libretro buildbot's Intel Mac builds against the 10.15 one. The deployment
// target matters as well as the SDK: kIOMainPortDefault is marked available
// from 12.0, so a newer SDK aimed at an older system would link it weakly.
#if !defined(MAC_OS_VERSION_12_0) || (MAC_OS_X_VERSION_MIN_REQUIRED < MAC_OS_VERSION_12_0)
#define kIOMainPortDefault kIOMasterPortDefault
#endif
#endif

struct hardfilehandle
{
	int zfile;
	struct zfile *zf;
	FILE *h;
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	void *ios_external;
	SDL_AtomicInt ios_external_failed;
#endif
};

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
static SDL_AtomicInt open_external_hardfiles{};

bool ios_external_hdf::has_open_handles()
{
	return SDL_GetAtomicInt(&open_external_hardfiles) != 0;
}
#endif

struct uae_driveinfo {
	TCHAR vendor_id[128];
	TCHAR product_id[128];
	TCHAR product_rev[128];
	TCHAR product_serial[128];
	TCHAR device_name[2048];
	TCHAR device_path[2048];
	uae_u64 size;
	uae_u64 offset;
	int bytespersector;
	int removablemedia;
	int nomedia;
	int dangerous;
	int readonly;
	int mounted;
	int access_denied;
};

#ifdef AMIBERRY_MACOS
#  define off64_t off_t
#  define fopen64 fopen
#  define fseeko64 fseeko
#  define ftello64 ftello
#endif

#define HDF_HANDLE_WIN32  1
#define HDF_HANDLE_ZFILE 2
#define HDF_HANDLE_LINUX 3
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
#define HDF_HANDLE_IOS_EXTERNAL 4
#endif
#undef INVALID_HANDLE_VALUE
#define INVALID_HANDLE_VALUE NULL

#define CACHE_SIZE 16384
#define CACHE_FLUSH_TIME 5

/* safety check: only accept drives that:
* - contain RDSK in block 0
* - block 0 is zeroed
*/

int harddrive_dangerous, do_rdbdump;
static struct uae_driveinfo uae_drives[MAX_FILESYSTEM_UNITS];
static int num_drives;

static void trim_spaces(char* s)
{
	if (!s)
		return;
	size_t len = strlen(s);
	while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\n' || s[len - 1] == '\r'))
		s[--len] = 0;
	size_t start = 0;
	while (s[start] == ' ' || s[start] == '\t')
		start++;
	if (start > 0)
		memmove(s, s + start, len - start + 1);
}

static uae_u64 read_uint64_file(const char* path)
{
	FILE* f = fopen(path, "r");
	if (!f)
		return 0;
	unsigned long long v = 0;
	if (fscanf(f, "%llu", &v) != 1)
		v = 0;
	fclose(f);
	return (uae_u64)v;
}

static int read_int_file(const char* path)
{
	FILE* f = fopen(path, "r");
	if (!f)
		return 0;
	int v = 0;
	if (fscanf(f, "%d", &v) != 1)
		v = 0;
	fclose(f);
	return v;
}

static bool read_string_file(const char* path, char* out, size_t outlen)
{
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	if (!fgets(out, (int)outlen, f)) {
		fclose(f);
		return false;
	}
	fclose(f);
	trim_spaces(out);
	return true;
}

static std::string format_size_bytes(uae_u64 bytes)
{
	char buf[64];
	if (bytes >= (1024ULL * 1024ULL * 1024ULL)) {
		snprintf(buf, sizeof(buf), "%.1fG", (double)bytes / (1024.0 * 1024.0 * 1024.0));
	} else if (bytes >= (1024ULL * 1024ULL)) {
		snprintf(buf, sizeof(buf), "%.1fM", (double)bytes / (1024.0 * 1024.0));
	} else {
		snprintf(buf, sizeof(buf), "%lluK", (unsigned long long)(bytes / 1024ULL));
	}
	return std::string(buf);
}

static bool is_skipped_sys_block(const char* name)
{
	if (!name || !name[0])
		return true;
	if (!strncmp(name, "loop", 4))
		return true;
	if (!strncmp(name, "ram", 3))
		return true;
	if (!strncmp(name, "zram", 4))
		return true;
	return false;
}

static bool is_partition_of(const char* disk, const char* part)
{
	if (!disk || !part)
		return false;
	const size_t disk_len = strlen(disk);
	if (strncmp(part, disk, disk_len) != 0)
		return false;
	const char* rest = part + disk_len;
	if (!*rest)
		return false;
	if (*rest == 'p')
		rest++;
	for (const char* p = rest; *p; ++p) {
		if (*p < '0' || *p > '9')
			return false;
	}
	return true;
}

static void add_drive_entry(const char* display, const char* path, uae_u64 size_bytes, int bytespersector,
	int readonly, int removable, int mounted, int access_denied = 0)
{
	if (num_drives >= MAX_FILESYSTEM_UNITS)
		return;
	struct uae_driveinfo* di = &uae_drives[num_drives++];
	memset(di, 0, sizeof(*di));
	if (display)
		_tcsncpy(di->device_name, display, sizeof(di->device_name) / sizeof(TCHAR) - 1);
	if (path)
		_tcsncpy(di->device_path, path, sizeof(di->device_path) / sizeof(TCHAR) - 1);
	di->size = size_bytes;
	di->bytespersector = bytespersector > 0 ? bytespersector : 512;
	di->readonly = readonly;
	di->removablemedia = removable;
	di->mounted = mounted;
	di->access_denied = access_denied;
}

#if !defined(_WIN32)
static void scan_harddrives_linux()
{
	DIR* d = opendir("/sys/block");
	if (!d)
		return;

	char vendor[128] = {};
	char model[128] = {};

	// Track mounted devices
	std::vector<std::string> mounted;
	FILE* mf = fopen("/proc/self/mounts", "r");
	if (!mf)
		mf = fopen("/proc/mounts", "r");
	if (mf) {
		char dev[256] = {};
		char mountpt[256] = {};
		char fstype[64] = {};
		while (fscanf(mf, "%255s %255s %63s %*s %*d %*d\n", dev, mountpt, fstype) == 3) {
			if (strncmp(dev, "/dev/", 5) == 0)
				mounted.emplace_back(dev);
		}
		fclose(mf);
	}

	std::map<std::string, bool> parent_mounted;

	struct dirent* ent;
	while ((ent = readdir(d)) != nullptr) {
		if (ent->d_name[0] == '.')
			continue;
		if (is_skipped_sys_block(ent->d_name))
			continue;

		const std::string disk(ent->d_name);
		const std::string disk_path = "/dev/" + disk;
		struct stat st{};
		if (stat(disk_path.c_str(), &st) != 0)
			continue;

		std::string sys_base = "/sys/block/" + disk;
		std::string size_path = sys_base + "/size";
		std::string ro_path = sys_base + "/ro";
		std::string rem_path = sys_base + "/removable";
		std::string hwsec_path = sys_base + "/queue/hw_sector_size";
		std::string logsec_path = sys_base + "/queue/logical_block_size";
		std::string vendor_path = sys_base + "/device/vendor";
		std::string model_path = sys_base + "/device/model";

		uae_u64 sectors = read_uint64_file(size_path.c_str());
		int readonly = read_int_file(ro_path.c_str());
		int removable = read_int_file(rem_path.c_str());
		int bytespersector = (int)read_uint64_file(hwsec_path.c_str());
		if (bytespersector <= 0)
			bytespersector = (int)read_uint64_file(logsec_path.c_str());
		if (bytespersector <= 0)
			bytespersector = 512;
		uae_u64 size_bytes = sectors * 512ULL;

		vendor[0] = model[0] = 0;
		read_string_file(vendor_path.c_str(), vendor, sizeof(vendor));
		read_string_file(model_path.c_str(), model, sizeof(model));

		std::string label;
		if (vendor[0] || model[0]) {
			label = std::string(vendor) + (vendor[0] && model[0] ? " " : "") + std::string(model);
		} else {
			label = disk;
		}

		bool mounted_self = std::find(mounted.begin(), mounted.end(), disk_path) != mounted.end();
		std::string display = label + " (" + format_size_bytes(size_bytes) + ") — " + disk_path;
		add_drive_entry(display.c_str(), disk_path.c_str(), size_bytes, bytespersector, readonly, removable, mounted_self);

		if (mounted_self)
			parent_mounted[disk] = true;

		// Partitions
		DIR* pd = opendir(sys_base.c_str());
		if (!pd)
			continue;
		struct dirent* pent;
		while ((pent = readdir(pd)) != nullptr) {
			if (pent->d_name[0] == '.')
				continue;
			if (!is_partition_of(disk.c_str(), pent->d_name))
				continue;

			const std::string part(pent->d_name);
			const std::string part_path = "/dev/" + part;
			struct stat pst{};
			if (stat(part_path.c_str(), &pst) != 0)
				continue;

			std::string p_sys = sys_base + "/" + part;
			uae_u64 p_sectors = read_uint64_file((p_sys + "/size").c_str());
			int p_readonly = read_int_file((p_sys + "/ro").c_str());
			uae_u64 p_size_bytes = p_sectors * 512ULL;
			bool p_mounted = std::find(mounted.begin(), mounted.end(), part_path) != mounted.end();
			if (p_mounted)
				parent_mounted[disk] = true;
			std::string p_display = part + " (" + format_size_bytes(p_size_bytes) + ") — " + part_path;
			add_drive_entry(p_display.c_str(), part_path.c_str(), p_size_bytes, bytespersector, p_readonly, removable, p_mounted);
		}
		closedir(pd);
	}
	closedir(d);

	// Update mounted flag for parent disks if any partition is mounted
	for (int i = 0; i < num_drives; ++i) {
		const char* path = ua(uae_drives[i].device_path);
		if (!path)
			continue;
		std::string spath(path);
		xfree((void*)path);
		if (spath.rfind("/dev/", 0) != 0)
			continue;
		std::string name = spath.substr(5);
		auto it = parent_mounted.find(name);
		if (it != parent_mounted.end() && it->second) {
			uae_drives[i].mounted = 1;
		}
	}
}
#endif /* !_WIN32 */

#ifdef AMIBERRY_MACOS
static bool macos_get_media_info(const std::string& bsd_name, uae_u64* out_size, int* out_blocksize)
{
	if (!out_size || !out_blocksize)
		return false;
	*out_size = 0;
	*out_blocksize = 0;

	CFMutableDictionaryRef match = IOBSDNameMatching(kIOMainPortDefault, 0, bsd_name.c_str());
	if (!match)
		return false;

	io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, match);
	if (service == MACH_PORT_NULL)
		return false;

	CFTypeRef size_cf = IORegistryEntryCreateCFProperty(service, CFSTR(kIOMediaSizeKey), kCFAllocatorDefault, 0);
	if (size_cf && CFGetTypeID(size_cf) == CFNumberGetTypeID()) {
		long long size_ll = 0;
		if (CFNumberGetValue((CFNumberRef)size_cf, kCFNumberLongLongType, &size_ll)) {
			if (size_ll > 0)
				*out_size = (uae_u64)size_ll;
		}
	}
	if (size_cf)
		CFRelease(size_cf);

	CFTypeRef block_cf = IORegistryEntryCreateCFProperty(service, CFSTR(kIOMediaPreferredBlockSizeKey), kCFAllocatorDefault, 0);
	if (block_cf && CFGetTypeID(block_cf) == CFNumberGetTypeID()) {
		int block_i = 0;
		if (CFNumberGetValue((CFNumberRef)block_cf, kCFNumberIntType, &block_i)) {
			if (block_i > 0)
				*out_blocksize = block_i;
		}
	}
	if (block_cf)
		CFRelease(block_cf);

	IOObjectRelease(service);
	return (*out_size > 0 || *out_blocksize > 0);
}

static bool is_disk_name(const char* name)
{
	if (!name)
		return false;
	if (strncmp(name, "disk", 4) != 0)
		return false;
	const char* p = name + 4;
	if (!isdigit((unsigned char)*p))
		return false;
	while (isdigit((unsigned char)*p))
		p++;
	if (*p == 0)
		return true;
	if (*p != 's')
		return false;
	p++;
	if (!isdigit((unsigned char)*p))
		return false;
	while (isdigit((unsigned char)*p))
		p++;
	return *p == 0;
}

static std::string disk_parent(const std::string& name)
{
	// name is "disk5" or "disk5s1" — find partition separator 's' after "disk<N>"
	size_t pos = 0;
	if (name.rfind("disk", 0) == 0)
		pos = 4;
	while (pos < name.size() && isdigit(static_cast<unsigned char>(name[pos])))
		pos++;
	if (pos < name.size() && name[pos] == 's')
		return name.substr(0, pos);
	return name;
}

static std::string canonical_disk_parent(const std::string& name)
{
	if (name.rfind("rdisk", 0) == 0)
		return disk_parent(name.substr(1));
	return disk_parent(name);
}

static void scan_harddrives_macos()
{
	DIR* d = opendir("/dev");
	if (!d)
		return;

	std::vector<std::string> mounted;
	struct statfs* mntbuf = nullptr;
	int mntcount = getmntinfo(&mntbuf, MNT_WAIT);
	for (int i = 0; i < mntcount; ++i) {
		if (mntbuf[i].f_mntfromname[0])
			mounted.emplace_back(mntbuf[i].f_mntfromname);
	}

	std::map<std::string, bool> parent_mounted;

	struct dirent* ent;
	while ((ent = readdir(d)) != nullptr) {
		if (!is_disk_name(ent->d_name))
			continue;
		std::string name(ent->d_name);
		std::string path = "/dev/" + name;
		std::string rpath = "/dev/r" + name;

		struct stat st{};
		if (stat(path.c_str(), &st) != 0)
			continue;
		bool has_rpath = (stat(rpath.c_str(), &st) == 0);
		const std::string& device_path = has_rpath ? rpath : path;

		int last_open_err = 0;
		int fd = open(rpath.c_str(), O_RDONLY);
		if (fd < 0)
			last_open_err = errno;
		if (fd < 0) {
			fd = open(path.c_str(), O_RDONLY);
			if (fd < 0)
				last_open_err = errno;
		}
		const int access_denied = fd < 0 && (last_open_err == EACCES || last_open_err == EPERM);

		uint32_t block_size = 0;
		uint64_t block_count = 0;
		uint64_t media_size = 0;
		if (fd >= 0) {
			if (ioctl(fd, DKIOCGETBLOCKSIZE, &block_size) != 0)
				block_size = 0;
#ifdef DKIOCGETMEDIASIZE
			if (ioctl(fd, DKIOCGETMEDIASIZE, &media_size) != 0)
				media_size = 0;
#endif
			if (media_size == 0 && ioctl(fd, DKIOCGETBLOCKCOUNT, &block_count) != 0)
				block_count = 0;
			close(fd);
		}

		uae_u64 size_bytes = media_size ? (uae_u64)media_size : (uae_u64)block_size * (uae_u64)block_count;
		if (size_bytes == 0 || block_size == 0) {
			uae_u64 iokit_size = 0;
			int iokit_block = 0;
			if (macos_get_media_info(name, &iokit_size, &iokit_block)) {
				if (size_bytes == 0)
					size_bytes = iokit_size;
				if (block_size == 0)
					block_size = (uint32_t)iokit_block;
			}
		}
		bool is_mounted = std::find(mounted.begin(), mounted.end(), path) != mounted.end();
		if (!is_mounted)
			is_mounted = std::find(mounted.begin(), mounted.end(), rpath) != mounted.end();
		if (is_mounted)
			parent_mounted[canonical_disk_parent(name)] = true;

		const std::string size_str = size_bytes ? format_size_bytes(size_bytes) : std::string("unknown");
		std::string display = name + " (" + size_str + ") — " + path;
		add_drive_entry(display.c_str(), device_path.c_str(), size_bytes, block_size > 0 ? (int)block_size : 512, 0, 0, is_mounted, access_denied);
	}
	closedir(d);

	for (int i = 0; i < num_drives; ++i) {
		const char* path = ua(uae_drives[i].device_path);
		if (!path)
			continue;
		std::string spath(path);
		xfree((void*)path);
		if (spath.rfind("/dev/", 0) != 0)
			continue;
		std::string name = spath.substr(5);
		auto it = parent_mounted.find(canonical_disk_parent(name));
		if (it != parent_mounted.end() && it->second) {
			uae_drives[i].mounted = 1;
		}
	}
}
#endif

#ifdef _WIN32
#include <winioctl.h>

static void scan_harddrives_windows()
{
	// Build a map of physical drive number -> list of mounted drive letters
	std::map<DWORD, std::string> drive_letter_map;
	DWORD logical_drives = GetLogicalDrives();
	for (char letter = 'A'; letter <= 'Z'; letter++, logical_drives >>= 1) {
		if (!(logical_drives & 1))
			continue;
		TCHAR vol_path[16];
		_sntprintf(vol_path, sizeof vol_path / sizeof(TCHAR), _T("\\\\.\\%c:"), letter);
		HANDLE hVol = CreateFile(vol_path, 0,
			FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (hVol == INVALID_HANDLE_VALUE)
			continue;
		STORAGE_DEVICE_NUMBER sdn{};
		DWORD bytes_returned = 0;
		if (DeviceIoControl(hVol, IOCTL_STORAGE_GET_DEVICE_NUMBER,
			nullptr, 0, &sdn, sizeof(sdn), &bytes_returned, nullptr)) {
			if (sdn.DeviceType == FILE_DEVICE_DISK) {
				if (drive_letter_map.find(sdn.DeviceNumber) == drive_letter_map.end()) {
					drive_letter_map[sdn.DeviceNumber] = std::string(1, letter) + ":";
				} else {
					drive_letter_map[sdn.DeviceNumber] += std::string(", ") + letter + ":";
				}
			}
		}
		CloseHandle(hVol);
	}

	for (int drv = 0; drv < 32; drv++) {
		TCHAR dev_path[64];
		_sntprintf(dev_path, sizeof dev_path / sizeof(TCHAR), _T("\\\\.\\PhysicalDrive%d"), drv);

		// Probe with zero access first (just check existence)
		HANDLE h = CreateFile(dev_path, 0,
			FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h == INVALID_HANDLE_VALUE)
			continue;

		// Get device properties (vendor, product, revision)
		char vendor[128] = {};
		char product[128] = {};
		char revision[128] = {};
		{
			BYTE buf[4096]{};
			STORAGE_PROPERTY_QUERY spq{};
			spq.PropertyId = StorageDeviceProperty;
			spq.QueryType = PropertyStandardQuery;
			DWORD bytes_returned = 0;
			if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY,
				&spq, sizeof(spq), buf, sizeof(buf), &bytes_returned, nullptr)) {
				auto* desc = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buf);
				if (desc->VendorIdOffset && desc->VendorIdOffset < bytes_returned) {
					strncpy(vendor, (char*)buf + desc->VendorIdOffset, sizeof(vendor) - 1);
					trim_spaces(vendor);
				}
				if (desc->ProductIdOffset && desc->ProductIdOffset < bytes_returned) {
					strncpy(product, (char*)buf + desc->ProductIdOffset, sizeof(product) - 1);
					trim_spaces(product);
				}
				if (desc->ProductRevisionOffset && desc->ProductRevisionOffset < bytes_returned) {
					strncpy(revision, (char*)buf + desc->ProductRevisionOffset, sizeof(revision) - 1);
					trim_spaces(revision);
				}
			}
		}

		// Get disk size
		uae_u64 size_bytes = 0;
		{
			GET_LENGTH_INFORMATION gli{};
			DWORD bytes_returned = 0;
			if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO,
				nullptr, 0, &gli, sizeof(gli), &bytes_returned, nullptr)) {
				size_bytes = gli.Length.QuadPart;
			}
		}

		// Get sector size
		int bytespersector = 512;
		{
			DISK_GEOMETRY dg{};
			DWORD bytes_returned = 0;
			if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY,
				nullptr, 0, &dg, sizeof(dg), &bytes_returned, nullptr)) {
				if (dg.BytesPerSector > 0)
					bytespersector = dg.BytesPerSector;
			}
		}

		// Check writable
		int readonly = 0;
		{
			DWORD bytes_returned = 0;
			if (!DeviceIoControl(h, IOCTL_DISK_IS_WRITABLE,
				nullptr, 0, nullptr, 0, &bytes_returned, nullptr)) {
				if (GetLastError() == ERROR_WRITE_PROTECT)
					readonly = 1;
			}
		}

		CloseHandle(h);

		// Check if any partitions on this drive are mounted
		int mounted = 0;
		std::string letters;
		auto it = drive_letter_map.find((DWORD)drv);
		if (it != drive_letter_map.end()) {
			mounted = 1;
			letters = it->second;
		}

		// Build display name
		std::string label;
		if (vendor[0] || product[0]) {
			label = std::string(vendor);
			if (vendor[0] && product[0])
				label += " ";
			label += product;
		} else {
			label = "Disk";
		}

		char display[2048];
		snprintf(display, sizeof(display), "%s (%s) \xe2\x80\x94 PhysicalDrive%d%s%s",
			label.c_str(), format_size_bytes(size_bytes).c_str(), drv,
			letters.empty() ? "" : " [",
			letters.empty() ? "" : (letters + "]").c_str());

		char path[256];
		snprintf(path, sizeof(path), "\\\\.\\PhysicalDrive%d", drv);

		add_drive_entry(display, path, size_bytes, bytespersector, readonly, 0, mounted);
		write_log(_T("HD: found %s\n"), display);
	}
}
#endif

static int scan_harddrives(bool force)
{
	static int done;
	if (done && !force)
		return num_drives;
	done = 1;
	num_drives = 0;
	memset(uae_drives, 0, sizeof(uae_drives));

#ifdef AMIBERRY_MACOS
	scan_harddrives_macos();
#elif defined(_WIN32)
	scan_harddrives_windows();
#else
	scan_harddrives_linux();
#endif

	return num_drives;
}

static void rdbdump(FILE* h, uae_u64 offset, uae_u8* buf, int blocksize)
{
	static int cnt = 1;
	char name[100];

	int blocks = (buf[132] << 24) | (buf[133] << 16) | (buf[134] << 8) | (buf[135] << 0);
	if (blocks < 0 || blocks > 100000)
		return;
	_sntprintf(name, sizeof name, "rdb_dump_%d.rdb", cnt);
	auto f = uae_tfopen(name, "wb");
	if (!f)
		return;
	for (int i = 0; i <= blocks; i++) {
		if (_fseeki64(h, offset, SEEK_SET) != 0)
			break;
		int outlen = fread(buf, 1, blocksize, h);
		if (outlen != blocksize) {
			write_log("rdbdump: warning: read %d bytes (not blocksize %d)\n",
				outlen, blocksize);
		}
		fwrite(buf, 1, blocksize, f);
		offset += blocksize;
	}
	fclose(f);
	cnt++;
}

static int ismounted(FILE* f) {
	//mounted = 1;
	int mounted = 0;
	return mounted;
}

#define CA "Commodore\0Amiga\0"
static int safetycheck(FILE* h, const char* name, uae_u64 offset, uae_u8* buf, int blocksize)
{
	int blocks = 63, empty = 1;

	for (int j = 0; j < blocks; j++) {
		if (_fseeki64(h, offset, SEEK_SET) != 0) {
			write_log("hd ignored, SetFilePointer failed, error %d\n", errno);
			return 1;
		}
		memset(buf, 0xaa, blocksize);
		auto outlen = fread(buf, 1, blocksize, h);
		if (outlen != blocksize) {
			write_log("hd ignored, read error %d!\n", errno);
			return 2;
		}
		if (j == 0 && offset > 0)
			return -5;
		if (j == 0 && buf[0] == 0x39 && buf[1] == 0x10 && buf[2] == 0xd3 && buf[3] == 0x12) {
			// ADIDE "CPRM" hidden block..
			if (do_rdbdump)
				rdbdump(h, offset, buf, blocksize);
			write_log("hd accepted (adide rdb detected at block %d)\n", j);
			return -3;
		}
		if (!memcmp(buf, "RDSK", 4) || !memcmp(buf, "DRKS", 4)) {
			if (do_rdbdump)
				rdbdump(h, offset, buf, blocksize);
			write_log("hd accepted (rdb detected at block %d)\n", j);
			return -1;
		}

		if (!memcmp(buf + 2, "CIS@", 4) && !memcmp(buf + 16, CA, strlen(CA))) {
			write_log("hd accepted (PCMCIA RAM)\n");
			return -2;
		}
		if (j == 0) {
			for (int i = 0; i < blocksize; i++) {
				if (buf[i])
					empty = 0;
			}
		}
		offset += blocksize;
	}
	if (!empty) {
		int mounted = ismounted(h);
		if (!mounted) {
			write_log("hd accepted, not empty and not mounted in Windows\n");
			return -8;
		}
		if (mounted < 0) {
			write_log("NTFS partitions\n");
			return 0;
		}
		if (harddrive_dangerous == 0x1234dead)
			return -6;
		write_log("hd ignored, not empty and no RDB detected or Windows mounted\n");
		return 0;
	}
	write_log("hd accepted (empty)\n");
	return -9;
}

static int isharddrive(const TCHAR* name)
{
	for (int i = 0; i < hdf_getnumharddrives(); i++) {
		if (!_tcscmp(uae_drives[i].device_name, name))
			return i;
	}
	return -1;
}

static const TCHAR *hdz[] = { _T("hdz"), _T("zip"), _T("7z"), nullptr };

#ifdef AMIBERRY_MACOS
// A hardfile path "/dev/fd/N" names a descriptor inherited from the program that started
// Amiberry, for example a raw disk a launcher opened through /usr/libexec/authopen.
// Opening that path again checks the device permissions (EACCES for a normal user), and
// where it succeeds it returns a dup() that shares one file offset with every other
// stream of the device, so hardfile I/O from different threads would land at each
// other's offsets. The stream below reads and writes the inherited descriptor with
// pread/pwrite at its own position, and leaves the descriptor open when it is closed,
// so every reset opens the hardfile again without a new authorization.
struct inherited_fd_stream {
	int fd;
	off_t pos;
};

static int inherited_fd_number(const char* name)
{
	if (strncmp(name, "/dev/fd/", 8) != 0 || !isdigit(static_cast<unsigned char>(name[8])))
		return -1;
	char* endp = nullptr;
	errno = 0;
	const long n = strtol(name + 8, &endp, 10);
	if (*endp != 0 || errno != 0 || n > INT_MAX)
		return -1;
	return static_cast<int>(n);
}

// Size without lseek(): the descriptor's offset is shared with the launcher.
static off_t inherited_fd_size(int fd)
{
	struct stat st{};
	if (fstat(fd, &st) != 0)
		return -1;
	if (S_ISBLK(st.st_mode) || S_ISCHR(st.st_mode)) {
		uint32_t block_size = 0;
		uint64_t block_count = 0;
		if (ioctl(fd, DKIOCGETBLOCKSIZE, &block_size) != 0 || ioctl(fd, DKIOCGETBLOCKCOUNT, &block_count) != 0)
			return -1;
		return static_cast<off_t>(block_size) * static_cast<off_t>(block_count);
	}
	return st.st_size;
}

static int inherited_fd_read(void* cookie, char* buf, int len)
{
	auto* s = static_cast<inherited_fd_stream*>(cookie);
	const ssize_t n = pread(s->fd, buf, len, s->pos);
	if (n > 0)
		s->pos += n;
	return static_cast<int>(n);
}

static int inherited_fd_write(void* cookie, const char* buf, int len)
{
	auto* s = static_cast<inherited_fd_stream*>(cookie);
	const ssize_t n = pwrite(s->fd, buf, len, s->pos);
	if (n > 0)
		s->pos += n;
	return static_cast<int>(n);
}

static fpos_t inherited_fd_seek(void* cookie, fpos_t offset, int whence)
{
	auto* s = static_cast<inherited_fd_stream*>(cookie);
	off_t base = 0;
	if (whence == SEEK_CUR) {
		base = s->pos;
	} else if (whence == SEEK_END) {
		base = inherited_fd_size(s->fd);
		if (base < 0)
			return -1;
	}
	if (base + offset < 0) {
		errno = EINVAL;
		return -1;
	}
	s->pos = base + offset;
	return s->pos;
}

static int inherited_fd_close(void* cookie)
{
	delete static_cast<inherited_fd_stream*>(cookie);
	return 0;
}

// Returns nullptr, with fd set to -1, when name is not "/dev/fd/N" for an open, readable
// descriptor. A descriptor without write access makes the hardfile read-only.
static FILE* open_inherited_fd(const char* name, bool& readonly, int& fd)
{
	fd = inherited_fd_number(name);
	if (fd < 0)
		return nullptr;
	const int flags = fcntl(fd, F_GETFL);
	if (flags < 0 || (flags & O_ACCMODE) == O_WRONLY) {
		fd = -1;
		return nullptr;
	}
	if ((flags & O_ACCMODE) != O_RDWR)
		readonly = true;
	auto* s = new inherited_fd_stream{ fd, 0 };
	FILE* f = funopen(s, inherited_fd_read, readonly ? nullptr : inherited_fd_write, inherited_fd_seek, inherited_fd_close);
	if (f == nullptr) {
		delete s;
		fd = -1;
		return nullptr;
	}
	// Unbuffered: reads and writes go to the device in the caller's whole blocks.
	setvbuf(f, nullptr, _IONBF, 0);
	return f;
}
#endif

int hdf_open_target(struct hardfiledata *hfd, const TCHAR *name)
{
	hfd->flags = 0;
	hdf_close(hfd);
	write_log(_T("hfd attempting to open: '%s'\n"), name);

	for (int i = _tcslen(name) - 1; i >= 0; i--) {
		if (i == 0 || name[i - 1] == '/' || name[i - 1] == '\\') {
			_tcsncpy(hfd->product_id, name + i, 15);
			hfd->product_id[15] = '\0';
			break;
		}
	}
	_tcscpy(hfd->vendor_id, _T("UAE"));
	_tcscpy(hfd->product_rev, _T("0.4"));

	if (ios_external_hdf::is_path(name)) {
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
		hfd->handle = xcalloc(struct hardfilehandle, 1);
		if (!hfd->handle)
			return 0;
		int64_t size = 0;
		hfd->handle->ios_external = amiberry_ios_hdf_open(name, !hfd->ci.readonly, &size);
		if (!hfd->handle->ios_external) {
			const int error = errno;
			write_log("HDF '%s' could not open the original hardfile (errno=%d)\n", name, error);
#ifdef AMIBERRY_NATIVE_HOST
			if (error == ENODATA) {
				native_host_message_deferred("The access record for the original hardfile is missing or unreadable. Remove this mount and attach the disk again.");
			} else if (error == ESTALE) {
				native_host_message_deferred("The original hardfile could not be verified. Check it in Files, then use Locate Original. If the provider cannot verify it, use Copy and Attach.");
			} else if (error == EBUSY) {
				native_host_message_deferred("This original hardfile is already mounted. Stop emulation before attaching it again.");
			} else {
				native_host_message_deferred("The original hardfile is unavailable in the requested access mode. Use Locate Original to grant access again, or use Copy and Attach.");
			}
#endif
			hdf_close_target(hfd);
			return 0;
		}
		SDL_AddAtomicInt(&open_external_hardfiles, 1);
		if (hfd->ci.blocksize <= 0 || size < hfd->ci.blocksize || size % hfd->ci.blocksize != 0) {
			write_log("HDF '%s' has an invalid size for the configured block size\n", name);
			hdf_close_target(hfd);
			return 0;
		}
		hfd->physsize = hfd->virtsize = static_cast<uae_u64>(size);
		hfd->handle_valid = HDF_HANDLE_IOS_EXTERNAL;
		return 1;
#else
		write_log("HDF '%s' requires the iOS external hardfile trial\n", name);
		return 0;
#endif
	}

	FILE *h = nullptr;
	int zmode = 0;
	int open_error = 0;
	int inherited_fd = -1;
	struct stat st{};
	hfd->cache = (uae_u8*)xmalloc(uae_u8, CACHE_SIZE);
	if (!hfd->cache)
	{
		write_log("VirtualAlloc(%d) failed in hdf_open_target, error %d\n", CACHE_SIZE, errno);
		goto end;
	}
	hfd->handle = xcalloc(struct hardfilehandle, 1);

	const TCHAR* ext;
	ext = _tcsrchr(name, '.');
	if (ext != nullptr) {
		ext++;
		for (int i = 0; hdz[i]; i++) {
			if (!_tcsicmp(ext, hdz[i]))
				zmode = 1;
		}
	}
#ifndef _WIN32
	if (!android_shared_media::is_path(name) && stat(name, &st) == 0) {
		if (S_ISBLK(st.st_mode) || S_ISCHR(st.st_mode))
			hfd->flags |= 1;
	}
#endif
#ifdef AMIBERRY_MACOS
	h = open_inherited_fd(name, hfd->ci.readonly, inherited_fd);
	if (h != nullptr)
		write_log("hfd: using inherited descriptor %d for '%s'%s\n", inherited_fd, name, hfd->ci.readonly ? " (read-only)" : "");
#endif
	if (h == nullptr) {
		h = uae_tfopen(name, hfd->ci.readonly ? "rb" : "r+b");
		if (h == nullptr && !hfd->ci.readonly) {
			h = uae_tfopen(name, "rb");
			if (h != nullptr)
				hfd->ci.readonly = true;
		}
	}
	open_error = errno;
#ifdef AMIBERRY_MACOS
	if (h == nullptr && !strncmp(name, "/dev/", 5) && (open_error == EACCES || open_error == EPERM)) {
		const int open_flags = hfd->ci.readonly ? O_RDONLY : O_RDWR;
		std::string authopen_error;
		const int auth_fd = macos_authopen_fd(name, open_flags, authopen_error);
		if (auth_fd >= 0) {
			h = fdopen(auth_fd, hfd->ci.readonly ? "rb" : "r+b");
        if (h != nullptr) {
            write_log("macOS authopen authorization of raw-disk path '%s' succeeded\n", name);
			} else {
				write_log("macOS authopen fdopen failed for '%s' (errno=%d)\n", name, errno);
				close(auth_fd);
			}
        } else {
            write_log("macOS authopen failed for '%s': %s\n", name, authopen_error.c_str());
            if (authopen_error.find("mounted") != std::string::npos) {
                write_log("authopen_result: mounted - disk must be unmounted before access.\n");
            } else if (authopen_error.find("not eligible") != std::string::npos) {
                write_log("authopen_result: not eligible for authopen; access denied.\n");
            } else {
                write_log("authopen_result: authopen failed (general) - please grant permission via GUI prompt.\n");
            }
        }
	}
#endif
	hfd->handle->h = h;
	if (h != nullptr) {
		uae_s64 size;
#ifdef AMIBERRY_MACOS
	// check type of file using fstat on the already-open descriptor
	// (more reliable than stat-by-path on network volumes like SMB/NFS);
	// an inherited-descriptor stream has no fileno() of its own
	const int fh = inherited_fd >= 0 ? inherited_fd : fileno(h);
	int ret = fstat(fh, &st);
	if(ret) {
		write_log("osx: fstat failed for '%s' (errno=%d), assuming regular file\n", name, errno);
	}
		// block devices need special handling on osx
		if(!ret && (S_ISBLK(st.st_mode) || S_ISCHR(st.st_mode))) {
			uint32_t block_size;
			uint64_t block_count;
			// get number of blocks
			ret = ioctl(fh, DKIOCGETBLOCKCOUNT, &block_count);
			if(ret) {
				write_log ("osx: can't get block count of '%s'(%d)\n", name, fh);
				goto end;
			}
			// get block size
			ret = ioctl(fh, DKIOCGETBLOCKSIZE, &block_size);
			if(ret) {
				write_log ("osx: can't get block size of '%s'(%d)\n", name, fh);
				goto end;
			}
			write_log("osx: found raw device: block_size=%u block_count=%lu\n",
					  block_size, block_count);
			size = block_size * block_count;
		} else {
#endif
			uae_s64 pos = _ftelli64(h);
			if (pos < 0) {
				write_log("HDF '%s' ftell failed (initial), error %d\n", name, errno);
				goto end;
			}
			if (_fseeki64(h, 0, SEEK_END) != 0) {
				write_log("HDF '%s' fseek(SEEK_END) failed, error %d\n", name, errno);
				goto end;
			}
			size = _ftelli64(h);
			if (size < 0) {
				write_log("HDF '%s' ftell failed (size), error %d\n", name, errno);
				goto end;
			}
			if (_fseeki64(h, pos, SEEK_SET) != 0) {
				write_log("HDF '%s' fseek(SEEK_SET) failed, error %d\n", name, errno);
				goto end;
			}
#ifdef AMIBERRY_MACOS
		}
#endif
		size &= ~(hfd->ci.blocksize - 1);
		hfd->physsize = hfd->virtsize = size;
		if (hfd->physsize < hfd->ci.blocksize || hfd->physsize == 0) {
			write_log(_T("HDF '%s' is too small\n"), name);
			goto end;
		}
		hfd->handle_valid = HDF_HANDLE_LINUX;
		if (hfd->physsize < 64 * 1024 * 1024 && zmode) {
			write_log("HDF '%s' re-opened in zfile-mode\n", name);
			fclose(h);
			hfd->handle->h = nullptr;
			hfd->handle->zf = zfile_fopen(name, _T("rb"), ZFD_NORMAL);
			hfd->handle->zfile = 1;
			if (!hfd->handle->zf)
				goto end;
			zfile_fseek(hfd->handle->zf, 0, SEEK_END);
			hfd->physsize = hfd->virtsize = zfile_ftell(hfd->handle->zf);
			zfile_fseek(hfd->handle->zf, 0, SEEK_SET);
			hfd->handle_valid = HDF_HANDLE_ZFILE;
		}
	}
	else {
		write_log("HDF '%s' failed to open. error = %d\n", name, errno);
#ifdef AMIBERRY_MACOS
        if (!strncmp(name, "/dev/", 5) && (errno == EACCES || errno == EPERM)) {
            write_log("macOS raw-disk access denied for '%s'.\n", name);
            write_log("Using macOS authopen fallback for raw-disk access. If the disk is mounted, unmount it first.\n");
        }
#endif
	}

	if (hfd->handle_valid || hfd->drive_empty) {
		write_log("HDF '%s' opened, size=%dK mode=%d empty=%d\n",
			name, static_cast<int>(hfd->physsize / 1024), hfd->handle_valid, hfd->drive_empty);
		return 1;
	}
end:
	hdf_close(hfd);
	return 0;
}

static void freehandle(struct hardfilehandle* h)
{
	if (!h)
		return;
	if (!h->zfile && h->h != nullptr)
		fclose(h->h);
	if (h->zfile && h->zf)
		zfile_fclose(h->zf);
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (h->ios_external) {
		amiberry_ios_hdf_close(h->ios_external);
		h->ios_external = nullptr;
		SDL_AddAtomicInt(&open_external_hardfiles, -1);
	}
#endif
	h->zf = nullptr;
	h->h = nullptr;
	h->zfile = 0;
}

void hdf_close_target(struct hardfiledata* hfd) {
	freehandle (hfd->handle);
	xfree(hfd->handle);
	xfree(hfd->emptyname);
	hfd->emptyname = nullptr;
	hfd->handle = nullptr;
	hfd->handle_valid = 0;
	if (hfd->cache)
		xfree(hfd->cache);
	xfree(hfd->virtual_rdb);
	hfd->virtual_rdb = nullptr;
	hfd->virtual_size = 0;
	hfd->cache = nullptr;
	hfd->cache_valid = 0;
	hfd->drive_empty = 0;
	hfd->dangerous = 0;
}

int hdf_dup_target(struct hardfiledata* dhfd, const struct hardfiledata* shfd)
{
	if (!shfd->handle_valid)
		return 0;

	return 0;
}

static int hdf_seek(const struct hardfiledata *hfd, uae_u64 offset)
{
	if (hfd->handle_valid == 0)
	{
		write_log(_T("hd: hdf handle is not valid.\n"));
		return -1;
	}
	if (hfd->physsize) {
		if (offset >= hfd->physsize) {
			write_log(_T("hd: tried to seek out of bounds! (%I64X >= %I64X - %I64X)\n"), offset, hfd->physsize, hfd->virtual_size);
			return -1;
		}
		offset += hfd->offset;
		if (offset & (hfd->ci.blocksize - 1))
		{
			write_log(_T("hd: poscheck failed, offset=%I64X not aligned to blocksize=%d! (%I64X & %04X = %04X)\n"),
				offset, hfd->ci.blocksize, offset, hfd->ci.blocksize, offset & (hfd->ci.blocksize - 1));
			return -1;
		}
	}
	
	if (hfd->handle_valid == HDF_HANDLE_LINUX)
	{
		const auto ret = _fseeki64(hfd->handle->h, offset, SEEK_SET);
		if (ret != 0)
		{
			write_log("hdf_seek failed\n");
			return -1;
		}
	}
	else if (hfd->handle_valid == HDF_HANDLE_ZFILE)
	{
		zfile_fseek(hfd->handle->zf, offset, SEEK_SET);
	}
	return 0;
}

static int poscheck(const struct hardfiledata *hfd, int len)
{
	uae_u64 pos = -1;

	if (hfd->handle_valid == HDF_HANDLE_LINUX)
	{
		const int ret = _fseeki64(hfd->handle->h, 0, SEEK_CUR);
		if (ret)
		{
			write_log(_T("hd: poscheck failed. seek failure\n"));
			return -1;
		}
		pos = _ftelli64(hfd->handle->h);
	}
	else if (hfd->handle_valid == HDF_HANDLE_ZFILE)
	{
		pos = zfile_ftell(hfd->handle->zf);
	}
	if (len < 0)
	{
		write_log(_T("hd: poscheck failed, negative length! (%d)\n"), len);
		return -1;
	}
	if (pos < hfd->offset)
	{
		write_log(_T("hd: poscheck failed, offset out of bounds! (%I64d < %I64d)\n"), pos, hfd->offset);
		return -1;
	}
	if (pos >= hfd->offset + hfd->physsize - hfd->virtual_size || pos >= hfd->offset + hfd->physsize + len - hfd->virtual_size)
	{
		write_log(_T("hd: poscheck failed, offset out of bounds! (%I64d >= %I64d, LEN=%d)\n"), pos, hfd->offset + hfd->physsize, len);
		return -1;
	}
	if (pos & (hfd->ci.blocksize - 1))
	{
		write_log(_T("hd: poscheck failed, offset not aligned to blocksize! (%I64X & %04X = %04X)\n"), pos, hfd->ci.blocksize, pos & hfd->ci.blocksize);
		return -1;
	}
	return 0;
}

static int isincache(const struct hardfiledata *hfd, uae_u64 offset, int len)
{
	if (!hfd->cache_valid)
		return -1;
	if (offset >= hfd->cache_offset && offset + len <= hfd->cache_offset + CACHE_SIZE)
		return static_cast<int>(offset - hfd->cache_offset);
	return -1;
}

static int hdf_read_2(struct hardfiledata *hfd, void *buffer, uae_u64 offset, int len)
{
	size_t outlen = 0;

	if (offset == 0)
		hfd->cache_valid = 0;
	auto coffset = isincache(hfd, offset, len);
	if (coffset >= 0)
	{
		memcpy(buffer, hfd->cache + coffset, len);
		return len;
	}
	hfd->cache_offset = offset;
	if (offset + CACHE_SIZE > hfd->offset + hfd->physsize) {
		hfd->cache_offset = hfd->offset + hfd->physsize - CACHE_SIZE;
	}
	if (hdf_seek(hfd, hfd->cache_offset))
		return 0;
	if (poscheck(hfd, CACHE_SIZE))
		return 0;
	if (hfd->handle_valid == HDF_HANDLE_LINUX)
		outlen = fread(hfd->cache, 1, CACHE_SIZE, hfd->handle->h);
	else if (hfd->handle_valid == HDF_HANDLE_ZFILE)
		outlen = zfile_fread(hfd->cache, 1, CACHE_SIZE, hfd->handle->zf);
	hfd->cache_valid = 0;
	if (outlen != CACHE_SIZE)
		return 0;
	hfd->cache_valid = 1;
	coffset = isincache(hfd, offset, len);
	if (coffset >= 0)
	{
		memcpy(buffer, hfd->cache + coffset, len);
		return len;
	}
	write_log(_T("hdf_read: cache bug! offset=%I64d len=%d\n"), offset, len);
	hfd->cache_valid = 0;
	return 0;
}

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
static int ios_external_hdf_transfer_result(hardfiledata *hfd, int result)
{
	if (result >= 0)
		return result;
	const int error = errno;
	if (error != ECANCELED && SDL_CompareAndSwapAtomicInt(&hfd->handle->ios_external_failed, 0, 1)) {
		write_log("HDF '%s' external I/O failed (errno=%d)\n", hfd->ci.rootdir, error);
#ifdef AMIBERRY_NATIVE_HOST
		native_host_message_deferred("I/O to the original hardfile failed. Stop emulation and check the disk in Files before restarting.");
#endif
	}
	return 0;
}

static bool ios_external_hdf_position(const hardfiledata *hfd, uae_u64& offset, int len)
{
	// The core already removed any synthesized RDB from offset. Limit the
	// transfer to the signed-size backing file before adding the base offset.
	if (len <= 0 || hfd->offset > hfd->physsize)
		return false;
	const auto size = hfd->physsize - hfd->offset;
	if (offset > size || static_cast<uae_u64>(len) > size - offset)
		return false;
	offset += hfd->offset;
	return hfd->ci.blocksize > 0 && offset % hfd->ci.blocksize == 0;
}
#endif

int hdf_read_target(struct hardfiledata *hfd, void *buffer, uae_u64 offset, int len)
{
	int got = 0;
	auto p = static_cast<uae_u8*>(buffer);

	if (hfd->drive_empty)
		return 0;

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (hfd->handle_valid == HDF_HANDLE_IOS_EXTERNAL) {
		if (!ios_external_hdf_position(hfd, offset, len))
			return 0;
		return ios_external_hdf_transfer_result(hfd,
			amiberry_ios_hdf_read(hfd->handle->ios_external, buffer, static_cast<int64_t>(offset), len));
	}
#endif

	while (len > 0)
	{
		int maxlen;
		size_t ret = 0;
		if (hfd->physsize < CACHE_SIZE)
		{
			hfd->cache_valid = 0;
			if (hdf_seek(hfd, offset))
				return got;
			if (hfd->physsize) {
				if (poscheck(hfd, len))
					return got;
			}
			if (hfd->handle_valid == HDF_HANDLE_LINUX)
			{
				ret = fread(hfd->cache, 1, len, hfd->handle->h);
				memcpy(buffer, hfd->cache, ret);
			}
			else if (hfd->handle_valid == HDF_HANDLE_ZFILE)
			{
				ret = zfile_fread(buffer, 1, len, hfd->handle->zf);
			}
			maxlen = len;
		}
		else
		{
			maxlen = len > CACHE_SIZE ? CACHE_SIZE : len;
			ret = hdf_read_2(hfd, p, offset, maxlen);
		}
		got += ret;
		if (ret != maxlen)
			return got;
		offset += maxlen;
		p += maxlen;
		len -= maxlen;
	}
	return got;
}

static int hdf_write_2(struct hardfiledata *hfd, const void *buffer, uae_u64 offset, int len)
{
	size_t outlen = 0;

	if (hfd->ci.readonly)
		return 0;
	if (hfd->dangerous)
		return 0;
	if (len == 0)
		return 0;

	hfd->cache_valid = 0;
	if (hdf_seek(hfd, offset))
		return 0;
	if (poscheck(hfd, len))
		return 0;
	memcpy(hfd->cache, buffer, len);
	if (hfd->handle_valid == HDF_HANDLE_LINUX)
	{
		outlen = fwrite(hfd->cache, 1, len, hfd->handle->h);
		const auto* const name = hfd->emptyname == nullptr ? _T("<unknown>") : hfd->emptyname;
		if (offset == 0)
		{
			constexpr auto tmplen = 512;
			auto* const tmp = (uae_u8*)xmalloc(uae_u8, tmplen);
			if (tmp)
			{
				int cmplen = tmplen > len ? len : tmplen;
				memset(tmp, 0xa1, tmplen);
				if (hdf_seek(hfd, offset)) {
					xfree(tmp);
					return static_cast<int>(outlen);
				}
				auto outlen2 = fread(tmp, 1, tmplen, hfd->handle->h);
				if (memcmp(hfd->cache, tmp, cmplen) != 0 || outlen != len)
					gui_message(_T("\"%s\"\n\nblock zero write failed!"), name);
				xfree(tmp);
			}
		}
	}
	else if (hfd->handle_valid == HDF_HANDLE_ZFILE)
		outlen = zfile_fwrite(hfd->cache, 1, len, hfd->handle->zf);
	return static_cast<int>(outlen);
}

int hdf_write_target(struct hardfiledata *hfd, void *buffer, uae_u64 offset, int len)
{
	auto got = 0;
	auto* p = static_cast<uae_u8*>(buffer);

	if (hfd->drive_empty || hfd->physsize == 0)
		return 0;

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (hfd->handle_valid == HDF_HANDLE_IOS_EXTERNAL) {
		if (hfd->ci.readonly || hfd->dangerous || !ios_external_hdf_position(hfd, offset, len))
			return 0;
		return ios_external_hdf_transfer_result(hfd,
			amiberry_ios_hdf_write(hfd->handle->ios_external, buffer, static_cast<int64_t>(offset), len));
	}
#endif

	while (len > 0)
	{
		const auto maxlen = len > CACHE_SIZE ? CACHE_SIZE : len;
		const auto ret = hdf_write_2(hfd, p, offset, maxlen);
		if (ret < 0)
			return ret;
		got += ret;
		if (ret != maxlen)
			return got;
		offset += maxlen;
		p += maxlen;
		len -= maxlen;
	}
	return got;
}

int hdf_resize_target(struct hardfiledata* hfd, uae_u64 newsize)
{
#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
	if (hfd->handle_valid == HDF_HANDLE_IOS_EXTERNAL)
		return newsize == hfd->physsize;
#endif
	if (newsize < hfd->physsize) {
		write_log("hdf_resize_target: truncation not implemented\n");
		return 0;
	}
	if (newsize == hfd->physsize) {
		return 1;
	}
	/* Now, newsize must be larger than hfd->physsize, we seek to newsize - 1
	 * and write a single 0 byte to make the file exactly newsize bytes big. */
	if (_fseeki64(hfd->handle->h, newsize - 1, SEEK_SET) != 0) {
		write_log("hdf_resize_target: fseek failed errno %d\n", errno);
		return 0;
	}
	if (fwrite("", 1, 1, hfd->handle->h) != 1) {
		write_log("hdf_resize_target: failed to write byte at position "
			"%lld errno %d\n", newsize - 1, errno);
		return 0;
	}
	write_log("hdf_resize_target: %lld -> %lld\n", hfd->physsize, newsize);
	hfd->physsize = newsize;
	return 1;
}

int get_guid_target(uae_u8* out)
{
	return 0;
}

static int hdf_init2(int force)
{
	return scan_harddrives(force != 0);
}

int hdf_init_target()
{
	return hdf_init2(1);
}

int hdf_getnumharddrives()
{
	return num_drives;
}

TCHAR *hdf_getnameharddrive (int index, int flags, int *sectorsize, int *dangerousdrive, uae_u32 *outflags)
{
	if (index >= num_drives || index < 0)
		return NULL;
	if (dangerousdrive)
		*dangerousdrive = uae_drives[index].dangerous;
	if (sectorsize)
		*sectorsize = uae_drives[index].bytespersector ? uae_drives[index].bytespersector : 512;
	if (outflags)
		*outflags = (uae_drives[index].mounted ? HDF_DRIVEFLAG_MOUNTED : 0) |
			(uae_drives[index].readonly ? HDF_DRIVEFLAG_READONLY : 0) |
			(uae_drives[index].removablemedia ? HDF_DRIVEFLAG_REMOVABLE : 0) |
			(uae_drives[index].access_denied ? HDF_DRIVEFLAG_ACCESS_DENIED : 0);
	return my_strdup(uae_drives[index].device_name);
}

TCHAR *hdf_getpathharddrive(int index)
{
	if (index >= num_drives || index < 0)
		return NULL;
	return my_strdup(uae_drives[index].device_path);
}
