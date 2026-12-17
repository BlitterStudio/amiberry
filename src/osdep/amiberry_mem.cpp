#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "sysconfig.h"
#include "sysdeps.h"
#include "options.h"
#include "memory.h"
#include "uae/mman.h"
#include "uae/vm.h"
#include "autoconf.h"
#include "gfxboard.h"
#include "cpuboard.h"
#include "newcpu.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "gui.h"
#if defined(__linux__) && !defined(__ANDROID__)
#include "sys/sysinfo.h"
#endif

#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#if defined(__x86_64__) || defined(CPU_AARCH64) || defined(__MACH__) || defined(_WIN64)
static int os_64bit = 1;
#else
static int os_64bit = 0;
#endif

#ifndef _WIN32
/* POSIX wrappers that emulate VirtualAlloc/VirtualProtect/VirtualFree
 * using mmap. On Windows, we use the real Win32 APIs directly. */
#define MEM_COMMIT       0x00001000
#define MEM_RESERVE      0x00002000
#define MEM_DECOMMIT         0x4000
#define MEM_RELEASE          0x8000
#define MEM_WRITE_WATCH  0x00200000
#define MEM_TOP_DOWN     0x00100000

#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_NOACCESS          0x01
#define PAGE_READONLY          0x02
#define PAGE_READWRITE         0x04

typedef void* LPVOID;
typedef size_t SIZE_T;
typedef unsigned long DWORD;

typedef struct {
	int dwPageSize;
} SYSTEM_INFO;

static void GetSystemInfo(SYSTEM_INFO* si)
{
	si->dwPageSize = sysconf(_SC_PAGESIZE);
}

static void* VirtualAlloc(void* lpAddress, size_t dwSize, int flAllocationType,
	int flProtect)
{
	write_log("- VirtualAlloc addr=%p size=%zu type=%d prot=%d\n",
		lpAddress, dwSize, flAllocationType, flProtect);
	if (flAllocationType & MEM_RESERVE) {
		write_log("  MEM_RESERVE\n");
	}
	if (flAllocationType & MEM_COMMIT) {
		write_log("  MEM_COMMIT\n");
	}

	int prot = 0;
	if (flProtect == PAGE_READWRITE) {
		write_log("  PAGE_READWRITE\n");
		prot = UAE_VM_READ_WRITE;
	}
	else if (flProtect == PAGE_READONLY) {
		write_log("  PAGE_READONLY\n");
		prot = UAE_VM_READ;
	}
	else if (flProtect == PAGE_EXECUTE_READWRITE) {
		write_log("  PAGE_EXECUTE_READWRITE\n");
		prot = UAE_VM_READ_WRITE_EXECUTE;
	}
	else {
		write_log("  WARNING: unknown protection\n");
	}

	void* address = nullptr;

	if (flAllocationType == MEM_COMMIT && lpAddress == nullptr) {
		write_log("NATMEM: Allocated non-reserved memory size %zu\n", dwSize);
		void* memory = uae_vm_alloc(dwSize, 0, UAE_VM_READ_WRITE);
		if (memory == nullptr) {
			write_log("memory allocated failed errno %d\n", errno);
		}
		return memory;
	}

	if (flAllocationType & MEM_RESERVE) {
		int flags = 0;
		if (flAllocationType & MEM_WRITE_WATCH) {
			flags |= UAE_VM_WRITE_WATCH;
		}
		address = lpAddress
			? uae_vm_reserve_fixed(lpAddress, dwSize, flags)
			: uae_vm_reserve(dwSize, flags);
	}
	else {
		address = lpAddress;
	}

	if (flAllocationType & MEM_COMMIT) {
		write_log("commit prot=%d\n", prot);
		uae_vm_commit(address, dwSize, prot);
	}

	return address;
}

static int VirtualProtect(void* lpAddress, size_t dwSize, int flNewProtect,
	DWORD* lpflOldProtect)
{
	write_log("- VirtualProtect addr=%p size=%zu prot=%d\n",
		lpAddress, dwSize, flNewProtect);
	int prot = 0;
	if (flNewProtect == PAGE_READWRITE) {
		write_log("  PAGE_READWRITE\n");
		prot = UAE_VM_READ_WRITE;
	}
	else if (flNewProtect == PAGE_READONLY) {
		write_log("  PAGE_READONLY\n");
		prot = UAE_VM_READ;
	}
	else {
		write_log("  -- unknown protection --\n");
	}
	if (uae_vm_protect(lpAddress, dwSize, prot) == 0) {
		write_log("mprotect failed errno %d\n", errno);
		return 0;
	}
	return 1;
}

static bool VirtualFree(void* lpAddress, size_t dwSize, int dwFreeType)
{
	if (dwFreeType == MEM_DECOMMIT) {
		return uae_vm_decommit(lpAddress, dwSize);
	}
	if (dwFreeType == MEM_RELEASE) {
		return uae_vm_free(lpAddress, dwSize);
	}
	return false;
}

static int GetLastError()
{
	return errno;
}

static int my_getpagesize()
{
	return uae_vm_page_size();
}

#define getpagesize my_getpagesize
#endif /* !_WIN32 */

size_t max_z3fastmem;
size_t max_physmem;

/* BARRIER is used in case Amiga memory is access across memory banks,
 * for example move.l $1fffffff,d0 when $10000000-$1fffffff is mapped and
 * $20000000+ is not mapped.
 * Note: BARRIER will probably effectively be rounded up the host memory
 * page size.
 */
#define BARRIER 32

#define MAXZ3MEM32 0x7F000000
#define MAXZ3MEM64 0xF0000000

static struct uae_shmid_ds shmids[MAX_SHMID];
// natmem windows made inaccessible by natmem_guard_banks(), one per 64 KB bank
static bool natmem_guarded[MEMORY_BANKS];
static size_t shm_allocsizes[MAX_SHMID];
static void* shm_heapallocs[MAX_SHMID];
static addrbank* shm_heapowners[MAX_SHMID];
uae_u8 *natmem_reserved, *natmem_offset;
size_t natmem_reserved_size;
static uae_u8 *p96mem_offset;
static int p96mem_size;
static uae_u32 p96base_offset;
static SYSTEM_INFO si;
static uaecptr start_rtg = 0;
static uaecptr end_rtg = 0;
int maxmem;
bool jit_direct_compatible_memory;
// doinit_shm() has laid memory out, and whether it was asked for JIT direct
static bool shm_laid_out;
static bool shm_laid_out_direct;

bool jit_direct_wanted(const struct uae_prefs *p)
{
	return p->cachesize && (!p->comptrustbyte || !p->comptrustword || !p->comptrustlong);
}

bool jit_direct_pending(const struct uae_prefs *p)
{
	return jit_direct_wanted(p) && !canbang && shm_laid_out && !shm_laid_out_direct;
}

bool can_have_1gb()
{
#if defined(_WIN32)
	MEMORYSTATUSEX memstatsex;
	memstatsex.dwLength = sizeof(MEMORYSTATUSEX);
	if (GlobalMemoryStatusEx(&memstatsex)) {
		if (memstatsex.ullTotalPhys > 2147483648ULL)
			return true;
	}
	return false;
#elif defined(__linux__) && !defined(__ANDROID__)
	struct sysinfo mem_info{};
	sysinfo(&mem_info);
	long long total_phys_mem = mem_info.totalram;
	total_phys_mem *= mem_info.mem_unit;
	// Do we have more than 2GB in the system?
	if (total_phys_mem > 2147483648LL)
		return true;
	return false;
#else
	// On OSX just return true, there's no M1 mac with less than 8G of RAM
	return true;
#endif
}

