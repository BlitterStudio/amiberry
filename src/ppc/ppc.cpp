
#include "sysconfig.h"
#include "sysdeps.h"

#include "options.h"
#include "threaddep/thread.h"
#include "machdep/rpt.h"
#include "memory.h"
#include "newcpu.h"
#include "cpuboard.h"
#include "debug.h"
#include "custom.h"
#include "uae.h"
#include "gui.h"
#include "autoconf.h"
#include "uae/dlopen.h"
#include "uae/log.h"
#include "uae/ppc.h"
#include "uae/qemu.h"
#include "devices.h"

#include <atomic>
#include <thread>

#define SPINLOCK_DEBUG 0
#define PPC_ACCESS_LOG 0

#define PPC_DEBUG_ADDR_FROM 0x000000
#define PPC_DEBUG_ADDR_TO   0xffffff

#define TRACE(format, ...) write_log(_T("PPC: ") format, ## __VA_ARGS__)

#ifdef WIN32
#define WIN32_SPINLOCK
#endif

#if SPINLOCK_DEBUG
static volatile int spinlock_cnt;
#endif

/* Set by the PPC thread while it waits for the handoff lock; polled lock-free
 * by the emulation thread. The mutexes provide the real synchronization, so
 * relaxed ordering is enough for this hint. */
static std::atomic<bool> ppc_spinlock_waiting;
static std::atomic<bool> qemu_ppc_jit_flush_pending;
static constexpr int QEMU_QUICK_HANDOFF_IDLE_MAX = 10;
static int qemu_ppc_quick_handoff_count;

#ifdef WIN32_SPINLOCK
#define CRITICAL_SECTION_SPIN_COUNT 5000
static CRITICAL_SECTION ppc_cs1, ppc_cs2;
static bool ppc_cs_initialized;
#else
static SDL_Mutex* ppc_mutex, *ppc_mutex2;
/* Userspace spin budget before falling back to a blocking lock. Mirrors the
 * Windows CRITICAL_SECTION spin count (CRITICAL_SECTION_SPIN_COUNT): the
 * PPC<->emulation handoff lock is taken on every PPC access to a non-thread-safe
 * memory bank, so contention is usually for only a handful of cycles. Spinning
 * with SDL_TryLockMutex (a userspace CAS, no syscall) avoids a kernel sleep/wake
 * on that common short-hold case; we only block once the spin budget is spent.
 * Without this, the SDL/pthread mutex blocks immediately on every contention,
 * which is a large slowdown on this extremely hot path (the Windows path never
 * had this problem because CRITICAL_SECTIONs spin first). */
#define PPC_SPINLOCK_SPIN_COUNT 5000
/* CPU "pause"/"yield" hint for spin-wait loops. Self-contained (no SDL
 * dependency) so it builds in every configuration, including the libretro
 * target whose threaddep does not pull in SDL3's SDL_atomic.h
 * (SDL_CPUPauseInstruction). */
static inline void ppc_spinlock_cpu_relax(void)
{
#if defined(__x86_64__)
	__asm__ __volatile__("pause");
#elif defined(__aarch64__)
	__asm__ __volatile__("yield");
#endif
}
static void ppc_spinlock_lock(SDL_Mutex *mutex)
{
	for (int i = 0; i < PPC_SPINLOCK_SPIN_COUNT; i++) {
		if (SDL_TryLockMutex(mutex))
			return;
		ppc_spinlock_cpu_relax();
	}
	SDL_LockMutex(mutex);
}
#endif

void uae_ppc_spinlock_get(void)
{
#ifdef WIN32_SPINLOCK
	EnterCriticalSection(&ppc_cs2);
	ppc_spinlock_waiting.store(true, std::memory_order_relaxed);
	EnterCriticalSection(&ppc_cs1);
	ppc_spinlock_waiting.store(false, std::memory_order_relaxed);
	LeaveCriticalSection(&ppc_cs2);
#else
	ppc_spinlock_lock(ppc_mutex2);
	ppc_spinlock_waiting.store(true, std::memory_order_relaxed);
	ppc_spinlock_lock(ppc_mutex);
	ppc_spinlock_waiting.store(false, std::memory_order_relaxed);
	SDL_UnlockMutex(ppc_mutex2);
#endif
#if SPINLOCK_DEBUG
	if (spinlock_cnt != 0)
		write_log(_T("uae_ppc_spinlock_get %d!\n"), spinlock_cnt);
	spinlock_cnt++;
#endif
}

static void request_qemu_ppc_jit_flush(void);

