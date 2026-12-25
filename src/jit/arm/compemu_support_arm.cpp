/*
 * compiler/compemu_support.cpp - Core dynamic translation engine
 *
 * Copyright (c) 2001-2009 Milan Jurik of ARAnyM dev team (see AUTHORS)
 * 
 * Inspired by Christian Bauer's Basilisk II
 *
 * This file is part of the ARAnyM project which builds a new and powerful
 * TOS/FreeMiNT compatible virtual machine running on almost any hardware.
 *
 * JIT compiler m68k -> ARM
 *
 * Original 68040 JIT compiler for UAE, copyright 2000-2002 Bernd Meyer
 * Adaptation for Basilisk II and improvements, copyright 2000-2004 Gwenole Beauchesne
 * Portions related to CPU detection come from linux/arch/i386/kernel/setup.c
 *
 * ARAnyM is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * ARAnyM is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with ARAnyM; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#include "sysdeps.h"

#include <math.h>
#if defined(CPU_AARCH64) && !defined(_WIN32)
#include <sys/mman.h>
#endif
#if defined(CPU_AARCH64) && defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifdef JIT_DEBUG_MEM_CORRUPTION
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <errno.h>
#include <dlfcn.h>
#endif

#include "sysconfig.h"
#include "sysdeps.h"

#if defined(JIT)

#include "options.h"
#include "events.h"
#include "include/memory.h"
#include "newcpu.h"
#include "comptbl_arm.h"
#include "compemu_arm.h"
#include "jit/jit_checksum.h"
#include "jit/jit_trap_policy.h"
#include <SDL3/SDL.h>

/* ARM64 JIT is PIE-compatible: it uses register-indirect addressing
 * (R_MEMSTART/R15) rather than PC-relative globals, so code placement
 * relative to .data does not matter. */

#ifdef __MACH__
// Needed for sys_cache_invalidate to on the JIT space region, Mac OS X specific
#include <libkern/OSCacheControl.h>
#endif

#include "uae/vm.h"
#define VM_PAGE_READ UAE_VM_READ
#define VM_PAGE_WRITE UAE_VM_WRITE
#define VM_PAGE_EXECUTE UAE_VM_EXECUTE
#define VM_MAP_FAILED UAE_VM_ALLOC_FAILED
#define VM_MAP_DEFAULT 1
#define VM_MAP_32BIT 1
#define vm_protect(address, size, protect) uae_vm_protect(address, size, protect)
#define vm_release(address, size) uae_vm_free(address, size)

static inline void *vm_acquire(uae_u32 size, int options = VM_MAP_DEFAULT)
{
	assert(options == (VM_MAP_DEFAULT | VM_MAP_32BIT));
	int flags = UAE_VM_32BIT;
	/* ARM64 JIT is 64-bit clean: metadata pools don't need low 4GB. */
	flags = 0;
	return uae_vm_alloc(size, flags, UAE_VM_READ_WRITE);
}

static inline void* vm_acquire_code(uae_u32 size, int options = VM_MAP_DEFAULT)
{
	assert(options == (VM_MAP_DEFAULT | VM_MAP_32BIT));
	int flags = UAE_VM_32BIT;
	int protect = UAE_VM_READ_WRITE;
#if defined(__APPLE__)
	/* On macOS ARM64, MAP_JIT mappings may not be placeable below 4GB.
	 * Allow normal placement and rely on ARM64 codegen's 64-bit pointers. */
	flags = UAE_VM_JIT;
#else
	/* ARM64 JIT is 64-bit pointer clean — no need for 32-bit constraint.
	 * On Android, the 32-bit scan loop would iterate ~460K times because
	 * natmem is placed well above 4GB by the kernel. */
	flags = 0;
#endif
	/* All ARM64: code memory must be executable from allocation time.
	 * On Android, SELinux may deny mprotect(PROT_EXEC) on non-exec pages. */
	protect = UAE_VM_READ_WRITE_EXECUTE;
	return uae_vm_alloc(size, flags, protect);
}

#define UNUSED(x)
#define PRINT_PTR "%016llx"

#define jit_log(format, ...) \
  write_log("JIT: " format "\n", ##__VA_ARGS__);
#define jit_log2(format, ...)

/* Not used on ARM64; R_MEMSTART (x27) holds full 64-bit natmem_offset */
#define MEMBaseDiff ((uae_u32)0)

#ifdef NATMEM_OFFSET
#define FIXED_ADDRESSING 1
#endif

// %%% BRIAN KING WAS HERE %%%
extern bool canbang;

#include "../compemu_prefs.cpp"

#define uint32 uae_u32
#define uint8 uae_u8


static inline int distrust_check(int value)
{
#ifdef JIT_ALWAYS_DISTRUST
    return 1;
#else
    int distrust = value;
#ifdef FSUAE
    switch (value) {
    case 0: distrust = 0; break;
    case 1: distrust = 1; break;
    case 2: distrust = ((start_pc & 0xF80000) == 0xF80000); break;
    case 3: distrust = !have_done_picasso; break;
    default: abort();
    }
#endif
    return distrust;
#endif
}

static inline int distrust_byte(void)
{
    return distrust_check(currprefs.comptrustbyte);
}

static inline int distrust_word(void)
{
    return distrust_check(currprefs.comptrustword);
}

static inline int distrust_long(void)
{
    return distrust_check(currprefs.comptrustlong);
}

static inline int distrust_addr(void)
{
    return distrust_check(currprefs.comptrustnaddr);
}

bool jit_distrust_size(int sz)
{
    if (sz == 0) return distrust_byte() != 0;
    if (sz == 1) return distrust_word() != 0;
    return distrust_long() != 0;
}

// An S_N_ADDR bank needs no global fallback: the trace marks the instructions
// that reach it (special_mem), a later access from direct code faults, is
// replayed and retranslates the block. Only MOVEM and MOVE16 stay on helpers.
static inline bool jit_use_compile_fallbacks(void)
{
    return jit_n_addr_bank_unsafe;
}

static inline bool jit_opcode_needs_compile_fallback(uae_u32 opcode)
{
    switch (table68k[opcode].mnemo) {
        case i_MVMEL:
        case i_MVMLE:
        case i_MOVE16:
            return true;
        default:
            return false;
    }
}

//#if DEBUG
//#define PROFILE_COMPILE_TIME        1
//#endif
//#define PROFILE_UNTRANSLATED_INSNS    1

#ifdef JIT_DEBUG
#undef abort
#define abort() do { \
  fprintf(stderr, "Abort in file %s at line %d\n", __FILE__, __LINE__); \
  SDL_Quit();  \
  exit(EXIT_FAILURE); \
} while (0)
#endif

#ifdef RECORD_REGISTER_USAGE
static uint64 reg_count[16];
static uint64 reg_count_local[16];

static int reg_count_compare(const void* ap, const void* bp)
{
    const int a = *((int*)ap);
    const int b = *((int*)bp);
    return reg_count[b] - reg_count[a];
}
#endif

#ifdef PROFILE_COMPILE_TIME
#include <time.h>
static uae_u32 compile_count    = 0;
static clock_t compile_time     = 0;
static clock_t emul_start_time  = 0;
static clock_t emul_end_time    = 0;
#endif

#ifdef PROFILE_UNTRANSLATED_INSNS
static const int untranslated_top_ten = 50;
static uae_u32 raw_cputbl_count[65536] = { 0, };
static uae_u16 opcode_nums[65536];


static int __cdecl untranslated_compfn(const void* e1, const void* e2)
{
    int v1 = *(const uae_u16*)e1;
    int v2 = *(const uae_u16*)e2;
    return (int)raw_cputbl_count[v2] - (int)raw_cputbl_count[v1];
}
#endif

static compop_func *compfunctbl[65536];
static compop_func *nfcompfunctbl[65536];
#ifdef NOFLAGS_SUPPORT_GENCOMP
static cpuop_func* nfcpufunctbl[65536];
#endif

uae_u8* comp_pc_p;

// gb-- Extra data for Basilisk II/JIT
#define follow_const_jumps (currprefs.comp_constjump != 0)

static uae_u32 cache_size = 0;            // Size of total cache allocated for compiled blocks
static uae_u32 current_cache_size   = 0;  // Cache grows upwards: how much has been consumed already
#ifdef USE_JIT_FPU
/* build_comp() runs before the FPU reset selects the core: from the settings,
 * not jit_fpu_enabled(). The exact core's FPU instructions compile to calls
 * into it whether the JIT FPU is on or not; comp_fpp_opp() picks native or
 * calls when it compiles, after the core is selected. */
#define avoid_fpu (!currprefs.fpu_model || (!currprefs.compfpu && !fpu_exact_wanted()))
#define lazy_flush (!currprefs.comp_hardflush)
#else
#define avoid_fpu (true)
#define lazy_flush (true)
#endif
static bool		have_cmov = false;	// target has CMOV instructions ?
static bool		have_rat_stall = true;	// target has partial register stalls ?
const bool		tune_alignment = true;	// Tune code alignments for running CPU ?
const bool		tune_nop_fillers = true;	// Tune no-op fillers for architecture
static bool		setzflg_uses_bsf = false;	// setzflg virtual instruction can use native BSF instruction correctly?
static int		align_loops = 32;	// Align the start of loops
static int		align_jumps = 32;	// Align the start of jumps
static int		optcount[10] = {
#ifdef UAE
    4,		// How often a block has to be executed before it is translated
#else
    10,		// How often a block has to be executed before it is translated
#endif
    0,		// How often to use naive translation
    0, 0, 0, 0,
    -1, -1, -1, -1
};

op_properties prop[65536];

#ifdef AMIBERRY
bool may_raise_exception = false;
static bool flags_carry_inverted = false;
static bool disasm_this = false;
#endif

static inline bool is_const_jump(uae_u32 opcode)
{
    return (prop[opcode].cflow == fl_const_jump);
}

static inline unsigned int cft_map(unsigned int f)
{
#ifdef UAE
#if !defined(HAVE_GET_WORD_UNSWAPPED)
    return f;
#else
    return do_byteswap_16(f);
#endif
#else
#if !defined(HAVE_GET_WORD_UNSWAPPED) || defined(FULLMMU)
    return f;
#else
    return ((f >> 8) & 255) | ((f & 255) << 8);
#endif
#endif
}

uae_u8* start_pc_p;
uae_u32 start_pc;
uintptr current_block_pc_p;
static uintptr current_block_start_target;
uae_u32 needed_flags;
static uintptr next_pc_p;
static uintptr taken_pc_p;
static int     branch_cc;
static int redo_current_block;

#ifdef UAE
int segvcount = 0;
#endif
uae_u8* current_compile_p = NULL;
static uae_u8* max_compile_start;
uae_u8* compiled_code = NULL;
static uae_s32 reg_alloc_run;
const int POPALLSPACE_SIZE = 4096; /* That should be enough space */
uae_u8* popallspace = NULL;

/* On ARM64, popallspace and JIT cache are allocated as one contiguous
 * block to guarantee the cache is within ARM64 B/BL branch range
 * (+-128 MB) of popallspace. Separate allocations may be scattered
 * too far apart by the kernel's mmap placement. */
static size_t popall_combined_alloc_size = 0;
static uint8 *popall_combined_cache_start = NULL;
static uint32 popall_combined_cache_kb = 0;

void* pushall_call_handler = NULL;
static void* popall_do_nothing = NULL;
static void* popall_exec_nostats = NULL;
static void* popall_execute_normal = NULL;
static void* popall_cache_miss = NULL;
static void* popall_recompile_block = NULL;
static void* popall_check_checksum = NULL;

#ifdef AMIBERRY
static void* popall_exec_nostats_setpc = NULL;
static void* popall_execute_normal_setpc = NULL;
static void* popall_check_checksum_setpc = NULL;
static void* popall_execute_exception = NULL;
static void* popall_indirect_jmp = NULL;
static void* popall_fpu_mode_recompile = NULL;
bool jit_fpu_exact_block;
bool jit_fpu_single_block;
bool jit_fpu_host_flags;
bool jit_fpu_host_settle;
bool jit_fpu_loop_ok;
/* the FPU JIT mode of the block being compiled (fpu_chain), -2: not an FPU
   block */
static int jit_fpu_chain_mode;
#endif

/* The 68k only ever executes from even addresses. So right now, we
 * waste half the entries in this array
 * UPDATE: We now use those entries to store the start of the linked
 * lists that we maintain for each hash result.
 */
static cacheline cache_tags[TAGSIZE];
static int cache_enabled = 0;
static blockinfo* hold_bi[MAX_HOLD_BI];
blockinfo* active;
blockinfo* dormant;

static void disable_jit_runtime(const char* reason)
{
	jit_log("JIT disabled: %s", reason);
	currprefs.cachesize = 0;
	changed_prefs.cachesize = 0;
	cache_size = 0;
	cache_enabled = 0;
}

#ifdef NOFLAGS_SUPPORT_GENCOMP
/* 68040 */
extern const struct cputbl op_smalltbl_0[];
#endif
extern const struct comptbl op_smalltbl_0_comp_nf[];
extern const struct comptbl op_smalltbl_0_comp_ff[];

static void flush_icache_hard(int);
static void flush_icache_lazy(int);
static void flush_icache_none(int);

#ifdef JIT_DEBUG_MEM_CORRUPTION
// JIT Page 0 DMA Guard
// Protects the first 4KB of Amiga memory (natmem page 0) from corruption
// caused by blitter DMA during Kickstart initialization.
//
// Root cause: Kickstart ROM programs the blitter to clear M68k addresses
// 0x004-0x01B (exception vectors 1-6) during init. With JIT's asynchronous
// blitter, this DMA fires BETWEEN JIT blocks, creating a window where
// exception vectors are zeroed. If an exception fires during this window,
// the CPU jumps to address 0, causing illegal instruction cascades.
//
// Fix: After the first vec2 (Bus Error vector) change — which signals that
// exec library init is replacing ROM handlers — we snapshot the entire first
// page and protect it with mprotect(PROT_READ). All writes trigger SIGSEGV,
// which uses BRK single-step to allow each write through individually.
// After each write completes (SIGTRAP from BRK):
//   - DMA writes (from blitter C code): restored from shadow
//   - CPU writes (from JIT compiled code): shadow updated with new value
// Exception_normal() also has a safety net guard using vector shadows.

// Vec2 tracking — detect when exec library init changes vectors, to arm protection
static uae_u32 jit_dbg_vec2_last = 0;

// Signal handler saved state
static struct sigaction jit_dbg_old_sigaction;
static struct sigaction jit_dbg_old_sigtrap_action;
static volatile int jit_dbg_vec2_page_protected = 0;
static volatile int jit_dbg_vec2_trap_armed = 0;

// BRK single-step state
static volatile uint32_t jit_dbg_saved_next_insn = 0;
static volatile uint32_t *jit_dbg_saved_next_insn_addr = NULL;
static volatile int jit_dbg_brk_step_count = 0;
#define JIT_DBG_BRK_IMM 0xD42EEEE0  // BRK #0x7777

// SIGSEGV→SIGTRAP communication
static volatile uae_u32 jit_dbg_last_write_m68k_addr = 0xFFFFFFFF;
static volatile uae_u64 jit_dbg_last_write_arm64_pc = 0;
static volatile int jit_dbg_vec2_sigsegv_count = 0;

// Full-page shadow (4KB) — initialized when protection is armed
static uae_u8 jit_page0_shadow[4096];
static int jit_page0_shadow_valid = 0;
static int jit_dbg_page0_restore_count = 0;
static int jit_dbg_vec_restore_count = 0;
static int jit_dbg_vec2_write_count = 0;

// Vector shadow for Exception_normal() safety net (M68k big-endian format)
#define JIT_VEC_SHADOW_COUNT 7
uae_u32 jit_vec_shadow[JIT_VEC_SHADOW_COUNT] = {0};


// v36: SIGTRAP handler for BRK single-step.
// When a non-vec2 store to the protected natmem page triggers SIGSEGV, the
// SIGSEGV handler inserts a BRK at the next instruction (PC+4) and unprotects
// the page. The faulting store executes, then hits BRK which fires SIGTRAP.
// This handler restores the original instruction and immediately re-protects
// the natmem page, eliminating the gap where vec2 corruption could slip through.
static void jit_dbg_vec2_sigtrap_handler(int sig, siginfo_t *si, void *ctx_raw)
{
    ucontext_t *uc = (ucontext_t*)ctx_raw;
    unsigned long long trap_pc = uc->uc_mcontext.pc;

    // Check if this is our BRK — the PC should point to our saved address
    if (jit_dbg_saved_next_insn_addr != NULL &&
        trap_pc == (unsigned long long)(uintptr_t)jit_dbg_saved_next_insn_addr)
    {
        jit_dbg_brk_step_count++;

        // Restore the original instruction that was replaced by BRK
        // First ensure the code page is writable
        uintptr_t code_page = (uintptr_t)jit_dbg_saved_next_insn_addr & ~0xFFFUL;
        mprotect((void*)code_page, 4096, PROT_READ | PROT_WRITE | PROT_EXEC);

        *(volatile uint32_t*)jit_dbg_saved_next_insn_addr = jit_dbg_saved_next_insn;
        __builtin___clear_cache(
            (char*)jit_dbg_saved_next_insn_addr,
            (char*)(jit_dbg_saved_next_insn_addr + 1));

        jit_dbg_saved_next_insn_addr = NULL;

        // v43: Full-page shadow restore/update after writes to page 0.
        // v42 only protected vectors 1-6 (0x004-0x01B). v43 protects the
        // entire 4KB page, catching DMA writes to FPU vectors (0x0c0-0x0d8),
        // OS data (0x5d0+), and any other low-memory locations.
        //   - DMA writes (ARM64 PC outside JIT cache): restore from shadow
        //   - CPU writes (ARM64 PC inside JIT cache): update shadow
        // The page is still unprotected here, so we can read/write natmem freely.
        {
            uae_u32 wr_addr = jit_dbg_last_write_m68k_addr;
            if (wr_addr < 4096 && jit_page0_shadow_valid) {
                uae_u64 wr_pc = jit_dbg_last_write_arm64_pc;
                // JIT code cache: compiled_code .. current_compile_p
                // If the write came from outside this range, it's DMA → restore
                int from_jit = (compiled_code != NULL &&
                    wr_pc >= (uae_u64)(uintptr_t)compiled_code &&
                    wr_pc < (uae_u64)(uintptr_t)current_compile_p);

                // Align to 4-byte boundary for the restore/update
                uae_u32 aligned_addr = wr_addr & ~3u;

                if (!from_jit) {
                    // DMA write — restore from shadow (undo the corruption)
                    uae_u32 shadow_val = *(uae_u32*)(jit_page0_shadow + aligned_addr);
                    *(volatile uae_u32*)(natmem_offset + aligned_addr) = shadow_val;
                    jit_dbg_page0_restore_count++;

                    // Also update jit_vec_shadow if this was a vector address (safety net)
                    int vec_nr = aligned_addr / 4;
                    if (vec_nr >= 1 && vec_nr <= 6) {
                        jit_dbg_vec_restore_count++;
                    }

                    if (jit_dbg_page0_restore_count <= 30 ||
                        (jit_dbg_page0_restore_count <= 300 && jit_dbg_page0_restore_count % 10 == 0) ||
                        (jit_dbg_page0_restore_count % 500 == 0)) {
                        write_log("JIT_VEC v43: page0 M68k 0x%03x restored from shadow "
                            "after DMA write #%d (ARM64 PC=0x%016llx)\n",
                            aligned_addr, jit_dbg_page0_restore_count,
                            (unsigned long long)wr_pc);
                    }
                } else {
                    // CPU write (from JIT cache) — update shadow with new value
                    uae_u32 new_val = *(volatile uae_u32*)(natmem_offset + aligned_addr);
                    *(uae_u32*)(jit_page0_shadow + aligned_addr) = new_val;

                    // Also update jit_vec_shadow for vectors (Exception_normal safety net)
                    int vec_nr = aligned_addr / 4;
                    if (vec_nr >= 1 && vec_nr <= 6) {
                        uae_u32 m68k_val = do_byteswap_32(new_val);
                        if (m68k_val != 0) {
                            jit_vec_shadow[vec_nr] = m68k_val;
                        }
                    }
                }
            }
            jit_dbg_last_write_m68k_addr = 0xFFFFFFFF;  // Reset for next write
        }

        // Re-protect the natmem page IMMEDIATELY — this is the key improvement.
        // The page was only unprotected for exactly ONE instruction (the faulting store).
        unsigned long page_base = (unsigned long)natmem_offset & ~0xFFFUL;
        mprotect((void*)page_base, 4096, PROT_READ);
        jit_dbg_vec2_page_protected = 1;

        // Log periodic stats
        if (jit_dbg_brk_step_count <= 10 ||
            (jit_dbg_brk_step_count <= 100 && jit_dbg_brk_step_count % 10 == 0) ||
            (jit_dbg_brk_step_count % 500 == 0)) {
            write_log("JIT_VEC v36:BRK step #%d completed, page re-protected.\n",
                jit_dbg_brk_step_count);
        }

        // Return — CPU re-executes at PC, which now has the restored original instruction
        return;
    }

    // Not our BRK — chain to original SIGTRAP handler
    if (jit_dbg_old_sigtrap_action.sa_flags & SA_SIGINFO) {
        jit_dbg_old_sigtrap_action.sa_sigaction(sig, si, ctx_raw);
    } else if (jit_dbg_old_sigtrap_action.sa_handler != SIG_DFL &&
               jit_dbg_old_sigtrap_action.sa_handler != SIG_IGN) {
        jit_dbg_old_sigtrap_action.sa_handler(sig);
    } else {
        // Default action for SIGTRAP is to terminate — but only if not ours
        write_log("JIT_VEC v36:WARNING: unexpected SIGTRAP at PC=0x%016llx (not our BRK)\n",
            trap_pc);
        // Don't terminate — just return and hope for the best
    }
}