static uae_u8 *virtualallocwithlock (LPVOID addr, SIZE_T size, unsigned int allocationtype, unsigned int protect)
{
	auto p = static_cast<uae_u8*>(VirtualAlloc(addr, size, allocationtype, protect));
	return p;
}
static void virtualfreewithlock (LPVOID addr, SIZE_T size, unsigned int freetype)
{
	VirtualFree(addr, size, freetype);
}

static uae_u32 lowmem ()
{
	uae_u32 change = 0;
	return change;
}

static uae_u64 size64;

static size_t page_round(size_t size)
{
	const size_t page_size = uae_vm_page_size();
	return (size + page_size - 1) & ~(page_size - 1);
}

static size_t shmid_protect_size(int shmid)
{
	if (!shm_heapallocs[shmid])
		return shmids[shmid].rosize;

	const size_t protectsize = page_round(shmids[shmid].rosize);
	return std::min(protectsize, shm_allocsizes[shmid]);
}

static void clear_shmid(int shmid)
{
	memset(&shmids[shmid], 0, sizeof shmids[shmid]);
	shmids[shmid].key = -1;
	shm_allocsizes[shmid] = 0;
	shm_heapallocs[shmid] = nullptr;
	shm_heapowners[shmid] = nullptr;
}

static void unprotect_nondirect_shmid(int shmid)
{
	if (shmid < 0 || shmid >= MAX_SHMID || !shm_heapallocs[shmid])
		return;

	if (shmids[shmid].mode == PAGE_READONLY && shmids[shmid].attached && shmids[shmid].rosize) {
		DWORD old;
		VirtualProtect(shmids[shmid].attached, shmid_protect_size(shmid), PAGE_READWRITE, &old);
	}
}

static bool release_nondirect_shmid(int shmid)
{
	if (shmid < 0 || shmid >= MAX_SHMID || !shm_heapallocs[shmid])
		return false;

	unprotect_nondirect_shmid(shmid);
	addrbank* owner = shm_heapowners[shmid];
	if (owner && owner->baseaddr == shmids[shmid].attached) {
		owner->baseaddr = nullptr;
		owner->flags &= ~(ABFLAG_DIRECTMAP | ABFLAG_MAPPED);
		owner->allocated_size = 0;
	}
	xfree(shm_heapallocs[shmid]);
	clear_shmid(shmid);
	return true;
}

static int find_shmid_by_address(const void* address)
{
	for (int i = 0; i < MAX_SHMID; i++) {
		if (shmids[i].key != -1 && shmids[i].attached == address)
			return i;
	}
	return -1;
}

#ifndef _WIN32
static void* alloc_page_aligned(size_t size, void** rawmem)
{
	const size_t page_size = uae_vm_page_size();
	void* raw = nullptr;

	if (posix_memalign(&raw, page_size, size) != 0)
		return nullptr;
	memset(raw, 0, size);

	*rawmem = raw;
	return raw;
}
#endif

static void clear_shm(const addrbank* keep)
{
	shm_start = nullptr;
	for (int i = 0; i < MAX_SHMID; i++) {
		if (keep && shm_heapowners[i] == keep && shmids[i].attached)
			continue;
		if (!release_nondirect_shmid(i))
			clear_shmid(i);
	}
}