void uae_ppc_spinlock_release(void)
{
	// The PPC can resume as soon as the lock is free, even outside the scheduler.
	request_qemu_ppc_jit_flush();
#if SPINLOCK_DEBUG
	if (spinlock_cnt != 1)
		write_log(_T("uae_ppc_spinlock_release %d!\n"), spinlock_cnt);
	spinlock_cnt--;
#endif
#ifdef WIN32_SPINLOCK
	LeaveCriticalSection(&ppc_cs1);
#else
	SDL_UnlockMutex(ppc_mutex);
#endif
}

static void uae_ppc_spinlock_create(void)
{
#ifdef WIN32_SPINLOCK
#if SPINLOCK_DEBUG
	write_log(_T("uae_ppc_spinlock_create\n"));
#endif
	if (ppc_cs_initialized) {
		DeleteCriticalSection(&ppc_cs1);
		DeleteCriticalSection(&ppc_cs2);
	}
	InitializeCriticalSectionAndSpinCount(&ppc_cs1, CRITICAL_SECTION_SPIN_COUNT);
	InitializeCriticalSectionAndSpinCount(&ppc_cs2, CRITICAL_SECTION_SPIN_COUNT);
#if SPINLOCK_DEBUG
	spinlock_cnt = 0;
#endif
	ppc_cs_initialized = true;
#else
	/* Create the SDL mutexes backing the PPC<->emulation handoff lock. Without
	 * this they stay NULL and SDL_LockMutex(NULL)/SDL_UnlockMutex(NULL) are
	 * no-ops, so on macOS/Linux there was NO mutual exclusion between the PPC
	 * CPU thread and the emulation thread at all (the Windows CRITICAL_SECTION
	 * path was the only one that initialized the lock). SDL mutexes are
	 * recursive, matching the CRITICAL_SECTION semantics this code relies on. */
	if (ppc_mutex) {
		SDL_DestroyMutex(ppc_mutex);
		SDL_DestroyMutex(ppc_mutex2);
	}
	ppc_mutex = SDL_CreateMutex();
	ppc_mutex2 = SDL_CreateMutex();
#if SPINLOCK_DEBUG
	spinlock_cnt = 0;
#endif
#endif
}

volatile int ppc_state;
static std::atomic<bool> ppc_thread_running;
static int ppc_cpu_lock_state;
static int ppc_implementation;
static bool ppc_paused;
static bool ppc_implementation_loaded;
static std::atomic<bool> ppc_retry_implementation;

#define KB * 1024
#define MB * (1024 * 1024)

/* Dummy PPC implementation */

static void PPCCALL dummy_ppc_cpu_run_continuous(void) { }
/* The common code calls these QEMU entry points without checking which
 * implementation is loaded. No thread is the PPC CPU thread, locking
 * always succeeds and interrupts go nowhere. */

static bool UAECALL dummy_qemu_uae_ppc_in_cpu_thread(void)
{
	return false;
}

static void UAECALL dummy_qemu_uae_ppc_external_interrupt(bool active)
{
}

static int UAECALL dummy_qemu_uae_lock(int type)
{
	return 0;
}

/* Functions typedefs for PPC implementation */

typedef bool (PPCCALL *ppc_cpu_init_function)(const char *model, uint32_t hid1);
typedef void (PPCCALL *ppc_cpu_map_memory_function)(PPCMemoryRegion *regions, int count);
typedef void (PPCCALL *ppc_cpu_run_continuous_function)(void);
typedef bool (PPCCALL *ppc_cpu_check_state_function)(int state);
typedef void (PPCCALL *ppc_cpu_set_state_function)(int state);
typedef void (PPCCALL *ppc_cpu_reset_function)(void);
typedef void (PPCCALL *ppc_cpu_flush_jit_function)(void);

/* Function pointers to active PPC implementation */

static struct impl {
	ppc_cpu_run_continuous_function run_continuous;
	ppc_cpu_init_function init;
	ppc_cpu_map_memory_function map_memory;
	ppc_cpu_check_state_function check_state;
	ppc_cpu_set_state_function set_state;
	ppc_cpu_reset_function reset;
	ppc_cpu_flush_jit_function flush_jit;
	qemu_uae_ppc_in_cpu_thread_function in_cpu_thread;
	qemu_uae_ppc_external_interrupt_function external_interrupt;
	qemu_uae_lock_function lock;
} impl;