// v36: SIGSEGV handler for mprotect-based vec2 write trap.
// When the first page of natmem is read-only, any write triggers this handler.
// If the write targets the vec2 area (M68k 0x008-0x00b), we dump the ARM64 PC
// and all registers — this identifies the EXACT JIT-compiled instruction responsible.
// For non-vec2 writes: uses BRK single-step to keep the page protected.
static void jit_dbg_vec2_sigsegv_handler(int sig, siginfo_t *si, void *ctx_raw)
{
    uae_u8 *fault_addr = (uae_u8*)si->si_addr;

    // Check if fault is in our protected page
    unsigned long page_base = (unsigned long)natmem_offset & ~0xFFFUL;
    if ((unsigned long)fault_addr < page_base ||
        (unsigned long)fault_addr >= page_base + 4096) {
        // Not our fault — chain to original handler
        if (jit_dbg_old_sigaction.sa_flags & SA_SIGINFO) {
            jit_dbg_old_sigaction.sa_sigaction(sig, si, ctx_raw);
        } else if (jit_dbg_old_sigaction.sa_handler != SIG_DFL &&
                   jit_dbg_old_sigaction.sa_handler != SIG_IGN) {
            jit_dbg_old_sigaction.sa_handler(sig);
        } else {
            signal(SIGSEGV, SIG_DFL);
            raise(SIGSEGV);
        }
        return;
    }

    ucontext_t *uc = (ucontext_t*)ctx_raw;
    unsigned long long arm64_pc = uc->uc_mcontext.pc;
    uae_u32 m68k_addr = (uae_u32)(fault_addr - natmem_offset);

    jit_dbg_vec2_sigsegv_count++;

    // v42: Save write info for SIGTRAP handler (immediate vector restore)
    jit_dbg_last_write_m68k_addr = m68k_addr;
    jit_dbg_last_write_arm64_pc = arm64_pc;

    // Unprotect the page so the write can complete and we can log
    mprotect((void*)page_base, 4096, PROT_READ | PROT_WRITE);
    jit_dbg_vec2_page_protected = 0;

    // Check if this write targets the vector table area (M68k 0x004-0x01b)
    // v41: expanded from vec2-only (0x008-0x00b) to full blitter-cleared range.
    // Vectors 1-6 all get corrupted by blitter DMA during Kickstart init.
    if (m68k_addr >= 0x004 && m68k_addr <= 0x01b) {
        jit_dbg_vec2_write_count++;
        if (jit_dbg_vec2_write_count <= 20 ||
            (jit_dbg_vec2_write_count <= 200 && jit_dbg_vec2_write_count % 10 == 0) ||
            (jit_dbg_vec2_write_count % 100 == 0)) {
            int vec_nr = m68k_addr / 4;
            write_log("JIT_VEC v41: vector DMA write #%d: vec%d M68k 0x%03x, "
                "ARM64 PC=0x%016llx, val=0x%04llx (BRK step)\n",
                jit_dbg_vec2_write_count, vec_nr, m68k_addr, arm64_pc,
                (unsigned long long)uc->uc_mcontext.regs[1]);
        }
        // Fall through to BRK single-step below (same path as non-vector writes)
    }

    // BRK single-step for ALL writes (vec2 and non-vec2).
    // Strategy: insert BRK at next instruction (PC+4), return.
    // Faulting store re-executes (succeeds), then hits BRK -> SIGTRAP handler
    // immediately re-protects the page. Page is unprotected for exactly ONE insn.

    if (jit_dbg_vec2_sigsegv_count <= 30 ||
        (jit_dbg_vec2_sigsegv_count <= 300 && jit_dbg_vec2_sigsegv_count % 10 == 0) ||
        (jit_dbg_vec2_sigsegv_count % 500 == 0)) {
        write_log("JIT_VEC v36:page write #%d: M68k 0x%03x ARM64_PC=0x%016llx (BRK step)\n",
            jit_dbg_vec2_sigsegv_count, m68k_addr, arm64_pc);
    }

    // Safety check: if a previous BRK is still pending, something went wrong.
    // Fall back to unprotect-and-return (v35 behavior) for safety.
    if (jit_dbg_saved_next_insn_addr != NULL) {
        write_log("JIT_VEC v36:WARNING: previous BRK still pending at %p! "
            "Falling back to unprotect-and-return.\n",
            (void*)jit_dbg_saved_next_insn_addr);
        // Page is already unprotected (we did it at line 684 above)
        jit_dbg_vec2_page_protected = 0;
        return;
    }

    // Insert BRK #0x7777 at the instruction AFTER the faulting store (PC+4).
    // When the store re-executes (page is unprotected), control flows to PC+4
    // which now has BRK. This fires SIGTRAP, and our handler re-protects the page.
    uint32_t *next_insn_addr = (uint32_t*)((uintptr_t)arm64_pc + 4);

    // Ensure the code page containing PC+4 is writable (JIT cache may be RX)
    uintptr_t code_page = (uintptr_t)next_insn_addr & ~0xFFFUL;
    mprotect((void*)code_page, 4096, PROT_READ | PROT_WRITE | PROT_EXEC);

    // Save the original instruction and insert BRK
    jit_dbg_saved_next_insn = *next_insn_addr;
    jit_dbg_saved_next_insn_addr = next_insn_addr;
    *next_insn_addr = JIT_DBG_BRK_IMM;

    // Flush instruction cache so CPU sees the BRK
    __builtin___clear_cache((char*)next_insn_addr, (char*)(next_insn_addr + 1));

    // Page is already unprotected (we did it above for logging).
    // The faulting store will re-execute successfully, then hit BRK → SIGTRAP.
    jit_dbg_vec2_page_protected = 0;
    // Return — store executes, then BRK fires SIGTRAP → handler re-protects page
}

// The page guard's SIGSEGV handler chains to Amiberry's own; signal-handler
// reclaim (install_fault_signal_handlers) must leave it installed.
bool jit_dbg_is_sigsegv_handler(void (*handler)(int, siginfo_t*, void*))
{
    return handler == jit_dbg_vec2_sigsegv_handler;
}

// v34: Vec2 check function callable from ALL C dispatch functions.
// This covers the "dark zone" where compiled blocks chain via hash table
// dispatch without any vec2 monitoring. Called from:
//   do_nothing(), exec_nostats(), execute_normal() [in newcpu.cpp]
//   cache_miss(), recompile_block(), compile_block end [in this file]
// Called from C dispatch functions to detect vec2 changes and arm page protection.
// Once armed, signal handlers take over — this function stops being called.
void jit_dbg_check_vec2_dispatch(const char* func_name)
{
    if (jit_dbg_vec2_trap_armed || !natmem_offset)
        return;

    // Read vec2 (Bus Error vector at M68k 0x008)
    uae_u32 cur_vec2 = *(volatile uae_u32*)(natmem_offset + 0x008);
    if (cur_vec2 == 0)
        return;  // ROM hasn't initialized vectors yet

    // Track first non-zero value
    if (jit_dbg_vec2_last == 0) {
        jit_dbg_vec2_last = cur_vec2;
        return;
    }

    // No change — nothing to do
    if (cur_vec2 == jit_dbg_vec2_last)
        return;

    // Vec2 changed — exec library is replacing ROM handlers.
    // Time to arm the page 0 DMA guard.
    write_log("JIT: Page 0 DMA guard: vec2 changed in %s, arming protection.\n", func_name);
    jit_dbg_vec2_last = cur_vec2;

    // Initialize vector shadows (M68k big-endian format)
    for (int vi = 1; vi <= 6; vi++) {
        uae_u32 raw_val = *(volatile uae_u32*)(natmem_offset + vi * 4);
        uae_u32 m68k_val = do_byteswap_32(raw_val);
        if (m68k_val != 0)
            jit_vec_shadow[vi] = m68k_val;
    }

    // Install SIGTRAP handler (for BRK single-step)
    struct sigaction sa_trap;
    memset(&sa_trap, 0, sizeof(sa_trap));
    sa_trap.sa_sigaction = jit_dbg_vec2_sigtrap_handler;
    sa_trap.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa_trap.sa_mask);
    if (sigaction(SIGTRAP, &sa_trap, &jit_dbg_old_sigtrap_action) != 0) {
        write_log("JIT: WARNING: SIGTRAP handler install failed, errno=%d\n", errno);
        return;
    }

    // Install SIGSEGV handler (for page fault interception)
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = jit_dbg_vec2_sigsegv_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, &jit_dbg_old_sigaction) != 0) {
        write_log("JIT: WARNING: SIGSEGV handler install failed, errno=%d\n", errno);
        return;
    }

    // Snapshot the entire first page BEFORE protecting it
    memcpy(jit_page0_shadow, (void*)natmem_offset, 4096);
    jit_page0_shadow_valid = 1;
    write_log("JIT: Page 0 shadow initialized (4096 bytes).\n");

    // Protect the first page of natmem (M68k 0x000-0xFFF)
    unsigned long page_base = (unsigned long)natmem_offset & ~0xFFFUL;
    if (mprotect((void*)page_base, 4096, PROT_READ) == 0) {
        jit_dbg_vec2_page_protected = 1;
        jit_dbg_vec2_trap_armed = 1;
        write_log("JIT: Page 0 DMA guard active at %p.\n", (void*)page_base);
    } else {
        write_log("JIT: WARNING: mprotect failed, errno=%d\n", errno);
    }
}
#endif

static bigstate live;
static smallstate empty_ss;
static smallstate default_ss;
static int optlev;

static int writereg(int r);
static void unlock2(int r);
static void setlock(int r);
static int readreg_specific(int r, int size, int spec);
static int writereg_specific(int r, int size, int spec);

#ifdef AMIBERRY
static int readreg(int r);
static void prepare_for_call_1(void);
static void prepare_for_call_2(void);

STATIC_INLINE void flush_cpu_icache(void *from, void *to);
STATIC_INLINE void jit_begin_write_window(void);
STATIC_INLINE void jit_end_write_window(void);
#endif
STATIC_INLINE void write_jmp_target(uae_u32 *jmpaddr, uintptr a);

/* pthread_jit_write_protect_np() toggles the W^X state per-thread, so the
 * nesting counter that gates it must be per-thread too. With the QEMU PPC
 * plugin a second thread (the TCG vCPU) drives the JIT via SMC/block
 * invalidation (write_jmp_target) at the same time the main thread is inside
 * compile_block(). A shared global counter lets the two threads' begin/end
 * pairs interleave, so the main thread's "restore execute mode" is skipped and
 * it faults (EXC_BAD_ACCESS code=2) the instant it runs the freshly compiled
 * block. thread_local keeps each thread's window depth and W^X state coherent. */
static thread_local int jit_write_window_depth = 0;
static thread_local uae_u8* jit_active_emit_start = nullptr;

STATIC_INLINE void jit_begin_write_window(void)
{
	jit_write_window_depth++;
#if defined(__APPLE__) && defined(CPU_AARCH64)
	if (jit_write_window_depth == 1) {
		uae_vm_jit_write_protect(false);
	}
#endif
}

STATIC_INLINE void jit_end_write_window(void)
{
	if (jit_write_window_depth <= 0) {
		write_log("JIT: write window underflow\n");
		jit_write_window_depth = 0;
		return;
	}
	jit_write_window_depth--;
#if defined(__APPLE__) && defined(CPU_AARCH64)
	if (jit_write_window_depth == 0) {
		uae_vm_jit_write_protect(true);
	}
#endif
}

uae_u32 m68k_pc_offset;

/* Some arithmetic operations can be optimized away if the operands
 * are known to be constant. But that's only a good idea when the
 * side effects they would have on the flags are not important. This
 * variable indicates whether we need the side effects or not
 */
static uae_u32 needflags = 0;

/* Flag handling is complicated.
 *
 * ARM instructions create flags, which quite often are exactly what we
 * want. So at times, the "68k" flags are actually in the ARM flags.
 * Exception: carry is often inverted.
 *
 * Then again, sometimes we do ARM instructions that clobber the ARM
 * flags, but don't represent a corresponding m68k instruction. In that
 * case, we have to save them.
 *
 * We used to save them to the stack, but now store them back directly
 * into the regflags.nzcv of the traditional emulation. Thus some odd
 * names.
 *
 * So flags can be in either of two places (used to be three; boy were
 * things complicated back then!); And either place can contain either
 * valid flags or invalid trash (and on the stack, there was also the
 * option of "nothing at all", now gone). A couple of variables keep
 * track of the respective states.
 *
 * To make things worse, we might or might not be interested in the flags.
 * by default, we are, but a call to dont_care_flags can change that
 * until the next call to live_flags. If we are not, pretty much whatever
 * is in the register and/or the native flags is seen as valid.
*/

static inline blockinfo* get_blockinfo(uae_u32 cl)
{
    return cache_tags[cl + 1].bi;
}

static inline blockinfo* get_blockinfo_addr(void* addr)
{
    blockinfo* bi = get_blockinfo(cacheline(addr));

    while (bi) {
        if (bi->pc_p == addr)
            return bi;
        bi = bi->next_same_cl;
    }
    return NULL;
}


/*******************************************************************
 * All sorts of list related functions for all of the lists        *
 *******************************************************************/

static inline void remove_from_cl_list(blockinfo* bi)
{
    uae_u32 cl = cacheline(bi->pc_p);

    if (bi->prev_same_cl_p)
        *(bi->prev_same_cl_p) = bi->next_same_cl;
    if (bi->next_same_cl)
        bi->next_same_cl->prev_same_cl_p = bi->prev_same_cl_p;
    if (cache_tags[cl + 1].bi)
        cache_tags[cl].handler = cache_tags[cl + 1].bi->handler_to_use;
    else
        cache_tags[cl].handler = (cpuop_func*)popall_execute_normal;
}

static inline void remove_from_list(blockinfo* bi)
{
    if (bi->prev_p)
        *(bi->prev_p) = bi->next;
    if (bi->next)
        bi->next->prev_p = bi->prev_p;
}

static inline void add_to_cl_list(blockinfo* bi)
{
    uae_u32 cl = cacheline(bi->pc_p);

    if (cache_tags[cl + 1].bi)
        cache_tags[cl + 1].bi->prev_same_cl_p = &(bi->next_same_cl);
    bi->next_same_cl = cache_tags[cl + 1].bi;

    cache_tags[cl + 1].bi = bi;
    bi->prev_same_cl_p = &(cache_tags[cl + 1].bi);

    cache_tags[cl].handler = bi->handler_to_use;
}

void raise_in_cl_list(blockinfo* bi)
{
    remove_from_cl_list(bi);
    add_to_cl_list(bi);
}

static inline void add_to_active(blockinfo* bi)
{
    if (active)
        active->prev_p = &(bi->next);
    bi->next = active;

    active = bi;
    bi->prev_p = &active;
}

static inline void add_to_dormant(blockinfo* bi)
{
    if (dormant)
        dormant->prev_p = &(bi->next);
    bi->next = dormant;

    dormant = bi;
    bi->prev_p = &dormant;
}

static inline void remove_dep(dependency* d)
{
    if (d->prev_p)
        *(d->prev_p) = d->next;
    if (d->next)
        d->next->prev_p = d->prev_p;
    d->prev_p = NULL;
    d->next = NULL;
}

/* This block's code is about to be thrown away, so it no longer
   depends on anything else */
static inline void remove_deps(blockinfo* bi)
{
    remove_dep(&(bi->dep[0]));
    remove_dep(&(bi->dep[1]));
}

static inline void adjust_jmpdep(dependency* d, cpuop_func* a)
{
    write_jmp_target(d->jmp_off, (uintptr)a);
}

/********************************************************************
 * Soft flush handling support functions                            *
 ********************************************************************/

/* Where a jump from a block that leaves the host FPSR live in FPU JIT mode
   <chain> (blockinfo::fpu_chain) enters block <bi> while its direct handler
   is <dh>: past the FPU block entry when the entry would pass anyway. */
static inline cpuop_func* fpu_chain_target(int chain, blockinfo* bi, cpuop_func* dh)
{
    if (chain >= -1 && bi->fpu_resume && dh == bi->direct_handler
        && (bi->fpu_mode < 0 || bi->fpu_mode == chain))
        return (cpuop_func*)bi->fpu_resume;
    return dh;
}

static inline void set_dhtu(blockinfo* bi, cpuop_func* dh)
{
    jit_log2("bi is %p", bi);
    if (dh != bi->direct_handler_to_use) {
        dependency* x = bi->deplist;
        jit_log2("bi->deplist=%p", bi->deplist);
        while (x) {
            jit_log2("x is %p", x);
            jit_log2("x->next is %p", x->next);
            jit_log2("x->prev_p is %p", x->prev_p);

            if (x->jmp_off) {
                adjust_jmpdep(x, fpu_chain_target(x->source->fpu_chain, bi, dh));
            }
            x = x->next;
        }
        bi->direct_handler_to_use = (cpuop_func*)dh;
    }
}

static inline void clear_fpu_chain(blockinfo* bi)
{
    bi->fpu_mode = -1;
    bi->fpu_chain = -2;
    bi->fpu_resume = NULL;
}

void invalidate_block(blockinfo* bi)
{
    int i;

    bi->optlevel = 0;
    bi->count = optcount[0] - 1;
    bi->handler = NULL;
    bi->handler_to_use = (cpuop_func*)popall_execute_normal;
    bi->direct_handler = NULL;
    clear_fpu_chain(bi);
    set_dhtu(bi, bi->direct_pen);
    bi->needed_flags = 0xff;
    bi->status = BI_INVALID;
    bi->fpu_trips = 0;
    for (i = 0; i < 2; i++) {
        bi->dep[i].jmp_off = NULL;
        bi->dep[i].target = NULL;
    }
    remove_deps(bi);
}

static inline void create_jmpdep(blockinfo* bi, int i, uae_u32* jmpaddr, uintptr target)
{
    blockinfo* tbi = get_blockinfo_addr((void*)target);

    Dif(!tbi) {
        jit_abort("Could not create jmpdep!");
    }
    bi->dep[i].jmp_off = jmpaddr;
    bi->dep[i].source = bi;
    bi->dep[i].target = tbi;
    bi->dep[i].next = tbi->deplist;
    if (bi->dep[i].next)
        bi->dep[i].next->prev_p = &(bi->dep[i].next);
    bi->dep[i].prev_p = &(tbi->deplist);
    tbi->deplist = &(bi->dep[i]);
}

static inline void block_need_recompile(blockinfo* bi)
{
    uae_u32 cl = cacheline(bi->pc_p);

    clear_fpu_chain(bi);
    set_dhtu(bi, bi->direct_pen);
    bi->direct_handler = bi->direct_pen;

    bi->handler_to_use = (cpuop_func*)popall_execute_normal;
    bi->handler = (cpuop_func*)popall_execute_normal;
    if (bi == cache_tags[cl + 1].bi)
        cache_tags[cl].handler = (cpuop_func*)popall_execute_normal;
    bi->status = BI_NEED_RECOMP;
}

static inline blockinfo* get_blockinfo_addr_new(void* addr)
{
    blockinfo* bi = get_blockinfo_addr(addr);
    int i;

    if (!bi) {
        for (i = 0; i < MAX_HOLD_BI && !bi; i++) {
            if (hold_bi[i]) {
                (void)cacheline(addr);

                bi = hold_bi[i];
                hold_bi[i] = NULL;
                bi->pc_p = (uae_u8*)addr;
                invalidate_block(bi);
                add_to_active(bi);
                add_to_cl_list(bi);
            }
        }
    }
    if (!bi) {
        jit_abort(_T("JIT: Looking for blockinfo, can't find free one\n"));
    }
    return bi;
}

static void prepare_block(blockinfo* bi);

/* Management of blockinfos.

   A blockinfo struct is allocated whenever a new block has to be
   compiled. If the list of free blockinfos is empty, we allocate a new
   pool of blockinfos and link the newly created blockinfos altogether
   into the list of free blockinfos. Otherwise, we simply pop a structure
   of the free list.

   Blockinfo are lazily deallocated, i.e. chained altogether in the
   list of free blockinfos whenvever a translation cache flush (hard or
   soft) request occurs.
*/

template< class T >
class LazyBlockAllocator
{
    enum {
        kPoolSize = 1 + (16384 - sizeof(T) - sizeof(void*)) / sizeof(T)
    };
    struct Pool {
        T chunk[kPoolSize];
        Pool* next;
    };
    Pool* mPools;
    T* mChunks;
public:
    LazyBlockAllocator() : mPools(0), mChunks(0) { }
#ifdef UAE
#else
    ~LazyBlockAllocator();
#endif
    T* acquire();
    void release(T* const);
};

#ifdef UAE
/* uae_vm_release may do logging, which isn't safe to do when the application
 * is shutting down. Better to release memory manually with a function call
 * to a release_all method on shutdown, or even simpler, just let the OS
 * handle it (we're shutting down anyway). */
#else
template< class T >
LazyBlockAllocator<T>::~LazyBlockAllocator()
{
    Pool* currentPool = mPools;
    while (currentPool) {
        Pool* deadPool = currentPool;
        currentPool = currentPool->next;
        vm_release(deadPool, sizeof(Pool));
    }
}
#endif