bool preinit_shm ()
{
	uae_u64 total64;
	uae_u64 totalphys64;
#if defined(_WIN32) && !defined(AMIBERRY)
	MEMORYSTATUS memstats;
	GLOBALMEMORYSTATUSEX pGlobalMemoryStatusEx;
	MEMORYSTATUSEX memstatsex;
#elif defined(_WIN32) && defined(AMIBERRY)
	MEMORYSTATUSEX memstatsex;
#endif

	if (natmem_reserved)
		VirtualFree (natmem_reserved, 0, MEM_RELEASE);

	natmem_reserved = nullptr;
	natmem_offset = nullptr;

	GetSystemInfo (&si);
	size_t max_allowed_mman = 512 + 256;
	if (os_64bit) {
		// 64-bit JITs are pointer-clean via a dedicated natmem base register.
		// Reserve 4GB to cover the full 68040 32-bit address space,
		// preventing SIGSEGV from JIT direct access to high M68K addresses.
		max_allowed_mman = 4096 - 1;
	}
	if (maxmem > 0)
		max_allowed_mman = std::max<size_t>(static_cast<size_t>(maxmem), max_allowed_mman);

#if defined(_WIN32) && defined(AMIBERRY)
	memstatsex.dwLength = sizeof (MEMORYSTATUSEX);
	if (GlobalMemoryStatusEx(&memstatsex)) {
		totalphys64 = memstatsex.ullTotalPhys;
		total64 = memstatsex.ullAvailPageFile + memstatsex.ullTotalPhys;
	} else {
		totalphys64 = 0;
		total64 = 0;
	}
#elif defined(_WIN32)
	memstats.dwLength = sizeof(memstats);
	GlobalMemoryStatus(&memstats);
	totalphys64 = memstats.dwTotalPhys;
	total64 = (uae_u64)memstats.dwAvailPageFile + (uae_u64)memstats.dwTotalPhys;
	pGlobalMemoryStatusEx = (GLOBALMEMORYSTATUSEX)GetProcAddress (GetModuleHandle (_T("kernel32.dll")), "GlobalMemoryStatusEx");
	if (pGlobalMemoryStatusEx) {
		memstatsex.dwLength = sizeof (MEMORYSTATUSEX);
		if (pGlobalMemoryStatusEx(&memstatsex)) {
			totalphys64 = memstatsex.ullTotalPhys;
			total64 = memstatsex.ullAvailPageFile + memstatsex.ullTotalPhys;
		}
	}
#else
#ifdef AMIBERRY
#ifdef __APPLE__
	int mib[2];
	size_t len;

	mib[0] = CTL_HW;
	// FIXME: check 64-bit compat
	mib[1] = HW_MEMSIZE; /* gives a 64 bit int */
	len = sizeof(totalphys64);
	sysctl(mib, 2, &totalphys64, &len, nullptr, 0);
	total64 = (uae_u64) totalphys64;
#else
	totalphys64 = sysconf (_SC_PHYS_PAGES) * (uae_u64)getpagesize();
	total64 = (uae_u64)sysconf (_SC_PHYS_PAGES) * (uae_u64)getpagesize();
#endif
#endif
#endif
	size64 = total64;
	if (os_64bit) {
		if (size64 > MAXZ3MEM64)
			size64 = MAXZ3MEM64;
	} else {
		if (size64 > MAXZ3MEM32)
			size64 = MAXZ3MEM32;
	}
	if (maxmem < 0) {
		size64 = MAXZ3MEM64;
		if (!os_64bit) {
			if (totalphys64 < 1536 * 1024 * 1024)
			max_allowed_mman = 256;
			max_allowed_mman = std::max<size_t>(max_allowed_mman, 256);
		}
	} else if (maxmem > 0) {
		size64 = static_cast<uae_u64>(maxmem) * 1024 * 1024;
	}
	size64 = std::max<uae_u64>(size64, 8 * 1024 * 1024);
	if (static_cast<uae_u64>(max_allowed_mman) * 1024 * 1024 > size64)
		max_allowed_mman = static_cast<size_t>(size64 / (1024 * 1024));

	size_t natmem_size = (max_allowed_mman + 1) * static_cast<size_t>(1024 * 1024);
	natmem_size = std::max<size_t>(natmem_size, 17 * 1024 * 1024);

#if WIN32_NATMEM_TEST
	natmem_size = WIN32_NATMEM_TEST * 1024 * 1024;
#endif

	// 64-bit JIT: ensure at least 4GB for full 68040 32-bit address space coverage.
	// MAXZ3MEM64 may cap size64 below 4GB, but we need the natmem reservation
	// to span all 4GB so JIT direct access to any M68K address won't fault outside it.
	natmem_size = std::max<size_t>(natmem_size, 0x100000000ULL);

	write_log (_T("MMAN: Total physical RAM %llu MB, all RAM %llu MB\n"),
	           totalphys64 >> 20, total64 >> 20);
	write_log(_T("MMAN: Attempting to reserve: %zu MB\n"), natmem_size >> 20);

#if 1
	{
		int vm_flags = UAE_VM_32BIT | UAE_VM_WRITE_WATCH;
		/* 64-bit JITs are pointer-clean (including add/sub on PC_P):
		   natmem can live above 4GB.  Dropping UAE_VM_32BIT avoids futile
		   mmap/munmap cycles on platforms where the kernel ignores low-address
		   hints (e.g. macOS x86-64/ARM64). */
		vm_flags &= ~UAE_VM_32BIT;
		natmem_reserved = static_cast<uae_u8*>(uae_vm_reserve(natmem_size, vm_flags));
	}
#else
	natmem_size = 0x20000000;
	natmem_reserved = (uae_u8 *) uae_vm_reserve_fixed(
		(void *) 0x90000000, natmem_size, UAE_VM_32BIT | UAE_VM_WRITE_WATCH);
#endif

	if (!natmem_reserved) {
		if (natmem_size <= 768 * 1024 * 1024) {
			uae_u32 p = 0x78000000 - natmem_size;
			for (;;) {
				natmem_reserved = static_cast<uae_u8*>(VirtualAlloc(reinterpret_cast<void*>(static_cast<intptr_t>(p)), natmem_size, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE));
				if (natmem_reserved)
					break;
				p -= 128 * 1024 * 1024;
				if (p <= 128 * 1024 * 1024)
					break;
			}
		}
	}
	if (!natmem_reserved) {
		unsigned int vaflags = MEM_RESERVE | MEM_WRITE_WATCH;
		for (;;) {
			natmem_reserved = static_cast<uae_u8*>(VirtualAlloc(nullptr, natmem_size, vaflags, PAGE_READWRITE));
			if (natmem_reserved)
				break;
			natmem_size -= 64 * 1024 * 1024;
			if (!natmem_size) {
				write_log (_T("MMAN: Can't allocate 257M of virtual address space!?\n"));
				natmem_size = 17 * 1024 * 1024;
				natmem_reserved = static_cast<uae_u8*>(VirtualAlloc(nullptr, natmem_size, vaflags, PAGE_READWRITE));
				if (!natmem_reserved) {
					write_log (_T("MMAN: Can't allocate 17M of virtual address space!? Something is seriously wrong\n"));
					notify_user(NUMSG_NOMEMORY);
					return false;
				}
				break;
			}
		}
	}
	natmem_reserved_size = natmem_size;
	natmem_offset = natmem_reserved;
	if (natmem_size <= 257 * 1024 * 1024) {
		max_z3fastmem = 0;
	} else {
		max_z3fastmem = natmem_size;
	}
	max_physmem = natmem_size;
	write_log (_T("MMAN: Reserved %p-%p (0x%zx %zuM)\n"),
			   natmem_reserved, natmem_reserved + natmem_reserved_size,
			   natmem_reserved_size, natmem_reserved_size / (1024 * 1024));

	clear_shm (nullptr);

	canbang = true;
	if ((uintptr_t)natmem_reserved + natmem_reserved_size > (uintptr_t)0x100000000ULL) {
		write_log (_T("MMAN: INFO: natmem at %p exceeds 32-bit range - JIT direct mode allowed (64-bit clean)\n"), natmem_reserved);
	}
	return true;
}

static void resetmem (bool decommit)
{
	if (!shm_start)
		return;
	for (auto & shmid : shmids) {
		struct uae_shmid_ds *s = &shmid;
		int size = s->size;

		if (!s->attached)
			continue;
		if (!s->natmembase)
			continue;
		if (s->fake)
			continue;
		if (!decommit && (static_cast<uae_u8*>(s->attached) - static_cast<uae_u8*>(s->natmembase)) >= 0x10000000)
			continue;
		uae_u8* shmaddr = natmem_offset + (static_cast<uae_u8*>(s->attached) - static_cast<uae_u8*>(s->natmembase));
		if (decommit) {
			VirtualFree (shmaddr, size, MEM_DECOMMIT);
		} else {
			const uae_u8* result = virtualallocwithlock(shmaddr, size, decommit ? MEM_DECOMMIT : MEM_COMMIT, PAGE_READWRITE);
			if (result != shmaddr)
				write_log (_T("MMAN: realloc(%p-%p,%d,%d,%s) failed, err=%d\n"), shmaddr, shmaddr + size, size, s->mode, s->name, GetLastError ());
			else
				write_log (_T("MMAN: rellocated(%p-%p,%d,%s)\n"), shmaddr, shmaddr + size, size, s->name);
		}
	}
}

static uae_u8 *va (uae_u32 offset, uae_u32 len, unsigned int alloc, unsigned int protect)
{
	auto* addr = static_cast<uae_u8*>(VirtualAlloc(natmem_offset + offset, len, alloc, protect));
	if (addr) {
		write_log (_T("VA(%p - %p, %4uM, %s)\n"),
			natmem_offset + offset, natmem_offset + offset + len, len >> 20, (alloc & MEM_WRITE_WATCH) ? _T("WATCH") : _T("RESERVED"));
		return addr;
	}
	write_log (_T("VA(%p - %p, %4uM, %s) failed %d\n"),
		natmem_offset + offset, natmem_offset + offset + len, len >> 20, (alloc & MEM_WRITE_WATCH) ? _T("WATCH") : _T("RESERVED"), GetLastError ());
	return nullptr;
}

// Amiga addresses below this offset can be reached by JIT direct through natmem.
static size_t jit_direct_limit(const struct uae_prefs *p)
{
	size_t limit = natmem_reserved_size;
#if defined(CPU_AARCH64)
	// The ARM64 JIT treats a host pointer that fits in 32 bits as a signed
	// value in places, so natmem + address must stay below 2 GB when natmem
	// itself lies below 4 GB. Desktop hosts reserve natmem above 4 GB; a
	// program embedding the core with its own memory map may not.
	const auto base = reinterpret_cast<uintptr_t>(natmem_reserved);
	if (p->cachesize && base < 0x100000000ULL)
		limit = base < 0x80000000ULL ? std::min<size_t>(limit, 0x80000000ULL - base) : 0;
#endif
	return limit;
}

