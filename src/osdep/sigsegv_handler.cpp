/*
 * sigsegv_linux_arm.cpp - x86_64 Linux SIGSEGV handler
 *
 * Copyright (c) 2014 Jens Heitmann ARAnyM dev team (see AUTHORS)
 *
 * Inspired by Bernie Meyer's UAE-JIT and Gwenole Beauchesne's Basilisk II-JIT
 *
 * This file is part of the ARAnyM project which builds a new and powerful
 * TOS/FreeMiNT compatible virtual machine running on almost any hardware.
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
 *
 */

#include "sysconfig.h"
#include "sysdeps.h"
#include "options.h"
#include "include/memory.h"
#include "newcpu.h"
#include "custom.h"
#ifdef JIT
#include "jit/comptbl.h"
#include "jit/compemu.h"
#endif
#include "uae.h"

#if defined(AMIBERRY_NO_HOST_SIGNALS)
/* Hosts without signals (AMIBERRY_NO_HOST_SIGNALS, e.g. bare metal): a
 * fault is the host's to report, and amiberry.cpp installs no handlers. */
void init_max_signals()
{
}

#elif defined(_WIN32)
/* On Windows x86_64, JIT exception handling is done via
 * AddVectoredExceptionHandler in jit/x86_64/exception_handler.cpp.
 * Windows ARM64 uses the ARM64 JIT and installs its vectored handler here. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <SDL3/SDL.h>
#if defined(JIT) && defined(CPU_AARCH64)
extern uae_u8* current_compile_p;
extern uae_u8* compiled_code;
extern uae_u8* popallspace;
extern blockinfo* active;
extern blockinfo* dormant;
extern void invalidate_block(blockinfo* bi);
extern void raise_in_cl_list(blockinfo* bi);
#endif

static int max_signals = 200;
static void* installed_arm64_vector_handler;

#if defined(JIT) && defined(CPU_AARCH64)
typedef uae_u64 uintptr;

enum transfer_type_t {
	TYPE_UNKNOWN,
	TYPE_LOAD,
	TYPE_STORE
};

enum type_size_t {
	SIZE_UNKNOWN,
	SIZE_BYTE,
	SIZE_WORD,
	SIZE_INT,
	SIZE_QUAD
};

static bool windows_arm64_jit_pc(uintptr pc)
{
	return (compiled_code && pc >= reinterpret_cast<uintptr>(compiled_code) && pc < reinterpret_cast<uintptr>(current_compile_p)) ||
		(popallspace && pc >= reinterpret_cast<uintptr>(popallspace) && pc < reinterpret_cast<uintptr>(popallspace + POPALLSPACE_SIZE));
}

static int delete_trigger(blockinfo* bi, void* pc)
{
	while (bi) {
		if (bi->handler && (uae_u8*)bi->direct_handler <= pc && (uae_u8*)bi->nexthandler > pc) {
			write_log(_T("JIT: Deleted trigger (%p < %p < %p) %p\n"),
				bi->handler, pc, bi->nexthandler, bi->pc_p);
			invalidate_block(bi);
			raise_in_cl_list(bi);
			set_special(0);
			return 1;
		}
		bi = bi->next;
	}
	return 0;
}

static int windows_arm64_exception_size(const int transfer_size)
{
	switch (transfer_size) {
	case SIZE_BYTE:
		return sz_byte;
	case SIZE_WORD:
		return sz_word;
	case SIZE_INT:
		return sz_long;
	case SIZE_QUAD:
	default:
		return sz_long;
	}
}

static void windows_arm64_jit_bus_error(const uaecptr amiga_addr, const bool read, const int transfer_size)
{
	exception2_setup(regs.opcode, amiga_addr, read, windows_arm64_exception_size(transfer_size), regs.s ? 4 : 0);
	flush_icache(3);
	jit_end_dispatch();
	set_special(SPCFLAG_END_COMPILE);
	longjmp(jit_bus_error_jmpbuf, 2);
}

static LONG CALLBACK windows_arm64_jit_exception_handler(PEXCEPTION_POINTERS info)
{
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
		return EXCEPTION_CONTINUE_SEARCH;
	if (!canbang || currprefs.cachesize == 0)
		return EXCEPTION_CONTINUE_SEARCH;

	const uintptr fault_pc = static_cast<uintptr>(info->ContextRecord->Pc);
	if (!windows_arm64_jit_pc(fault_pc))
		return EXCEPTION_CONTINUE_SEARCH;
	if (!natmem_offset)
		return EXCEPTION_CONTINUE_SEARCH;

	if (info->ExceptionRecord->NumberParameters < 2)
		return EXCEPTION_CONTINUE_SEARCH;
	const auto access_type = info->ExceptionRecord->ExceptionInformation[0];
	if (access_type != 0 && access_type != 1)
		return EXCEPTION_CONTINUE_SEARCH;
	const uintptr fault_addr = static_cast<uintptr>(info->ExceptionRecord->ExceptionInformation[1]);
	const uintptr amiga_addr_wide = fault_addr - reinterpret_cast<uintptr>(natmem_offset);
	if (amiga_addr_wide > 0xffffffffULL) {
		write_log(_T("JIT: Windows ARM64 AV outside natmem PC=%p fault=%p\n"),
			reinterpret_cast<void*>(fault_pc), reinterpret_cast<void*>(fault_addr));
		return EXCEPTION_CONTINUE_SEARCH;
	}
	const uaecptr amiga_addr = static_cast<uaecptr>(amiga_addr_wide);

	if (a3000lmem_bank.allocated_size > 0 &&
		amiga_addr >= a3000lmem_bank.start - 0x00100000 &&
		amiga_addr < a3000lmem_bank.start - 0x00100000 + 8) {
		write_log(_T("JIT: Windows ARM64 ramsey_low probe at 0x%08x, skipping faulting instruction.\n"), amiga_addr);
		info->ContextRecord->Pc += 4;
		return EXCEPTION_CONTINUE_EXECUTION;
	}
	if (a3000hmem_bank.allocated_size > 0 &&
		amiga_addr >= a3000hmem_bank.start + a3000hmem_bank.allocated_size &&
		amiga_addr < a3000hmem_bank.start + a3000hmem_bank.allocated_size + 8) {
		write_log(_T("JIT: Windows ARM64 ramsey_high probe at 0x%08x, skipping faulting instruction.\n"), amiga_addr);
		info->ContextRecord->Pc += 4;
		return EXCEPTION_CONTINUE_EXECUTION;
	}

	addrbank* ab = &get_mem_bank(amiga_addr);
	const bool arm64_quarantine_candidate = (ab == &dummy_bank);
	const unsigned int opcode = *reinterpret_cast<uae_u32*>(fault_pc);
	transfer_type_t transfer_type = TYPE_UNKNOWN;
	int transfer_size = SIZE_UNKNOWN;

	const int rd = opcode & 0x1f;
	const int rn = (opcode >> 5) & 0x1f;
	const int rm = (opcode >> 16) & 0x1f;
	const uae_u32 option = (opcode >> 13) & 0x7;
	const uae_u32 sbit = (opcode >> 12) & 0x1;
	const uae_u32 imm12 = (opcode >> 10) & 0xfff;
	bool reg_indexed = false;
	bool unsigned_imm = false;
	bool unscaled_imm = false;

	unsigned int masked_op = opcode & 0xffe00c00;
	switch (masked_op) {
	case 0x38000000: // STURB_wXi
		transfer_size = SIZE_BYTE;
		transfer_type = TYPE_STORE;
		unscaled_imm = true;
		break;
	case 0x38200800: // STRB_wXx
		transfer_size = SIZE_BYTE;
		transfer_type = TYPE_STORE;
		reg_indexed = true;
		break;
	case 0x38400000: // LDURB_wXi
		transfer_size = SIZE_BYTE;
		transfer_type = TYPE_LOAD;
		unscaled_imm = true;
		break;
	case 0x78000000: // STURH_wXi
		transfer_size = SIZE_WORD;
		transfer_type = TYPE_STORE;
		unscaled_imm = true;
		break;
	case 0x78200800: // STRH_wXx
		transfer_size = SIZE_WORD;
		transfer_type = TYPE_STORE;
		reg_indexed = true;
		break;
	case 0x78400000: // LDURH_wXi
		transfer_size = SIZE_WORD;
		transfer_type = TYPE_LOAD;
		unscaled_imm = true;
		break;
	case 0xb8000000: // STUR_wXi
		transfer_size = SIZE_INT;
		transfer_type = TYPE_STORE;
		unscaled_imm = true;
		break;
	case 0xb8200800: // STR_wXx
		transfer_size = SIZE_INT;
		transfer_type = TYPE_STORE;
		reg_indexed = true;
		break;
	case 0xb8400000: // LDUR_wXi
		transfer_size = SIZE_INT;
		transfer_type = TYPE_LOAD;
		unscaled_imm = true;
		break;
	case 0x38600800: // LDRB_wXx
		transfer_size = SIZE_BYTE;
		transfer_type = TYPE_LOAD;
		reg_indexed = true;
		break;
	case 0x78600800: // LDRH_wXx
		transfer_size = SIZE_WORD;
		transfer_type = TYPE_LOAD;
		reg_indexed = true;
		break;
	case 0xb8600800: // LDR_wXx
		transfer_size = SIZE_INT;
		transfer_type = TYPE_LOAD;
		reg_indexed = true;
		break;
	case 0xf8000000: // STUR_xXi
		transfer_size = SIZE_QUAD;
		transfer_type = TYPE_STORE;
		unscaled_imm = true;
		break;
	case 0xf8200800: // STR_xXx
		transfer_size = SIZE_QUAD;
		transfer_type = TYPE_STORE;
		reg_indexed = true;
		break;
	case 0xf8400000: // LDUR_xXi
		transfer_size = SIZE_QUAD;
		transfer_type = TYPE_LOAD;
		unscaled_imm = true;
		break;
	case 0xf8600800: // LDR_xXx
		transfer_size = SIZE_QUAD;
		transfer_type = TYPE_LOAD;
		reg_indexed = true;
		break;
	default:
		break;
	}

	if (transfer_size == SIZE_UNKNOWN) {
		masked_op = opcode & 0xffc00000;
		switch (masked_op) {
		case 0x39000000: // STRB_wXi
			transfer_size = SIZE_BYTE;
			transfer_type = TYPE_STORE;
			unsigned_imm = true;
			break;
		case 0x79000000: // STRH_wXi
			transfer_size = SIZE_WORD;
			transfer_type = TYPE_STORE;
			unsigned_imm = true;
			break;
		case 0xb9000000: // STR_wXi
			transfer_size = SIZE_INT;
			transfer_type = TYPE_STORE;
			unsigned_imm = true;
			break;
		case 0x39400000: // LDRB_wXi
			transfer_size = SIZE_BYTE;
			transfer_type = TYPE_LOAD;
			unsigned_imm = true;
			break;
		case 0x79400000: // LDRH_wXi
			transfer_size = SIZE_WORD;
			transfer_type = TYPE_LOAD;
			unsigned_imm = true;
			break;
		case 0xb9400000: // LDR_wXi
			transfer_size = SIZE_INT;
			transfer_type = TYPE_LOAD;
			unsigned_imm = true;
			break;
		case 0xf9000000: // STR_xXi
			transfer_size = SIZE_QUAD;
			transfer_type = TYPE_STORE;
			unsigned_imm = true;
			break;
		case 0xf9400000: // LDR_xXi
			transfer_size = SIZE_QUAD;
			transfer_type = TYPE_LOAD;
			unsigned_imm = true;
			break;
		default:
			break;
		}
	}

	const auto get_reg_w = [&](const int reg) -> uae_u32 {
		if (reg == 31)
			return 0;
		return static_cast<uae_u32>(info->ContextRecord->X[reg]);
	};
	const auto get_reg_x = [&](const int reg) -> uae_u64 {
		if (reg == 31)
			return 0;
		return static_cast<uae_u64>(info->ContextRecord->X[reg]);
	};
	const auto get_base_x = [&](const int reg) -> uae_u64 {
		if (reg == 31)
			return static_cast<uae_u64>(info->ContextRecord->Sp);
		return get_reg_x(reg);
	};
	const auto set_reg_w = [&](const int reg, const uae_u32 value) {
		if (reg == 31)
			return;
		info->ContextRecord->X[reg] = value;
	};
	const auto set_reg_x = [&](const int reg, const uae_u64 value) {
		if (reg == 31)
			return;
		info->ContextRecord->X[reg] = value;
	};

	if (transfer_size != SIZE_UNKNOWN) {
		const uae_u64 rn_val = get_base_x(rn);
		uae_u64 rm_x = 0;
		uae_u64 offset = 0;
		const int scale_bits = transfer_size == SIZE_WORD ? 1 : transfer_size == SIZE_INT ? 2 : transfer_size == SIZE_QUAD ? 3 : 0;
		const uae_u64 access_bytes = transfer_size == SIZE_QUAD ? 8 : transfer_size == SIZE_INT ? 4 : transfer_size == SIZE_WORD ? 2 : 1;
		if (reg_indexed) {
			const uae_u32 shift = sbit ? static_cast<uae_u32>(scale_bits) : 0;
			rm_x = get_reg_x(rm);
			offset = rm_x;
			switch (option) {
			case 0b010: // UXTW
				offset = static_cast<uae_u64>(static_cast<uae_u32>(rm_x)) << shift;
				break;
			case 0b011: // LSL
				offset = rm_x << shift;
				break;
			case 0b110: { // SXTW
				uae_s64 s = static_cast<uae_s64>(static_cast<uae_s32>(static_cast<uae_u32>(rm_x)));
				if (shift)
					s <<= shift;
				offset = static_cast<uae_u64>(s);
				break;
			}
			case 0b111: { // SXTX
				uae_s64 s = static_cast<uae_s64>(rm_x);
				if (shift)
					s <<= shift;
				offset = static_cast<uae_u64>(s);
				break;
			}
			default:
				offset = rm_x << shift;
				break;
			}
		} else if (unsigned_imm) {
			offset = static_cast<uae_u64>(imm12) << scale_bits;
		} else if (unscaled_imm) {
			const uae_u32 imm9 = (opcode >> 12) & 0x1ff;
			const auto signed_imm9 = static_cast<uae_s64>(imm9 & 0x100 ? static_cast<int>(imm9) - 0x200 : static_cast<int>(imm9));
			offset = static_cast<uae_u64>(signed_imm9);
		}

		const uae_u64 eff_addr = rn_val + offset;
		const uae_u64 fault_u64 = static_cast<uae_u64>(fault_addr);
		if (fault_u64 < eff_addr || fault_u64 >= eff_addr + access_bytes) {
			write_log(_T("JIT: Windows ARM64 EA mismatch fault=%016llx ea=%016llx opcode=%08x\n"),
				static_cast<unsigned long long>(fault_addr), static_cast<unsigned long long>(eff_addr), opcode);
			if (arm64_quarantine_candidate && jit_in_compiled_code) {
				windows_arm64_jit_bus_error(amiga_addr, transfer_type == TYPE_LOAD, transfer_size);
			}
			return EXCEPTION_CONTINUE_SEARCH;
		}
		const uae_u64 ea_amiga_wide = eff_addr - static_cast<uae_u64>(reinterpret_cast<uintptr>(natmem_offset));
		const uaecptr ea_amiga_addr = (ea_amiga_wide <= 0xffffffffULL) ? static_cast<uaecptr>(ea_amiga_wide) : amiga_addr;
		const bool cross_bank =
			(transfer_size == SIZE_WORD && &get_mem_bank(ea_amiga_addr) != &get_mem_bank(ea_amiga_addr + 1)) ||
			(transfer_size == SIZE_INT && &get_mem_bank(ea_amiga_addr) != &get_mem_bank(ea_amiga_addr + 3)) ||
			((transfer_size == SIZE_WORD || transfer_size == SIZE_INT) && fault_u64 > eff_addr && fault_u64 < eff_addr + access_bytes);

		if (transfer_size == SIZE_QUAD) {
			const uaecptr addr0 = ea_amiga_addr;
			const uaecptr addr1 = ea_amiga_addr + 4;
			if (transfer_type == TYPE_LOAD) {
				const uae_u32 lo = (&get_mem_bank(addr0) == &dummy_bank) ? 0 : uae_bswap_32(get_long_jit(addr0));
				const uae_u32 hi = (&get_mem_bank(addr1) == &dummy_bank) ? 0 : uae_bswap_32(get_long_jit(addr1));
				set_reg_x(rd, static_cast<uae_u64>(lo) | (static_cast<uae_u64>(hi) << 32));
			} else {
				const uae_u64 regval64 = get_reg_x(rd);
				if (&get_mem_bank(addr0) != &dummy_bank)
					put_long_jit(addr0, uae_bswap_32(static_cast<uae_u32>(regval64)));
				if (&get_mem_bank(addr1) != &dummy_bank)
					put_long_jit(addr1, uae_bswap_32(static_cast<uae_u32>(regval64 >> 32)));
			}
		} else if (cross_bank) {
			if (transfer_type == TYPE_LOAD) {
				uae_u32 newval = 0;
				for (uae_u64 k = 0; k < access_bytes; k++) {
					const uaecptr ba = ea_amiga_addr + static_cast<uaecptr>(k);
					const uae_u32 b = (&get_mem_bank(ba) == &dummy_bank) ? 0 : static_cast<uae_u8>(get_byte_jit(ba));
					newval |= b << (k * 8);
				}
				set_reg_w(rd, newval);
			} else {
				const uae_u32 regval = get_reg_w(rd);
				for (uae_u64 k = 0; k < access_bytes; k++) {
					const uaecptr ba = ea_amiga_addr + static_cast<uaecptr>(k);
					if (&get_mem_bank(ba) != &dummy_bank)
						put_byte_jit(ba, (regval >> (k * 8)) & 0xff);
				}
			}
		} else if (ab == &dummy_bank) {
			if (transfer_type == TYPE_LOAD) {
				set_reg_w(rd, 0);
				write_log(_T("JIT: Windows ARM64 dummy_bank load at %08x, returning 0 to x%d\n"), amiga_addr, rd);
			} else {
				write_log(_T("JIT: Windows ARM64 dummy_bank store at %08x ignored\n"), amiga_addr);
			}
		} else if (transfer_type == TYPE_LOAD) {
			uae_u32 newval = get_reg_w(rd);
			switch (transfer_size) {
			case SIZE_BYTE:
				newval = static_cast<uae_u8>(get_byte_jit(amiga_addr));
				break;
			case SIZE_WORD:
				newval = uae_bswap_16(static_cast<uae_u16>(get_word_jit(amiga_addr)));
				break;
			case SIZE_INT:
				newval = uae_bswap_32(get_long_jit(amiga_addr));
				break;
			default:
				break;
			}
			set_reg_w(rd, newval);
		} else {
			const uae_u32 regval = get_reg_w(rd);
			switch (transfer_size) {
			case SIZE_BYTE:
				put_byte_jit(amiga_addr, regval);
				break;
			case SIZE_WORD:
				put_word_jit(amiga_addr, uae_bswap_16(static_cast<uae_u16>(regval)));
				break;
			case SIZE_INT:
				put_long_jit(amiga_addr, uae_bswap_32(regval));
				break;
			default:
				break;
			}
		}

		info->ContextRecord->Pc += 4;
		jit_end_dispatch();
		set_special(SPCFLAG_END_COMPILE);
		if (arm64_quarantine_candidate) {
			flush_icache(3);
		}

		bool deleted = delete_trigger(active, reinterpret_cast<void*>(fault_pc));
		if (!deleted) {
			deleted = delete_trigger(dormant, reinterpret_cast<void*>(fault_pc));
		}
		if (!deleted) {
			set_special(0);
		}
		return EXCEPTION_CONTINUE_EXECUTION;
	}

	if (arm64_quarantine_candidate && jit_in_compiled_code) {
		write_log(_T("JIT: Windows ARM64 unhandled insn 0x%08x at unmapped %08x, returning to interpreter.\n"),
			opcode, amiga_addr);
		const bool read = access_type == 0;
		windows_arm64_jit_bus_error(amiga_addr, read, transfer_size);
	}

	write_log(_T("JIT: Windows ARM64 unhandled access violation at PC=%p fault=%p amiga=%08x opcode=%08x bank=%s\n"),
		reinterpret_cast<void*>(fault_pc), reinterpret_cast<void*>(fault_addr), amiga_addr, opcode,
		ab && ab->name ? ab->name : _T("NONE"));
	return EXCEPTION_CONTINUE_SEARCH;
}

static const TCHAR* windows_arm64_av_type(const ULONG_PTR access_type)
{
	switch (access_type) {
	case 0:
		return _T("read");
	case 1:
		return _T("write");
	case 8:
		return _T("execute");
	default:
		return _T("unknown");
	}
}

static LONG WINAPI windows_arm64_jit_unhandled_exception_filter(PEXCEPTION_POINTERS info)
{
	const auto* er = info->ExceptionRecord;
	const auto* ctx = info->ContextRecord;
	const uintptr fault_pc = static_cast<uintptr>(ctx->Pc);
	write_log(_T("JIT: Windows ARM64 unhandled exception code=%08lx PC=%p in_jit=%d\n"),
		er->ExceptionCode, reinterpret_cast<void*>(fault_pc), windows_arm64_jit_pc(fault_pc) ? 1 : 0);
	if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
		const uintptr fault_addr = static_cast<uintptr>(er->ExceptionInformation[1]);
		write_log(_T("JIT: Windows ARM64 unhandled AV type=%s target=%p natmem=%p amiga=%08x\n"),
			windows_arm64_av_type(er->ExceptionInformation[0]), reinterpret_cast<void*>(fault_addr),
			natmem_offset, natmem_offset ? static_cast<uaecptr>(fault_addr - reinterpret_cast<uintptr>(natmem_offset)) : 0);
		/* Flag the classic "32-bit value with bit 31 set sign-extended
		 * to 64-bit" pattern so we can correlate future reports with
		 * natmem-placement regressions. */
		if ((fault_addr >> 32) == 0xFFFFFFFFu) {
			write_log(_T("JIT: Windows ARM64 fault target looks sign-extended (upper32=FFFFFFFF)\n"));
		}
	}
	write_log(_T("JIT: Windows ARM64 ranges compiled=%p current=%p popall=%p-%p M68K PC=%08x pc_p=%p spcflags=%08x\n"),
		compiled_code, current_compile_p, popallspace, popallspace ? popallspace + POPALLSPACE_SIZE : nullptr,
		static_cast<uae_u32>(M68K_GETPC), regs.pc_p, regs.spcflags);
	/* Dump X0..X30, SP, LR so we can inspect which register held the bad
	 * effective-address base when the fault hit.  Grouped four per line to
	 * keep the log readable. */
	write_log(_T("JIT: Windows ARM64 X0=%016llx  X1=%016llx  X2=%016llx  X3=%016llx\n"),
		(unsigned long long)ctx->X[0], (unsigned long long)ctx->X[1],
		(unsigned long long)ctx->X[2], (unsigned long long)ctx->X[3]);
	write_log(_T("JIT: Windows ARM64 X4=%016llx  X5=%016llx  X6=%016llx  X7=%016llx\n"),
		(unsigned long long)ctx->X[4], (unsigned long long)ctx->X[5],
		(unsigned long long)ctx->X[6], (unsigned long long)ctx->X[7]);
	write_log(_T("JIT: Windows ARM64 X8=%016llx  X9=%016llx X10=%016llx X11=%016llx\n"),
		(unsigned long long)ctx->X[8], (unsigned long long)ctx->X[9],
		(unsigned long long)ctx->X[10], (unsigned long long)ctx->X[11]);
	write_log(_T("JIT: Windows ARM64 X12=%016llx X13=%016llx X14=%016llx X15=%016llx\n"),
		(unsigned long long)ctx->X[12], (unsigned long long)ctx->X[13],
		(unsigned long long)ctx->X[14], (unsigned long long)ctx->X[15]);
	write_log(_T("JIT: Windows ARM64 X16=%016llx X17=%016llx X18=%016llx X19=%016llx\n"),
		(unsigned long long)ctx->X[16], (unsigned long long)ctx->X[17],
		(unsigned long long)ctx->X[18], (unsigned long long)ctx->X[19]);
	write_log(_T("JIT: Windows ARM64 X20=%016llx X21=%016llx X22=%016llx X23=%016llx\n"),
		(unsigned long long)ctx->X[20], (unsigned long long)ctx->X[21],
		(unsigned long long)ctx->X[22], (unsigned long long)ctx->X[23]);
	write_log(_T("JIT: Windows ARM64 X24=%016llx X25=%016llx X26=%016llx X27=%016llx\n"),
		(unsigned long long)ctx->X[24], (unsigned long long)ctx->X[25],
		(unsigned long long)ctx->X[26], (unsigned long long)ctx->X[27]);
	write_log(_T("JIT: Windows ARM64 X28=%016llx X29=%016llx LR=%016llx  SP=%016llx\n"),
		(unsigned long long)ctx->X[28], (unsigned long long)ctx->X[29],
		(unsigned long long)ctx->Lr, (unsigned long long)ctx->Sp);
	/* Print the faulting instruction regardless of whether the PC is in
	 * the JIT cache or in the main executable.  Probe the page with
	 * VirtualQuery before the read so a nested fault while logging the
	 * primary fault does not tear down the process. */
	MEMORY_BASIC_INFORMATION mbi{};
	bool pc_readable = false;
	if (VirtualQuery(reinterpret_cast<LPCVOID>(fault_pc), &mbi, sizeof(mbi)) == sizeof(mbi)) {
		const DWORD mask = PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ |
			PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY;
		pc_readable = (mbi.State == MEM_COMMIT) && ((mbi.Protect & mask) != 0) &&
			((mbi.Protect & PAGE_GUARD) == 0) && ((mbi.Protect & PAGE_NOACCESS) == 0);
	}
	if (pc_readable) {
		const uae_u32 insn = *reinterpret_cast<const uae_u32*>(fault_pc);
		write_log(_T("JIT: Windows ARM64 instruction at PC insn=%08x jit=%d\n"),
			insn, windows_arm64_jit_pc(fault_pc) ? 1 : 0);
	} else {
		write_log(_T("JIT: Windows ARM64 could not read instruction at fault PC\n"));
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

static void install_windows_arm64_jit_exception_handler()
{
	if (!installed_arm64_vector_handler) {
		write_log(_T("JIT: Installing Windows ARM64 vectored exception handler\n"));
		installed_arm64_vector_handler = AddVectoredExceptionHandler(0, windows_arm64_jit_exception_handler);
		SetUnhandledExceptionFilter(windows_arm64_jit_unhandled_exception_filter);
	}
}
#endif

void init_max_signals()
{
#ifdef WITH_LOGGING
	max_signals = 20;
#else
	max_signals = 200;
#endif
#if defined(JIT) && defined(CPU_AARCH64)
	install_windows_arm64_jit_exception_handler();
#endif
}

/* Windows stubs -- signal_segv, signal_buserror, signal_term are not used.
 * The install_segv_handler in amiberry.cpp will skip sigaction on Windows. */

#else /* !_WIN32 */

#if defined(__HAIKU__)
#include <signal.h>
#else
#include <sys/ucontext.h>
#endif
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
#include <machine/ucontext.h>
#endif
#include <csignal>
#include <dlfcn.h>

#ifdef __GLIBC__
#define HAVE_EXECINFO
#endif

#ifdef HAVE_EXECINFO
#include <execinfo.h>
#endif
#include <SDL3/SDL.h>

#ifdef JIT
extern uae_u8* current_compile_p;
extern uae_u8* compiled_code;
extern uae_u8 *popallspace;
extern blockinfo* active;
extern blockinfo* dormant;
extern void invalidate_block(blockinfo* bi);
extern void raise_in_cl_list(blockinfo* bi);
#endif


#define SHOW_DETAILS 2

#define output_log write_log

enum transfer_type_t {
	TYPE_UNKNOWN,
	TYPE_LOAD,
	TYPE_STORE
};

enum type_size_t {
	SIZE_UNKNOWN,
	SIZE_BYTE,
	SIZE_WORD,
	SIZE_INT,
	SIZE_QUAD
};

enum style_type_t {
  STYLE_SIGNED,
  STYLE_UNSIGNED
};

#define HANDLE_EXCEPTION_NONE 0
#define HANDLE_EXCEPTION_OK 1
#define HANDLE_EXCEPTION_A4000RAM 2

static int in_handler = 0;
static int max_signals = 200;

void init_max_signals()
{
#ifdef WITH_LOGGING
	max_signals = 20;
#else
	max_signals = 200;
#endif
}


#if defined(CPU_AARCH64)

#ifdef JIT
static int delete_trigger(blockinfo *bi, void *pc)
{
	while (bi) {
		if (bi->handler && (uae_u8*)bi->direct_handler <= pc &&	(uae_u8*)bi->nexthandler > pc) {
			output_log(_T("JIT: Deleted trigger (%p < %p < %p) %p\n"),
				bi->handler, pc, bi->nexthandler, bi->pc_p);
			invalidate_block(bi);
			raise_in_cl_list(bi);
			set_special(0);
			return 1;
		}
		bi = bi->next;
	}
	return 0;
}
#endif


typedef uae_u64 uintptr;
#ifndef __MACH__
static int handle_exception(mcontext_t* sigcont, long fault_addr)
#else
static int handle_exception(mcontext_t sigcont, long fault_addr)
#endif
{
	int handled = HANDLE_EXCEPTION_NONE;
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
	auto fault_pc = static_cast<uintptr>(sigcont->mc_gpregs.gp_elr);
#elif !defined(__MACH__)
// Mac OS X struct for this is different
	auto fault_pc = static_cast<uintptr>(sigcont->pc);
#else
	auto fault_pc = static_cast<uintptr>(sigcont->__ss.__pc);
#endif

	if (fault_pc == 0) {
		output_log(_T("PC is NULL.\n"));
		return HANDLE_EXCEPTION_NONE;
	}

	// Check for exception in handler
	if (in_handler > 0) {
		output_log(_T("Segmentation fault in handler.\n"));
		return HANDLE_EXCEPTION_NONE;
	}
	++in_handler;

#ifdef JIT
	for (;;) {
		// We analyze only exceptions from JIT
		if (!canbang || currprefs.cachesize == 0) {
			output_log(_T("JIT not in use.\n"));
			break;
		}

		// Did the error happen in compiled code?
		if (fault_pc >= uintptr(compiled_code) && fault_pc < uintptr(current_compile_p))
			output_log(_T("Error in compiled code.\n"));
		else if (fault_pc >= uintptr(popallspace) && fault_pc < uintptr(popallspace + POPALLSPACE_SIZE))
			output_log(_T("Error in popallspace code.\n"));
		else {
			output_log(_T("Error not in JIT code.\n"));
			break;
		}

		// Get Amiga address of illegal memory address using 32-bit wrap semantics.
		const uae_u32 fault_addr32 = static_cast<uae_u32>(static_cast<uintptr>(fault_addr));
		const uae_u32 natmem32 = static_cast<uae_u32>(reinterpret_cast<uintptr>(natmem_offset));
		uaecptr amiga_addr = fault_addr32 - natmem32;

		// Check for stupid RAM detection of kickstart
		if (a3000lmem_bank.allocated_size > 0 && amiga_addr >= a3000lmem_bank.start - 0x00100000 && amiga_addr < a3000lmem_bank.start - 0x00100000 + 8) {
			output_log(_T("  Stupid kickstart detection for size of ramsey_low at 0x%08x.\n"), amiga_addr);
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
			sigcont->mc_gpregs.gp_elr += 4;
#elif !defined(__MACH__)
			sigcont->pc += 4;
#else
			sigcont->__ss.__pc += 4;
#endif
			handled = HANDLE_EXCEPTION_A4000RAM;
			break;
		}

		// Check for stupid RAM detection of kickstart
		if (a3000hmem_bank.allocated_size > 0 && amiga_addr >= a3000hmem_bank.start + a3000hmem_bank.allocated_size && amiga_addr < a3000hmem_bank.start + a3000hmem_bank.allocated_size + 8) {
			output_log(_T("  Stupid kickstart detection for size of ramsey_high at 0x%08x.\n"), amiga_addr);
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
			sigcont->mc_gpregs.gp_elr += 4;
#elif !defined(__MACH__)
			sigcont->pc += 4;
#else
			sigcont->__ss.__pc += 4;
#endif
			handled = HANDLE_EXCEPTION_A4000RAM;
			break;
		}

			// Get memory bank of address
			addrbank* ab = &get_mem_bank(amiga_addr);
			if (ab) {
				output_log(_T("JIT: Address bank: %s, address %08x (jit_read=%d jit_write=%d flags=%08x)\n"),
					ab->name ? ab->name : _T("NONE"), amiga_addr, ab->jit_read_flag, ab->jit_write_flag, ab->flags);
			}
			/* Quarantine any JIT fault that hits the dummy bank (unmapped
			 * address space). This prevents repeated SIGSEGV from JIT direct
			 * access to addresses outside natmem reservation. */
			const bool arm64_quarantine_candidate = (ab == &dummy_bank);

		// Analyze AARCH64 instruction
		const unsigned int opcode = ((uae_u32*)fault_pc)[0];
		output_log(_T("JIT: AARCH64 opcode = 0x%08x\n"), opcode);
#ifdef JIT_DEBUG
		extern void disam_range(void* start, void* stop);
		disam_range((void*)(fault_pc - 128), (void*)(fault_pc + 32));
#endif
		transfer_type_t transfer_type = TYPE_UNKNOWN;
		int transfer_size = SIZE_UNKNOWN;

				const auto get_reg_w = [&](const int reg) -> uae_u32 {
					if (reg == 31)
						return 0;
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
					if (reg < 30)
						return static_cast<uae_u32>(sigcont->mc_gpregs.gp_x[reg]);
					return static_cast<uae_u32>(sigcont->mc_gpregs.gp_lr);
#elif !defined(__MACH__)
					return static_cast<uae_u32>(sigcont->regs[reg]);
#else
					return static_cast<uae_u32>(sigcont->__ss.__x[reg]);
#endif
				};
				const auto get_reg_x = [&](const int reg) -> uae_u64 {
					if (reg == 31)
						return 0;
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
					if (reg < 30)
						return static_cast<uae_u64>(sigcont->mc_gpregs.gp_x[reg]);
					return static_cast<uae_u64>(sigcont->mc_gpregs.gp_lr);
#elif !defined(__MACH__)
					return static_cast<uae_u64>(sigcont->regs[reg]);
#else
					return static_cast<uae_u64>(sigcont->__ss.__x[reg]);
#endif
				};
				const auto get_base_x = [&](const int reg) -> uae_u64 {
					if (reg == 31) {
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
						return static_cast<uae_u64>(sigcont->mc_gpregs.gp_sp);
#elif !defined(__MACH__)
						return static_cast<uae_u64>(sigcont->sp);
#else
						return static_cast<uae_u64>(sigcont->__ss.__sp);
#endif
					}
					return get_reg_x(reg);
				};
				const auto set_reg_w = [&](const int reg, const uae_u32 value) {
					if (reg == 31)
						return;
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
					if (reg < 30)
						sigcont->mc_gpregs.gp_x[reg] = value;
					else
						sigcont->mc_gpregs.gp_lr = value;
#elif !defined(__MACH__)
					sigcont->regs[reg] = value;
#else
					sigcont->__ss.__x[reg] = value;
#endif
				};
				const auto set_reg_x = [&](const int reg, const uae_u64 value) {
					if (reg == 31)
						return;
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
					if (reg < 30)
						sigcont->mc_gpregs.gp_x[reg] = value;
					else
						sigcont->mc_gpregs.gp_lr = value;
#elif !defined(__MACH__)
					sigcont->regs[reg] = value;
#else
					sigcont->__ss.__x[reg] = value;
#endif
				};

			// Decode memory operands for additional diagnostics.
			const int rd = opcode & 0x1f;
			const int rn = (opcode >> 5) & 0x1f;
			const int rm = (opcode >> 16) & 0x1f;
			const uae_u32 option = (opcode >> 13) & 0x7;
			const uae_u32 sbit = (opcode >> 12) & 0x1;
			const uae_u32 imm12 = (opcode >> 10) & 0xfff;
			bool reg_indexed = false;
			bool unsigned_imm = false;
			bool unscaled_imm = false;

			unsigned int masked_op = opcode & 0xffe00c00;
			switch (masked_op) {
			case 0x38000000: // STURB_wXi
				transfer_size = SIZE_BYTE;
				transfer_type = TYPE_STORE;
				unscaled_imm = true;
				break;

			case 0x38200800: // STRB_wXx
				transfer_size = SIZE_BYTE;
				transfer_type = TYPE_STORE;
				reg_indexed = true;
				break;

			case 0x38400000: // LDURB_wXi
				transfer_size = SIZE_BYTE;
				transfer_type = TYPE_LOAD;
				unscaled_imm = true;
				break;

			case 0x78000000: // STURH_wXi
				transfer_size = SIZE_WORD;
				transfer_type = TYPE_STORE;
				unscaled_imm = true;
				break;

			case 0x78200800: // STRH_wXx
				transfer_size = SIZE_WORD;
				transfer_type = TYPE_STORE;
				reg_indexed = true;
				break;

			case 0x78400000: // LDURH_wXi
				transfer_size = SIZE_WORD;
				transfer_type = TYPE_LOAD;
				unscaled_imm = true;
				break;

			case 0xb8000000: // STUR_wXi
				transfer_size = SIZE_INT;
				transfer_type = TYPE_STORE;
				unscaled_imm = true;
				break;

			case 0xb8200800: // STR_wXx
				transfer_size = SIZE_INT;
				transfer_type = TYPE_STORE;
				reg_indexed = true;
				break;

			case 0xb8400000: // LDUR_wXi
				transfer_size = SIZE_INT;
				transfer_type = TYPE_LOAD;
				unscaled_imm = true;
				break;

			case 0x38600800: // LDRB_wXx
				transfer_size = SIZE_BYTE;
				transfer_type = TYPE_LOAD;
				reg_indexed = true;
				break;

			case 0x78600800: // LDRH_wXx
				transfer_size = SIZE_WORD;
				transfer_type = TYPE_LOAD;
				reg_indexed = true;
				break;

			case 0xb8600800: // LDR_wXx
				transfer_size = SIZE_INT;
				transfer_type = TYPE_LOAD;
				reg_indexed = true;
				break;

			case 0xf8000000: // STUR_xXi
				transfer_size = SIZE_QUAD;
				transfer_type = TYPE_STORE;
				unscaled_imm = true;
				break;

			case 0xf8200800: // STR_xXx
				transfer_size = SIZE_QUAD;
				transfer_type = TYPE_STORE;
				reg_indexed = true;
				break;

			case 0xf8400000: // LDUR_xXi
				transfer_size = SIZE_QUAD;
				transfer_type = TYPE_LOAD;
				unscaled_imm = true;
				break;

			case 0xf8600800: // LDR_xXx
				transfer_size = SIZE_QUAD;
				transfer_type = TYPE_LOAD;
				reg_indexed = true;
				break;

			default:
				break;
			}

			if (transfer_size == SIZE_UNKNOWN) {
				// Unsigned immediate forms: [Xn, #imm12 << scale]
				masked_op = opcode & 0xffc00000;
				switch (masked_op) {
				case 0x39000000: // STRB_wXi
					transfer_size = SIZE_BYTE;
					transfer_type = TYPE_STORE;
					unsigned_imm = true;
					break;
				case 0x79000000: // STRH_wXi
					transfer_size = SIZE_WORD;
					transfer_type = TYPE_STORE;
					unsigned_imm = true;
					break;
				case 0xb9000000: // STR_wXi
					transfer_size = SIZE_INT;
					transfer_type = TYPE_STORE;
					unsigned_imm = true;
					break;
				case 0x39400000: // LDRB_wXi
					transfer_size = SIZE_BYTE;
					transfer_type = TYPE_LOAD;
					unsigned_imm = true;
					break;
				case 0x79400000: // LDRH_wXi
					transfer_size = SIZE_WORD;
					transfer_type = TYPE_LOAD;
					unsigned_imm = true;
					break;
				case 0xb9400000: // LDR_wXi
					transfer_size = SIZE_INT;
					transfer_type = TYPE_LOAD;
					unsigned_imm = true;
					break;
				case 0xf9000000: // STR_xXi
					transfer_size = SIZE_QUAD;
					transfer_type = TYPE_STORE;
					unsigned_imm = true;
					break;
				case 0xf9400000: // LDR_xXi
					transfer_size = SIZE_QUAD;
					transfer_type = TYPE_LOAD;
					unsigned_imm = true;
					break;
				default:
					output_log(_T("AARCH64: Handling of instruction 0x%08x not supported.\n"), opcode);
					break;
				}
			}

			const uae_u64 rn_val = get_base_x(rn);
			uae_u64 rm_x = 0;
			uae_u64 offset = 0;
			uae_u64 access_bytes = 1;
			if (transfer_size != SIZE_UNKNOWN) {
				const int scale_bits = transfer_size == SIZE_WORD ? 1 : transfer_size == SIZE_INT ? 2 : transfer_size == SIZE_QUAD ? 3 : 0;
				access_bytes = transfer_size == SIZE_QUAD ? 8 : transfer_size == SIZE_INT ? 4 : transfer_size == SIZE_WORD ? 2 : 1;
				if (reg_indexed) {
					const uae_u32 shift = sbit ? static_cast<uae_u32>(scale_bits) : 0;
					rm_x = get_reg_x(rm);
					offset = rm_x;
					switch (option) {
					case 0b010: // UXTW
						offset = static_cast<uae_u64>(static_cast<uae_u32>(rm_x)) << shift;
						break;
					case 0b011: // LSL
						offset = rm_x << shift;
						break;
					case 0b110: { // SXTW
						uae_s64 s = static_cast<uae_s64>(static_cast<uae_s32>(static_cast<uae_u32>(rm_x)));
						if (shift)
							s <<= shift;
						offset = static_cast<uae_u64>(s);
						break;
					}
					case 0b111: { // SXTX
						uae_s64 s = static_cast<uae_s64>(rm_x);
						if (shift)
							s <<= shift;
						offset = static_cast<uae_u64>(s);
						break;
					}
					default:
						offset = rm_x << shift;
						break;
					}
				} else if (unsigned_imm) {
					offset = static_cast<uae_u64>(imm12) << scale_bits;
				} else if (unscaled_imm) {
					const uae_u32 imm9 = (opcode >> 12) & 0x1ff;
					const auto signed_imm9 = static_cast<uae_s64>(imm9 & 0x100
						? static_cast<int>(imm9) - 0x200 : static_cast<int>(imm9));
					offset = static_cast<uae_u64>(signed_imm9);
				}
			}
			const uae_u64 eff_addr = rn_val + offset;
			const uae_u32 fault_m68k_pc = static_cast<uae_u32>(M68K_GETPC);
			output_log(_T("JIT: fault64=%016llx natmem64=%016llx m68k=%08x op=%04x rd=x%d rn=x%d=%016llx rm=x%d=%016llx opt=%u s=%u imm12=%u mode=%s ea64=%016llx\n"),
				static_cast<unsigned long long>(static_cast<uintptr>(fault_addr)),
				static_cast<unsigned long long>(reinterpret_cast<uintptr>(natmem_offset)),
				fault_m68k_pc, regs.opcode, rd, rn,
				static_cast<unsigned long long>(rn_val), rm, static_cast<unsigned long long>(rm_x),
				option, sbit, imm12, reg_indexed ? "reg" :
					(unsigned_imm ? "imm" : (unscaled_imm ? "unscaled" : "unknown")),
				static_cast<unsigned long long>(eff_addr));
			output_log(_T("JIT: regs.pc=%08x A7=%08x A6=%08x D0=%08x D1=%08x pc_p=%p pc_oldp=%p spcflags=%08x special_mem=%02x\n"),
				regs.pc, m68k_areg(regs, 7), m68k_areg(regs, 6), m68k_dreg(regs, 0), m68k_dreg(regs, 1),
				regs.pc_p, regs.pc_oldp, regs.spcflags, special_mem);
			if (eff_addr != static_cast<uae_u64>(static_cast<uintptr>(fault_addr))) {
				output_log(_T("JIT: EA mismatch: fault64=%016llx ea64=%016llx (delta=%016llx)\n"),
					static_cast<unsigned long long>(static_cast<uintptr>(fault_addr)),
					static_cast<unsigned long long>(eff_addr),
					static_cast<unsigned long long>(eff_addr - static_cast<uae_u64>(static_cast<uintptr>(fault_addr))));
			}

			if (transfer_size != SIZE_UNKNOWN) {
				output_log(_T("%s %s register x%d\n"),
					transfer_size == SIZE_BYTE ? _T("byte") : transfer_size == SIZE_WORD ? _T("word") : transfer_size == SIZE_INT ? _T("long") : transfer_size == SIZE_QUAD ? _T("quad") : _T("unknown"),
					transfer_type == TYPE_LOAD ? _T("load to") : _T("store from"),
					rd);

				const uae_u64 fault_u64 = static_cast<uae_u64>(static_cast<uintptr>(fault_addr));
				const uae_u64 ea_amiga_wide = eff_addr - static_cast<uae_u64>(reinterpret_cast<uintptr>(natmem_offset));
				const uaecptr ea_amiga_addr = (ea_amiga_wide <= 0xffffffffULL) ? static_cast<uaecptr>(ea_amiga_wide) : amiga_addr;
				const bool cross_bank =
					(transfer_size == SIZE_WORD && &get_mem_bank(ea_amiga_addr) != &get_mem_bank(ea_amiga_addr + 1)) ||
					(transfer_size == SIZE_INT && &get_mem_bank(ea_amiga_addr) != &get_mem_bank(ea_amiga_addr + 3)) ||
					((transfer_size == SIZE_WORD || transfer_size == SIZE_INT) && fault_u64 > eff_addr && fault_u64 < eff_addr + access_bytes);

				/* dummy_bank handler is NOT signal-safe: it calls gary_nonrange()
				 * which can trigger hardware_exception2() -> THROW(2) (longjmp from
				 * signal handler = undefined behavior). For dummy_bank, return 0
				 * for loads and silently ignore stores. */
				if (transfer_size == SIZE_QUAD) {
					const uaecptr addr0 = ea_amiga_addr;
					const uaecptr addr1 = ea_amiga_addr + 4;
					if (transfer_type == TYPE_LOAD) {
						const uae_u32 lo = (&get_mem_bank(addr0) == &dummy_bank) ? 0 : uae_bswap_32(get_long_jit(addr0));
						const uae_u32 hi = (&get_mem_bank(addr1) == &dummy_bank) ? 0 : uae_bswap_32(get_long_jit(addr1));
						set_reg_x(rd, static_cast<uae_u64>(lo) | (static_cast<uae_u64>(hi) << 32));
					} else {
						const uae_u64 regval64 = get_reg_x(rd);
						if (&get_mem_bank(addr0) != &dummy_bank)
							put_long_jit(addr0, uae_bswap_32(static_cast<uae_u32>(regval64)));
						if (&get_mem_bank(addr1) != &dummy_bank)
							put_long_jit(addr1, uae_bswap_32(static_cast<uae_u32>(regval64 >> 32)));
					}
				} else if (cross_bank) {
					if (transfer_type == TYPE_LOAD) {
						uae_u32 newval = 0;
						for (uae_u64 k = 0; k < access_bytes; k++) {
							const uaecptr ba = ea_amiga_addr + static_cast<uaecptr>(k);
							const uae_u32 b = (&get_mem_bank(ba) == &dummy_bank) ? 0 : static_cast<uae_u8>(get_byte_jit(ba));
							newval |= b << (k * 8);
						}
						set_reg_w(rd, newval);
					} else {
						const uae_u32 regval = get_reg_w(rd);
						for (uae_u64 k = 0; k < access_bytes; k++) {
							const uaecptr ba = ea_amiga_addr + static_cast<uaecptr>(k);
							if (&get_mem_bank(ba) != &dummy_bank)
								put_byte_jit(ba, (regval >> (k * 8)) & 0xff);
						}
					}
				} else if (ab == &dummy_bank) {
					if (transfer_type == TYPE_LOAD) {
						set_reg_w(rd, 0);
						output_log(_T("JIT: dummy_bank load at %08x, returning 0 to x%d\n"), amiga_addr, rd);
					} else {
						output_log(_T("JIT: dummy_bank store at %08x, ignored\n"), amiga_addr);
					}
				} else if (transfer_type == TYPE_LOAD) {
					// Perform load via indirect memory call
					const uae_u32 oldval = get_reg_w(rd);
					uae_u32 newval = oldval;
					switch (transfer_size) {
					case SIZE_BYTE:
						newval = static_cast<uae_u8>(get_byte_jit(amiga_addr));
						break;

					case SIZE_WORD:
						newval = uae_bswap_16(static_cast<uae_u16>(get_word_jit(amiga_addr)));
						break;

					case SIZE_INT:
						newval = uae_bswap_32(get_long_jit(amiga_addr));
						break;
					}
					if (rd != 31) {
						set_reg_w(rd, newval);
						output_log(_T("New value in x%d: 0x%08x (old: 0x%08x)\n"), rd, get_reg_w(rd), oldval);
					} else {
						output_log(_T("Load target x31/WZR ignored (value 0x%08x)\n"), newval);
					}
				} else {
					// Perform store via indirect memory call
					const uae_u32 regval = get_reg_w(rd);
					switch (transfer_size) {
					case SIZE_BYTE: {
						put_byte_jit(amiga_addr, regval);
						break;
					}
					case SIZE_WORD: {
						put_word_jit(amiga_addr, uae_bswap_16(static_cast<uae_u16>(regval)));
						break;
					}
					case SIZE_INT: {
						put_long_jit(amiga_addr, uae_bswap_32(regval));
						break;
					}
					}
					output_log(_T("Stored value 0x%08x from x%d to 0x%08x\n"), regval, rd, amiga_addr);
				}

				// Go to next instruction
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
				sigcont->mc_gpregs.gp_elr += 4;
#elif !defined(__MACH__)
				sigcont->pc += 4;
#else
				sigcont->__ss.__pc += 4;
#endif
				/* After fault-emulated memory access, force a quick return
				 * to interpreter so we don't keep running the same JIT block. */
				jit_end_dispatch();
				handled = HANDLE_EXCEPTION_OK;
				/* End current compiled fragment immediately after any handled
				 * fault-emulated memory operation to avoid cascading faults in
				 * the same translated block. */
				set_special(SPCFLAG_END_COMPILE);
				if (arm64_quarantine_candidate) {
					/* Flush translated cache so control returns via interpreter. */
					flush_icache(3);
				}

				bool deleted = delete_trigger(active, (void*)fault_pc);
				if (!deleted) {
					/* Not found in the active list. Might be a rom routine that
					 * is in the dormant list */
					deleted = delete_trigger(dormant, (void*)fault_pc);
				}
				if (!deleted) {
					// Can happen if one emulated instruction causes multiple faults.
					set_special(0);
				}

			}
			/* Fallback for unrecognized ARM64 instructions in JIT code:
			 * If the fault is on unmapped memory (dummy_bank) and we couldn't
			 * decode the instruction, quarantine the block and bail out via
			 * longjmp to m68k_run_jit's setjmp recovery point. */
			if (transfer_size == SIZE_UNKNOWN && arm64_quarantine_candidate) {
				output_log(_T("JIT: unhandled insn 0x%08x at unmapped %08x, quarantine PC=%08x\n"),
					opcode, amiga_addr, regs.pc);
				flush_icache(3);
				jit_end_dispatch();
				set_special(SPCFLAG_END_COMPILE);
				in_handler--;
				longjmp(jit_bus_error_jmpbuf, 2);
			}

		break;
	}
#endif

	in_handler--;
	return handled;
}

void signal_segv(int signum, siginfo_t* info, void* ptr)
{
	int handled = HANDLE_EXCEPTION_NONE;

	auto ucontext = static_cast<ucontext_t*>(ptr);
	Dl_info dlinfo;

	output_log(_T("--- New exception ---\n"));

#ifdef TRACER
	trace_end();
#endif

#ifndef __MACH__
	mcontext_t* context = &(ucontext->uc_mcontext);
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
	[[maybe_unused]] unsigned long long* regs = reinterpret_cast<unsigned long long*>(context->mc_gpregs.gp_x);
#else
	[[maybe_unused]] unsigned long long* regs = context->regs;
#endif
#else
	mcontext_t context = ucontext->uc_mcontext;
	[[maybe_unused]] unsigned long long* regs = context->__ss.__x;
#endif

	const auto addr = reinterpret_cast<uintptr>(info->si_addr);

	handled = handle_exception(context, addr);
	if (handled == HANDLE_EXCEPTION_OK || handled == HANDLE_EXCEPTION_A4000RAM)
		return;

#if SHOW_DETAILS
	if (handled != HANDLE_EXCEPTION_A4000RAM) {
		if (signum == 4)
			output_log(_T("Illegal Instruction\n"));
		else
			output_log(_T("Segmentation Fault\n"));

			output_log(_T("info.si_signo = %d\n"), signum);
			output_log(_T("info.si_errno = %d\n"), info->si_errno);
			output_log(_T("info.si_code = %d\n"), info->si_code);
			output_log(_T("info.si_addr = %p\n"), info->si_addr);
			output_log(_T("JIT: regs.pc=%08x regs.pc_p=%p regs.pc_oldp=%p canbang=%d cachesize=%d\n"),
				::regs.pc, ::regs.pc_p, ::regs.pc_oldp, canbang, currprefs.cachesize);
			if (signum == 4)
				output_log(_T("       value = 0x%08x\n"), *static_cast<uae_u32*>(info->si_addr));

	#if defined(__FreeBSD__) && defined(CPU_AARCH64)
			for (int i = 0; i < 30; ++i)
				output_log(_T("x%02d  = 0x%016llx\n"), i, ucontext->uc_mcontext.mc_gpregs.gp_x[i]);
			output_log(_T("x30  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_lr);
	#elif !defined(__MACH__)
			for (int i = 0; i < 31; ++i)
				output_log(_T("x%02d  = 0x%016llx\n"), i, ucontext->uc_mcontext.regs[i]);
	#else
			for (int i = 0; i < 31; ++i)
				output_log(_T("x%02d  = 0x%016llx\n"), i, context->__ss.__x[i]);
	#endif
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
		output_log(_T("SP  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_sp);
		output_log(_T("PC  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_elr);
		output_log(_T("Fault Address = 0x%016llx\n"), static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
		output_log(_T("SPSR  = 0x%016llx\n"), static_cast<unsigned long long>(ucontext->uc_mcontext.mc_gpregs.gp_spsr));
		void* getaddr = reinterpret_cast<void*>(ucontext->uc_mcontext.mc_gpregs.gp_lr);
#elif !defined(__MACH__)
		output_log(_T("SP  = 0x%016llx\n"), ucontext->uc_mcontext.sp);
		output_log(_T("PC  = 0x%016llx\n"), ucontext->uc_mcontext.pc);
		output_log(_T("Fault Address = 0x%016llx\n"), ucontext->uc_mcontext.fault_address);
		output_log(_T("pstate  = 0x%016llx\n"), ucontext->uc_mcontext.pstate);
		void* getaddr = (void*)ucontext->uc_mcontext.regs[30];
#else
		output_log(_T("SP  = 0x%016llx\n"), context->__ss.__sp);
		output_log(_T("PC  = 0x%016llx\n"), context->__ss.__pc);
		// I can't find an obvious way to get at the fault address from the OS X side
		//output_log(_T("Fault Address = 0x%016llx\n"), ucontext->uc_mcontext.fault_address);
		output_log(_T("pstate  = 0x%016llx\n"), context->__ss.__cpsr);
		void* getaddr = reinterpret_cast<void*>(context->__ss.__x[30]);
#endif

		if (dladdr(getaddr, &dlinfo))
			output_log(_T("LR - 0x%08X: <%s> (%s)\n"), getaddr, dlinfo.dli_sname, dlinfo.dli_fname);
		else
			output_log(_T("LR - 0x%08X: symbol not found\n"), getaddr);
	}
#endif

#if SHOW_DETAILS > 1 && defined(HAVE_EXECINFO)
	if (handled != HANDLE_EXCEPTION_A4000RAM) {
		output_log(_T("Stack trace:\n"));

#define MAX_BACKTRACE 20

		void* array[MAX_BACKTRACE];
		int size = backtrace(array, MAX_BACKTRACE);
		for (int i = 0; i < size; ++i)
		{
			if (dladdr(array[i], &dlinfo)) {
				const char* symname = dlinfo.dli_sname;
				output_log(_T("0x%08x <%s + 0x%08x> (%s)\n"), array[i], symname,
					reinterpret_cast<unsigned long>(array[i]) - reinterpret_cast<unsigned long>(dlinfo.dli_saddr), dlinfo.dli_fname);
			}
		}

		output_log(_T("Stack trace (non-dedicated):\n"));
		char** strings;
		void* bt[100];
		int sz = backtrace(bt, 100);
		strings = backtrace_symbols(bt, sz);
		for (int i = 0; i < sz; ++i)
			output_log(_T("%s\n"), strings[i]);
		output_log(_T("End of stack trace.\n"));
	}
#endif

	output_log(_T("--- end exception ---\n"));

	if (handled != HANDLE_EXCEPTION_A4000RAM) {
		--max_signals;
		if (max_signals <= 0) {
			target_startup_msg(_T("Exception"), _T("Too many access violations. Please turn off JIT."));
			uae_restart(&currprefs, 1, nullptr);
			return;
		}
	}

	if (handled != HANDLE_EXCEPTION_NONE)
		return;

	SDL_Quit();
	exit(1);
}

void signal_buserror(int signum, siginfo_t* info, void* ptr)
{
	auto ucontext = static_cast<ucontext_t*>(ptr);
	Dl_info dlinfo;

	output_log(_T("--- New exception ---\n"));

#ifdef TRACER
	trace_end();
#endif

#ifndef __MACH__
	mcontext_t* context = &(ucontext->uc_mcontext);
#if defined(__FreeBSD__) && defined(CPU_AARCH64)
	[[maybe_unused]] unsigned long long* regs = reinterpret_cast<unsigned long long*>(context->mc_gpregs.gp_x);
#else
	[[maybe_unused]] unsigned long long* regs = context->regs;
#endif
#else
	mcontext_t context = ucontext->uc_mcontext;
	[[maybe_unused]] unsigned long long* regs = context->__ss.__x;
#endif

	auto addr = reinterpret_cast<uintptr_t>(info->si_addr);

	/* Try JIT fault recovery (same as signal_segv). On macOS, accessing
	 * PROT_NONE natmem gap pages raises SIGBUS, not SIGSEGV. */
	int handled = handle_exception(context, addr);
	if (handled == HANDLE_EXCEPTION_OK || handled == HANDLE_EXCEPTION_A4000RAM)
		return;

		output_log(_T("info.si_signo = %d\n"), signum);
		output_log(_T("info.si_errno = %d\n"), info->si_errno);
		output_log(_T("info.si_code = %d\n"), info->si_code);
		output_log(_T("info.si_addr = %p\n"), info->si_addr);
		output_log(_T("JIT: regs.pc=%08x regs.pc_p=%p regs.pc_oldp=%p canbang=%d cachesize=%d\n"),
			::regs.pc, ::regs.pc_p, ::regs.pc_oldp, canbang, currprefs.cachesize);
		if (signum == 4)
			output_log(_T("       value = 0x%08x\n"), *static_cast<uae_u32*>(info->si_addr));

	#if defined(__FreeBSD__) && defined(CPU_AARCH64)
	for (int i = 0; i < 30; ++i)
		output_log(_T("x%02d  = 0x%016llx\n"), i, ucontext->uc_mcontext.mc_gpregs.gp_x[i]);
	output_log(_T("x30  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_lr);
	output_log(_T("SP  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_sp);
	output_log(_T("PC  = 0x%016llx\n"), ucontext->uc_mcontext.mc_gpregs.gp_elr);
	output_log(_T("Fault Address = 0x%016llx\n"), static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
	output_log(_T("SPSR  = 0x%016llx\n"), static_cast<unsigned long long>(ucontext->uc_mcontext.mc_gpregs.gp_spsr));
	void* getaddr = reinterpret_cast<void*>(ucontext->uc_mcontext.mc_gpregs.gp_lr);
	#elif !defined(__MACH__)
	for (int i = 0; i < 31; ++i)
		output_log(_T("x%02d  = 0x%016llx\n"), i, ucontext->uc_mcontext.regs[i]);
	output_log(_T("SP  = 0x%016llx\n"), ucontext->uc_mcontext.sp);
	output_log(_T("PC  = 0x%016llx\n"), ucontext->uc_mcontext.pc);
	output_log(_T("Fault Address = 0x%016llx\n"), ucontext->uc_mcontext.fault_address);
	output_log(_T("pstate  = 0x%016llx\n"), ucontext->uc_mcontext.pstate);

	void* getaddr = (void*)ucontext->uc_mcontext.regs[30];
	#else
	for (int i = 0; i < 31; ++i)
		output_log(_T("x%02d  = 0x%016llx\n"), i, context->__ss.__x[i]);
	output_log(_T("SP  = 0x%016llx\n"), context->__ss.__sp);
	output_log(_T("PC  = 0x%016llx\n"), context->__ss.__pc);
	// Can't find an obvious way to get at the fault address from the OS X side
	//output_log(_T("Fault Address = 0x%016llx\n"), context->uc_mcontext.fault_address);
	output_log(_T("pstate  = 0x%016llx\n"), context->__ss.__cpsr);

	void* getaddr = reinterpret_cast<void*>(context->__ss.__x[30]);
#endif


	if (dladdr(getaddr, &dlinfo))
		output_log(_T("LR - 0x%08X: <%s> (%s)\n"), getaddr, dlinfo.dli_sname, dlinfo.dli_fname);
	else
		output_log(_T("LR - 0x%08X: symbol not found\n"), getaddr);

#if defined(HAVE_EXECINFO)
	output_log(_T("Stack trace:\n"));

#define MAX_BACKTRACE 20

	void* array[MAX_BACKTRACE];
	int size = backtrace(array, MAX_BACKTRACE);
	for (int i = 0; i < size; ++i)
	{
		if (dladdr(array[i], &dlinfo)) {
			const char* symname = dlinfo.dli_sname;
			output_log(_T("0x%08x <%s + 0x%08x> (%s)\n"), array[i], symname,
				reinterpret_cast<unsigned long>(array[i]) - reinterpret_cast<unsigned long>(dlinfo.dli_saddr), dlinfo.dli_fname);
		}
	}

	output_log(_T("Stack trace (non-dedicated):\n"));
	void* bt[100];
	const int sz = backtrace(bt, 100);
	char** strings = backtrace_symbols(bt, sz);
	for (int i = 0; i < sz; ++i)
		output_log(_T("%s\n"), strings[i]);
	output_log(_T("End of stack trace.\n"));
#endif /* HAVE_EXECINFO */
	output_log(_T("--- end exception ---\n"));

	SDL_Quit();
	exit(1);
}

#endif

void signal_term(int signum, siginfo_t* info, void* ptr)
{
	output_log(_T("--- SIGTERM ---\n"));

#ifdef TRACER
	trace_end();
#endif

	_exit(0);
}

#endif /* !_WIN32 */