template< class T >
T* LazyBlockAllocator<T>::acquire()
{
    if (!mChunks) {
        // There is no chunk left, allocate a new pool and link the
        // chunks into the free list
		Pool * newPool = (Pool *)vm_acquire(sizeof(Pool), VM_MAP_DEFAULT | VM_MAP_32BIT);
		if (newPool == VM_MAP_FAILED) {
			jit_abort("Could not allocate block pool!\n");
        }
        for (T* chunk = &newPool->chunk[0]; chunk < &newPool->chunk[kPoolSize]; chunk++) {
            chunk->next = mChunks;
            mChunks = chunk;
        }
        newPool->next = mPools;
        mPools = newPool;
    }
    T* chunk = mChunks;
    mChunks = chunk->next;
    return chunk;
}

template< class T >
void LazyBlockAllocator<T>::release(T* const chunk)
{
    chunk->next = mChunks;
    mChunks = chunk;
}

template< class T >
class HardBlockAllocator
{
public:
    T* acquire() {
        T* data = (T*)current_compile_p;
        current_compile_p += sizeof(T);
        return data;
    }

    void release(T* const) {
        // Deallocated on invalidation
    }
};

static LazyBlockAllocator<blockinfo> BlockInfoAllocator;
static LazyBlockAllocator<checksum_info> ChecksumInfoAllocator;

static inline checksum_info* alloc_checksum_info(void)
{
    checksum_info* csi = ChecksumInfoAllocator.acquire();
    csi->next = NULL;
    return csi;
}

static inline void free_checksum_info(checksum_info* csi)
{
    csi->next = NULL;
    ChecksumInfoAllocator.release(csi);
}

static inline void free_checksum_info_chain(checksum_info* csi)
{
    while (csi != NULL) {
        checksum_info* csi2 = csi->next;
        free_checksum_info(csi);
        csi = csi2;
    }
}

static inline blockinfo* alloc_blockinfo(void)
{
    blockinfo* bi = BlockInfoAllocator.acquire();
    bi->csi = NULL;
    return bi;
}

static inline void free_blockinfo(blockinfo* bi)
{
    free_checksum_info_chain(bi->csi);
    bi->csi = NULL;
    BlockInfoAllocator.release(bi);
}

static inline void alloc_blockinfos(void)
{
    int i;
    blockinfo* bi;

    for (i = 0; i < MAX_HOLD_BI; i++) {
        if (hold_bi[i])
            return;
        bi = hold_bi[i] = alloc_blockinfo();
        prepare_block(bi);
    }
}

/********************************************************************
 * Functions to emit data into memory, and other general support    *
 ********************************************************************/

static uae_u8* target;

static inline void emit_byte(uae_u8 x)
{
    *target++ = x;
}

static inline void skip_n_bytes(int n) {
    target += n;
}

static inline void skip_byte()
{
    skip_n_bytes(1);
}

static inline void skip_word()
{
    skip_n_bytes(2);
}

static inline void skip_long()
{
    skip_n_bytes(4);
}

static inline void skip_quad()
{
    skip_n_bytes(8);
}

static inline void emit_word(uae_u16 x)
{
    *((uae_u16*)target) = x;
    skip_word();
}

static inline void emit_long(uae_u32 x)
{
    *((uae_u32*)target) = x;
    skip_long();
}

static inline void emit_quad(uae_u64 x)
{
    *((uae_u64*)target) = x;
    skip_quad();
}

static inline void emit_block(const uae_u8* block, uae_u32 blocklen)
{
    memcpy((uae_u8*)target, block, blocklen);
    target += blocklen;
}

#define MAX_COMPILE_PTR max_compile_start

static inline uae_u32 reverse32(uae_u32 v)
{
    return uae_bswap_32(v);
}

static void set_target(uae_u8* t)
{
    target = t;
}

static inline uae_u8* get_target_noopt(void)
{
    return target;
}

inline uae_u8* get_target(void)
{
    return get_target_noopt();
}

/********************************************************************
 * New version of data buffer: interleave data and code             *
 ********************************************************************/
#if defined(USE_DATA_BUFFER)

#define DATA_BUFFER_SIZE 768             // Enlarge POPALLSPACE_SIZE if this value is greater than 768
#define DATA_BUFFER_MAXOFFSET 4096 - 32  // max range between emit of data and use of data
static uae_u8* data_writepos = 0;
static uae_u8* data_endpos = 0;
#ifdef DEBUG_DATA_BUFFER
static uae_u32 data_wasted = 0;
static uae_u32 data_buffers_used = 0;
#endif

STATIC_INLINE void compemu_raw_branch(IM32 d);

STATIC_INLINE void data_check_end(uae_s32 n, uae_s32 codesize)
{
    if (data_writepos + n > data_endpos || get_target() + codesize - data_writepos > DATA_BUFFER_MAXOFFSET) {
        // Start new buffer
#ifdef DEBUG_DATA_BUFFER
        if (data_writepos < data_endpos)
            data_wasted += data_endpos - data_writepos;
        data_buffers_used++;
#endif
        compemu_raw_branch(DATA_BUFFER_SIZE);
        data_writepos = get_target();
        data_endpos = data_writepos + DATA_BUFFER_SIZE;
        set_target(get_target() + DATA_BUFFER_SIZE);
    }
}

STATIC_INLINE uae_s32 data_word_offs(uae_u16 x)
{
    data_check_end(4, 4);
    *((uae_u16*)data_writepos) = x;
    data_writepos += 2;
    *((uae_u16*)data_writepos) = 0;
    data_writepos += 2;
    return (uae_s32)data_writepos - (uae_s32)get_target() - 12;
}

STATIC_INLINE uae_s32 data_long(uae_u32 x, uae_s32 codesize)
{
    data_check_end(4, codesize);
    *((uae_u32*)data_writepos) = x;
    data_writepos += 4;
    return (uae_s32)data_writepos - 4;
}

STATIC_INLINE uae_s32 data_long_offs(uae_u32 x)
{
    data_check_end(4, 4);
    *((uae_u32*)data_writepos) = x;
    data_writepos += 4;
    return (uae_s32)data_writepos - (uae_s32)get_target() - 12;
}

STATIC_INLINE uae_s32 get_data_offset(uae_s32 t)
{
    return t - (uae_s32)get_target() - 8;
}

STATIC_INLINE void reset_data_buffer(void)
{
    data_writepos = 0;
    data_endpos = 0;
}

#endif

/********************************************************************
 * Getting the information about the target CPU                     *
 ********************************************************************/
#ifdef AMIBERRY
STATIC_INLINE void clobber_flags(void);
#endif

#include "codegen_arm64.cpp"

/********************************************************************
 * Flags status handling. EMIT TIME!                                *
 ********************************************************************/

static void bt_l_ri_noclobber(RR4 r, IM8 i);

static void make_flags_live_internal(void)
{
    if (live.flags_in_flags == VALID)
        return;
    Dif(live.flags_on_stack == TRASH) {
        jit_abort("Want flags, got something on stack, but it is TRASH");
    }
    if (live.flags_on_stack == VALID) {
        int tmp;
        tmp = readreg(FLAGTMP);
        raw_reg_to_flags(tmp);
        unlock2(tmp);
        flags_carry_inverted = false;

        live.flags_in_flags = VALID;
        return;
    }
    jit_abort("Huh? live.flags_in_flags=%d, live.flags_on_stack=%d, but need to make live",
        live.flags_in_flags, live.flags_on_stack);
}

static inline void set_status(int r, int status);
static inline void disassociate(int r);

static void flags_to_stack(void)
{
    if (live.flags_on_stack == VALID)
        return;
    if (!live.flags_are_important) {
        live.flags_on_stack = VALID;
        return;
    }
    Dif(live.flags_in_flags != VALID)
        jit_abort("flags_to_stack != VALID");
    disassociate(FLAGTMP);
    raw_flags_to_stack();
    set_status(FLAGTMP, INMEM);
    live.flags_on_stack = VALID;
}

STATIC_INLINE void clobber_flags(void)
{
    if (live.flags_in_flags == VALID && live.flags_on_stack != VALID)
        flags_to_stack();
    live.flags_in_flags = TRASH;
    flags_carry_inverted = false;
}

/* Prepare for leaving the compiled stuff */
static inline void flush_flags(void)
{
    flags_to_stack();
}

static int touchcnt;

/********************************************************************
 * Partial register flushing for optimized calls                    *
 ********************************************************************/

struct regusage {
    uae_u16 rmask;
    uae_u16 wmask;
};

/********************************************************************
 * register allocation per block logging                            *
 ********************************************************************/

static uae_s8 vstate[VREGS];
static uae_s8 vwritten[VREGS];
static uae_s8 nstate[N_REGS];

#define L_UNKNOWN -127
#define L_UNAVAIL -1
#define L_NEEDED -2
#define L_UNNEEDED -3

static inline void log_startblock(void)
{
    int i;

    for (i = 0; i < VREGS; i++) {
        vstate[i] = L_UNKNOWN;
        vwritten[i] = 0;
    }
    for (i = 0; i < N_REGS; i++)
        nstate[i] = L_UNKNOWN;
}

/* Using an n-reg for a temp variable */
static inline void log_isused(int n)
{
    if (nstate[n] == L_UNKNOWN)
        nstate[n] = L_UNAVAIL;
}

static inline void log_visused(int r)
{
    if (vstate[r] == L_UNKNOWN)
        vstate[r] = L_NEEDED;
}

STATIC_INLINE void do_load_reg(int n, int r)
{
    compemu_raw_mov_l_rm(n, (uintptr)live.state[r].mem);
}

static inline void log_vwrite(int r)
{
    vwritten[r] = 1;
}

/* Using an n-reg to hold a v-reg */
static inline void log_isreg(int n, int r)
{
    if (nstate[n] == L_UNKNOWN && r < 16 && !vwritten[r] && 0)
        nstate[n] = r;
    else {
        do_load_reg(n, r);
        if (nstate[n] == L_UNKNOWN)
            nstate[n] = L_UNAVAIL;
    }
    if (vstate[r] == L_UNKNOWN)
        vstate[r] = L_NEEDED;
}

static inline void log_clobberreg(int r)
{
    if (vstate[r] == L_UNKNOWN)
        vstate[r] = L_UNNEEDED;
}

/* This ends all possibility of clever register allocation */

static inline void log_flush(void)
{
    int i;

    for (i = 0; i < VREGS; i++)
        if (vstate[i] == L_UNKNOWN)
            vstate[i] = L_NEEDED;
    for (i = 0; i < N_REGS; i++)
        if (nstate[i] == L_UNKNOWN)
            nstate[i] = L_UNAVAIL;
}

static inline void log_dump(void)
{
    return;
}

/********************************************************************
 * register status handling. EMIT TIME!                             *
 ********************************************************************/

static inline void set_status(int r, int status)
{
    if (status == ISCONST)
        log_clobberreg(r);
    live.state[r].status = status;
}

static inline int isinreg(int r)
{
    return live.state[r].status == CLEAN || live.state[r].status == DIRTY;
}

static void tomem(int r)
{
    int rr = live.state[r].realreg;

    if (live.state[r].status == DIRTY) {
        compemu_raw_mov_l_mr((uintptr)live.state[r].mem, live.state[r].realreg);
        set_status(r, CLEAN);
    }
}

static inline int isconst(int r)
{
    return live.state[r].status == ISCONST;
}

int is_const(int r)
{
    return isconst(r);
}

static inline void writeback_const(int r)
{
    if (!isconst(r))
        return;
    Dif(live.state[r].needflush == NF_HANDLER) {
        jit_abort("Trying to write back constant NF_HANDLER!");
    }

    if (r == PC_P) {
        /* PC_P holds a 64-bit host pointer — use the dedicated 64-bit
           store path (LOAD_U64 + STR_xXi) instead of compemu_raw_mov_l_mi
           which truncates to 32 bits via its IM32 parameter. */
        compemu_raw_set_pc_i(live.state[r].val);
    } else {
        compemu_raw_mov_l_mi((uintptr)live.state[r].mem, live.state[r].val);
    }
    log_vwrite(r);
    live.state[r].val = 0;
    set_status(r, INMEM);
}

static inline void tomem_c(int r)
{
    if (isconst(r)) {
        writeback_const(r);
    }
    else
        tomem(r);
}

static void evict(int r)
{
    if (!isinreg(r))
        return;
    tomem(r);
    int rr = live.state[r].realreg;

    Dif(live.nat[rr].locked &&
        live.nat[rr].nholds == 1) {
        jit_abort("register %d in nreg %d is locked!", r, live.state[r].realreg);
    }

    live.nat[rr].nholds--;
    if (live.nat[rr].nholds != live.state[r].realind) { /* Was not last */
        int topreg = live.nat[rr].holds[live.nat[rr].nholds];
        int thisind = live.state[r].realind;

        live.nat[rr].holds[thisind] = topreg;
        live.state[topreg].realind = thisind;
    }
    live.state[r].realreg = -1;
    set_status(r, INMEM);
}

static inline void free_nreg(int r)
{
    int i = live.nat[r].nholds;

    while (i) {
        int vr;

        --i;
        vr = live.nat[r].holds[i];
        evict(vr);
    }
    Dif(live.nat[r].nholds != 0) {
        jit_abort("Failed to free nreg %d, nholds is %d", r, live.nat[r].nholds);
    }
}

/* Use with care! */
static inline void isclean(int r)
{
    if (!isinreg(r))
        return;
    live.state[r].val = 0;
    set_status(r, CLEAN);
}

static inline void disassociate(int r)
{
    isclean(r);
    evict(r);
}

static inline void set_const(int r, uintptr val)
{
    disassociate(r);
    // On ARM64, guest registers (Dn, An, flags) are 32-bit values.
    // Only PC_P holds a 64-bit host pointer.  Mask val to 32-bit for
    // all other registers to prevent 64-bit arithmetic leaking into
    // constant-propagation paths (sub_l_ri underflow, etc.).
    if (r != PC_P)
        val = (uae_u32)val;
    live.state[r].val = val;
    set_status(r, ISCONST);
}

static inline uae_u32 get_offset(int r)
{
    return live.state[r].val;
}

#ifdef AMIBERRY
bool has_free_reg(void)
{
    for (int i = N_REGS - 1; i >= 0; i--) {
        if (!live.nat[i].locked) {
            if (live.nat[i].nholds == 0)
                return true;
        }
    }
    return false;
}
#endif

static int alloc_reg_hinted(int r, int willclobber, int hint)
{
    int bestreg = -1;
    uae_s32 when = 2000000000;
    int i;

    for (i = N_REGS - 1; i >= 0; i--) {
        if (!live.nat[i].locked) {
            uae_s32 badness = live.nat[i].touched;
            if (live.nat[i].nholds == 0)
                badness = 0;
            if (i == hint)
                badness -= 200000000;
            if (badness < when) {
                bestreg = i;
                when = badness;
                if (live.nat[i].nholds == 0 && hint < 0)
                    break;
                if (i == hint)
                    break;
            }
        }
    }
    Dif(bestreg == -1)
        jit_abort("alloc_reg_hinted bestreg=-1");

    if (live.nat[bestreg].nholds > 0) {
        free_nreg(bestreg);
    }

    if (!willclobber) {
        if (live.state[r].status != UNDEF) {
            if (isconst(r)) {
                if (r == PC_P) {
                    /* PC_P holds a 64-bit host pointer — use LOAD_U64.
                       compemu_raw_mov_l_ri uses LOAD_U32 which truncates. */
                    LOAD_U64(bestreg, live.state[r].val);
                } else {
                    compemu_raw_mov_l_ri(bestreg, live.state[r].val);
                }
                live.state[r].val = 0;
                set_status(r, DIRTY);
                log_isused(bestreg);
            } else {
                do_load_reg(bestreg, r);
                set_status(r, CLEAN);
            }
        } else {
            live.state[r].val = 0;
            set_status(r, CLEAN);
            log_isused(bestreg);
        }
    } else { /* this is the easiest way, but not optimal. */
        live.state[r].val = 0;
        set_status(r, DIRTY);
    }
    live.state[r].realreg = bestreg;
    live.state[r].realind = 0;
    live.nat[bestreg].touched = touchcnt++;
    live.nat[bestreg].holds[0] = r;
    live.nat[bestreg].nholds = 1;

    return bestreg;
}


static void unlock2(int r)
{
    Dif(!live.nat[r].locked)
        jit_abort("unlock2 %d not locked", r);
    live.nat[r].locked--;
}

static void setlock(int r)
{
    live.nat[r].locked++;
}


static void mov_nregs(int d, int s)
{
    if (s == d)
        return;

    if (live.nat[d].nholds > 0)
        free_nreg(d);

    log_isused(d);
    compemu_raw_mov_l_rr(d, s);

    for (int i = 0; i < live.nat[s].nholds; i++) {
        int vs = live.nat[s].holds[i];

        live.state[vs].realreg = d;
        live.state[vs].realind = i;
        live.nat[d].holds[i] = vs;
    }
    live.nat[d].nholds = live.nat[s].nholds;

    live.nat[s].nholds = 0;
}


static inline void make_exclusive(int r, int needcopy)
{
    reg_status oldstate;
    int rr = live.state[r].realreg;
    int nr;
    int nind;

    if (!isinreg(r))
        return;
    if (live.nat[rr].nholds == 1)
        return;

    /* We have to split the register */
    oldstate = live.state[r];

    setlock(rr); /* Make sure this doesn't go away */
    /* Forget about r being in the register rr */
    disassociate(r);
    /* Get a new register, that we will clobber completely */
    nr = alloc_reg_hinted(r, 1, -1);
    nind = live.state[r].realind;
    live.state[r] = oldstate;   /* Keep all the old state info */
    live.state[r].realreg = nr;
    live.state[r].realind = nind;

    if (needcopy) {
        compemu_raw_mov_l_rr(nr, rr);  /* Make another copy */
    }
    unlock2(rr);
}

static inline int readreg_general(int r, int spec)
{
    int answer = -1;

    if (live.state[r].status == UNDEF) {
        jit_log("WARNING: Unexpected read of undefined register %d", r);
    }

    if (isinreg(r)) {
        answer = live.state[r].realreg;
    } else {
        /* the value is in memory to start with */
        answer = alloc_reg_hinted(r, 0, spec);
    }

    if (spec >= 0 && spec != answer) {
        /* Too bad */
        mov_nregs(spec, answer);
        answer = spec;
    }
    live.nat[answer].locked++;
    live.nat[answer].touched = touchcnt++;
    return answer;
}


static int readreg(int r)
{
    return readreg_general(r, -1);
}

static int readreg_specific(int r, int spec)
{
    return readreg_general(r, spec);
}

/* writereg(r)
 *
 * INPUT
 * - r    : mid-layer register
 *
 * OUTPUT
 * - hard (physical, x86 here) register allocated to virtual register r
 */
static int writereg(int r)
{
    int answer = -1;

    make_exclusive(r, 0);
    if (isinreg(r)) {
        answer = live.state[r].realreg;
    } else {
        /* the value is in memory to start with */
        answer = alloc_reg_hinted(r, 1, -1);
    }

    live.nat[answer].locked++;
    live.nat[answer].touched = touchcnt++;
    live.state[r].val = 0;
    set_status(r, DIRTY);
    return answer;
}

static int rmw(int r)
{
    int answer = -1;

    if (live.state[r].status == UNDEF) {
        jit_log("WARNING: Unexpected read of undefined register %d", r);
    }
    make_exclusive(r, 1);

    if (isinreg(r)) {
        answer = live.state[r].realreg;
    } else {
        /* the value is in memory to start with */
        answer = alloc_reg_hinted(r, 0, -1);
    }

    set_status(r, DIRTY);

    live.nat[answer].locked++;
    live.nat[answer].touched = touchcnt++;

    return answer;
}

/********************************************************************
 * FPU register status handling. EMIT TIME!                         *
 ********************************************************************/

static void f_tomem_drop(int r)
{
    if (live.fate[r].status == DIRTY) {
        compemu_raw_fmov_mr_drop((uintptr)live.fate[r].mem, live.fate[r].realreg);
        live.fate[r].status = INMEM;
    }
}


static int f_isinreg(int r)
{
    return live.fate[r].status == CLEAN || live.fate[r].status == DIRTY;
}

static void f_evict(int r)
{
    int rr;

    if (!f_isinreg(r))
        return;
    rr = live.fate[r].realreg;
    f_tomem_drop(r);

    live.fat[rr].nholds = 0;
    live.fate[r].status = INMEM;
    live.fate[r].realreg = -1;
}

static inline void f_free_nreg(int r)
{
    int vr = live.fat[r].holds;
    f_evict(vr);
}


/* Use with care! */
static inline void f_isclean(int r)
{
    if (!f_isinreg(r))
        return;
    live.fate[r].status = CLEAN;
}

static inline void f_disassociate(int r)
{
    f_isclean(r);
    f_evict(r);
}

static int f_alloc_reg(int r, int willclobber)
{
    int bestreg;

    if (r < 8)
        bestreg = r + 8;   // map real Amiga reg to ARM VFP reg 8-15 (call save)
    else if (r == FP_RESULT)
        bestreg = 6;         // map FP_RESULT to ARM VFP reg 6
    else // FS1
        bestreg = 7;         // map FS1 to ARM VFP reg 7

    if (!willclobber) {
        if (live.fate[r].status == INMEM) {
            compemu_raw_fmov_rm(bestreg, (uintptr)live.fate[r].mem);
            live.fate[r].status = CLEAN;
        }
    } else {
        live.fate[r].status = DIRTY;
    }
    live.fate[r].realreg = bestreg;
    live.fat[bestreg].holds = r;
    live.fat[bestreg].nholds = 1;

    return bestreg;
}

static void f_unlock(int r)
{
}