static int doinit_shm ()
{
	struct rtgboardconfig *rbc = &changed_prefs.rtgboards[0];
	struct rtgboardconfig *crbc = &currprefs.rtgboards[0];
	uae_u32 extra = 65536;
	struct uae_prefs *p = &changed_prefs;

	changed_prefs.z3autoconfig_start = currprefs.z3autoconfig_start = 0;
	set_expamem_z3_hack_mode(0);
	expansion_scan_autoconfig(&currprefs, true);

	canbang = true;
	natmem_offset = natmem_reserved;

	uae_u32 align = 16 * 1024 * 1024 - 1;
	uae_u32 totalsize = 0x01000000;

	uae_u32 z3rtgmem_size = gfxboard_get_configtype(rbc) == 3 ? rbc->rtgmem_size : 0;

	if (p->cpu_model >= 68020)
		totalsize = 0x10000000;
	totalsize += (p->z3chipmem.size + align) & ~align;
	uae_u32 totalsize_z3 = totalsize;

	start_rtg = 0;
	end_rtg = 0;

	jit_direct_compatible_memory = jit_direct_wanted(p);
	shm_laid_out = true;
	shm_laid_out_direct = jit_direct_compatible_memory;
	const size_t direct_limit = jit_direct_limit(p);

	// 1G Z3chip?
	if ((Z3BASE_UAE + p->z3chipmem.size > Z3BASE_REAL) ||
		// real wrapped around
		(expamem_z3_highram_real == 0xffffffff) ||
		// Real highram > 0x80000000 && UAE highram <= 0x80000000 && Automatic
		(expamem_z3_highram_real > 0x80000000 && expamem_z3_highram_uae <= 0x80000000 && p->z3_mapping_mode == Z3MAPPING_AUTO) ||
		// Wanted UAE || Blizzard RAM
		p->z3_mapping_mode == Z3MAPPING_UAE || cpuboard_memorytype(&changed_prefs) == BOARD_MEMORY_BLIZZARD_12xx ||
		// JIT && Automatic && Real does not fit in NATMEM && UAE fits in NATMEM
		(expamem_z3_highram_real + extra >= direct_limit && expamem_z3_highram_uae + extra <= direct_limit && p->z3_mapping_mode == Z3MAPPING_AUTO && jit_direct_compatible_memory)) {
		changed_prefs.z3autoconfig_start = currprefs.z3autoconfig_start = Z3BASE_UAE;
		if (p->z3_mapping_mode == Z3MAPPING_AUTO)
			write_log(_T("MMAN: Selected UAE Z3 mapping mode\n"));
		set_expamem_z3_hack_mode(Z3MAPPING_UAE);
		totalsize_z3 = std::max(expamem_z3_highram_uae, totalsize_z3);
	} else {
		if (p->z3_mapping_mode == Z3MAPPING_AUTO)
			write_log(_T("MMAN: Selected REAL Z3 mapping mode\n"));
		changed_prefs.z3autoconfig_start = currprefs.z3autoconfig_start = Z3BASE_REAL;
		set_expamem_z3_hack_mode(Z3MAPPING_REAL);
		if (expamem_z3_highram_real > totalsize_z3 && jit_direct_compatible_memory) {
			totalsize_z3 = expamem_z3_highram_real;
			if (totalsize_z3 + extra >= direct_limit) {
				jit_direct_compatible_memory = false;
				write_log(_T("MMAN: Not enough direct memory for Z3REAL. Switching off JIT Direct.\n"));
			}
		}
	}
	write_log(_T("Total %uM Z3 Total %uM, HM %uM\n"), totalsize >> 20, totalsize_z3 >> 20, expamem_highmem_pointer >> 20);

	totalsize_z3 = std::max(totalsize_z3, expamem_highmem_pointer);

	expansion_scan_autoconfig(&currprefs, true);

	if (jit_direct_compatible_memory && (totalsize > size64 || totalsize + extra >= direct_limit)) {
		jit_direct_compatible_memory = false;
		write_log(_T("MMAN: Not enough direct memory. Switching off JIT Direct.\n"));
	}

	int idx = 0;
	for (;;) {
		struct autoconfig_info *aci = expansion_get_autoconfig_data(&currprefs, idx++);
		if (!aci)
			break;
		addrbank *ab = aci->addrbank;
		if (!ab)
			continue;
		if (aci->direct_vram && aci->start != 0xffffffff) {
			if (!start_rtg)
				start_rtg = aci->start;
			end_rtg = aci->start + aci->size;
		} else if (aci->direct_vram && aci->zorro == 2) {
			// Zorro II space (8 MB) is full: the board stays unconfigured.
			write_log(_T("MMAN: %s (%u MB) does not fit in Zorro II space, disabled.\n"), aci->name, aci->size >> 20);
			gui_message(_T("%s (%u MB) does not fit in the 8 MB Zorro II address space beside the other Zorro II boards, so it is disabled.\nLower the Z2 Fast RAM or the RTG board memory."),
				aci->name, aci->size >> 20);
		}
	}

	// rtg outside of natmem?
	if (start_rtg > 0 && start_rtg < 0xffffffff && end_rtg > natmem_reserved_size) {
		if (jit_direct_compatible_memory) {
			write_log(_T("MMAN: VRAM outside of natmem (%08x > %zx), switching off JIT Direct.\n"), end_rtg, natmem_reserved_size);
			jit_direct_compatible_memory = false;
		}
		if (end_rtg - start_rtg > natmem_reserved_size) {
			write_log(_T("MMAN: VRAMs don't fit in natmem space! (%08x > %zx)\n"), end_rtg - start_rtg, natmem_reserved_size);
			notify_user(NUMSG_NOMEMORY);
			return -1;
		}
		// 64-bit can't do natmem_offset..
		notify_user(NUMSG_NOMEMORY);
		return -1;
	} else {
		if (end_rtg > direct_limit && jit_direct_compatible_memory) {
			write_log(_T("MMAN: VRAM above the JIT direct limit (%08x > %zx), switching off JIT Direct.\n"), end_rtg, direct_limit);
			jit_direct_compatible_memory = false;
		}
		start_rtg = 0;
		end_rtg = 0;
	}

	idx = 0;
	for (;;) {
		struct autoconfig_info *aci = expansion_get_autoconfig_data(&currprefs, idx++);
		if (!aci)
			break;
		addrbank *ab = aci->addrbank;
		// disable JIT direct from Z3 boards that are outside of natmem
		for (auto & i : z3fastmem_bank) {
			if (&i == ab) {
				ab->flags &= ~ABFLAG_ALLOCINDIRECT;
				ab->jit_read_flag = 0;
				ab->jit_write_flag = 0;
				if (aci->start + aci->size > direct_limit) {
					write_log(_T("%s %08x-%08x: not JIT direct capable (>%zx)!\n"), ab->name, aci->start, aci->start + aci->size - 1, direct_limit);
					ab->flags |= ABFLAG_ALLOCINDIRECT;
					ab->jit_read_flag = S_READ;
					ab->jit_write_flag = S_WRITE;
				}
			}
		}
	}

	if (!natmem_offset) {
		write_log (_T("MMAN: No special area could be allocated! err=%d\n"), GetLastError ());
	} else {
		write_log(_T("MMAN: Our special area: %p-%p (0x%08x %dM)\n"),
			natmem_offset, natmem_offset + totalsize,
			totalsize, totalsize / (1024 * 1024));
		canbang = jit_direct_compatible_memory;
	}

	return canbang;
}