static void load_dummy_implementation(void)
{
	write_log(_T("PPC: Loading dummy implementation\n"));
	memset(&impl, 0, sizeof(impl));
	impl.run_continuous = dummy_ppc_cpu_run_continuous;
	impl.in_cpu_thread = dummy_qemu_uae_ppc_in_cpu_thread;
	impl.external_interrupt = dummy_qemu_uae_ppc_external_interrupt;
	impl.lock = dummy_qemu_uae_lock;
}

template<typename T>
static bool require_qemu_symbol(UAE_DLHANDLE handle, T& function, const char *name)
{
	function = (T)uae_dlsym(handle, name);
	if (!function) {
		write_log("PPC: qemu-uae plugin missing required symbol: %s\n", name);
		return false;
	}
	write_log("PPC: Imported %s\n", name);
	return true;
}

static void uae_patch_library_ppc(UAE_DLHANDLE handle)
{
	void *ptr;

	ptr = uae_dlsym(handle, "uae_ppc_io_mem_read");
	if (ptr) *((uae_ppc_io_mem_read_function *) ptr) = &uae_ppc_io_mem_read;
	else write_log(_T("WARNING: uae_ppc_io_mem_read not set\n"));

	ptr = uae_dlsym(handle, "uae_ppc_io_mem_write");
	if (ptr) *((uae_ppc_io_mem_write_function *) ptr) = &uae_ppc_io_mem_write;
	else write_log(_T("WARNING: uae_ppc_io_mem_write not set\n"));

	ptr = uae_dlsym(handle, "uae_ppc_io_mem_read64");
	if (ptr) *((uae_ppc_io_mem_read64_function *) ptr) = &uae_ppc_io_mem_read64;
	else write_log(_T("WARNING: uae_ppc_io_mem_read64 not set\n"));

	ptr = uae_dlsym(handle, "uae_ppc_io_mem_write64");
	if (ptr) *((uae_ppc_io_mem_write64_function *) ptr) = &uae_ppc_io_mem_write64;
	else write_log(_T("WARNING: uae_ppc_io_mem_write64 not set\n"));
}

static bool load_qemu_implementation(void)
{
#ifdef WITH_QEMU_PPC
	write_log(_T("PPC: Loading QEmu implementation\n"));
	memset(&impl, 0, sizeof(impl));

	UAE_DLHANDLE handle = uae_qemu_uae_init();
	if (!handle) {
		notify_user (NUMSG_NO_PPC);
		return false;
	}
	write_log(_T("PPC: Loaded qemu-uae library at %p\n"), handle);

	/* Retrieve function pointers from library */

	if (!require_qemu_symbol(handle, impl.init, "ppc_cpu_init") ||
		!require_qemu_symbol(handle, impl.external_interrupt, "qemu_uae_ppc_external_interrupt") ||
		!require_qemu_symbol(handle, impl.map_memory, "ppc_cpu_map_memory") ||
		!require_qemu_symbol(handle, impl.run_continuous, "ppc_cpu_run_continuous") ||
		!require_qemu_symbol(handle, impl.set_state, "ppc_cpu_set_state") ||
		!require_qemu_symbol(handle, impl.reset, "ppc_cpu_reset") ||
		!require_qemu_symbol(handle, impl.in_cpu_thread, "qemu_uae_ppc_in_cpu_thread") ||
		!require_qemu_symbol(handle, impl.lock, "qemu_uae_lock")) {
		notify_user(NUMSG_NO_PPC);
		return false;
	}
	//impl.free = (ppc_cpu_free_function) uae_dlsym(handle, "ppc_cpu_free");
	//impl.stop = (ppc_cpu_stop_function) uae_dlsym(handle, "ppc_cpu_stop");
	impl.flush_jit = (ppc_cpu_flush_jit_function) uae_dlsym(handle, "ppc_cpu_flush_jit");
	if (impl.flush_jit) {
		write_log(_T("PPC: Imported optional ppc_cpu_flush_jit\n"));
	}

	// FIXME: not needed, handled internally by uae_dlopen_plugin
	// uae_dlopen_patch_common(handle);

	uae_patch_library_ppc(handle);
	return true;
#else
	return false;
#endif
}

static void load_ppc_implementation(void)
{
	int impl = currprefs.ppc_implementation;
	if (impl == PPC_IMPLEMENTATION_AUTO || impl == PPC_IMPLEMENTATION_QEMU) {
		if (load_qemu_implementation()) {
			ppc_implementation = PPC_IMPLEMENTATION_QEMU;
			return;
		}
	}
	load_dummy_implementation();
	ppc_implementation = PPC_IMPLEMENTATION_DUMMY;
}