static inline int f_readreg(int r)
{
    int answer;

    if (f_isinreg(r)) {
        answer = live.fate[r].realreg;
    } else {
        /* the value is in memory to start with */
        answer = f_alloc_reg(r, 0);
    }

    return answer;
}

static inline int f_writereg(int r)
{
    int answer;

    if (f_isinreg(r)) {
        answer = live.fate[r].realreg;
    }  else {
        answer = f_alloc_reg(r, 1);
    }
    live.fate[r].status = DIRTY;
    return answer;
}

STATIC_INLINE int f_rmw(int r)
{
    int n;

    if (f_isinreg(r)) {
        n = live.fate[r].realreg;
    } else {
        n = f_alloc_reg(r, 0);
    }
    live.fate[r].status = DIRTY;
    return n;
}

static void fflags_into_flags_internal(void)
{
    int r = f_readreg(FP_RESULT);
    raw_fflags_into_flags(r);
    f_unlock(r);
    live_flags();
}

/********************************************************************
 * Support functions, internal                                      *
 ********************************************************************/

static inline int isinrom(uintptr addr)
{
#ifdef UAE
    if (addr >= (uintptr)kickmem_bank.baseaddr &&
        addr < (uintptr)kickmem_bank.baseaddr + 8 * 65536) {
        return 1;
    }
    /* Treat UAE Boot ROM (rtarea) as ROM too for ARM64 JIT safety guards. */
    if (rtarea_bank.baseaddr &&
        addr >= (uintptr)rtarea_bank.baseaddr &&
        addr < (uintptr)rtarea_bank.baseaddr + 65536) {
        return 1;
    }
    return 0;
#else
    return ((addr >= (uintptr)ROMBaseHost) && (addr < (uintptr)ROMBaseHost + ROMSize));
#endif
}

static inline int isinrtarea(uintptr addr)
{
#ifdef UAE
    return rtarea_bank.baseaddr &&
        addr >= (uintptr)rtarea_bank.baseaddr &&
        addr < (uintptr)rtarea_bank.baseaddr + 65536;
#else
    return 0;
#endif
}

#if defined(UAE) || defined(FLIGHT_RECORDER)
static void flush_all(void)
{
    int i;

    for (i = 0; i < VREGS; i++) {
        if (live.state[i].status == DIRTY) {
            if (!call_saved[live.state[i].realreg]) {
                tomem(i);
            }
        }
    }

    if (f_isinreg(FP_RESULT))
        f_evict(FP_RESULT);
    if (f_isinreg(FS1))
        f_evict(FS1);
}

/* Flush all dirty/const guest registers to memory without evicting
   callee-saved registers. Used before I/O memory bank calls, which may
   enter do_cycles/vsync_handler/save_state and read regs[]/FP regs. */
static void sync_guest_regs_for_io(void)
{
    for (int i = 0; i <= FLAGTMP; i++) {
        if (i == PC_P)
            continue;
        if (live.state[i].status == DIRTY) {
            tomem(i);
        } else if (isconst(i)) {
            writeback_const(i);
        }
    }
#ifdef USE_JIT_FPU
    for (int i = 0; i < 8; i++) {
        if (live.fate[i].status == DIRTY) {
            compemu_raw_fmov_mr_drop((uintptr)live.fate[i].mem, live.fate[i].realreg);
            live.fate[i].status = CLEAN;
        }
    }
#endif
}

/* Constant 68k registers (moveq, lea) live only in the compiler's state:
 * store them, as flush() does, before a helper that reads or writes the 68k
 * registers in memory. Uses REG_WORK1/2 only. */
static void writeback_consts(void)
{
    for (int i = 0; i <= FLAGTMP; i++) {
        if (i != PC_P && isconst(i))
            writeback_const(i);
    }
}


/* Make sure all registers that will get clobbered by a call are
   save and sound in memory */
static void prepare_for_call_1(void)
{
    flush_all();  /* If there are registers that don't get clobbered,
                   * we should be a bit more selective here */
}

/* We will call a C routine in a moment. That will clobber all registers,
   so we need to disassociate everything */
static void prepare_for_call_2(void)
{
    int i;
    for (i = 0; i < N_REGS; i++) {
        if (!call_saved[i] && live.nat[i].nholds > 0)
            free_nreg(i);
    }

#ifdef USE_JIT_FPU
    for (i = 6; i <= 7; i++) // only FP_RESULT and FS1, FP0-FP7 are call save
        if (live.fat[i].nholds > 0)
            f_free_nreg(i);
#endif
    live.flags_in_flags = TRASH;  /* Note: We assume we already rescued the
                                     flags at the very start of the call_r functions! */
}

/* Flush and disassociate all cached registers (including callee-saved
   X19-X23) before helpers that read or mutate guest regs[] in memory. */
static void flush_all_regs_for_guest_helper(void)
{
    for (int i = 0; i < N_REGS; i++) {
        if (live.nat[i].nholds > 0)
            free_nreg(i);
    }
#ifdef USE_JIT_FPU
    for (int i = 6; i < N_FREGS; i++) {
        if (live.fat[i].nholds > 0)
            f_free_nreg(i);
    }
#endif
    live.flags_in_flags = TRASH;
}
#endif

#include "compemu_midfunc_arm64.cpp"
#include "compemu_midfunc_arm64_2.cpp"

/********************************************************************
 * Support functions exposed to gencomp. CREATE time                *
 ********************************************************************/

#ifdef __MACH__
void cache_invalidate(void) {
        // Invalidate cache on the JIT cache
        sys_icache_invalidate(popallspace, POPALLSPACE_SIZE + MAX_JIT_CACHE * 1024);
}
#endif

uintptr get_const(int r)
{
    Dif(!isconst(r)) {
        jit_abort("Register %d should be constant, but isn't", r);
    }
    return live.state[r].val;
}

uae_u8* compemu_host_pc_from_const(uintptr pc_const)
{
    return (uae_u8*)pc_const;
}

void sync_m68k_pc(void)
{
    if (m68k_pc_offset) {
        arm_ADD_l_ri(PC_P, m68k_pc_offset);
        comp_pc_p += m68k_pc_offset;
        m68k_pc_offset = 0;
    }
}

/********************************************************************
 * Support functions exposed to newcpu                              *
 ********************************************************************/

void compiler_init(void)
{
    static bool initialized = false;
    if (initialized)
        return;

    flush_icache = flush_icache_none;

    flush_icache = lazy_flush ? flush_icache_lazy : flush_icache_hard;

    initialized = true;

#ifdef PROFILE_UNTRANSLATED_INSNS
    jit_log("<JIT compiler> : gather statistics on untranslated insns count");
#endif

#ifdef PROFILE_COMPILE_TIME
    jit_log("<JIT compiler> : gather statistics on translation time");
    emul_start_time = clock();
#endif
}

void compiler_exit(void)
{

#ifdef PROFILE_COMPILE_TIME
    emul_end_time = clock();
#endif

#ifdef UAE
#else
#if DEBUG
#if defined(USE_DATA_BUFFER)
    jit_log("data_wasted = %ld bytes", data_wasted);
#endif
#endif

    // Deallocate translation cache
    if (compiled_code) {
        /* Don't free separately if part of the combined popallspace block */
        if (compiled_code != popall_combined_cache_start) {
            vm_release(compiled_code, cache_size * 1024);
        }
        compiled_code = 0;
    }

    // Deallocate popallspace
    if (popallspace) {
        vm_release(popallspace, popall_combined_alloc_size ? popall_combined_alloc_size : POPALLSPACE_SIZE);
        popall_combined_alloc_size = 0;
        popall_combined_cache_start = NULL;
        popall_combined_cache_kb = 0;
        popallspace = 0;
    }
#endif

#ifdef PROFILE_COMPILE_TIME
    jit_log("### Compile Block statistics");
    jit_log("Number of calls to compile_block : %d", compile_count);
    uae_u32 emul_time = emul_end_time - emul_start_time;
    jit_log("Total emulation time   : %.1f sec", double(emul_time) / double(CLOCKS_PER_SEC));
    jit_log("Total compilation time : %.1f sec (%.1f%%)", double(compile_time) / double(CLOCKS_PER_SEC), 100.0 * double(compile_time) / double(emul_time));
#endif

#ifdef PROFILE_UNTRANSLATED_INSNS
    uae_u64 untranslated_count = 0;
    for (int i = 0; i < 65536; i++) {
        opcode_nums[i] = i;
        untranslated_count += raw_cputbl_count[i];
    }
    bug("Sorting out untranslated instructions count, total %llu...\n", untranslated_count);
    qsort(opcode_nums, 65536, sizeof(uae_u16), untranslated_compfn);
    jit_log("Rank  Opc      Count Name\n");
    for (int i = 0; i < untranslated_top_ten; i++) {
        uae_u32 count = raw_cputbl_count[opcode_nums[i]];
        struct instr* dp;
        struct mnemolookup* lookup;
        if (!count)
            break;
        dp = table68k + opcode_nums[i];
        for (lookup = lookuptab; lookup->mnemo != (instrmnem)dp->mnemo; lookup++)
            ;
        bug(_T("%03d: %04x %10u %s\n"), i, opcode_nums[i], count, lookup->name);
    }
#endif

#ifdef RECORD_REGISTER_USAGE
    int reg_count_ids[16];
    uint64 tot_reg_count = 0;
    for (int i = 0; i < 16; i++) {
        reg_count_ids[i] = i;
        tot_reg_count += reg_count[i];
    }
    qsort(reg_count_ids, 16, sizeof(int), reg_count_compare);
    uint64 cum_reg_count = 0;
    for (int i = 0; i < 16; i++) {
        int r = reg_count_ids[i];
        cum_reg_count += reg_count[r];
        jit_log("%c%d : %16ld %2.1f%% [%2.1f]", r < 8 ? 'D' : 'A', r % 8,
            reg_count[r],
            100.0 * double(reg_count[r]) / double(tot_reg_count),
            100.0 * double(cum_reg_count) / double(tot_reg_count));
    }
#endif

	exit_table68k();
}

static void init_comp(void)
{
    int i;
    uae_s8* au = always_used;

    for (i = 0; i < VREGS; i++) {
        live.state[i].realreg = -1;
        live.state[i].val = 0;
        set_status(i, UNDEF);
    }
    for (i = 0; i < SCRATCH_REGS; ++i)
        live.scratch_in_use[i] = 0;

    for (i = 0; i < VFREGS; i++) {
        live.fate[i].status = UNDEF;
        live.fate[i].realreg = -1;
        live.fate[i].needflush = NF_SCRATCH;
    }

    for (i = 0; i < VREGS; i++) {
        if (i < 16) { /* First 16 registers map to 68k registers */
            live.state[i].mem = &regs.regs[i];
            set_status(i, INMEM);
        } else if (i >= S1) {
            live.state[i].mem = &regs.scratchregs[i - S1];
        }
    }
    live.state[PC_P].mem = (uae_u32*)&(regs.pc_p);
    set_const(PC_P, (uintptr)comp_pc_p);

    live.state[FLAGX].mem = (uae_u32*)&(regflags.x);
    set_status(FLAGX, INMEM);
  
    live.state[FLAGTMP].mem = (uae_u32*)&(regflags.nzcv);

    set_status(FLAGTMP, INMEM);
    flags_carry_inverted = false;


    for (i = 0; i < VFREGS; i++) {
        if (i < 8) { /* First 8 registers map to 68k FPU registers */
            live.fate[i].mem = (uae_u32*)(&regs.fp[i].fp);
            live.fate[i].needflush = NF_TOMEM;
            live.fate[i].status = INMEM;
        } else if (i == FP_RESULT) {
            live.fate[i].mem = (uae_u32*)(&regs.fp_result.fp);
            live.fate[i].needflush = NF_TOMEM;
            live.fate[i].status = INMEM;
        } else {
            live.fate[i].mem = (uae_u32*)(&regs.scratchfregs[i - 8]);
        }
    }

    for (i = 0; i < N_REGS; i++) {
        live.nat[i].touched = 0;
        live.nat[i].nholds = 0;
        live.nat[i].locked = 0;
        if (*au == i) {
            live.nat[i].locked = 1;
            au++;
        }
    }

    for (i = 0; i < N_FREGS; i++) {
        live.fat[i].nholds = 0;
    }

    touchcnt = 1;
    m68k_pc_offset = 0;
    live.flags_in_flags = TRASH;
    live.flags_on_stack = VALID;
    live.flags_are_important = 1;

    regs.jit_exception = 0;
}

/* Only do this if you really mean it! The next call should be to init!*/
static void flush(int save_regs)
{
    int i;

    log_flush();
    flush_flags(); /* low level */
    sync_m68k_pc(); /* mid level */

    if (save_regs) {
        for (i = 0; i < VFREGS; i++) {
            if (live.fate[i].needflush == NF_SCRATCH || live.fate[i].status == CLEAN) {
                f_disassociate(i);
            }
        }
        for (i = 0; i <= FLAGTMP; i++) {
            switch (live.state[i].status) {
            case INMEM:
                if (live.state[i].val) {
                    write_log("JIT: flush INMEM and val != 0!\n");
                }
                break;
            case CLEAN:
            case DIRTY:
                tomem(i);
                break;
            case ISCONST:
                if (i != PC_P)
                    writeback_const(i);
                break;
            default:
                break;
            }
        }
        for (i = 0; i <= FP_RESULT; i++) {
            if (live.fate[i].status == DIRTY) {
                f_evict(i);
            }
        }
    }
}

/* After a compiled instruction that may raise an exception (DIV by zero,
 * CHK, TRAPcc, ...): if regs.jit_exception is set, leave for
 * execute_exception(). Exception_cpu() reads the 68k state from regs: the
 * PC (regs.pc_p), the address of the instruction (regs.instruction_pc, the
 * format $2 frame's instruction address) and the registers. Compiled code
 * holds those in host registers and in m68k_pc_offset, so write them back
 * on the exception path first: without that the frame carried the PC of an
 * earlier instruction and a stale instruction address, and register values
 * the block had changed were lost. The normal path continues with the
 * allocator state from before the write-back. */
struct jit_exc_stub_t {
    uae_u32* branch_exc;
    bigstate live;
    uae_u32 m68k_pc_offset;
    uae_u8* comp_pc_p;
    bool flags_carry_inverted;
    uae_u32 cycles;
    uae_u32 insn_pc;
};
static const int MAX_JIT_EXC_STUBS = 16;
static jit_exc_stub_t jit_exc_stubs[MAX_JIT_EXC_STUBS];
static int jit_exc_stub_count = 0;

static void emit_deferred_except_stubs(void)
{
    if (jit_exc_stub_count == 0)
        return;

    const bigstate saved_live = live;
    const uae_u32 saved_pc_offset = m68k_pc_offset;
    uae_u8* const saved_comp_pc_p = comp_pc_p;
    const bool saved_carry_inverted = flags_carry_inverted;

    for (int i = 0; i < jit_exc_stub_count; i++) {
        const jit_exc_stub_t& s = jit_exc_stubs[i];
        write_jmp_target(s.branch_exc, (uintptr)get_target());
        live = s.live;
        m68k_pc_offset = s.m68k_pc_offset;
        comp_pc_p = s.comp_pc_p;
        flags_carry_inverted = s.flags_carry_inverted;

        /* On a division-by-zero exception, the handler may inspect CCR even if
         * fallthrough code did not need flags (dont_care_flags() ran after the
         * opcode). Force flags_to_stack() to save live host NZCV before exit. */
        if (live.flags_in_flags == VALID)
            live.flags_are_important = 1;
        flush(1);                               // registers, flags, PC_P = next instruction
        if (isconst(PC_P))
            compemu_raw_mov_l_mi((uintptr)&regs.pc_p, live.state[PC_P].val);
        compemu_raw_mov_l_mi((uintptr)&regs.instruction_pc, s.insn_pc);
        LOAD_U32(REG_PAR1, s.cycles);
        uae_u32* branch_pop = (uae_u32*)get_target();
        B_i(0);
        write_jmp_target(branch_pop, (uintptr)popall_execute_exception);
    }

    live = saved_live;
    m68k_pc_offset = saved_pc_offset;
    comp_pc_p = saved_comp_pc_p;
    flags_carry_inverted = saved_carry_inverted;
    jit_exc_stub_count = 0;
}

static void compemu_handle_except_sync(uae_u32 cycles, uae_u32 insn_pc)
{
    /* Fast path (LDR + CBNZ/CBZ) does not touch NZCV, so keep host flags
     * live across the check; flush(1) on the rare exception path saves them
     * via flush_flags() before writing back registers and exiting. */
    uintptr idx = (uintptr)(&regs.jit_exception) - (uintptr)(&regs);
    LDR_wXi(REG_WORK1, R_REGSTRUCT, idx);

    if (jit_exc_stub_count < MAX_JIT_EXC_STUBS &&
        (uintptr)get_target() + (uintptr)(jit_exc_stub_count + 1) * 320 < (uintptr)MAX_COMPILE_PTR) {
        jit_exc_stub_t& s = jit_exc_stubs[jit_exc_stub_count++];
        s.branch_exc = (uae_u32*)get_target();
        CBNZ_wi(REG_WORK1, 0);                  // exception (rare): deferred stub
        s.live = live;
        s.m68k_pc_offset = m68k_pc_offset;
        s.comp_pc_p = comp_pc_p;
        s.flags_carry_inverted = flags_carry_inverted;
        s.cycles = cycles;
        s.insn_pc = insn_pc;
        return;
    }

    uae_u32* branch_none = (uae_u32*)get_target();
    CBZ_wi(REG_WORK1, 0);                   // no exception: next instruction

    bigstate saved = live;
    const uae_u32 saved_pc_offset = m68k_pc_offset;
    uae_u8* const saved_comp_pc_p = comp_pc_p;
    const bool saved_carry_inverted = flags_carry_inverted;

    if (live.flags_in_flags == VALID)
        live.flags_are_important = 1;
    flush(1);                               // registers, flags, PC_P = next instruction
    if (isconst(PC_P))
        compemu_raw_mov_l_mi((uintptr)&regs.pc_p, live.state[PC_P].val);
    compemu_raw_mov_l_mi((uintptr)&regs.instruction_pc, insn_pc);
    LOAD_U32(REG_PAR1, cycles);
    uae_u32* branch_exc = (uae_u32*)get_target();
    B_i(0);
    write_jmp_target(branch_exc, (uintptr)popall_execute_exception);

    live = saved;
    m68k_pc_offset = saved_pc_offset;
    comp_pc_p = saved_comp_pc_p;
    flags_carry_inverted = saved_carry_inverted;

    write_jmp_target(branch_none, (uintptr)get_target());
}

int alloc_scratch(void)
{
    for (int i = 0; i < SCRATCH_REGS; ++i) {
        if (live.scratch_in_use[i] == 0) {
            live.scratch_in_use[i] = 1;
            return S1 + i;
        }
    }
    jit_log("Running out of scratch register.");
    abort();
}

void release_scratch(int i)
{
    if (i < S1 || i >= S1 + SCRATCH_REGS)
        jit_log("release_scratch(): %d is not a scratch reg.", i);
    if (live.scratch_in_use[i - S1]) {
        forget_about(i);
        live.scratch_in_use[i - S1] = 0;
    }
    else {
        jit_log("release_scratch(): %d not in use.", i);
    }
}

static void freescratch(void)
{
    int i;
    for (i = 0; i < N_REGS; i++) {
        if (live.nat[i].locked && i > 5 && i != 18) {
            jit_log("Warning! %d is locked", i);
        }
    }

    for (i = S1; i < VREGS; i++)
        forget_about(i);
    for (i = 0; i < SCRATCH_REGS; ++i)
        live.scratch_in_use[i] = 0;

#ifdef USE_JIT_FPU
    f_forget_about(FS1);
#endif
}

/********************************************************************
 * Memory access and related functions, CREATE time                 *
 ********************************************************************/

void register_branch(uintptr not_taken, uintptr taken, uae_u8 cond)
{
    next_pc_p = not_taken;
    taken_pc_p = taken;
    branch_cc = cond;
}

void register_possible_exception(void)
{
    may_raise_exception = true;
}

static bool jit_bsr_hint_valid;
static uae_u32 jit_bsr_ret_m68k;
static uintptr jit_bsr_ret_pcp;
static bool jit_rts_fast_valid;
static uae_u32 jit_rts_fast_m68k;
static uintptr jit_rts_fast_pcp;
static bool jit_is_last_insn;
static bool jit_had_uncompiled_insn;
static uae_u32 jit_post_trace_pc;
static uintptr jit_post_trace_pcp;
static uintptr jit_post_trace_pc_oldp;
static uae_u32 jit_post_trace_spcflags;
static bool jit_jsr_ras_valid;
static uae_u32 jit_jsr_ras_ret_m68k;
static uintptr jit_jsr_ras_ret_pcp;
static bool jit_rts_ras_valid;
static bool jit_jmp_fast_valid;
static uae_u32 jit_jmp_fast_bank;
static uintptr jit_jmp_fast_base;
static int jit_jmp_fast_reg;

void register_bsr_ret_hint(uae_u32 ret_m68k, uintptr ret_pcp, uae_u32 insn_len)
{
    if (!canbang || special_mem || distrust_addr() || !currprefs.comp_constjump) {
        jit_bsr_hint_valid = false;
        return;
    }
    if (((ret_m68k - insn_len) >> 16) != (ret_m68k >> 16)) {
        jit_bsr_hint_valid = false;
        return;
    }
    if (!valid_address(ret_m68k, 2) || (uintptr)get_real_address(ret_m68k) != ret_pcp) {
        jit_bsr_hint_valid = false;
        return;
    }
    jit_bsr_hint_valid = true;
    jit_bsr_ret_m68k = ret_m68k;
    jit_bsr_ret_pcp = ret_pcp;
}