static uae_u32 oz3fastmem_size[MAX_RAM_BOARDS];
static uae_u32 ofastmem_size[MAX_RAM_BOARDS];
static uae_u32 oz3chipmem_size;
static uae_u32 ortgmem_size[MAX_RTG_BOARDS];
static int ortgmem_type[MAX_RTG_BOARDS];

bool init_shm()
{
	auto changed = false;

	for (auto i = 0; i < MAX_RAM_BOARDS; i++)
	{
		if (oz3fastmem_size[i] != changed_prefs.z3fastmem[i].size)
			changed = true;
		if (ofastmem_size[i] != changed_prefs.fastmem[i].size)
			changed = true;
	}
	for (auto i = 0; i < MAX_RTG_BOARDS; i++)
	{
		if (ortgmem_size[i] != changed_prefs.rtgboards[i].rtgmem_size)
			changed = true;
		if (ortgmem_type[i] != changed_prefs.rtgboards[i].rtgmem_type)
			changed = true;
	}
	// JIT direct access (or the JIT) switched on or off since the layout
	if (shm_laid_out && shm_laid_out_direct != jit_direct_wanted(&changed_prefs))
		changed = true;
	if (!changed && oz3chipmem_size == changed_prefs.z3chipmem.size)
		return true;

	for (auto i = 0; i < MAX_RAM_BOARDS; i++)
	{
		oz3fastmem_size[i] = changed_prefs.z3fastmem[i].size;
		ofastmem_size[i] = changed_prefs.fastmem[i].size;
	}
	for (auto i = 0; i < MAX_RTG_BOARDS; i++)
	{
		ortgmem_size[i] = changed_prefs.rtgboards[i].rtgmem_size;
		ortgmem_type[i] = changed_prefs.rtgboards[i].rtgmem_type;
	}
	oz3chipmem_size = changed_prefs.z3chipmem.size;

	if (doinit_shm() < 0)
		return false;

	resetmem (false);
	// The UAE Boot ROM (rtarea) is allocated once, by virtualdevice_init():
	// keep its non-direct allocation, or expamem_reset() writes through a
	// NULL rtarea_bank.baseaddr.
	clear_shm (&rtarea_bank);

	memory_hardreset(2);
	return true;
}

void free_shm ()
{
	resetmem (true);
	clear_shm (nullptr);
	for (int & i : ortgmem_type) {
		i = -1;
	}
}

void mapped_free (addrbank *ab)
{
	shmpiece *x = shm_start;
	bool rtgmem = (ab->flags & ABFLAG_RTG) != 0;

	ab->flags &= ~ABFLAG_MAPPED;
	if (ab->baseaddr == nullptr)
		return;

	const int nondirect_shmid = find_shmid_by_address(ab->baseaddr);
	if (release_nondirect_shmid(nondirect_shmid)) {
		ab->baseaddr = nullptr;
		ab->flags &= ~ABFLAG_DIRECTMAP;
		ab->allocated_size = 0;
		write_log(_T("mapped_free nondirect %s\n"), ab->name);
		return;
	}

	if (ab->flags & ABFLAG_INDIRECT) {
		while(x) {
			if (ab->baseaddr == x->native_address) {
				int shmid = x->id;
				shmids[shmid].key = -1;
				shmids[shmid].name[0] = '\0';
				shmids[shmid].size = 0;
				shmids[shmid].attached = nullptr;
				shmids[shmid].mode = 0;
				shmids[shmid].natmembase = nullptr;
				if (!(ab->flags & ABFLAG_NOALLOC)) {
					xfree(ab->baseaddr);
					ab->baseaddr = nullptr;
				}
			}
			x = x->next;
		}
		ab->baseaddr = nullptr;
		ab->flags &= ~ABFLAG_DIRECTMAP;
		ab->allocated_size = 0;
		write_log(_T("mapped_free indirect %s\n"), ab->name);
		return;
	}

	if (!(ab->flags & ABFLAG_DIRECTMAP)) {
		if (!(ab->flags & ABFLAG_NOALLOC)) {
			xfree(ab->baseaddr);
		}
		ab->baseaddr = nullptr;
		ab->allocated_size = 0;
		write_log(_T("mapped_free nondirect %s\n"), ab->name);
		return;
	}

	while(x) {
		if(ab->baseaddr == x->native_address)
			uae_shmdt (x->native_address);
		x = x->next;
	}
	x = shm_start;
	while(x) {
		uae_shmid_ds blah{};
		if (ab->baseaddr == x->native_address) {
			if (uae_shmctl (x->id, UAE_IPC_STAT, &blah) == 0)
				uae_shmctl (x->id, UAE_IPC_RMID, &blah);
		}
		x = x->next;
	}
	ab->baseaddr = nullptr;
	ab->allocated_size = 0;
	write_log(_T("mapped_free direct %s\n"), ab->name);
}

static uae_key_t get_next_shmkey ()
{
	uae_key_t result = -1;
	for (int i = 0; i < MAX_SHMID; i++) {
		if (shmids[i].key == -1) {
			shmids[i].key = i;
			result = i;
			break;
		}
	}
	return result;
}

STATIC_INLINE uae_key_t find_shmkey (uae_key_t key)
{
	if (key >= 0 && key < MAX_SHMID && shmids[key].key == key)
		return key;
	return -1;
}