static bool using_qemu(void)
{
	return ppc_implementation == PPC_IMPLEMENTATION_QEMU;
}

static int qemu_ppc_quick_handoff_sleep_ms(void)
{
	if (!using_qemu()) {
		qemu_ppc_quick_handoff_count = 0;
		return 1;
	}

	const int idle = currprefs.ppc_cpu_idle;
	if (idle <= 0) {
		qemu_ppc_quick_handoff_count = 0;
		return 0;
	}
	if (idle >= QEMU_QUICK_HANDOFF_IDLE_MAX) {
		qemu_ppc_quick_handoff_count = 0;
		return 1;
	}

	const int sleep_interval = QEMU_QUICK_HANDOFF_IDLE_MAX + 1 - idle;
	if (++qemu_ppc_quick_handoff_count >= sleep_interval) {
		qemu_ppc_quick_handoff_count = 0;
		return 1;
	}
	return 0;
}

void uae_ppc_mark_code_cache_dirty(void)
{
	qemu_ppc_jit_flush_pending.store(true, std::memory_order_relaxed);
}

/* QEMU PPC can execute direct-mapped shared RAM that the m68k patched outside
 * QEMU's softmmu. Use m68k cache flushes as the dirty signal and consume one
 * JIT/TLB flush at the next m68k->PPC handoff (#2114), instead of flushing on
 * every scheduler poll. Also while the m68k is halted: code it flushed just
 * before halting is what the PPC runs next, and a halted m68k cannot set the
 * flag again, so this costs one flush at most. */
static void request_qemu_ppc_jit_flush(void)
{
	if (!qemu_ppc_jit_flush_pending.load(std::memory_order_relaxed) || !using_qemu() || !impl.flush_jit) {
		return;
	}
	qemu_ppc_jit_flush_pending.store(false, std::memory_order_relaxed);
	impl.flush_jit();
}

enum PPCLockMethod {
	PPC_RELEASE_SPINLOCK,
	PPC_KEEP_SPINLOCK,
};

enum PPCLockStatus {
	PPC_NO_LOCK_NEEDED,
	PPC_LOCKED,
	PPC_LOCKED_WITHOUT_SPINLOCK,
};

static PPCLockStatus get_ppc_lock(PPCLockMethod method)
{
	if (!using_qemu() || !impl.in_cpu_thread || !impl.lock) {
		return PPC_NO_LOCK_NEEDED;
	}
	if (impl.in_cpu_thread()) {
		return PPC_NO_LOCK_NEEDED;
	} else if (method == PPC_RELEASE_SPINLOCK) {

		uae_ppc_spinlock_release();
		impl.lock(QEMU_UAE_LOCK_ACQUIRE);
		return PPC_LOCKED_WITHOUT_SPINLOCK;

	} else if (method == PPC_KEEP_SPINLOCK) {

		bool trylock_called = false;
		while (true) {
			if (ppc_spinlock_waiting.load(std::memory_order_relaxed)) {
				/* PPC CPU is waiting for the spinlock and the UAE side
				 * owns the spinlock - no additional locking needed */
				if (trylock_called) {
					impl.lock(QEMU_UAE_LOCK_TRYLOCK_CANCEL);
				}
				return PPC_NO_LOCK_NEEDED;
			}
			int error = impl.lock(QEMU_UAE_LOCK_TRYLOCK);
			if (error == 0) {
				/* Lock succeeded */
				return PPC_LOCKED;
			}
			trylock_called = true;
		}
	} else {
		write_log("?\n");
		return PPC_NO_LOCK_NEEDED;
	}
}

static void release_ppc_lock(PPCLockStatus status)
{
	if (!impl.lock) {
		return;
	}
	if (status == PPC_NO_LOCK_NEEDED) {
		return;
	} else if (status == PPC_LOCKED_WITHOUT_SPINLOCK) {
		impl.lock(QEMU_UAE_LOCK_RELEASE);
		uae_ppc_spinlock_get();
	} else if (status == PPC_LOCKED) {
		impl.lock(QEMU_UAE_LOCK_RELEASE);
	}
}

static bool wants_qemu(void)
{
	return currprefs.ppc_implementation == PPC_IMPLEMENTATION_AUTO ||
		currprefs.ppc_implementation == PPC_IMPLEMENTATION_QEMU;
}