bool try_register_rts_fast(void)
{
    if (!jit_bsr_hint_valid || !jit_is_last_insn || jit_had_uncompiled_insn || !canbang || special_mem
        || distrust_addr() || !currprefs.comp_constjump || next_pc_p != 0)
        return false;
    jit_rts_fast_valid = true;
    jit_rts_fast_m68k = jit_bsr_ret_m68k;
    jit_rts_fast_pcp = jit_bsr_ret_pcp;
    return true;
}

bool try_register_jsr_fast(uae_u32 ret_m68k, uintptr ret_pcp, uae_u32 insn_len)
{
    if (!jit_is_last_insn || jit_had_uncompiled_insn || !canbang || special_mem
        || distrust_addr() || !currprefs.comp_constjump || next_pc_p != 0)
        return false;
    if (jit_post_trace_spcflags != 0 || (jit_post_trace_pc & 1) != 0)
        return false;
    if (jit_post_trace_pcp != jit_post_trace_pc_oldp)
        return false;
    if (!valid_address(jit_post_trace_pc, 2)
        || (uintptr)get_real_address(jit_post_trace_pc) != jit_post_trace_pcp)
        return false;
    if ((uae_u32)(start_pc + (jit_post_trace_pcp - (uintptr)start_pc_p)) != jit_post_trace_pc)
        return false;
    jit_rts_fast_valid = true;
    jit_rts_fast_m68k = jit_post_trace_pc;
    jit_rts_fast_pcp = jit_post_trace_pcp;

    const bool ras_ok = (ret_m68k & 1) == 0
        && (((ret_m68k - insn_len) >> 16) == (ret_m68k >> 16))
        && valid_address(ret_m68k, 2)
        && (uintptr)get_real_address(ret_m68k) == ret_pcp
        && (uae_u32)(start_pc + (ret_pcp - (uintptr)start_pc_p)) == ret_m68k
        && jit_post_trace_pcp == (uintptr)NATMEM_OFFSET + jit_post_trace_pc
        && ret_pcp == (uintptr)NATMEM_OFFSET + ret_m68k;
    if (ras_ok) {
        jit_jsr_ras_valid = true;
        jit_jsr_ras_ret_m68k = ret_m68k;
        jit_jsr_ras_ret_pcp = ret_pcp;
        jit_fpu_loop_ok = false;
    }
    return true;
}

bool try_register_rts_ras(void)
{
    if (!jit_is_last_insn || jit_had_uncompiled_insn || !canbang || special_mem
        || distrust_addr() || !currprefs.comp_constjump || next_pc_p != 0)
        return false;
    if ((uintptr)start_pc_p != (uintptr)NATMEM_OFFSET + start_pc)
        return false;
    jit_rts_ras_valid = true;
    return true;
}

bool try_register_jmp_fast(int srca)
{
    if (!jit_is_last_insn || jit_had_uncompiled_insn || !canbang || special_mem
        || distrust_addr() || currprefs.address_space_24 || !currprefs.comp_constjump
        || next_pc_p != 0 || jit_post_trace_spcflags != 0 || !jit_post_trace_pcp)
        return false;
    const uae_u32 bank = jit_post_trace_pc >> 16;
    const uintptr base = (uintptr)baseaddr[bank];
    if (base + (jit_post_trace_pc & ~1u) != jit_post_trace_pcp)
        return false;
    jit_jmp_fast_valid = true;
    jit_jmp_fast_bank = bank;
    jit_jmp_fast_base = base;
    if (srca < 16) {
        jit_jmp_fast_reg = srca;
    } else {
        mov_l_mr((uintptr)&regs.scratchregs[0], srca);
        jit_jmp_fast_reg = -1;
    }
    return true;
}

/* Note: get_handler may fail in 64 Bit environments, if direct_handler_to_use is
 *       outside 32 bit
 */
static uintptr get_handler(uintptr addr)
{
    blockinfo* bi = get_blockinfo_addr_new((void*)(uintptr)addr);
    return (uintptr)bi->direct_handler_to_use;
}

/* the jump target of the block being compiled to the block at <pc> */
static uintptr block_jump_target(uintptr pc)
{
    blockinfo* tbi = get_blockinfo_addr_new((void*)pc);
    int chain = jit_fpu_loop_ok ? jit_fpu_chain_mode : -2;
    return (uintptr)fpu_chain_target(chain, tbi, tbi->direct_handler_to_use);
}

/* This version assumes that it is writing *real* memory, and *will* fail
 *  if that assumption is wrong! No branches, no second chances, just
 *  straight go-for-it attitude */

static void writemem_real(int address, int source, int size)
{
    if (currprefs.address_space_24) {
        switch (size) {
        case 1: jnf_MEM_WRITE24_OFF_b(address, source); break;
        case 2: jnf_MEM_WRITE24_OFF_w(address, source); break;
        case 4: jnf_MEM_WRITE24_OFF_l(address, source); break;
        }
    } else {
        switch (size) {
        case 1: jnf_MEM_WRITE_OFF_b(address, source); break;
        case 2: jnf_MEM_WRITE_OFF_w(address, source); break;
        case 4: jnf_MEM_WRITE_OFF_l(address, source); break;
        }
    }
}

static inline void writemem_special(int address, int source, int offset)
{
    jnf_MEM_WRITEMEMBANK(address, source, offset);
}

void writebyte(int address, int source)
{
    if ((special_mem & S_WRITE) || distrust_byte())
        writemem_special(address, source, SIZEOF_VOID_P * 5);
    else
        writemem_real(address, source, 1);
}

void writeword(int address, int source)
{
    if ((special_mem & S_WRITE) || distrust_word())
        writemem_special(address, source, SIZEOF_VOID_P * 4);
    else
        writemem_real(address, source, 2);
}

void writelong(int address, int source)
{
    if ((special_mem & S_WRITE) || distrust_long())
        writemem_special(address, source, SIZEOF_VOID_P * 3);
    else
        writemem_real(address, source, 4);
}

// Now the same for clobber variant
void writeword_clobber(int address, int source)
{
    if ((special_mem & S_WRITE) || distrust_word())
        writemem_special(address, source, SIZEOF_VOID_P * 4);
    else
        writemem_real(address, source, 2);
    forget_about(source);
}

void writelong_clobber(int address, int source)
{
    if ((special_mem & S_WRITE) || distrust_long())
        writemem_special(address, source, SIZEOF_VOID_P * 3);
    else
        writemem_real(address, source, 4);
    forget_about(source);
}


/* This version assumes that it is reading *real* memory, and *will* fail
 *  if that assumption is wrong! No branches, no second chances, just
 *  straight go-for-it attitude */

static void readmem_real(int address, int dest, int size)
{
    if (currprefs.address_space_24) {
        switch (size) {
        case 1: jnf_MEM_READ24_OFF_b(dest, address); break;
        case 2: jnf_MEM_READ24_OFF_w(dest, address); break;
        case 4: jnf_MEM_READ24_OFF_l(dest, address); break;
        }
    } else {
        switch (size) {
        case 1: jnf_MEM_READ_OFF_b(dest, address); break;
        case 2: jnf_MEM_READ_OFF_w(dest, address); break;
        case 4: jnf_MEM_READ_OFF_l(dest, address); break;
        }
    }
}

static inline void readmem_special(int address, int dest, int offset)
{
    jnf_MEM_READMEMBANK(dest, address, offset);
}

void readbyte(int address, int dest)
{
    if ((special_mem & S_READ) || distrust_byte())
        readmem_special(address, dest, SIZEOF_VOID_P * 2);
    else
        readmem_real(address, dest, 1);
}

void readword(int address, int dest)
{
    if ((special_mem & S_READ) || distrust_word())
        readmem_special(address, dest, SIZEOF_VOID_P * 1);
    else
        readmem_real(address, dest, 2);
}

void readlong(int address, int dest)
{
    if ((special_mem & S_READ) || distrust_long())
        readmem_special(address, dest, SIZEOF_VOID_P * 0);
    else
        readmem_real(address, dest, 4);
}

/* This one might appear a bit odd... */
STATIC_INLINE void get_n_addr_old(int address, int dest)
{
    readmem_special(address, dest, SIZEOF_VOID_P * 6);
}

STATIC_INLINE void get_n_addr_real(int address, int dest)
{
    if (currprefs.address_space_24)
        jnf_MEM_GETADR24_OFF(dest, address);
    else
        jnf_MEM_GETADR_OFF(dest, address);
}

void get_n_addr(int address, int dest)
{
    if (special_mem || distrust_addr())
        get_n_addr_old(address, dest);
    else
        get_n_addr_real(address, dest);
}

void get_n_addr_jmp(int address, int dest)
{
    /* For this, we need to get the same address as the rest of UAE
       would --- otherwise we end up translating everything twice */
    if (special_mem || distrust_addr())
        get_n_addr_old(address, dest);
    else
        jnf_MEM_GETADR_JMP_OFF(dest, address);
}

/* base is a register, but dp is an actual value. 
   target is a register */
void calc_disp_ea_020(int base, uae_u32 dp, int target)
{
    int reg = (dp >> 12) & 15;
    int regd_shift = (dp >> 9) & 3;

    if (dp & 0x100) {
        int ignorebase = (dp & 0x80);
        int ignorereg = (dp & 0x40);
        int addbase = 0;
        int outer = 0;

        if ((dp & 0x30) == 0x20)
            addbase = (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2);
        if ((dp & 0x30) == 0x30)
            addbase = comp_get_ilong((m68k_pc_offset += 4) - 4);

        if ((dp & 0x3) == 0x2)
            outer = (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2);
        if ((dp & 0x3) == 0x3)
            outer = comp_get_ilong((m68k_pc_offset += 4) - 4);

        if ((dp & 0x4) == 0) {  /* add regd *before* the get_long */
            if (!ignorereg) {
                disp_ea20_target_mov(target, reg, regd_shift, ((dp & 0x800) == 0));
            } else {
                mov_l_ri(target, 0);
            }

            /* target is now regd */
            if (!ignorebase)
                arm_ADD_l(target, base);
            arm_ADD_l_ri(target, addbase);
            if (dp & 0x03)
                readlong(target, target);
        } else { /* do the getlong first, then add regd */
            if (!ignorebase) {
                mov_l_rr(target, base);
                arm_ADD_l_ri(target, addbase);
            } else {
                mov_l_ri(target, addbase);
            }
            if (dp & 0x03)
                readlong(target, target);

            if (!ignorereg) {
                disp_ea20_target_add(target, reg, regd_shift, ((dp & 0x800) == 0));
            }
        }
        arm_ADD_l_ri(target, outer);
    } else { /* 68000 version */
        if ((dp & 0x800) == 0) { /* Sign extend */
            sign_extend_16_rr(target, reg);
            lea_l_brr_indexed(target, base, target, 1 << regd_shift, (uae_s8)dp);
        } else {
            lea_l_brr_indexed(target, base, reg, 1 << regd_shift, (uae_s8)dp);
        }
    }
}

void set_cache_state(int enabled)
{
    if (enabled != cache_enabled)
        flush_icache_hard(3);
    cache_enabled = enabled;
}

int get_cache_state(void)
{
	return cache_enabled;
}

uae_u32 get_jitted_size(void)
{
	if (compiled_code)
		return JITPTR current_compile_p - JITPTR compiled_code;
	return 0;
}

static uint8 *do_alloc_code(uint32 size, int depth)
{
	UNUSED(depth);
    uint8*code = (uint8 *)vm_acquire_code(size, VM_MAP_DEFAULT | VM_MAP_32BIT);
	return code == VM_MAP_FAILED ? NULL : code;
}

static inline uint8 *alloc_code(uint32 size)
{
    uint8 *ptr = do_alloc_code(size, 0);
	/* allocated code must fit in 32-bit boundaries */
	/* ARM64 JIT is 64-bit pointer clean — tolerate high addresses. */
	if (ptr && (uintptr)ptr + size > (uintptr)0xffffffff) {
		static bool arm64_high_jit_logged = false;
		if (!arm64_high_jit_logged) {
			jit_log("ARM64: JIT code allocated above 32-bit boundary at %p (size %u)", ptr, size);
			arm64_high_jit_logged = true;
		}
	}
	return ptr;
}

static inline bool arm64_uncond_branch_reachable(uintptr from, uintptr to)
{
	/* AArch64 B immediate range: signed 26-bit immediate, shifted left by 2. */
	const intptr_t diff = (intptr_t)to - (intptr_t)from;
	const intptr_t min = -(128 * 1024 * 1024);
	const intptr_t max = (128 * 1024 * 1024) - 4;
	return diff >= min && diff <= max;
}

static inline bool arm64_cache_reaches_popall(uint8 *cache_start, uint32 cache_size_bytes)
{
	if (!cache_start || !cache_size_bytes || !popallspace) {
		return false;
	}
	const uintptr popall = (uintptr)popallspace;
	const uintptr start = (uintptr)cache_start;
	const uintptr end = start + cache_size_bytes - 4;
	return arm64_uncond_branch_reachable(start, popall) &&
		arm64_uncond_branch_reachable(end, popall);
}

#if defined(__APPLE__)
static uint8 *alloc_code_near_popall(uint32 size)
{
	if (!popallspace || size == 0) {
		return alloc_code(size);
	}
#ifdef MAP_JIT
	const int prot = PROT_READ | PROT_WRITE | PROT_EXEC;
	const int flags = MAP_PRIVATE | MAP_ANON | MAP_JIT;
	const uintptr page = (uintptr)uae_vm_page_size();
	const uintptr anchor = (uintptr)popallspace;
	const intptr_t max_delta = 120 * 1024 * 1024;
	const intptr_t step = 4 * 1024 * 1024;

	for (intptr_t delta = 0; delta <= max_delta; delta += step) {
		for (int dir = 0; dir < 2; dir++) {
			if (delta == 0 && dir == 1) {
				continue;
			}
			const intptr_t signed_delta = dir == 0 ? delta : -delta;
			uintptr hint = (uintptr)((intptr_t)anchor + signed_delta);
			hint &= ~(page - 1);
			void *p = mmap((void *)hint, size, prot, flags, -1, 0);
			if (p == MAP_FAILED) {
				continue;
			}
			uint8 *code = (uint8 *)p;
			if (arm64_cache_reaches_popall(code, size)) {
				return code;
			}
			munmap(code, size);
		}
	}
#endif
	/* Fallback allocation may place cache out of branch range, checked by caller. */
	return alloc_code(size);
}
#endif /* __APPLE__ */
STATIC_INLINE void create_popalls(void);

/* popallspace was allocated without room for a cache of this size, because
 * JIT was off at startup or the cache has grown since. A separately
 * allocated cache can land out of B/BL range of popallspace, so allocate
 * both again as one block and regenerate the stubs. Generated code leaves
 * popallspace through tail jumps only, so nothing runs from it here. */
static void realloc_popallspace_with_cache(void)
{
	if (popallspace) {
		vm_release(popallspace, popall_combined_alloc_size ? popall_combined_alloc_size : POPALLSPACE_SIZE);
		popallspace = NULL;
	}
	popall_combined_alloc_size = 0;
	popall_combined_cache_start = NULL;
	popall_combined_cache_kb = 0;
	pushall_call_handler = NULL;
	popall_execute_normal = NULL;
	popall_check_checksum = NULL;
	create_popalls();
	if (!pushall_call_handler || !popall_execute_normal) {
		return;
	}
	for (int i = 0; i < TAGSIZE; i += 2) {
		cache_tags[i].handler = (cpuop_func*)popall_execute_normal;
		cache_tags[i + 1].bi = NULL;
	}
}


void alloc_cache(void)
{
    if (compiled_code) {
        flush_icache_hard(3);
        /* Don't free if it's part of the combined popallspace block */
        if (compiled_code != popall_combined_cache_start) {
            vm_release(compiled_code, cache_size * 1024);
        }
        compiled_code = 0;
    }

    cache_size = currprefs.cachesize;
    if (cache_size == 0)
        return;

	if (!popall_combined_cache_start || (uint32)cache_size > popall_combined_cache_kb) {
		realloc_popallspace_with_cache();
	}
	/* Use pre-allocated cache from the combined popallspace block if available */
	if (popall_combined_cache_start && (uint32)cache_size <= popall_combined_cache_kb) {
		compiled_code = popall_combined_cache_start;
	} else {
		/* Fall back to separate allocation */
		while (!compiled_code && cache_size) {
			const uint32 cache_bytes = cache_size * 1024;
#if defined(__APPLE__)
			compiled_code = alloc_code_near_popall(cache_bytes);
#else
			compiled_code = alloc_code(cache_bytes);
#endif
			if (compiled_code && !arm64_cache_reaches_popall(compiled_code, cache_bytes)) {
				jit_log("ARM64: JIT cache %p (size %u) is out of branch range from popallspace %p",
					compiled_code, cache_bytes, popallspace);
				vm_release(compiled_code, cache_bytes);
				compiled_code = NULL;
			}
			if (compiled_code == NULL) {
				compiled_code = 0;
				cache_size /= 2;
			}
		}
	}

    if (compiled_code) {
		static bool arm64_jit_mode_logged = false;
		if (!arm64_jit_mode_logged) {
#if defined(__APPLE__)
			jit_log("ARM64 macOS JIT mode: MAP_JIT + write/execute switching");
#elif defined(__ANDROID__)
			jit_log("ARM64 Android JIT mode: RWX anonymous mapping");
#else
			jit_log("ARM64 JIT mode: RWX anonymous mapping");
#endif
			arm64_jit_mode_logged = true;
		}
        jit_log("<JIT compiler> : actual translation cache size : %d KB at %p-%p\n", cache_size, compiled_code, compiled_code + cache_size * 1024);
#ifdef USE_DATA_BUFFER
        max_compile_start = compiled_code + cache_size * 1024 - BYTES_PER_INST - DATA_BUFFER_SIZE;
#else
        max_compile_start = compiled_code + cache_size * 1024 - BYTES_PER_INST;
#endif
        current_compile_p = compiled_code;
        current_cache_size = 0;
#if defined(USE_DATA_BUFFER)
        reset_data_buffer();
#endif
    }
}

static void calc_checksum(blockinfo* bi, uae_u32* c1, uae_u32* c2)
{
    jit_checksum checksum;

    const checksum_info* csi = bi->csi;
    Dif(!csi) abort();
    while (csi) {
        checksum.add_range(csi->start_p, csi->length, MAX_CHECKSUM_LEN);
        csi = csi->next;
    }

    *c1 = checksum.low();
    *c2 = checksum.high();
}

int check_for_cache_miss(void)
{
    blockinfo* bi = get_blockinfo_addr(regs.pc_p);

    if (bi) {
        int cl = cacheline(regs.pc_p);
        if (bi != cache_tags[cl + 1].bi) {
            raise_in_cl_list(bi);
            return 1;
        }
    }
    return 0;
}


static void recompile_block(void)
{
#ifdef JIT_DEBUG_MEM_CORRUPTION
    jit_dbg_check_vec2_dispatch("recompile_block");
#endif
    /* An existing block's countdown code has expired. We need to make
       sure that execute_normal doesn't refuse to recompile due to a
       perceived cache miss... */
    blockinfo* bi = get_blockinfo_addr(regs.pc_p);

    Dif(!bi)
        jit_abort("recompile_block");
    raise_in_cl_list(bi);
    execute_normal();
}

/* A block was entered with an FPCR whose mode (fpu_jit_fpcr_mode()) is not the
   one its FPU code was compiled for. Recompile it for the current FPCR. */
static void fpu_mode_recompile(void)
{
    blockinfo* bi = get_blockinfo_addr(regs.pc_p);

    Dif(!bi)
        jit_abort("fpu_mode_recompile");
    if (bi->fpu_trips < FPU_JIT_FPCR_TRIPS)
        bi->fpu_trips++;
    fpu_jit_log_recompile(m68k_getpc(), bi->fpu_trips >= FPU_JIT_FPCR_TRIPS ?
        FPU_JIT_MODE_EXACT : fpu_jit_fpcr_mode(regs.fpcr), bi->fpu_trips);
    bi->status = BI_NEED_RECOMP;
    raise_in_cl_list(bi);
    execute_normal();
}

static void cache_miss(void)
{
#ifdef JIT_DEBUG_MEM_CORRUPTION
    jit_dbg_check_vec2_dispatch("cache_miss");
#endif
    blockinfo* bi = get_blockinfo_addr(regs.pc_p);
#if COMP_DEBUG
    uae_u32     cl = cacheline(regs.pc_p);
    blockinfo* bi2 = get_blockinfo(cl);
#endif

    if (!bi) {
        execute_normal(); /* Compile this block now */
        return;
    }
    Dif(!bi2 || bi == bi2) {
        jit_abort("Unexplained cache miss %p %p", bi, bi2);
    }
    raise_in_cl_list(bi);
}

static int called_check_checksum(blockinfo* bi);