bool uae_mman_info(addrbank* ab, struct uae_mman_data* md)
{
	auto got = false;
	bool readonly = false, maprom = false;
	bool directsupport = true;
	uaecptr start;
	auto size = ab->reserved_size;
	auto readonlysize = size;
	auto barrier = false;

	if (!_tcscmp(ab->label, _T("*")))
	{
		start = ab->start;
		got = true;
		if (expansion_get_autoconfig_by_address(&currprefs, ab->start, 0)) {
			struct autoconfig_info* aci = expansion_get_autoconfig_by_address(&currprefs, ab->start + size, 0);
			if (!aci || aci->indirect) {
				barrier = true;
			}
		}
	}
	else if (!_tcscmp(ab->label, _T("*B")))
	{
		start = ab->start;
		got = true;
		barrier = true;
	}
	else if (!_tcscmp(ab->label, _T("chip")))
	{
		start = 0;
		got = true;
		if (!expansion_get_autoconfig_by_address(&currprefs, 0x00200000, 0) && currprefs.chipmem.size == 2 * 1024 * 1024)
			barrier = true;
		if (currprefs.chipmem.size > 2 * 1024 * 1024)
			barrier = true;
	}
	else if (!_tcscmp(ab->label, _T("kick")))
	{
		start = 0xf80000;
		got = true;
		barrier = true;
		readonly = true;
		maprom = true;
	}
	else if (!_tcscmp(ab->label, _T("rom_a8")))
	{
		start = 0xa80000;
		got = true;
		readonly = true;
		maprom = true;
    }
	else if (!_tcscmp(ab->label, _T("rom_b0"))) {
		start = 0xb00000;
		got = true;
		readonly = true;
		maprom = true;
	}
	else if (!_tcscmp(ab->label, _T("rom_e0")))
	{
		start = 0xe00000;
		got = true;
		readonly = true;
		maprom = true;
	}
	else if (!_tcscmp(ab->label, _T("rom_f0")))
	{
		start = 0xf00000;
		got = true;
		readonly = true;
	}
	else if (!_tcscmp(ab->label, _T("rom_f0_ppc")))
	{
		// this is flash and also contains IO
		start = 0xf00000;
		got = true;
		readonly = false;
	}
	else if (!_tcscmp(ab->label, _T("rtarea")))
	{
		start = rtarea_base;
		got = true;
		readonly = true;
		readonlysize = RTAREA_TRAPS;
	}
	else if (!_tcscmp(ab->label, _T("ramsey_low")))
	{
		start = a3000lmem_bank.start;
		if (!a3000hmem_bank.start)
			barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("csmk1_maprom")))
	{
		start = 0x07f80000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("25bitram")))
	{
		start = 0x01000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("ramsey_high")))
	{
		start = 0x08000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("dkb")))
	{
		start = 0x10000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("fusionforty")))
	{
		start = 0x11000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("blizzard_40")))
	{
		start = 0x40000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("blizzard_48")))
	{
		start = 0x48000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("blizzard_68")))
	{
		start = 0x68000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("blizzard_70")))
	{
		start = 0x70000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("cyberstorm")))
	{
		start = 0x0c000000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("cyberstormmaprom")))
	{
		start = 0xfff00000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("bogo")))
	{
		start = 0x00C00000;
		got = true;
		if (currprefs.bogomem.size <= 0x100000)
			barrier = true;
	}
	else if (!_tcscmp(ab->label, _T("custmem1")))
	{
		start = currprefs.custom_memory_addrs[0];
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("custmem2")))
	{
		start = currprefs.custom_memory_addrs[1];
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("hrtmem")))
	{
		start = 0x00a10000;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("arhrtmon")))
	{
		start = 0x00800000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("xpower_e2")))
	{
		start = 0x00e20000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("xpower_f2")))
	{
		start = 0x00f20000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("nordic_f0")))
	{
		start = 0x00f00000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("nordic_f4")))
	{
		start = 0x00f40000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("nordic_f6")))
	{
		start = 0x00f60000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("superiv_b0")))
	{
		start = 0x00b00000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("superiv_d0")))
	{
		start = 0x00d00000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("superiv_e0")))
	{
		start = 0x00e00000;
		barrier = true;
		got = true;
	}
	else if (!_tcscmp(ab->label, _T("ram_a8")))
	{
		start = 0x00a80000;
		barrier = true;
		got = true;
	}
	else
	{
		directsupport = false;
	}
	if (got)
	{
		md->start = start;
		md->size = size;
		md->readonly = readonly;
		md->readonlysize = readonlysize;
		md->maprom = maprom;
		md->hasbarrier = barrier;

		// 64-bit sums: an unassigned board (start 0xffffffff) wraps a 32-bit
		// start + size below the limit and would be mapped past natmem.
		const uae_u64 end = static_cast<uae_u64>(start) + size;
		if (start_rtg && end_rtg) {
			if (start < start_rtg || end > end_rtg)
				directsupport = false;
		} else if (start >= natmem_reserved_size || end > natmem_reserved_size) {
			directsupport = false;
		}
		md->directsupport = directsupport;
		if (md->hasbarrier) {
			md->size += BARRIER;
		}
	}
	return got;
}

bool uae_mman_alloc_nodirect(addrbank* ab, uae_u32 size)
{
#ifdef _WIN32
	(void)ab;
	(void)size;
	return false;
#else
	struct uae_mman_data md{};
	if (!uae_mman_info(ab, &md) || !md.readonly)
		return false;

	const int shmid = get_next_shmkey();
	if (shmid < 0)
		return false;

	const size_t requested = std::max<size_t>(md.size, size);
	const size_t allocsize = page_round(requested);
	void* rawmem = nullptr;
	void* result = alloc_page_aligned(allocsize, &rawmem);
	if (!result) {
		write_log(_T("MMAN: failed to allocate %zu bytes for %s (%s)\n"),
			allocsize, ab && ab->label ? ab->label : _T("?"),
			ab && ab->name ? ab->name : _T("?"));
		clear_shmid(shmid);
		return false;
	}

	shmids[shmid].size = ab->reserved_size;
	_tcscpy(shmids[shmid].name, ab->label ? ab->label : _T(""));
	shmids[shmid].attached = result;
	shmids[shmid].mode = PAGE_READONLY;
	shmids[shmid].rosize = md.readonlysize;
	shmids[shmid].maprom = md.maprom ? 1 : 0;
	shmids[shmid].natmembase = nullptr;
	shm_allocsizes[shmid] = allocsize;
	shm_heapallocs[shmid] = rawmem;
	shm_heapowners[shmid] = ab;
	ab->baseaddr = static_cast<uae_u8*>(result);
	write_log(_T("MMAN: allocated %s %p-%p %zu (%zuk) readonly-capable\n"),
		ab->label ? ab->label : _T("?"), result,
		static_cast<uae_u8*>(result) + allocsize, allocsize, allocsize >> 10);
	return true;
#endif
}

void *uae_shmat (addrbank *ab, int shmid, void *shmaddr, int shmflg, struct uae_mman_data *md)
{
	void *result = reinterpret_cast<void*>(-1);
	bool readonly = false, maprom = false;
	int p96special = FALSE;
	struct uae_mman_data md2{};

#ifdef NATMEM_OFFSET

	unsigned int size = shmids[shmid].size;
	unsigned int readonlysize = size;

	if (shmids[shmid].attached)
		return shmids[shmid].attached;

	if (ab->flags & ABFLAG_INDIRECT) {
		shmids[shmid].attached = ab->baseaddr;
		shmids[shmid].fake = true;
		return shmids[shmid].attached;
	}

	if (static_cast<uae_u8*>(shmaddr) < natmem_offset) {
		if (!md) {
			if (!uae_mman_info(ab, &md2))
				return nullptr;
			md = &md2;
		}
		if (!shmaddr) {
			shmaddr = natmem_offset + md->start;
			size = md->size;
			readonlysize = md->readonlysize;
			readonly = md->readonly;
			maprom = md->maprom;
		}
	}

	uintptr_t natmem_end = reinterpret_cast<uintptr_t>(natmem_reserved) + natmem_reserved_size;
	if (md && md->hasbarrier && reinterpret_cast<uintptr_t>(shmaddr) + size > natmem_end && reinterpret_cast<uintptr_t>(shmaddr) <= natmem_end) {
		/* We cannot add a barrier beyond the end of the reserved memory. */
		//assert((uintptr_t) shmaddr + size - natmem_end == BARRIER);
		write_log(_T("NATMEM: Removing barrier (%d bytes) beyond reserved memory\n"), BARRIER);
		size -= BARRIER;
		md->size -= BARRIER;
		md->hasbarrier = false;
	}

#endif

	if (shmids[shmid].key == shmid && shmids[shmid].size) {
		unsigned int protect = readonly ? PAGE_READONLY : PAGE_READWRITE;
		shmids[shmid].mode = protect;
		shmids[shmid].rosize = readonlysize;
		shmids[shmid].natmembase = natmem_offset;
		shmids[shmid].maprom = maprom ? 1 : 0;
		if (shmaddr)
			virtualfreewithlock (shmaddr, size, MEM_DECOMMIT);
		result = virtualallocwithlock (shmaddr, size, MEM_COMMIT, PAGE_READWRITE);
		if (result == nullptr)
			virtualfreewithlock (shmaddr, size, MEM_DECOMMIT);
		result = virtualallocwithlock (shmaddr, size, MEM_COMMIT, PAGE_READWRITE);
		if (result == nullptr) {
			result = reinterpret_cast<void*>(-1);
			error_log (_T("Memory %s (%s) failed to allocate %p: VA %08X - %08X %x (%dk). Error %d."),
				shmids[shmid].name, ab ? ab->name : _T("?"), shmaddr,
				static_cast<uae_u8*>(shmaddr) - natmem_offset, static_cast<uae_u8*>(shmaddr) - natmem_offset + size,
				size, size >> 10, GetLastError ());
		} else {
			shmids[shmid].attached = result;
			write_log (_T("%p: VA %08lX - %08lX %x (%dk) ok (%p)%s\n"),
				shmaddr, static_cast<uae_u8*>(shmaddr) - natmem_offset, static_cast<uae_u8*>(shmaddr) - natmem_offset + size,
				size, size >> 10, shmaddr, p96special ? _T(" RTG") : _T(""));
		}
	}
	return result;
}