static void initialize(void)
{
	static bool initialized = false;

	/* If QEMU could not be loaded (e.g. the plugin was not installed yet),
	 * try again once after a hard reset instead of staying on the dummy
	 * implementation for the rest of the session. The QEMU plugin itself is
	 * never unloaded: its threads live for the whole process. */
	if (ppc_implementation_loaded && !using_qemu() && !ppc_thread_running &&
		wants_qemu() && ppc_retry_implementation.exchange(false)) {
		ppc_implementation_loaded = false;
	}
	if (!ppc_implementation_loaded) {
		ppc_implementation_loaded = true;
		load_ppc_implementation();
	}

	if (initialized) {
		return;
	}
	initialized = true;

	uae_ppc_spinlock_create();
	/* Grab the lock for the first time. This lock will be released
	 * by the UAE emulation thread when the PPC CPU can do I/O. The lock
	 * lives for the whole process, like the QEMU plugin. */
	uae_ppc_spinlock_get();
}

static bool ppc_regions_mapped;

static void map_banks(void)
{
	if (impl.map_memory == NULL) {
		return;
	}
	/*
	 * Use NULL for memory to get callbacks for read/write. Use real
	 * memory address for direct access to RAM banks (looks like this
	 * is needed by JIT, or at least more work is needed on QEmu Side
	 * to allow all memory access to go via callbacks).
	 */

	PPCMemoryRegion regions[UAE_MEMORY_REGIONS_MAX];
	UaeMemoryMap map;
	map.num_regions = 0;
#ifdef DEBUGGER
	uae_memory_map(&map);
#else
	write_log(_T("PPC: no memory map available (built without DEBUGGER)\n"));
#endif

	for (int i = 0; i < map.num_regions; i++) {
		UaeMemoryRegion *r = &map.regions[i];
		PPCMemoryRegion *pr = &regions[i];
		pr->start = r->start;
		pr->size = r->size;
		pr->name = ua(r->name);
		pr->alias = r->alias;
		pr->memory = r->memory;
	}

	if (impl.in_cpu_thread && impl.in_cpu_thread() == false) {
		uae_ppc_spinlock_release();
	}
	impl.map_memory(regions, map.num_regions);
	ppc_regions_mapped = true;
	if (impl.in_cpu_thread && impl.in_cpu_thread() == false) {
		uae_ppc_spinlock_get();
	}

	for (int i = 0; i < map.num_regions; i++) {
		free(regions[i].name);
	}
}

static void set_and_wait_for_state(int state, int unlock)
{
	if (state == PPC_CPU_STATE_PAUSED) {
		if (ppc_paused)
			return;
		ppc_paused = true;
	} else if (state == PPC_CPU_STATE_RUNNING) {
		if (!ppc_paused)
			return;
		ppc_paused = false;
	} else {
		return;
	}
	if (using_qemu()) {
		if (impl.in_cpu_thread() == false) {
			uae_ppc_spinlock_release();
		}
		impl.set_state(state);
		if (impl.in_cpu_thread() == false) {
			uae_ppc_spinlock_get();
		}
	}
}

bool uae_self_is_ppc(void)
{
	if (ppc_state == PPC_STATE_INACTIVE)
		return false;
	return impl.in_cpu_thread && impl.in_cpu_thread();
}

void uae_ppc_wakeup_main(void)
{
	if (uae_self_is_ppc()) {
		sleep_cpu_wakeup();
	}
}

static void ppc_map_region(PPCMemoryRegion *r, bool dolock)
{
	if (dolock && impl.in_cpu_thread() == false) {
		/* map_memory will acquire the qemu global lock, so we must ensure
		* the PPC CPU can finish any I/O requests and release the lock. */
		uae_ppc_spinlock_release();
	}
	impl.map_memory(r, -1);
	if (dolock && impl.in_cpu_thread() == false) {
		uae_ppc_spinlock_get();
	}
	free((void*)r->name);
}