static inline int block_check_checksum(blockinfo* bi)
{
    uae_u32 c1, c2;
    int isgood;

    if (bi->status != BI_NEED_CHECK)
        return 1;  /* This block is in a checked state */

    if (bi->c1 || bi->c2)
        calc_checksum(bi, &c1, &c2);
    else
        c1 = c2 = 1;  /* Make sure it doesn't match */

    isgood = (c1 == bi->c1 && c2 == bi->c2);

    if (isgood) {
        /* This block is still OK. So we reactivate. Of course, that
           means we have to move it into the needs-to-be-flushed list */
        bi->handler_to_use = bi->handler;
        set_dhtu(bi, bi->direct_handler);
        bi->status = BI_CHECKING;
        isgood = called_check_checksum(bi) != 0;
    }
    if (isgood) {
        jit_log2("reactivate %p/%p (%x %x/%x %x)", bi, bi->pc_p, c1, c2, bi->c1, bi->c2);
        remove_from_list(bi);
        add_to_active(bi);
        raise_in_cl_list(bi);
        bi->status = BI_ACTIVE;
    } else {
        /* This block actually changed. We need to invalidate it,
           and set it up to be recompiled */
        jit_log2("discard %p/%p (%x %x/%x %x)", bi, bi->pc_p, c1, c2, bi->c1, bi->c2);
        invalidate_block(bi);
        raise_in_cl_list(bi);
    }
    return isgood;
}

static int called_check_checksum(blockinfo* bi)
{
    int isgood = 1;
    int i;

    for (i = 0; i < 2 && isgood; i++) {
        if (bi->dep[i].jmp_off) {
            isgood = block_check_checksum(bi->dep[i].target);
        }
    }
    return isgood;
}

static void check_checksum(void)
{
    blockinfo* bi = get_blockinfo_addr(regs.pc_p);
    uae_u32 cl = cacheline(regs.pc_p);
    blockinfo* bi2 = get_blockinfo(cl);

    /* These are not the droids you are looking for...  */
    if (!bi) {
        /* Whoever is the primary target is in a dormant state, but
           calling it was accidental, and we should just compile this
           new block */
        execute_normal();
        return;
    }
    if (bi != bi2) {
        /* The block was hit accidentally, but it does exist. Cache miss */
        cache_miss();
        return;
    }

    if (!block_check_checksum(bi))
        execute_normal();
}

STATIC_INLINE void match_states(blockinfo* bi)
{
    if (bi->status == BI_NEED_CHECK) {
        block_check_checksum(bi);
    }
}

STATIC_INLINE void create_popalls(void)
{
    int i, r;

    if (popallspace == NULL) {
        /* On ARM64, allocate popallspace + JIT cache as one contiguous block
         * to guarantee the cache is within B/BL branch range (+-128 MB). */
        if (currprefs.cachesize > 0) {
            const uint32 cache_kb = currprefs.cachesize;
            const size_t cache_bytes = (size_t)cache_kb * 1024;
            const size_t combined_size = POPALLSPACE_SIZE + cache_bytes;
            jit_log("ARM64: allocating popallspace+cache (cache=%u KB, total=%zu bytes)",
                cache_kb, combined_size);
            popallspace = alloc_code(combined_size);
            if (popallspace) {
                popall_combined_alloc_size = combined_size;
                popall_combined_cache_start = popallspace + POPALLSPACE_SIZE;
                popall_combined_cache_kb = cache_kb;
                jit_log("ARM64: combined popallspace+cache allocation at %p (%u KB cache)",
                    popallspace, cache_kb);
            } else {
                /* Fall back to popallspace-only allocation */
                popall_combined_alloc_size = 0;
                popall_combined_cache_start = NULL;
                popall_combined_cache_kb = 0;
                jit_log("ARM64: combined popallspace+cache allocation failed; retrying popallspace-only (%u bytes)",
                    (unsigned)POPALLSPACE_SIZE);
                popallspace = alloc_code(POPALLSPACE_SIZE);
            }
        } else {
            popall_combined_alloc_size = 0;
            popall_combined_cache_start = NULL;
            popall_combined_cache_kb = 0;
            popallspace = alloc_code(POPALLSPACE_SIZE);
        }
        if (popallspace == NULL) {
            jit_log("WARNING: Could not allocate popallspace!");
            if (currprefs.cachesize > 0)
            {
#if defined(_WIN32) && defined(CPU_AARCH64)
                /* Windows ARM64: RWX allocations can be denied by VBS/HVCI or
                 * similar security policies (commonly seen in VMware WoA VMs).
                 * Rather than jit_abort() (which kills the process), log
                 * clearly and fall back to the interpreter — the caller will
                 * call disable_jit_runtime() on our NULL pushall_call_handler. */
                jit_log("ARM64: Windows RWX allocation denied — disabling JIT. "
                    "Check VBS/HVCI/Arbitrary Code Guard policy in the VM.");
#else
                jit_abort("Could not allocate popallspace!");
#endif
            }
            /* This is not fatal if JIT is not used. If JIT is
             * turned on, it will crash, but it would have crashed
             * anyway. */
            return;
        }
    }
	jit_begin_write_window();

    current_compile_p = popallspace;
    set_target(current_compile_p);
    jit_active_emit_start = popallspace;


  /* We need to guarantee 16-byte stack alignment on x86 at any point
     within the JIT generated code. We have multiple exit points
     possible but a single entry. A "jmp" is used so that we don't
     have to generate stack alignment in generated code that has to
     call external functions (e.g. a generic instruction handler).

     In summary, JIT generated code is not leaf so we have to deal
     with it here to maintain correct stack alignment. */
    current_compile_p = get_target();
    pushall_call_handler = get_target();
    raw_push_regs_to_preserve();
#ifdef JIT_DEBUG
    write_log("Address of regs: 0x%016x, regs.pc_p: 0x%016x\n", &regs, &regs.pc_p);
    write_log("Address of natmem_offset: 0x%016x, natmem_offset = 0x%016x\n", &natmem_offset, natmem_offset);
    write_log("Address of cache_tags: 0x%016x\n", cache_tags);
#endif
    compemu_raw_init_r_regstruct((uintptr)&regs);
    compemu_raw_jmp_pc_tag();

    /* now the exit points */
    popall_execute_normal_setpc = get_target();
    compemu_raw_store_pc_state_from_work1();
    popall_execute_normal = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)execute_normal);

    popall_check_checksum_setpc = get_target();
    compemu_raw_store_pc_state_from_work1();
    popall_check_checksum = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)check_checksum);

    popall_exec_nostats_setpc = get_target();
    compemu_raw_store_pc_state_from_work1();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)exec_nostats);

    popall_recompile_block = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)recompile_block);

    popall_fpu_mode_recompile = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)fpu_mode_recompile);

    popall_do_nothing = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)do_nothing);

    popall_cache_miss = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)cache_miss);

    popall_execute_exception = get_target();
    compemu_raw_fpsr_settle();
    raw_pop_preserved_regs();
    compemu_raw_jmp((uintptr)execute_exception);

    /* Shared slow path for guarded BSR->RTS / JSR target mismatches.
       Inputs: REG_WORK1 (W2) = 32-bit target 68k PC (zero-extended in X2),
               REG_WORK2 (W3) = scaled_cycles(totcycles). */
    popall_indirect_jmp = get_target();
    STR_wXi(REG_WORK1, R_REGSTRUCT, (uintptr)&regs.pc - (uintptr)&regs);
    LOAD_U64(REG_WORK4, (uintptr)baseaddr);
    LSR_wwi(REG_WORK3, REG_WORK1, 16);
    LDR_xXxLSLi(REG_WORK4, REG_WORK4, REG_WORK3, 1);
    ADD_xxx(REG_WORK4, REG_WORK4, REG_WORK1);
    CLEAR_xxbit(REG_WORK4, REG_WORK4, 0);
    STR_xXi(REG_WORK4, R_REGSTRUCT, (uintptr)&regs.pc_oldp - (uintptr)&regs);
    STR_xXi(REG_WORK4, R_REGSTRUCT, (uintptr)&regs.pc_p - (uintptr)&regs);
    LDR_wXi(REG_WORK1, R_COUNTDOWN, 0);
    SUB_www(REG_WORK1, REG_WORK1, REG_WORK2);
    STR_wXi(REG_WORK1, R_COUNTDOWN, 0);
    TBNZ_xii(REG_WORK1, 31, 4);
    UBFIZ_xxii(REG_WORK4, REG_WORK4, 0, 16);
    LDR_xXxLSLi(REG_WORK1, R_CACHE_TAGS, REG_WORK4, 1);
    BR_x(REG_WORK1);
    {
        uae_u32* branchadd = (uae_u32*)get_target();
        B_i(0);
        write_jmp_target(branchadd, (uintptr)popall_do_nothing);
    }

#if defined(USE_DATA_BUFFER)
    reset_data_buffer();
#endif

    // no need to further write into popallspace
    // ARM64 has separate I-cache and D-cache: we MUST flush the I-cache
    // after writing code before making it executable, or we'll execute
    // stale/random data from the I-cache.
    jit_active_emit_start = nullptr;
    if ((uintptr)get_target() - (uintptr)popallspace > (uintptr)POPALLSPACE_SIZE)
        jit_abort("popallspace overflow (%zu > %d)", (size_t)((uintptr)get_target() - (uintptr)popallspace), POPALLSPACE_SIZE);
    flush_cpu_icache((void *)popallspace, (void *)get_target());
	jit_end_write_window();
}

static inline void reset_lists(void)
{
    int i;

    for (i = 0; i < MAX_HOLD_BI; i++)
        hold_bi[i] = NULL;
    active = NULL;
    dormant = NULL;
}

static void prepare_block(blockinfo* bi)
{
    int i;

	jit_begin_write_window();
    set_target(current_compile_p);
    jit_active_emit_start = current_compile_p;
    bi->direct_pen = (cpuop_func*)get_target();
    compemu_raw_execute_normal((uintptr) & (bi->pc_p));

    bi->direct_pcc = (cpuop_func*)get_target();
    compemu_raw_check_checksum((uintptr) & (bi->pc_p));

    jit_active_emit_start = nullptr;
    flush_cpu_icache((void*)current_compile_p, (void*)target);
	jit_end_write_window();
    current_compile_p = get_target();

    bi->deplist = NULL;
    for (i = 0; i < 2; i++) {
        bi->dep[i].prev_p = NULL;
        bi->dep[i].next = NULL;
    }
    bi->status = BI_INVALID;
    bi->needed_flags = FLAG_ALL;
}

void compemu_reset(void)
{
    flush_icache = lazy_flush ? flush_icache_lazy : flush_icache_hard;
    set_cache_state(0);
}

// OPCODE is in big endian format
static inline void reset_compop(int opcode)
{
    compfunctbl[opcode] = NULL;
    nfcompfunctbl[opcode] = NULL;
}

void build_comp(void)
{
    int i, j;
    unsigned long opcode;
    const struct comptbl* tbl = op_smalltbl_0_comp_ff;
    const struct comptbl* nftbl = op_smalltbl_0_comp_nf;
    unsigned int cpu_level = (currprefs.cpu_model - 68000) / 10;
    if (cpu_level > 4)
        cpu_level--;
#ifdef NOFLAGS_SUPPORT_GENCOMP
    const struct cputbl* nfctbl = uaegetjitcputbl();
#endif

    regs.mem_banks = (uintptr)mem_banks;
    regs.cache_tags = (uintptr)cache_tags;

    jit_log("<JIT compiler> : building compiler function tables");

    for (opcode = 0; opcode < 65536; opcode++) {
        reset_compop(opcode);
#ifdef NOFLAGS_SUPPORT_GENCOMP
        nfcpufunctbl[opcode] = op_illg;
#endif
        prop[opcode].use_flags = FLAG_ALL;
        prop[opcode].set_flags = FLAG_ALL;
        prop[opcode].cflow = fl_trap; // ILLEGAL instructions do trap
    }

    for (i = 0; tbl[i].opcode < 65536; i++) {
        int cflow = table68k[tbl[i].opcode].cflow;
        if (follow_const_jumps && (tbl[i].specific & COMP_OPCODE_ISCJUMP))
            cflow = fl_const_jump;
        else
            cflow &= ~fl_const_jump;
        prop[cft_map(tbl[i].opcode)].cflow = cflow;

        bool uses_fpu = (tbl[i].specific & COMP_OPCODE_USES_FPU) != 0;
        if (uses_fpu && avoid_fpu)
            compfunctbl[cft_map(tbl[i].opcode)] = NULL;
        else
            compfunctbl[cft_map(tbl[i].opcode)] = tbl[i].handler;
    }

    for (i = 0; nftbl[i].opcode < 65536; i++) {
        bool uses_fpu = (nftbl[i].specific & COMP_OPCODE_USES_FPU) != 0;
        if (uses_fpu && avoid_fpu)
            nfcompfunctbl[cft_map(nftbl[i].opcode)] = NULL;
        else
            nfcompfunctbl[cft_map(nftbl[i].opcode)] = nftbl[i].handler;
        for (j = 0; nfctbl[j].handler_ff; j++) {
            if (nfctbl[j].opcode == nftbl[i].opcode) {
#ifdef NOFLAGS_SUPPORT_GENCOMP
#ifdef NOFLAGS_SUPPORT_GENCPU
                nfcpufunctbl[cft_map(nftbl[i].opcode)] = nfctbl[j].handler_nf;
#else
                nfcpufunctbl[cft_map(nftbl[i].opcode)] = nfctbl[j].handler_ff;
#endif
#endif
                break;
            }
        }
        if (!nfctbl[j].handler_ff && currprefs.cachesize) {
            int mnemo = table68k[nftbl[i].opcode].mnemo;
            struct mnemolookup* lookup;
            for (lookup = lookuptab; lookup->mnemo != mnemo; lookup++)
                ;
            char* s = ua(lookup->name);
            jit_log("%04x (%s) unavailable", nftbl[i].opcode, s);
            xfree(s);
        }
    }

#ifdef NOFLAGS_SUPPORT_GENCOMP
#ifdef NOFLAGS_SUPPORT_GENCPU
    for (i = 0; nfctbl[i].handler_nf; i++) {
        nfcpufunctbl[cft_map(nfctbl[i].opcode)] = nfctbl[i].handler_nf;
    }
#else
    for (i = 0; nfctbl[i].handler_ff; i++) {
        nfcpufunctbl[cft_map(nfctbl[i].opcode)] = nfctbl[i].handler_ff;
    }
#endif
#endif

    for (opcode = 0; opcode < 65536; opcode++) {
        compop_func* f;
        compop_func* nff;
#ifdef NOFLAGS_SUPPORT_GENCOMP
        cpuop_func* nfcf;
#endif
        int isaddx, cflow;

        if (table68k[opcode].mnemo == i_ILLG || table68k[opcode].clev > cpu_level)
            continue;

        if (table68k[opcode].handler != -1) {
            f = compfunctbl[cft_map(table68k[opcode].handler)];
            nff = nfcompfunctbl[cft_map(table68k[opcode].handler)];
#ifdef NOFLAGS_SUPPORT_GENCOMP
            nfcf = nfcpufunctbl[cft_map(table68k[opcode].handler)];
#endif
            isaddx = prop[cft_map(table68k[opcode].handler)].is_addx;
            prop[cft_map(opcode)].is_addx = isaddx;
            cflow = prop[cft_map(table68k[opcode].handler)].cflow;
            prop[cft_map(opcode)].cflow = cflow;
            compfunctbl[cft_map(opcode)] = f;
            nfcompfunctbl[cft_map(opcode)] = nff;
#ifdef NOFLAGS_SUPPORT_GENCOMP
            Dif(nfcf == op_illg)
                abort();
            nfcpufunctbl[cft_map(opcode)] = nfcf;
#endif
        }
        prop[cft_map(opcode)].set_flags = table68k[opcode].flagdead;
        prop[cft_map(opcode)].use_flags = table68k[opcode].flaglive;
        if (table68k[opcode].mnemo == i_DIVU || table68k[opcode].mnemo == i_DIVS || table68k[opcode].mnemo == i_DIVL) {
            if (currprefs.cpu_model >= 68040)
                prop[cft_map(opcode)].use_flags |= FLAG_CZNV;
            nfcompfunctbl[cft_map(opcode)] = compfunctbl[cft_map(opcode)];
            if (compfunctbl[cft_map(opcode)] && !currprefs.cputester)
                prop[cft_map(opcode)].cflow |= fl_inline_trap;
        } else if (table68k[opcode].mnemo == i_ABCD || table68k[opcode].mnemo == i_SBCD || table68k[opcode].mnemo == i_NBCD) {
            prop[cft_map(opcode)].use_flags |= FLAG_Z | FLAG_X;
            if (currprefs.cpu_model >= 68040)
                prop[cft_map(opcode)].use_flags |= FLAG_N | FLAG_V;
            nfcompfunctbl[cft_map(opcode)] = compfunctbl[cft_map(opcode)];
        } else if (table68k[opcode].mnemo == i_CHK2) {
            if (currprefs.cpu_model == 68040)
                prop[cft_map(opcode)].use_flags |= FLAG_CZNV;
            nfcompfunctbl[cft_map(opcode)] = compfunctbl[cft_map(opcode)];
            if (compfunctbl[cft_map(opcode)] && !currprefs.cputester)
                prop[cft_map(opcode)].cflow |= fl_inline_trap;
        }
        /* Unconditional jumps don't evaluate condition codes, so they
         * don't actually use any flags themselves */
        if (prop[cft_map(opcode)].cflow & fl_const_jump)
            prop[cft_map(opcode)].use_flags = 0;
    }

    for (i = 0; nfctbl[i].handler_ff != NULL; i++) {
        if (nfctbl[i].specific)
            nfcpufunctbl[cft_map(nfctbl[i].opcode)] = nfctbl[i].handler_ff;
    }

    int count = 0;
    for (opcode = 0; opcode < 65536; opcode++) {
        if (compfunctbl[cft_map(opcode)])
            count++;
    }
    jit_log("<JIT compiler> : supposedly %d compileable opcodes!", count);

	/* Initialise state */
	create_popalls();
	if (!pushall_call_handler || !popall_execute_normal) {
		disable_jit_runtime("failed to initialize JIT dispatcher stubs (popallspace)");
		return;
	}
	alloc_cache();
	if (currprefs.cachesize == 0)
		return;
	if (!compiled_code) {
		disable_jit_runtime("failed to allocate ARM64 JIT code cache");
		return;
	}
	reset_lists();

    for (i = 0; i < TAGSIZE; i += 2) {
        cache_tags[i].handler = (cpuop_func*)popall_execute_normal;
        cache_tags[i + 1].bi = NULL;
    }
    compemu_reset();
}

static void flush_icache_none(int v)
{
    /* Nothing to do.  */
}

void flush_icache_hard(int n)
{
    blockinfo* bi, * dbi;

    bi = active;
    while (bi) {
        cache_tags[cacheline(bi->pc_p)].handler = (cpuop_func*)popall_execute_normal;
        cache_tags[cacheline(bi->pc_p) + 1].bi = NULL;
        dbi = bi;
        bi = bi->next;
        free_blockinfo(dbi);
    }
    bi = dormant;
    while (bi) {
        cache_tags[cacheline(bi->pc_p)].handler = (cpuop_func*)popall_execute_normal;
        cache_tags[cacheline(bi->pc_p) + 1].bi = NULL;
        dbi = bi;
        bi = bi->next;
        free_blockinfo(dbi);
    }

    for (int i = 0; i < MAX_HOLD_BI; i++) {
        if (hold_bi[i]) {
            free_blockinfo(hold_bi[i]);
            hold_bi[i] = NULL;
        }
    }

    reset_lists();
    if (!compiled_code)
        return;

#if defined(USE_DATA_BUFFER)
    reset_data_buffer();
#endif

    current_compile_p = compiled_code;
    set_special(0); /* To get out of compiled code */
}

/* "Soft flushing" --- instead of actually throwing everything away,
we simply mark everything as "needs to be checked".
*/

static inline void flush_icache_lazy(int v)
{
    blockinfo* bi;
    blockinfo* bi2;

    if (v == 4) {
        flush_icache_hard(v);
        return;
    }
    if (!active)
        return;

    jit_begin_write_window();
    bi = active;
    while (bi) {
        uae_u32 cl = cacheline(bi->pc_p);
        if (bi->status == BI_INVALID || bi->status == BI_NEED_RECOMP) {
            if (bi == cache_tags[cl + 1].bi)
                cache_tags[cl].handler = (cpuop_func*)popall_execute_normal;
            bi->handler_to_use = (cpuop_func*)popall_execute_normal;
            set_dhtu(bi, bi->direct_pen);
            bi->status = BI_INVALID;
        } else {
            if (bi == cache_tags[cl + 1].bi)
                cache_tags[cl].handler = (cpuop_func*)popall_check_checksum;
            bi->handler_to_use = (cpuop_func*)popall_check_checksum;
            set_dhtu(bi, bi->direct_pcc);
            bi->status = BI_NEED_CHECK;
        }
        bi2 = bi;
        bi = bi->next;
    }
    jit_end_write_window();
    /* bi2 is now the last entry in the active list */
    bi2->next = dormant;
    if (dormant)
        dormant->prev_p = &(bi2->next);

    dormant = active;
    active->prev_p = &dormant;
    active = NULL;
}

int failure;

static inline unsigned int get_opcode_cft_map(unsigned int f)
{
    return uae_bswap_16(f);
}
#define DO_GET_OPCODE(a) (get_opcode_cft_map((uae_u16)*(a)))

/* Which fl_trap opcodes force whole-block interpretation. The policy itself
 * lives in src/jit/jit_trap_policy.h, where tests/jit_trap_policy_test.cpp can
 * assert it without building the emulator; that header documents why each
 * group demotes or does not. */
static bool jit_trap_demote_opcode(uae_u32 op)
{
    /* op is already the true opcode (DO_GET_OPCODE mapped it once); a
     * second get_opcode_cft_map() would index junk. See #2315. */
    return jit_trap_demote_mnemo(table68k[op].mnemo);
}