void unprotect_maprom()
{
	for (int i = 0; i < MAX_SHMID; i++) {
		struct uae_shmid_ds *shm = &shmids[i];
		if (shm->mode != PAGE_READONLY)
			continue;
		if (!shm->attached || !shm->rosize)
			continue;
		if (shm->maprom <= 0)
			continue;
		shm->maprom = -1;
		const size_t protectsize = shmid_protect_size(i);
		DWORD old;
		if (!VirtualProtect(shm->attached, protectsize, PAGE_READWRITE, &old)) {
			write_log(_T("unprotect_maprom VP %p - %p %zx (%zuk) failed %d\n"),
				shm->attached, static_cast<uae_u8*>(shm->attached) + protectsize,
				protectsize, protectsize >> 10, GetLastError());
		}
	}
}

void protect_roms(bool protect)
{
	if (protect) {
		// protect only if JIT enabled, always allow unprotect.
		// Only comp_trustbyte=indirect makes every access indirect
		// (special_mem_default, jit/compemu_prefs.cpp); with
		// comp_trustword/trustlong=indirect the other sizes are still
		// native stores, so the ROM must stay write-protected.
		if (!currprefs.cachesize || currprefs.comptrustbyte) {
			return;
		}
		if (currprefs.rom_readwrite || rom_write_enabled) {
			return;
		}
	}
	for (int i = 0; i < MAX_SHMID; i++) {
		struct uae_shmid_ds *shm = &shmids[i];
		if (shm->mode != PAGE_READONLY)
			continue;
		if (!shm->attached || !shm->rosize)
			continue;
		if (shm->maprom < 0 && protect)
			continue;
		const size_t protectsize = shmid_protect_size(i);
		DWORD old;
		if (!VirtualProtect(shm->attached, protectsize, protect ? PAGE_READONLY : PAGE_READWRITE, &old)) {
			write_log(_T("protect_roms VP %p - %p %zx (%zuk) failed %d\n"),
				shm->attached, static_cast<uae_u8*>(shm->attached) + protectsize,
				protectsize, protectsize >> 10, GetLastError());
		} else {
			write_log(_T("ROM VP %p - %p %zx (%zuk) %s\n"),
				shm->attached, static_cast<uae_u8*>(shm->attached) + protectsize,
				protectsize, protectsize >> 10, protect ? _T("WPROT") : _T("UNPROT"));
		}
	}
}

// Mark indirect regions (indirect VRAM) as non-accessible when JIT direct is active.
// Beginning of region might have barrier region which is not marked as non-accessible,
// allowing JIT direct to think it is directly accessible VRAM.
void mman_set_barriers(bool disable)
{
#ifdef JIT
	addrbank* abprev = NULL;
	int maxbank = currprefs.address_space_24 ? MEMORY_BANKS_24 : MEMORY_BANKS;
	for (int i = 0; i < maxbank; i++) {
		uaecptr addr = i * 0x10000;
		addrbank* ab = &get_mem_bank(addr);
		if (ab == abprev) {
			continue;
		}
		int size = 0x10000;
		for (int j = i + 1; j < maxbank; j++) {
			uaecptr addr2 = j * 0x10000;
			addrbank* ab2 = &get_mem_bank(addr2);
			if (ab2 != ab) {
				break;
			}
			size += 0x10000;
		}
		abprev = ab;
		if (ab && ab->baseaddr == NULL && (ab->flags & ABFLAG_ALLOCINDIRECT)) {
			DWORD old;
			if (disable || !currprefs.cachesize || currprefs.comptrustbyte || currprefs.comptrustword || currprefs.comptrustlong) {
				if (!ab->protectmode) {
					ab->protectmode = PAGE_READWRITE;
				}
				if (!VirtualProtect(addr + natmem_offset, size, ab->protectmode, &old)) {
					size = 0x1000;
					VirtualProtect(addr + natmem_offset, size, ab->protectmode, &old);
				}
				write_log("%08x-%08x = access restored (%08x)\n", addr, size, ab->protectmode);
			} else {
				if (VirtualProtect(addr + natmem_offset, size, PAGE_NOACCESS, &old)) {
					ab->protectmode = old;
					write_log("%08x-%08x = set to no access\n", addr, addr + size);
				} else {
					size = 0x1000;
					if (VirtualProtect(addr + natmem_offset, size, PAGE_NOACCESS, &old)) {
						ab->protectmode = old;
						write_log("%08x-%08x = set to no access\n", addr, addr + size);
					}
				}
			}
		}
	}
	// Restoring access above can cover the windows of S_N_ADDR banks.
	if (!disable) {
		for (int slot = 0; slot < MEMORY_BANKS; slot++) {
			if (natmem_guarded[slot])
				uae_vm_protect(natmem_offset + (static_cast<uaecptr>(slot) << 16), 0x10000, UAE_VM_NO_ACCESS);
		}
	}
#endif
}

/*
 * Commit dummy pages for all unmapped gaps in the natmem reservation.
 *
 * When JIT direct memory access (canbang) is active, both JIT-compiled code
 * and the interpreter access emulated memory via natmem_offset + M68k_address.
 * The natmem block is reserved with PROT_NONE, and only actual memory banks
 * (chip RAM, ROMs, Z3 RAM, RTG, etc.) get committed. Gaps between banks
 * remain uncommitted, causing SIGSEGV on direct access.
 *
 * This function commits all gap pages so they are readable/writable,
 * filled with the appropriate value based on cs_unmapped_space:
 *   0/1 = zero (matches dummy_bank returning 0)
 *   2   = 0xFF (matches dummy_bank returning 0xFFFFFFFF)
 */