static void ppc_map_banks2(uae_u32 start, uae_u32 size, const TCHAR *name, void *addr, bool remove, bool direct, bool dolock)
{
	if (ppc_state == PPC_STATE_INACTIVE || !impl.map_memory)
		return;

	PPCMemoryRegion r;
	r.start = start;
	r.size = size;
	r.name = ua(name);
	r.alias = remove ? 0xffffffff : 0;
	r.memory = addr;

	if (r.start == rtarea_base && rtarea_base && direct) {
		// Map first half directly, it contains code only.
		// Second half has dynamic data, it must not be direct mapped.
		r.memory = rtarea_bank.baseaddr;
		r.size = RTAREA_DATAREGION;
		ppc_map_region(&r, dolock);
		r.start = start + RTAREA_DATAREGION;
		r.size = size - RTAREA_DATAREGION;
		r.name = ua(name);
		r.alias = remove ? 0xffffffff : 0;
		r.memory = NULL;
	} else if (r.start == uaeboard_base && uaeboard_base && direct) {
		// Opposite here, first half indirect, second half direct.
		r.memory = NULL;
		r.size = UAEBOARD_DATAREGION_START;
		ppc_map_region(&r, dolock);
		r.start = start + UAEBOARD_DATAREGION_START;
		r.size = UAEBOARD_DATAREGION_SIZE;
		r.name = ua(name);
		r.alias = remove ? 0xffffffff : 0;
		r.memory = uaeboard_bank.baseaddr + UAEBOARD_DATAREGION_START;
	}
	ppc_map_region(&r, dolock);
}
void ppc_map_banks(uae_u32 start, uae_u32 size, const TCHAR *name, void *addr, bool remove)
{
	ppc_map_banks2(start, size, name, addr, remove, true, true);
}

void ppc_remap_bank(uae_u32 start, uae_u32 size, const TCHAR *name, void *addr)
{
	if (ppc_state == PPC_STATE_INACTIVE || !impl.map_memory)
		return;

	if (impl.in_cpu_thread() == false) {
		uae_ppc_spinlock_release();
	}
	ppc_map_banks2(start, size, name, addr, true, false, false);
	ppc_map_banks2(start, size, name, addr, false, true, false);
	if (impl.in_cpu_thread() == false) {
		uae_ppc_spinlock_get();
	}

}

void uae_ppc_get_model(const TCHAR **model, uint32_t *hid1)
{
	if (currprefs.ppc_model[0]) {
		/* Override PPC CPU model. See qemu/target-ppc/cpu-models.c for
		 * a list of valid CPU model identifiers */
		*model = currprefs.ppc_model;
	} else {
		/* Set default CPU model based on accelerator board */
		if (ISCPUBOARD(BOARD_BLIZZARD, BOARD_BLIZZARD_SUB_PPC)) {
			*model = _T("603ev");
		} else {
			*model = _T("604e");
		}
	}
	if (ISCPUBOARD(BOARD_BLIZZARD, BOARD_BLIZZARD_SUB_PPC)) {
		*hid1 = 0xc0000000; // 4x
	} else {
		*hid1 = 0xa0000000; // 4x
	}
}

static TCHAR qemu_loaded_model[MAX_DPATH];

void uae_ppc_set_loaded_model(const TCHAR *model)
{
	_tcsncpy(qemu_loaded_model, model, MAX_DPATH - 1);
}

/* The plugin creates its CPU once per process, so the model is fixed at the
 * first load, but ppc_cpu_init() stores HID1 before that check and reset
 * applies it: calling it again keeps HID1 matched to the current board. */
static void refresh_qemu_model(void)
{
	const TCHAR *model;
	uint32_t hid1;
	uae_ppc_get_model(&model, &hid1);
	if (qemu_loaded_model[0] && _tcsicmp(qemu_loaded_model, model))
		write_log(_T("PPC: model %s needs a restart, %s stays in use\n"), model, qemu_loaded_model);
	char *model_s = ua(model);
	impl.init(model_s, hid1);
	free(model_s);
}

static void uae_ppc_cpu_reset(void)
{
	TRACE(_T("uae_ppc_cpu_reset\n"));

	initialize();

	/* Map memory and I/O banks (for QEmu PPC implementation) */
	map_banks();

	if (using_qemu()) {
		refresh_qemu_model();
		impl.reset();
		qemu_ppc_jit_flush_pending.store(true, std::memory_order_relaxed);
	}

	ppc_cpu_lock_state = 0;
	ppc_state = PPC_STATE_ACTIVE;
}

static int ppc_thread(void *v)
{
	if (using_qemu()) {
		write_log(_T("PPC: Warning - ppc_thread started with QEMU impl\n"));
	} else {
		uae_ppc_cpu_reset();
		impl.run_continuous();

		if (ppc_state == PPC_STATE_ACTIVE)
			ppc_state = PPC_STATE_STOP;
		write_log(_T("ppc_cpu_run() exited.\n"));
		ppc_thread_running = false;
	}
	return 0;
}

void uae_ppc_execute_check(void)
{
	if (ppc_spinlock_waiting.load(std::memory_order_relaxed)) {
		uae_ppc_spinlock_release();
		uae_ppc_spinlock_get();
	}
}