/* Must compiled code for this instruction set regs.fpu_state, as
 * fpuop_arithmetic() and maybe_idle_state() do in the interpreter? The exact
 * core's FPP code and helpers do it themselves. */
static bool jit_sets_fpu_state(uae_u32 op)
{
    switch (table68k[op].mnemo) {
    case i_FPP:
        return jit_fpu_enabled();
    case i_FBcc:
    case i_FScc:
        return currprefs.fpu_model == 68881 || currprefs.fpu_model == 68882;
    default:
        return false;
    }
}

void compile_block(cpu_history* pc_hist, int blocklen, int totcycles)
{
    if (cache_enabled && compiled_code && currprefs.cpu_model >= 68020) {
		jit_begin_write_window();
#ifdef PROFILE_COMPILE_TIME
        compile_count++;
        clock_t start_time = clock();
#endif

        /* OK, here we need to 'compile' a block */
        int i;
        int r;
        int was_comp = 0;
        uae_u8 liveflags[MAXRUN + 1];
        bool trace_in_rom = isinrom((uintptr)pc_hist[0].location) != 0;
        bool ram_trap_block = false;
        bool ram_trap_any = false;
        uintptr max_pcp = (uintptr)pc_hist[blocklen - 1].location;
        uintptr min_pcp = max_pcp;
        uae_u32 cl = cacheline(pc_hist[0].location);
		void* specflags=(void*)&regs.spcflags;
        blockinfo* bi = NULL;
        blockinfo* bi2;
		int extra_len=0;
        const bool indirect_rtarea_block =
            currprefs.uaeboard > 2 && isinrtarea((uintptr)pc_hist[0].location) != 0;
        bool unsafe_special_mem_block = indirect_rtarea_block;
        const bool unsafe_compile_fallbacks = jit_use_compile_fallbacks();

        redo_current_block = 0;
        if (current_compile_p >= MAX_COMPILE_PTR)
            flush_icache_hard(3);

        alloc_blockinfos();

        bi = get_blockinfo_addr_new(pc_hist[0].location);
        bi2 = get_blockinfo(cl);

        optlev = bi->optlevel;
        /* When cpu_compatible is set, force blocks to interpreter mode */
        if (currprefs.cpu_compatible) {
            optlev = 0;
        }
        if (bi->status != BI_INVALID) {
            Dif(bi != bi2) {
                /* I don't think it can happen anymore. Shouldn't, in
                   any case. So let's make sure... */
                jit_abort("WOOOWOO count=%d, ol=%d %p %p", bi->count, bi->optlevel, bi->handler_to_use, cache_tags[cl].handler);
            }

            Dif(bi->count != -1 && bi->status != BI_NEED_RECOMP) {
                jit_abort("bi->count=%d, bi->status=%d,bi->optlevel=%d", bi->count, bi->status, bi->optlevel);
                /* What the heck? We are not supposed to be here! */
            }
        }
        if (bi->count == -1) {
            if (currprefs.cpu_compatible) {
                optlev = 0;
            } else
            {
            optlev++;
            while (!optcount[optlev])
                optlev++;
            bi->count = optcount[optlev] - 1;
            }
        }
        current_block_pc_p = JITPTR pc_hist[0].location;

        /* Save successor needed_flags BEFORE remove_deps clears them.
           On recompilation, deps still point to the previous successor blocks.
           Use their needed_flags to initialize liveflags[blocklen] more
           precisely than the conservative FLAG_ALL. This allows the backward
           liveflags analysis to eliminate more flag operations within the block.
           First compilation or after invalidation: deps are NULL, falls back to FLAG_ALL.
           Only use needed_flags from blocks that have actually been compiled
           (status != BI_INVALID), since uncompiled blocks have uninitialized flags. */
        uae_u8 successor_flags = FLAG_ALL;
        if (bi->dep[0].target && bi->dep[0].target->status != BI_INVALID) {
            successor_flags = bi->dep[0].target->needed_flags;
            if (bi->dep[1].target) {
                if (bi->dep[1].target->status != BI_INVALID)
                    successor_flags |= bi->dep[1].target->needed_flags;
                else
                    successor_flags = FLAG_ALL; /* dep[1] uncompiled, be conservative */
            }
        }

        remove_deps(bi); /* We are about to create new code */
        bi->optlevel = optlev;
        bi->pc_p = (uae_u8*)pc_hist[0].location;
        free_checksum_info_chain(bi->csi);
        bi->csi = NULL;

        liveflags[blocklen] = successor_flags; /* Use successor info if available, else FLAG_ALL */
        bool has_fpu_gen = false;
        i = blocklen;
        while (i--) {
            uae_u16* currpcp = pc_hist[i].location;
            uae_u32 op = DO_GET_OPCODE(currpcp);

            if ((op & 0xff00) == 0xf200)	/* arithmetic, FScc, FBcc */
                has_fpu_gen = true;

            trace_in_rom = trace_in_rom && isinrom((uintptr)currpcp);
            if ((prop[op].cflow & fl_trap) && !isinrom((uintptr)currpcp)) {
                ram_trap_any = true;
                if (jit_trap_demote_opcode(op))
                    ram_trap_block = true;
            }
            if (follow_const_jumps && is_const_jump(op)) {
                checksum_info* csi = alloc_checksum_info();
                csi->start_p = (uae_u8*)min_pcp;
                csi->length = JITPTR max_pcp - JITPTR min_pcp + LONGEST_68K_INST;
                csi->next = bi->csi;
                bi->csi = csi;
                max_pcp = (uintptr)currpcp;
            }
            min_pcp = (uintptr)currpcp;

            if (!currprefs.compnf) {
                liveflags[i] = FLAG_ALL;
            }
            else
            {
                liveflags[i] = ((liveflags[i + 1] & (~prop[op].set_flags)) | prop[op].use_flags);
                if (prop[op].is_addx && (liveflags[i + 1] & FLAG_Z) == 0)
                    liveflags[i] &= ~FLAG_Z;
            }
        }

        checksum_info* csi = alloc_checksum_info();
        csi->start_p = (uae_u8*)min_pcp;
        csi->length = max_pcp - min_pcp + LONGEST_68K_INST;
        csi->next = bi->csi;
        bi->csi = csi;

        bi->needed_flags = liveflags[0];

        if (ram_trap_block || (currprefs.cputester && ram_trap_any)) {
            /* RAM test code can rewrite branch targets around fallback/trap
             * opcodes before active compiled blocks are invalidated; and
             * mixing interpreted trap/fallback opcodes with compiled flag
             * readers inside one block can expose stale lazy-flag state.
             * Interpret blocks carrying structural/supervisor trap opcodes
             * (and, under the CPU tester, every trap-bearing block) so
             * exception frames and flag capture use current state.
             *
             * Blocks whose only trap opcodes are hot user-mode arithmetic
             * ones (DIVU/DIVS/DIVL, CHK) stay compiled: the opcode runs via
             * the per-opcode fallback, which syncs the 68k PC before the
             * interpreter handler call (#2299). */
            optlev = 0;
            bi->optlevel = optlev;
            bi->count = -1;
        }

        /* This is the non-direct handler */
        was_comp = 0;

        /* Start each block on a cache line. The padding is never executed. */
        while ((uintptr)get_target() & 63)
            _W(0xd503201f); /* NOP */

        bi->direct_handler = (cpuop_func*)get_target();
        clear_fpu_chain(bi);
        set_dhtu(bi, bi->direct_handler);
        bi->status = BI_COMPILING;
        current_block_start_target = (uintptr)get_target();
        jit_active_emit_start = (uae_u8*)current_block_start_target;
        uae_u32* fpu_enter_branch = NULL;
        uae_u32* fpu_enter_resume = NULL;
        int fpu_enter_mode = -1;
        jit_fpu_host_flags = false;
        jit_fpu_host_settle = jit_fpu_enabled() && currprefs.fpu_model;
        jit_fpu_chain_mode = -2;
        jit_fpu_loop_ok = true;

        if (bi->count >= 0) { /* Need to generate countdown code */
            compemu_raw_set_pc_i((uintptr)pc_hist[0].location);
            compemu_raw_dec_m((uintptr) & (bi->count));
            compemu_raw_maybe_recompile();
        }
        if (optlev == 0
            || unsafe_special_mem_block
            ) { /* No need to actually translate */
          /* Execute normally without keeping stats */
            compemu_raw_exec_nostats((uintptr)pc_hist[0].location);
        } else {
            reg_alloc_run = 0;
            next_pc_p = 0;
            taken_pc_p = 0;
            branch_cc = 0; // Only to be initialized. Will be set together with next_pc_p
            jit_exc_stub_count = 0;
            jit_bsr_hint_valid = false;
            jit_rts_fast_valid = false;
            jit_jsr_ras_valid = false;
            jit_rts_ras_valid = false;
            jit_jmp_fast_valid = false;
            jit_is_last_insn = false;
            jit_had_uncompiled_insn = false;
            jit_post_trace_pc = regs.pc;
            jit_post_trace_pcp = (uintptr)regs.pc_p;
            jit_post_trace_pc_oldp = (uintptr)regs.pc_oldp;
            jit_post_trace_spcflags = regs.spcflags;

            comp_pc_p = (uae_u8*)pc_hist[0].location;
            init_comp();
            was_comp = 1;

            /* compile for the mode of the current FPCR, and recompile when
               the block is entered in another (fpu_mode_recompile()) */
            const bool fpu_gen = has_fpu_gen && jit_fpu_enabled() && currprefs.fpu_model;
            int fpcr_mode = fpu_jit_fpcr_mode(regs.fpcr);
            if (bi->fpu_trips >= FPU_JIT_FPCR_TRIPS)
                fpcr_mode = FPU_JIT_MODE_EXACT;
            jit_fpu_exact_block = fpcr_mode == FPU_JIT_MODE_EXACT;
            jit_fpu_single_block = fpcr_mode == FPU_JIT_MODE_SINGLE;
            if (fpu_gen) {
                fpu_enter_mode = bi->fpu_trips < FPU_JIT_FPCR_TRIPS ? fpcr_mode : -1;
                fpu_enter_branch = compemu_raw_fpu_enter(fpu_enter_mode);
                fpu_enter_resume = (uae_u32*)get_target();
                jit_fpu_host_flags = true;
                jit_fpu_host_settle = false;
                jit_fpu_chain_mode = fpu_enter_mode;
                /* no countdown code above the entry */
                if (bi->count < 0) {
                    bi->fpu_mode = fpu_enter_mode;
                    bi->fpu_resume = fpu_enter_resume;
                }
            }

            uae_u8* self_loop_retry_target = get_target();
            auto emit_block_body = [&]() {
                /* Per pass: a self-loop block is emitted again from the start. */
                bool fpu_state_set = false;
                for (i = 0; i < blocklen && get_target() < MAX_COMPILE_PTR; i++) {
                    may_raise_exception = false;
                    cpuop_func** cputbl;
                    compop_func** comptbl;
                    uae_u32 opcode = DO_GET_OPCODE(pc_hist[i].location);
                    needed_flags = (liveflags[i + 1] & prop[opcode].set_flags);
                    special_mem = pc_hist[i].specmem;
                    /* Runtime data addresses can enter an indirect bank even when
                     * instruction history has no special-memory marker. Keep native
                     * multi-access operations on bounded per-access helpers without
                     * disabling unrelated opcode compilers such as the FPU JIT. */
                    if (unsafe_compile_fallbacks && jit_opcode_needs_compile_fallback(opcode))
                        special_mem |= S_READ | S_WRITE | S_N_ADDR;
                    if (!needed_flags && currprefs.compnf) {
#ifdef NOFLAGS_SUPPORT_GENCOMP
                        cputbl = nfcpufunctbl;
#else
                        cputbl = cpufunctbl;
#endif
                        comptbl = nfcompfunctbl;
                    } else {
                        cputbl = cpufunctbl;
                        comptbl = compfunctbl;
                    }


                    failure = 1; // gb-- defaults to failure state
                    if (comptbl[opcode] && optlev > 1) {
                        failure = 0;
                        if (!was_comp) {
                            comp_pc_p = (uae_u8*)pc_hist[i].location;
                            init_comp();
                        }
                        was_comp = 1;

                        jit_is_last_insn = (i == blocklen - 1);
                        /* Otherwise FSAVE stores a null frame, and the OS loses
                         * FP0-FP7 at a task switch. Once per block, and again
                         * after an interpreted instruction: FRESTORE clears it. */
                        if (!fpu_state_set && jit_sets_fpu_state(opcode)) {
                            mov_l_mi((uintptr)&regs.fpu_state, 1);
                            fpu_state_set = true;
                        }
                        comptbl[opcode](opcode);
                        freescratch();
                        if (!(liveflags[i + 1] & FLAG_CZNV)) {
                            /* We can forget about flags */
                            dont_care_flags();
                        }
                    }


                    if (failure) {
                        jit_bsr_hint_valid = false;
                        jit_had_uncompiled_insn = true;
                        if (was_comp) {
                            flush(1);
                            was_comp = 0;
                        }
                        jit_fpu_loop_ok = false;
                        fpu_state_set = false;
                        compemu_raw_mov_l_ri(REG_PAR1, (uae_u32)opcode);
                        compemu_raw_mov_l_rr(REG_PAR2, R_REGSTRUCT);
                        compemu_raw_set_pc_i((uintptr)pc_hist[i].location);
                        compemu_raw_call((uintptr)cputbl[opcode]);
#ifdef PROFILE_UNTRANSLATED_INSNS
                        // raw_cputbl_count[] is indexed with plain opcode (in m68k order)
                        compemu_raw_inc_opcount(opcode);
#endif

                        if (i < blocklen - 1) {
                            /* if (SPCFLAGS_TEST(SPCFLAG_ALL)) popall_do_nothing() */
                            compemu_raw_mov_l_rm(0, (uintptr)specflags);
#if defined(USE_DATA_BUFFER)
                            data_check_end(8, 64);
#endif
                            compemu_raw_maybe_do_nothing(scaled_cycles(totcycles));
                        }
                    } else if (may_raise_exception) {
#if defined(USE_DATA_BUFFER)
                        data_check_end(8, 256);
#endif
                        compemu_handle_except_sync(scaled_cycles(totcycles),
                            start_pc + (uae_u32)((uae_u8*)pc_hist[i].location - start_pc_p));
                        may_raise_exception = false;
                    }
                    if (jit_exc_stub_count > 0 &&
                        (uintptr)get_target() - (uintptr)jit_exc_stubs[0].branch_exc >= 768 * 1024) {
                        uae_u32* skip_stubs = (uae_u32*)get_target();
                        B_i(0);
                        emit_deferred_except_stubs();
                        write_jmp_target(skip_stubs, (uintptr)get_target());
                    }
                }
            };

            emit_block_body();

            bool emitted_self_loop = false;
#ifdef CPU_AARCH64
            /* Wave 3: self-loop register persistence.
               When a hot, pure-compiled block branches conditionally back
               to its own entry PC, re-emit with live guest registers preloaded
               once before loop_body_target and kept in fixed host registers
               across the backward branch. */
            const IM32 loop_cyc = scaled_cycles(totcycles);
            bool has_specmem = false;
            for (int j = 0; j < blocklen; j++) {
                if (pc_hist[j].specmem != 0) { has_specmem = true; break; }
            }
            if (optlev > 1 && bi->count < 0
                && was_comp && !jit_had_uncompiled_insn && jit_exc_stub_count == 0
                && !redo_current_block && !has_specmem
                && next_pc_p != 0 && taken_pc_p == current_block_pc_p && taken_pc_p < next_pc_p
                && branch_cc != NATIVE_CC_AL
                && blocklen <= 64 && isconst(PC_P)
                && !(liveflags[0] & FLAG_ALL)
                && (!fpu_gen || jit_fpu_loop_ok)
                && loop_cyc > 0
                && get_target() < MAX_COMPILE_PTR)
            {
                static const int kFreeHostRegs[] = {
                    19, 20, 21, 22, 23, 0, 1, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17
                };
                int pin_vreg[17];
                int pin_host[17];
                bool pin_dirty[17];
                bool is_pinned_int[VREGS] = {};
                int pin_int_count = 0;

                for (int v = 0; v < 18; v++) {
                    if (v == PC_P) continue;
                    const uae_u8 st = live.state[v].status;
                    if (st == CLEAN || st == DIRTY || st == ISCONST) {
                        if (pin_int_count < 17) {
                            pin_vreg[pin_int_count] = v;
                            pin_host[pin_int_count] = kFreeHostRegs[pin_int_count];
                            pin_dirty[pin_int_count] = (st == DIRTY || st == ISCONST);
                            is_pinned_int[v] = true;
                            pin_int_count++;
                        }
                    }
                }

                int pin_fp[9];
                bool pin_fp_dirty[9];
                bool is_pinned_fp[VFREGS] = {};
                int pin_fp_count = 0;
                if (fpu_gen) {
                    for (int f = 0; f <= FP_RESULT; f++) {
                        const uae_u8 fst = live.fate[f].status;
                        if (fst == CLEAN || fst == DIRTY) {
                            pin_fp[pin_fp_count] = f;
                            pin_fp_dirty[pin_fp_count] = (fst == DIRTY);
                            is_pinned_fp[f] = true;
                            pin_fp_count++;
                        }
                    }
                }

                if (pin_int_count > 0 && pin_int_count <= 14) {
                    const bool saved_fpu_loop_ok = jit_fpu_loop_ok;
                    auto reset_pass_state = [&]() {
                        set_target(self_loop_retry_target);
                        next_pc_p = 0;
                        taken_pc_p = 0;
                        branch_cc = 0;
                        jit_exc_stub_count = 0;
                        jit_bsr_hint_valid = false;
                        jit_rts_fast_valid = false;
                        jit_jsr_ras_valid = false;
                        jit_rts_ras_valid = false;
                        jit_jmp_fast_valid = false;
                        jit_is_last_insn = false;
                        jit_had_uncompiled_insn = false;
                        jit_fpu_loop_ok = saved_fpu_loop_ok;
                        jit_post_trace_pc = regs.pc;
                        jit_post_trace_pcp = (uintptr)regs.pc_p;
                        jit_post_trace_pc_oldp = (uintptr)regs.pc_oldp;
                        jit_post_trace_spcflags = regs.spcflags;
                        comp_pc_p = (uae_u8*)pc_hist[0].location;
                        init_comp();
                        was_comp = 1;
                    };
                    auto emit_int_load = [](int hr, int v) {
                        if (v == FLAGX) {
                            LDR_wXi(hr, R_REGFLAGS, offsetof(struct flag_struct, x));
                        } else {
                            LDR_wXi(hr, R_REGSTRUCT, offsetof(struct regstruct, regs) + (uintptr)v * 4);
                        }
                    };
                    auto emit_int_store = [](int hr, int v) {
                        if (v == FLAGX) {
                            STR_wXi(hr, R_REGFLAGS, offsetof(struct flag_struct, x));
                        } else {
                            STR_wXi(hr, R_REGSTRUCT, offsetof(struct regstruct, regs) + (uintptr)v * 4);
                        }
                    };

                    reset_pass_state();

                    /* Loop prologue: runs once on block entry. */
                    for (int k = 0; k < pin_int_count; k++) {
                        const int v = pin_vreg[k];
                        const int h = pin_host[k];
                        emit_int_load(h, v);
                        live.state[v].realreg = (uae_s8)h;
                        live.state[v].realind = 0;
                        set_status(v, pin_dirty[k] ? DIRTY : CLEAN);
                        live.nat[h].nholds = 1;
                        live.nat[h].holds[0] = (uae_s8)v;
                        live.nat[h].touched = touchcnt++;
                    }
                    for (int k = 0; k < pin_fp_count; k++) {
                        const int f = pin_fp[k];
                        const int fh = (f < 8) ? (f + 8) : 6;
                        compemu_raw_fmov_rm(fh, (uintptr)live.fate[f].mem);
                        live.fate[f].realreg = (uae_s8)fh;
                        live.fate[f].status = pin_fp_dirty[k] ? DIRTY : CLEAN;
                        live.fat[fh].nholds = 1;
                        live.fat[fh].holds = (uae_s8)f;
                    }

                    /* Align hot loop body entry to 16 bytes for A76 fetch. */
                    while ((uintptr)get_target() & 15)
                        _W(0xd503201f); /* NOP */
                    const uintptr loop_body_target = (uintptr)get_target();

                    emit_block_body();

                    bool pass2_ok = was_comp && !jit_had_uncompiled_insn && jit_exc_stub_count == 0
                        && !redo_current_block
                        && next_pc_p != 0 && taken_pc_p == current_block_pc_p && taken_pc_p < next_pc_p
                        && branch_cc != NATIVE_CC_AL
                        && isconst(PC_P)
                        && get_target() < MAX_COMPILE_PTR;
                    for (int k = 0; pass2_ok && k < pin_int_count; k++) {
                        if (!pin_dirty[k]) {
                            const int v = pin_vreg[k];
                            if (live.state[v].status != CLEAN || live.state[v].realreg != pin_host[k])
                                pass2_ok = false;
                        }
                    }
                    for (int k = 0; pass2_ok && k < pin_fp_count; k++) {
                        if (!pin_fp_dirty[k]) {
                            const int f = pin_fp[k];
                            const int fh = (f < 8) ? (f + 8) : 6;
                            if (live.fate[f].status != CLEAN || live.fate[f].realreg != fh)
                                pass2_ok = false;
                        }
                    }

                    if (pass2_ok) {
                        log_flush();
                        const bigstate end_live = live;
                        const bool end_carry_inv = flags_carry_inverted;
                        const uae_u32 end_pc_offset = m68k_pc_offset;
                        uae_u8* const end_comp_pc_p = comp_pc_p;

                        int cc_exit = branch_cc;
                        if (cc_exit < NATIVE_CC_AL)
                            cc_exit = branch_cc ^ 1;
                        else if (cc_exit > NATIVE_CC_AL)
                            cc_exit = 0x10 | (branch_cc ^ 0xf);

#if defined(USE_DATA_BUFFER)
                        data_check_end(8, 128);
#endif
                        compemu_raw_jcc_l_oponly(cc_exit);
                        uae_u32* branch_exit = (uae_u32*)get_target() - 1;

                        /* Hot taken fallthrough: decrement countdown, keep pinned regs live. */
                        LDR_wXi(REG_WORK1, R_COUNTDOWN, 0);
                        if (loop_cyc >= 0 && loop_cyc <= 0xfff) {
                            SUB_wwi(REG_WORK1, REG_WORK1, loop_cyc);
                        } else {
                            LOAD_U32(REG_WORK2, loop_cyc);
                            SUB_www(REG_WORK1, REG_WORK1, REG_WORK2);
                        }
                        STR_wXi(REG_WORK1, R_COUNTDOWN, 0);
                        uae_u32* branch_cd = (uae_u32*)get_target();
                        TBNZ_xii(REG_WORK1, 31, 0);

                        /* Back-edge reconciliation (0 insns in the common case). */
                        for (int v = 0; v < 18; v++) {
                            if (v == PC_P || is_pinned_int[v]) continue;
                            const uae_u8 st = end_live.state[v].status;
                            if (st == DIRTY) {
                                emit_int_store(end_live.state[v].realreg, v);
                            } else if (st == ISCONST) {
                                LOAD_U32(REG_WORK1, (uae_u32)end_live.state[v].val);
                                emit_int_store(REG_WORK1, v);
                            }
                        }
                        for (int f = 0; f <= FP_RESULT; f++) {
                            if (is_pinned_fp[f]) continue;
                            if (end_live.fate[f].status == DIRTY) {
                                compemu_raw_fmov_mr_drop((uintptr)end_live.fate[f].mem, end_live.fate[f].realreg);
                            }
                        }
                        /* Spill all mismatched DIRTY pinned int regs strictly before any reload
                           (handles aliasing, swaps, chains, and cycles safely). */
                        for (int k = 0; k < pin_int_count; k++) {
                            const int v = pin_vreg[k];
                            const uae_u8 st = end_live.state[v].status;
                            if (st == DIRTY && end_live.state[v].realreg != pin_host[k]) {
                                emit_int_store(end_live.state[v].realreg, v);
                            }
                        }
                        for (int k = 0; k < pin_int_count; k++) {
                            const int v = pin_vreg[k];
                            const uae_u8 st = end_live.state[v].status;
                            if ((st == CLEAN || st == DIRTY) && end_live.state[v].realreg != pin_host[k]) {
                                emit_int_load(pin_host[k], v);
                            } else if (st == ISCONST) {
                                LOAD_U32(pin_host[k], (uae_u32)end_live.state[v].val);
                            } else if (st == INMEM) {
                                emit_int_load(pin_host[k], v);
                            }
                        }
                        for (int k = 0; k < pin_fp_count; k++) {
                            const int f = pin_fp[k];
                            const int fh = (f < 8) ? (f + 8) : 6;
                            if (end_live.fate[f].status == INMEM) {
                                compemu_raw_fmov_rm(fh, (uintptr)end_live.fate[f].mem);
                            }
                        }
                        {
                            uae_u32* back_br = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(back_br, loop_body_target);
                        }

                        /* Exit path (condition false -> next_pc_p). */
                        write_jmp_target(branch_exit, (uintptr)get_target());
                        live = end_live;
                        flags_carry_inverted = end_carry_inv;
                        m68k_pc_offset = end_pc_offset;
                        comp_pc_p = end_comp_pc_p;
                        if (live.flags_in_flags == VALID)
                            live.flags_are_important = 1;
                        flush(1);
                        {
                            blockinfo* tbi = get_blockinfo_addr_new((void*)next_pc_p);
                            match_states(tbi);
                            uae_u32* tba = compemu_raw_endblock_pc_isconst(loop_cyc, next_pc_p);
                            write_jmp_target(tba, block_jump_target(next_pc_p));
                            create_jmpdep(bi, 0, tba, next_pc_p);
                        }

                        /* Preemption path (countdown < 0 on back-edge -> taken_pc_p). */
                        write_jmp_target(branch_cd, (uintptr)get_target());
                        live = end_live;
                        flags_carry_inverted = end_carry_inv;
                        m68k_pc_offset = end_pc_offset;
                        comp_pc_p = end_comp_pc_p;
                        if (live.flags_in_flags == VALID)
                            live.flags_are_important = 1;
                        flush(1);
                        LDR_xPCi(REG_WORK1, 12);
                        STR_xXi(REG_WORK1, R_REGSTRUCT, (uintptr)&regs.pc_p - (uintptr)&regs);
                        {
                            uae_u32* pop_br = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(pop_br, (uintptr)popall_do_nothing);
                        }
                        emit_quad(taken_pc_p);

                        emitted_self_loop = true;
                    } else {
                        /* Fallback: rewind and re-emit normal single-pass block. */
                        reset_pass_state();
                        emit_block_body();
                    }
                }
            }
#endif

            if (!emitted_self_loop) {
                if (next_pc_p && taken_pc_p &&
                    was_comp && taken_pc_p == current_block_pc_p)
                {
                    blockinfo* bi1 = get_blockinfo_addr_new((void*)next_pc_p);
                    blockinfo* bi2 = get_blockinfo_addr_new((void*)taken_pc_p);
                    uae_u8 x = bi1->needed_flags;

                    if (x == 0xff) {  /* Block not yet compiled — use conservative single-op lookahead */
                        uae_u16* next = (uae_u16*)next_pc_p;
                        uae_u32 op = DO_GET_OPCODE(next);

                        x = FLAG_ALL;
                        x &= (~prop[op].set_flags);
                        x |= prop[op].use_flags;
                    }
                    /* else: bi1->needed_flags already has the full block's requirements */

                    x |= bi2->needed_flags;
                    if (!(x & FLAG_CZNV)) {
                        /* Save flags to memory FIRST, so the interpreter slow path
                           (countdown < 0 → popall_do_nothing) has correct regflags.nzcv.
                           Then mark flags as unimportant so successor blocks benefit
                           from not needing to restore them. flush(1) will see
                           flags_on_stack==VALID and skip the redundant save. */
                        flush_flags();
                        dont_care_flags();
                    }
                }
                log_flush();

                if (next_pc_p) { /* A branch was registered */
                    uintptr t1 = next_pc_p;
                    uintptr t2 = taken_pc_p;
                    int cc = branch_cc; // this is native (ARM) condition code

                    uae_u32* branchadd;
                    uae_u32* tba;
                    bigstate tmp;
                    blockinfo* tbi;

                    if (taken_pc_p < next_pc_p) {
                        /* backward branch. Optimize for the "taken" case ---
                           which means the raw_jcc should fall through when
                           the 68k branch is taken. */
                        t1 = taken_pc_p;
                        t2 = next_pc_p;
                        if (cc < NATIVE_CC_AL)
                            cc = branch_cc ^ 1;
                        else if (cc > NATIVE_CC_AL)
                            cc = 0x10 | (branch_cc ^ 0xf);
                    }

#if defined(USE_DATA_BUFFER)
                    data_check_end(8, 128);
#endif
                    flush(1);                       // Emitted code of this call doesn't modify flags
                    compemu_raw_jcc_l_oponly(cc);   // Last emitted opcode is branch to target
                    branchadd = (uae_u32*)get_target() - 1;

                    /* predicted outcome */
                    tbi = get_blockinfo_addr_new((void*)t1);
                    match_states(tbi);

                    tba = compemu_raw_endblock_pc_isconst(scaled_cycles(totcycles), t1);
                    write_jmp_target(tba, block_jump_target(t1));
                    create_jmpdep(bi, 0, tba, t1);

                    /* not-predicted outcome */
                    write_jmp_target(branchadd, (uintptr)get_target());
                    tbi = get_blockinfo_addr_new((void*)t2);
                    match_states(tbi);

                    tba = compemu_raw_endblock_pc_isconst(scaled_cycles(totcycles), t2);
                    write_jmp_target(tba, block_jump_target(t2));
                    create_jmpdep(bi, 1, tba, t2);
                } else {
                    if (was_comp) {
                        flush(1);
                    }

                    /* Let's find out where next_handler is... */
                    if (was_comp && jit_rts_fast_valid && jit_jsr_ras_valid) {
                        /* Guarded monomorphic JSR with 1-deep hardware BL/RET RAS. */
                        uintptr sr_offs = (uintptr)&regs.scratchregs[0] - (uintptr)&regs;
                        uintptr ras_offs = offsetof(struct regstruct, jit_ras_ret_pc);
                        IM32 cyc = scaled_cycles(totcycles);
                        LDR_wXi(REG_WORK1, R_REGSTRUCT, sr_offs);
                        LOAD_U32(REG_WORK2, jit_rts_fast_m68k);
                        CMP_ww(REG_WORK1, REG_WORK2);
                        uae_u32* branch_mismatch = (uae_u32*)get_target();
                        BNE_i(0);

                        LDR_wXi(REG_WORK2, R_COUNTDOWN, 0);
                        if (cyc >= 0 && cyc <= 0xfff) {
                            SUB_wwi(REG_WORK2, REG_WORK2, cyc);
                        } else {
                            LOAD_U32(REG_WORK3, cyc);
                            SUB_www(REG_WORK2, REG_WORK2, REG_WORK3);
                        }
                        STR_wXi(REG_WORK2, R_COUNTDOWN, 0);
                        uae_u32* branch_cd = (uae_u32*)get_target();
                        TBNZ_xii(REG_WORK2, 31, 0);

                        LOAD_U32(REG_WORK2, jit_jsr_ras_ret_m68k);
                        STR_wXi(REG_WORK2, R_REGSTRUCT, ras_offs);

                        blockinfo* tbi = get_blockinfo_addr_new((void*)jit_rts_fast_pcp);
                        match_states(tbi);
                        uae_u32* tba = (uae_u32*)get_target();
                        BL_i(0);
                        write_jmp_target(tba, block_jump_target(jit_rts_fast_pcp));
                        create_jmpdep(bi, 0, tba, jit_rts_fast_pcp);

                        blockinfo* rbi = get_blockinfo_addr_new((void*)jit_jsr_ras_ret_pcp);
                        match_states(rbi);
                        uae_u32* ret_tba = (uae_u32*)get_target();
                        B_i(0);
                        write_jmp_target(ret_tba, block_jump_target(jit_jsr_ras_ret_pcp));
                        create_jmpdep(bi, 1, ret_tba, jit_jsr_ras_ret_pcp);

                        write_jmp_target(branch_cd, (uintptr)get_target());
                        LDR_xPCi(REG_WORK1, 12);
                        STR_xXi(REG_WORK1, R_REGSTRUCT, (uintptr)&regs.pc_p - (uintptr)&regs);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_do_nothing);
                        }
                        emit_quad(jit_rts_fast_pcp);

                        write_jmp_target(branch_mismatch, (uintptr)get_target());
                        LOAD_U32(REG_WORK2, cyc);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_indirect_jmp);
                        }
                    } else if (was_comp && jit_rts_fast_valid) {
                        /* Guarded direct return for inlined BSR->RTS: verify the
                           popped 68k PC matches the BSR return address. On match,
                           chain directly via endblock_pc_isconst (regs.pc/pc_oldp
                           remain coherent because BSR used relative PC_P and no
                           uncompiled instruction ran). On mismatch, fall back to
                           full baseaddr lookup + cache_tags indirect dispatch. */
                        uintptr sr_offs = (uintptr)&regs.scratchregs[0] - (uintptr)&regs;
                        LDR_wXi(REG_WORK1, R_REGSTRUCT, sr_offs);
                        LOAD_U32(REG_WORK2, jit_rts_fast_m68k);
                        CMP_ww(REG_WORK1, REG_WORK2);
                        uae_u32* branch_mismatch = (uae_u32*)get_target();
                        BNE_i(0);

                        blockinfo* tbi = get_blockinfo_addr_new((void*)jit_rts_fast_pcp);
                        match_states(tbi);
                        uae_u32* tba = compemu_raw_endblock_pc_isconst(scaled_cycles(totcycles), jit_rts_fast_pcp);
                        write_jmp_target(tba, block_jump_target(jit_rts_fast_pcp));
                        create_jmpdep(bi, 0, tba, jit_rts_fast_pcp);

                        write_jmp_target(branch_mismatch, (uintptr)get_target());
                        LOAD_U32(REG_WORK2, scaled_cycles(totcycles));
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_indirect_jmp);
                        }
                    } else if (was_comp && jit_rts_ras_valid) {
                        /* Leaf RTS using 1-deep hardware RAS (RET when popped 68k PC
                           matches regs.jit_ras_ret_pc, else popall_indirect_jmp). */
                        uintptr sr_offs = (uintptr)&regs.scratchregs[0] - (uintptr)&regs;
                        uintptr ras_offs = offsetof(struct regstruct, jit_ras_ret_pc);
                        IM32 cyc = scaled_cycles(totcycles);
                        LDR_wXi(REG_WORK1, R_REGSTRUCT, sr_offs);
                        uae_u32* branch_odd = (uae_u32*)get_target();
                        TBNZ_wii(REG_WORK1, 0, 0);
                        LDR_wXi(REG_WORK2, R_REGSTRUCT, ras_offs);
                        CMP_ww(REG_WORK1, REG_WORK2);
                        uae_u32* branch_slow = (uae_u32*)get_target();
                        BNE_i(0);

                        MOV_wi(REG_WORK2, 1);
                        STR_wXi(REG_WORK2, R_REGSTRUCT, ras_offs);

                        LDR_wXi(REG_WORK3, R_COUNTDOWN, 0);
                        if (cyc >= 0 && cyc <= 0xfff) {
                            SUB_wwi(REG_WORK3, REG_WORK3, cyc);
                        } else {
                            LOAD_U32(REG_WORK2, cyc);
                            SUB_www(REG_WORK3, REG_WORK3, REG_WORK2);
                        }
                        STR_wXi(REG_WORK3, R_COUNTDOWN, 0);
                        uae_u32* branch_cd = (uae_u32*)get_target();
                        TBNZ_xii(REG_WORK3, 31, 0);
                        RET;

                        write_jmp_target(branch_cd, (uintptr)get_target());
                        MOV_wi(REG_WORK2, 0);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_indirect_jmp);
                        }

                        write_jmp_target(branch_odd, (uintptr)get_target());
                        write_jmp_target(branch_slow, (uintptr)get_target());
                        LOAD_U32(REG_WORK2, cyc);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_indirect_jmp);
                        }
                    } else if (was_comp && jit_jmp_fast_valid) {
                        /* Indirect JMP same-64KB-bank fast path. */
                        const uintptr tgt_off = (jit_jmp_fast_reg >= 0)
                            ? (offsetof(struct regstruct, regs) + (uintptr)jit_jmp_fast_reg * 4)
                            : ((uintptr)&regs.scratchregs[0] - (uintptr)&regs);
                        const IM32 cyc = scaled_cycles(totcycles);
                        LDR_wXi(REG_WORK1, R_REGSTRUCT, tgt_off);
                        LSR_wwi(REG_WORK2, REG_WORK1, 16);
                        uae_u32* branch_slow = NULL;
                        if (jit_jmp_fast_bank == 0) {
                            branch_slow = (uae_u32*)get_target();
                            CBNZ_wi(REG_WORK2, 0);
                        } else {
                            LOAD_U32(REG_WORK3, jit_jmp_fast_bank);
                            CMP_ww(REG_WORK2, REG_WORK3);
                            branch_slow = (uae_u32*)get_target();
                            BNE_i(0);
                        }
                        STR_wXi(REG_WORK1, R_REGSTRUCT, offsetof(struct regstruct, pc));
                        if (jit_jmp_fast_base == (uintptr)NATMEM_OFFSET) {
                            ADD_xxx(REG_WORK3, R_MEMSTART, REG_WORK1);
                        } else {
                            LOAD_U64(REG_WORK3, jit_jmp_fast_base);
                            ADD_xxx(REG_WORK3, REG_WORK3, REG_WORK1);
                        }
                        CLEAR_xxbit(REG_WORK3, REG_WORK3, 0);
                        STR_xXi(REG_WORK3, R_REGSTRUCT, (uintptr)&regs.pc_oldp - (uintptr)&regs);
                        STR_xXi(REG_WORK3, R_REGSTRUCT, (uintptr)&regs.pc_p - (uintptr)&regs);
                        LDR_wXi(REG_WORK1, R_COUNTDOWN, 0);
                        if (cyc >= 0 && cyc <= 0xfff) {
                            SUB_wwi(REG_WORK1, REG_WORK1, cyc);
                        } else {
                            LOAD_U32(REG_WORK2, cyc);
                            SUB_www(REG_WORK1, REG_WORK1, REG_WORK2);
                        }
                        STR_wXi(REG_WORK1, R_COUNTDOWN, 0);
                        TBNZ_xii(REG_WORK1, 31, 4);
                        UBFIZ_xxii(REG_WORK3, REG_WORK3, 0, 16);
                        LDR_xXxLSLi(REG_WORK1, R_CACHE_TAGS, REG_WORK3, 1);
                        BR_x(REG_WORK1);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_do_nothing);
                        }
                        write_jmp_target(branch_slow, (uintptr)get_target());
                        LOAD_U32(REG_WORK2, cyc);
                        {
                            uae_u32* branchadd = (uae_u32*)get_target();
                            B_i(0);
                            write_jmp_target(branchadd, (uintptr)popall_indirect_jmp);
                        }
                    } else if (was_comp && isinreg(PC_P)) {
#if defined(USE_DATA_BUFFER)
                        data_check_end(4, 64);
#endif
                        r = live.state[PC_P].realreg;
                        compemu_raw_endblock_pc_inreg(r, scaled_cycles(totcycles));
                    } else if (was_comp && isconst(PC_P)) {
                        uintptr v = live.state[PC_P].val;
                        uae_u32* tba;
                        blockinfo* tbi;


                        tbi = get_blockinfo_addr_new((void*)v);
                        match_states(tbi);

#if defined(USE_DATA_BUFFER)
                        data_check_end(4, 64);
#endif
                        tba = compemu_raw_endblock_pc_isconst(scaled_cycles(totcycles), v);
                        write_jmp_target(tba, block_jump_target(v));
                        create_jmpdep(bi, 0, tba, v);
                    } else {
                        r = REG_PC_TMP;
                        compemu_raw_mov_l_rm(r, (uintptr)&regs.pc_p);
#if defined(USE_DATA_BUFFER)
                        data_check_end(4, 64);
#endif
                        compemu_raw_endblock_pc_inreg(r, scaled_cycles(totcycles));
                    }
                }
            }
        }

        /* the slow path of the FPU block entry, out of line */
        if (fpu_enter_branch)
            compemu_raw_fpu_enter_stub(fpu_enter_branch, fpu_enter_resume,
                fpu_enter_mode, (uintptr)pc_hist[0].location);

        /* deferred exception-sync stubs, out of line */
        if (jit_exc_stub_count > 0)
            emit_deferred_except_stubs();

        /* blocks compiled earlier that jump here with the host FPSR live in
           this block's mode may now enter past the FPU block entry */
        bi->fpu_chain = jit_fpu_loop_ok ? jit_fpu_chain_mode : -2;
        if (bi->fpu_resume) {
            for (dependency* x = bi->deplist; x; x = x->next) {
                if (x->jmp_off && x->source != bi)
                    adjust_jmpdep(x, fpu_chain_target(x->source->fpu_chain, bi, bi->direct_handler_to_use));
            }
        }

        remove_from_list(bi);
        if (trace_in_rom) {
            // No need to checksum that block trace on cache invalidation
            free_checksum_info_chain(bi->csi);
            bi->csi = NULL;
            add_to_dormant(bi);
        } else {
            calc_checksum(bi, &(bi->c1), &(bi->c2));
            add_to_active(bi);
        }

        current_cache_size += JITPTR get_target() - JITPTR current_compile_p;

        /* This is the non-direct handler */
        bi->handler = bi->handler_to_use = (cpuop_func*)get_target();
        compemu_raw_cmp_pc((uintptr)pc_hist[0].location);
        compemu_raw_maybe_cachemiss();
        comp_pc_p = (uae_u8*)pc_hist[0].location;

        bi->status = BI_FINALIZING;
        init_comp();
        match_states(bi);
        flush(1);

        compemu_raw_jmp((uintptr)bi->direct_handler);



        jit_active_emit_start = nullptr;
        flush_cpu_icache((void*)current_block_start_target, (void*)target);
        current_compile_p = get_target();
        raise_in_cl_list(bi);
        bi->nexthandler = current_compile_p;

        bi->status = BI_ACTIVE;
        if (redo_current_block)
            block_need_recompile(bi);

        /* We will flush soon, anyway, so let's do it now */
        if (current_compile_p >= MAX_COMPILE_PTR)
            flush_icache_hard(3);

#ifdef JIT_DEBUG_MEM_CORRUPTION
        jit_dbg_check_vec2_dispatch("compile_block_end");
#endif

#ifdef PROFILE_COMPILE_TIME
        compile_time += (clock() - start_time);
#endif
        /* Account for compilation time */
        do_extra_cycles(totcycles);
		jit_end_write_window();
    }
}

#endif /* JIT */