void commit_natmem_gaps(void)
{
	if (!canbang || !natmem_reserved || !natmem_reserved_size)
		return;

	struct range {
		size_t start;
		size_t end;
	};

	std::vector<range> committed;

	// Collect all committed regions from shmids[]
	for (int i = 0; i < MAX_SHMID; i++) {
		if (shmids[i].key == -1 || !shmids[i].attached || !shmids[i].natmembase)
			continue;

		// Calculate offset relative to natmem_reserved (not natmem_offset,
		// which may differ when RTG VRAM is offset)
		auto host_addr = static_cast<uae_u8*>(shmids[i].attached);
		if (host_addr < natmem_reserved || host_addr >= natmem_reserved + natmem_reserved_size)
			continue;

		size_t offset = static_cast<size_t>(host_addr - natmem_reserved);
		size_t size = shmids[i].size;
		if (offset + size > natmem_reserved_size)
			size = natmem_reserved_size - offset;
		if (size > 0)
			committed.push_back({offset, offset + size});
	}

	// Sort by start offset
	std::sort(committed.begin(), committed.end(),
		[](const range& a, const range& b) { return a.start < b.start; });

	// Merge overlapping/adjacent ranges
	std::vector<range> merged;
	for (auto& r : committed) {
		if (!merged.empty() && r.start <= merged.back().end) {
			if (r.end > merged.back().end)
				merged.back().end = r.end;
		} else {
			merged.push_back(r);
		}
	}

	// Determine fill byte based on unmapped_address_space config
	uae_u8 fill_byte = (currprefs.cs_unmapped_space == 2) ? 0xFF : 0x00;

	int page_size = uae_vm_page_size();
	size_t page_mask = static_cast<size_t>(page_size - 1);
	size_t total_gap = 0;
	size_t pos = 0;

	// Walk gaps between committed regions and commit them
	for (auto& r : merged) {
		if (r.start > pos) {
			// Gap from pos to r.start — align to page boundaries
			size_t gap_start = (pos + page_mask) & ~page_mask;
			size_t gap_end = r.start & ~page_mask;
			if (gap_end > gap_start) {
				size_t gap_size = gap_end - gap_start;
				uae_u8* addr = natmem_reserved + gap_start;
				if (uae_vm_commit(addr, gap_size, UAE_VM_READ_WRITE)) {
					/* On POSIX and Windows, freshly committed anonymous pages are
					 * zero-filled by the OS. Only memset if we need a non-zero fill. */
					if (fill_byte != 0)
						memset(addr, fill_byte, gap_size);
					/* Make gap pages read-only: with special_mem_default=0 (default),
					 * JIT uses direct memory access for ALL addresses. R/W gap pages
					 * would let JIT writes persist, creating 'phantom RAM' that
					 * confuses Kickstart memory probing. Read-only gap pages cause
					 * JIT writes to fault to SIGSEGV handler (which discards them),
					 * while reads return the fill byte (correct for unmapped). */
					uae_vm_protect(addr, gap_size, UAE_VM_READ);
					total_gap += gap_size;
					write_log(_T("MMAN: Committed gap %zx-%zx (%zuK) fill=0x%02x [read-only]\n"),
						gap_start, gap_end, gap_size >> 10, fill_byte);
				}
			}
		}
		pos = r.end;
	}

	// Trailing gap after last committed region
	if (pos < natmem_reserved_size) {
		size_t gap_start = (pos + page_mask) & ~page_mask;
		size_t gap_end = natmem_reserved_size & ~page_mask;
		if (gap_end > gap_start) {
			size_t gap_size = gap_end - gap_start;
			uae_u8* addr = natmem_reserved + gap_start;
			if (uae_vm_commit(addr, gap_size, UAE_VM_READ_WRITE)) {
				/* See comment above — OS zero-fills committed pages. */
				if (fill_byte != 0)
					memset(addr, fill_byte, gap_size);
				/* Read-only gap pages — see comment above. */
				uae_vm_protect(addr, gap_size, UAE_VM_READ);
				total_gap += gap_size;
				write_log(_T("MMAN: Committed trailing gap %zx-%zx (%zuK) fill=0x%02x [read-only]\n"),
					gap_start, gap_end, gap_size >> 10, fill_byte);
			}
		}
	}

	if (total_gap > 0)
		write_log(_T("MMAN: Total gap pages committed: %zuK\n"), total_gap >> 10);

	// The gaps are readable again: guard the windows of the S_N_ADDR banks
	// that are still mapped.
	std::fill(std::begin(natmem_guarded), std::end(natmem_guarded), false);
	const int maxbank = currprefs.address_space_24 ? MEMORY_BANKS_24 : MEMORY_BANKS;
	for (int slot = 0; slot < maxbank; slot++) {
		addrbank* ab = &get_mem_bank(static_cast<uaecptr>(slot) << 16);
		if ((ab->jit_read_flag | ab->jit_write_flag) & S_N_ADDR)
			natmem_guard_banks(ab, slot, 1);
	}
}

/*
 * S_N_ADDR banks (the gfxboard VRAM views) keep their storage outside natmem,
 * so their natmem window is a gap page that commit_natmem_gaps() left
 * readable. A direct JIT read compiled from a trace that never reached the
 * bank would return the gap fill instead of calling the bank. While such a
 * bank is mapped, its window is made inaccessible: the access faults, the JIT
 * fault handler replays it through the bank and the block is retranslated.
 */
static bool natmem_window_backed(const uae_u8* window)
{
	for (int i = 0; i < MAX_SHMID; i++) {
		if (shmids[i].key == -1 || !shmids[i].attached || !shmids[i].natmembase)
			continue;
		auto start = static_cast<const uae_u8*>(shmids[i].attached);
		if (window < start + shmids[i].size && start < window + 0x10000)
			return true;
	}
	return false;
}

void natmem_guard_banks(const addrbank* bank, int start, int size)
{
	if (!canbang || !natmem_reserved || !natmem_reserved_size)
		return;
	const bool guard = ((bank->jit_read_flag | bank->jit_write_flag) & S_N_ADDR) != 0;
	for (int slot = start; slot < start + size && slot < MEMORY_BANKS; slot++) {
		if (natmem_guarded[slot] == guard)
			continue;
		uae_u8* window = natmem_offset + (static_cast<uaecptr>(slot) << 16);
		if (window < natmem_reserved || window + 0x10000 > natmem_reserved + natmem_reserved_size)
			continue;
		// A window backed by an allocation belongs to that allocation's bank.
		if (natmem_window_backed(window)) {
			if (guard)
				write_log(_T("MMAN: %s at %08x overlaps natmem storage, JIT direct access not guarded\n"),
					bank->name ? bank->name : _T("<unnamed>"), slot << 16);
			natmem_guarded[slot] = false;
			continue;
		}
		uae_vm_protect(window, 0x10000, guard ? UAE_VM_NO_ACCESS : UAE_VM_READ);
		natmem_guarded[slot] = guard;
	}
}

int uae_shmdt (const void *shmaddr)
{
	return 0;
}

int uae_shmget (uae_key_t key, const addrbank *ab, int shmflg)
{
	int result = -1;

	if ((key == UAE_IPC_PRIVATE) || ((shmflg & UAE_IPC_CREAT) && (find_shmkey (key) == -1))) {
		write_log (_T("shmget of size %zd (%zdk) for %s (%s)\n"), ab->reserved_size, ab->reserved_size >> 10, ab->label, ab->name);
		if ((result = get_next_shmkey ()) != -1) {
			shmids[result].size = ab->reserved_size;
			_tcscpy (shmids[result].name, ab->label);
		} else {
			result = -1;
		}
	}
	return result;
}

int uae_shmctl (int shmid, int cmd, struct uae_shmid_ds *buf)
{
	int result = -1;

	if ((find_shmkey (shmid) != -1) && buf) {
		switch (cmd)
		{
		case UAE_IPC_STAT:
			*buf = shmids[shmid];
			result = 0;
			break;
		case UAE_IPC_RMID:
			if (!release_nondirect_shmid(shmid)) {
				if (shmids[shmid].attached && !shmids[shmid].fake)
					VirtualFree (shmids[shmid].attached, shmids[shmid].size, MEM_DECOMMIT);
				clear_shmid(shmid);
			}
			result = 0;
			break;
		default: /* Invalid command */
			break;
		}
	}
	return result;
}