void uae_ppc_execute_quick()
{
	uae_ppc_spinlock_release();
	const int sleep_ms = qemu_ppc_quick_handoff_sleep_ms();
	if (sleep_ms > 0) {
		sleep_millis_main(sleep_ms);
	} else {
		// PPC idle disabled: keep polling, but let other threads use the core.
		std::this_thread::yield();
	}
	uae_ppc_spinlock_get();
}

STATIC_INLINE bool spinlock_pre(uaecptr addr)
{
	addrbank *ab = &get_mem_bank(addr);
	if ((ab->flags & ABFLAG_THREADSAFE) == 0) {
		sleep_cpu_wakeup();
		uae_ppc_spinlock_get();
		return true;
	}
	return false;
}

STATIC_INLINE void spinlock_post(bool locked)
{
	if (locked)
		uae_ppc_spinlock_release();
}

static bool is_intena_or_intreq(uint32_t addr)
{
	const int reg = addr & 0x1fe;
	return reg == 0x09a || reg == 0x09c;
}

/* Does this write set (SET/CLR bit 15) bits in INTENA or INTREQ? A long write
 * covers two registers; a byte write's bit 7 becomes the SET/CLR bit (custom
 * byte writes are duplicated into both halves of the word). */
static bool ppc_write_sets_interrupt_bits(uint32_t addr, uint32_t data, int size)
{
	switch (size) {
	case 4:
		return (is_intena_or_intreq(addr) && (data & 0x80000000)) ||
			(is_intena_or_intreq(addr + 2) && (data & 0x8000));
	case 2:
		return is_intena_or_intreq(addr) && (data & 0x8000);
	case 1:
		return is_intena_or_intreq(addr) && (data & 0x80);
	}
	return false;
}

bool UAECALL uae_ppc_io_mem_write(uint32_t addr, uint32_t data, int size)
{
	bool locked = false;

#if PPC_ACCESS_LOG > 0 && PPC_ACCESS_LOG < 2
	if (!valid_address(addr, size)) {
		if (addr >= PPC_DEBUG_ADDR_FROM && addr < PPC_DEBUG_ADDR_TO)
			write_log(_T("PPC io write %08x = %08x %d\n"), addr, data, size);
	}
#endif

	locked = spinlock_pre(addr);
	switch (size)
	{
	case 4:
		put_long(addr, data);
		break;
	case 2:
		put_word(addr, data);
		break;
	case 1:
		put_byte(addr, data);
		break;
	}

	if (addr >= 0xdff000 && addr < 0xe00000 && ppc_write_sets_interrupt_bits(addr, data, size)) {
		// possible interrupt change:
		// make sure M68K thread reacts to it ASAP.
		atomic_or(&uae_int_requested, 0x010000);
	}

	spinlock_post(locked);

#if PPC_ACCESS_LOG >= 2
	write_log(_T("PPC write %08x = %08x %d\n"), addr, data, size);
#endif

	return true;
}

bool UAECALL uae_ppc_io_mem_read(uint32_t addr, uint32_t *data, int size)
{
	uint32_t v = 0;
	bool locked = false;

	if (size == 2 && (addr & 1) == 0 && addr >= 0xdff000 && addr < 0xe00000) {
		// Lock-free shortcuts for common registers. Byte, long and odd
		// accesses take the normal path so they get the right bytes.
		switch (addr & 0x1fe) {
			case 0x01c: // INTENAR
			*data = intena & 0x7fff;
			return true;
			case 0x01e: // INTREQR
			*data = intreq & 0x7fff;
			return true;
		}
	}

	locked = spinlock_pre(addr);
	switch (size)
	{
	case 4:
		v = get_long(addr);
		break;
	case 2:
		v = get_word(addr);
		break;
	case 1:
		v = get_byte(addr);
		break;
	}
	*data = v;
	spinlock_post(locked);

#if PPC_ACCESS_LOG > 0 && PPC_ACCESS_LOG < 2
	if (!valid_address(addr, size)) {
		if (addr >= PPC_DEBUG_ADDR_FROM && addr < PPC_DEBUG_ADDR_TO && addr != 0xdff006)
			write_log(_T("PPC io read %08x=%08x %d\n"), addr, v, size);
	}
#endif
#if PPC_ACCESS_LOG >= 2
	if (addr < 0xb00000 || addr > 0xc00000)
		write_log(_T("PPC read %08x=%08x %d\n"), addr, v, size);
#endif
	return true;
}

bool UAECALL uae_ppc_io_mem_write64(uint32_t addr, uint64_t data)
{
	bool locked = false;

	locked = spinlock_pre(addr);
	put_long(addr + 0, data >> 32);
	put_long(addr + 4, data & 0xffffffff);
	spinlock_post(locked);

#if PPC_ACCESS_LOG >= 2
	write_log(_T("PPC mem write64 %08x = %08llx\n"), addr, data);
#endif

	return true;
}

bool UAECALL uae_ppc_io_mem_read64(uint32_t addr, uint64_t *data)
{
	bool locked = false;
	uint32_t v1, v2;

	locked = spinlock_pre(addr);
	v1 = get_long(addr + 0);
	v2 = get_long(addr + 4);
	*data = ((uint64_t)v1 << 32) | v2;
	spinlock_post(locked);

#if PPC_ACCESS_LOG >= 2
	write_log(_T("PPC mem read64 %08x = %08llx\n"), addr, *data);
#endif

	return true;
}

void uae_ppc_cpu_stop(void)
{
	if (ppc_state == PPC_STATE_INACTIVE)
		return;
	TRACE(_T("uae_ppc_cpu_stop %d %d\n"), ppc_thread_running.load() ? 1 : 0, ppc_state);
	if (using_qemu()) {
		write_log(_T("PPC: Stopping...\n"));
		set_and_wait_for_state(PPC_CPU_STATE_PAUSED, 1);
		write_log(_T("PPC: Stopped\n"));
	}
	ppc_state = PPC_STATE_INACTIVE;
}

void uae_ppc_cpu_reboot(void)
{
	TRACE(_T("uae_ppc_cpu_reboot\n"));

	initialize();

	if (!ppc_thread_running) {
		write_log(_T("Starting PPC thread.\n"));
		ppc_thread_running = true;
		if (using_qemu()) {
			uae_ppc_cpu_reset();
			// ppc_paused is false here, so set_and_wait_for_state()
			// would do nothing. Same locking as it uses, though.
			uae_ppc_spinlock_release();
			impl.set_state(PPC_CPU_STATE_RUNNING);
			uae_ppc_spinlock_get();
		} else {
			uae_start_thread(NULL, ppc_thread, NULL, NULL);
		}
	} else if (using_qemu()) {
		write_log(_T("PPC: Thread already running, resetting\n"));
		uae_ppc_cpu_reset();
		set_and_wait_for_state(PPC_CPU_STATE_RUNNING, 1);
	}
}

void uae_ppc_reset(bool hardreset)
{
	if (!currprefs.ppc_mode)
		return;
	TRACE(_T("uae_ppc_reset hardreset=%d\n"), hardreset);
	if (using_qemu()) {
	    set_and_wait_for_state(PPC_CPU_STATE_PAUSED, 1);
	}
	ppc_state = PPC_STATE_INACTIVE;
	if (hardreset)
		ppc_retry_implementation = true;
}

void uae_ppc_free(void)
{
	uae_ppc_cpu_stop();
	// uae_ppc_reset() may already have left the state inactive: the
	// regions still point at memory that is about to be freed.
	if (ppc_regions_mapped && impl.map_memory) {
		ppc_regions_mapped = false;
		const bool unlock = impl.in_cpu_thread() == false;
		if (unlock)
			uae_ppc_spinlock_release();
		impl.map_memory(NULL, 0);
		if (unlock)
			uae_ppc_spinlock_get();
	}
}

void uae_ppc_cpu_lock(void)
{
	// When called, the lock was already set by the other CPU. Only the
	// m68k side of the CSIII lock handshake is emulated: a PPC that loses
	// the race is not stalled.
	ppc_cpu_lock_state = 1;
}

bool uae_ppc_cpu_unlock(void)
{
	if (!ppc_cpu_lock_state)
		return true;
	ppc_cpu_lock_state = 0;
	return false;
}


void uae_ppc_interrupt(const std::atomic<bool>& active)
{
	if (!using_qemu() || !impl.external_interrupt) {
		return;
	}

	PPCLockStatus status = get_ppc_lock(PPC_RELEASE_SPINLOCK);
	// The PPC may have changed the line while we were acquiring its lock.
	impl.external_interrupt(active.load());
	release_ppc_lock(status);
}

void uae_ppc_pause(int pause)
{
	if (ppc_state == PPC_STATE_INACTIVE)
		return;
	// FIXME: assert(uae_is_emulation_thread())
	if (using_qemu()) {
		if (pause) {
			set_and_wait_for_state(PPC_CPU_STATE_PAUSED, 1);
		} else {
			set_and_wait_for_state(PPC_CPU_STATE_RUNNING, 1);
		}
	}
}
