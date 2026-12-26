/*
 *  compiler/gencomp_arm.cpp - MC680x0 compilation generator (ARM Adaption JIT v2)
 *
 *  Based on work Copyright 1995, 1996 Bernd Schmidt
 *  Changes for UAE-JIT Copyright 2000 Bernd Meyer
 *
 *  Adaptation for ARAnyM/ARM, copyright 2001-2015
 *    Milan Jurik, Jens Heitmann
 *
 *  Basilisk II (C) 1997-2005 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/*
 * Generates compemu_arm.cpp, compstbl_arm.cpp and comptbl_arm.h. They are
 * checked in, and CMake does not run this program. After a change here run
 *
 *     tests/test_arm64_jit_generator.sh --update
 *
 * and commit the result. Without --update the script fails if the checked-in
 * files are not what this program writes; CI runs it. Never edit them by hand.
 *
 * Each instruction has two compile functions: _ff sets the flags, _nf does
 * not. Both come from the same template, see emit(). The work is done by the
 * midfuncs (compemu_midfunc_arm64*.cpp): jff_xxx sets flags, jnf_xxx does not.
 * Instructions compiled by one function for all addressing modes only get a
 * call to it here; those functions are in compemu_helpers_arm.h.
 */

#define CC_FOR_BUILD 1
#include "sysconfig.h"

#include "sysdeps.h"
#include "readcpu.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#undef abort

#include "flags_arm.h"

/* Properties of an opcode in comptbl.specific, as COMP_OPCODE_xxx in newcpu.h */
enum {
	OP_JUMP = 0x01,
	OP_EXTENSION = 0x02,	/* reads extension words */
	OP_CMOV = 0x04,
	OP_ADDX = 0x08,
	OP_CONST_JUMP = 0x10,
	OP_FPU = 0x20
};

static const int cond_codes[] = {
	NATIVE_CC_AL, -1,
	NATIVE_CC_HI, NATIVE_CC_LS,
	NATIVE_CC_CC, NATIVE_CC_CS,
	NATIVE_CC_NE, NATIVE_CC_EQ,
	NATIVE_CC_VC, NATIVE_CC_VS,
	NATIVE_CC_PL, NATIVE_CC_MI,
	NATIVE_CC_GE, NATIVE_CC_LT,
	NATIVE_CC_GT, NATIVE_CC_LE
};

/* The opcode being generated */
static struct instr *ins;
static bool noflags;
static wordsizes op_size;		/* operand size: %z, %S and %n in templates */
static int op_flags;
static bool may_fail;		/* the compile function can set failure */
static std::string body;

static void replace_all(std::string &s, const std::string &from, const std::string &to)
{
	for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size())
		s.replace(p, from.size(), to);
}

/*
 * Add lines to the body of the function. In the text
 *   @ at the start of a line: only in the _ff function
 *   %f  jff or jnf
 *   %z  operand size as b, w or l        %S  as byte, word or long
 *   %n  as the number of bytes
 *   %B, %W  the next byte or word after the opcode, sign-extended
 *   %L, %X  the next long or word after the opcode, unsigned
 *   %1, %2  the arguments
 */
static void emit(const char *text, const std::string &arg1 = "", const std::string &arg2 = "")
{
	std::string s;
	for (const char *p = text; *p;) {
		const char *end = strchr(p, '\n');
		std::string line = end ? std::string(p, end - p) : std::string(p);
		p = end ? end + 1 : p + line.size();
		const size_t start = line.find_first_not_of('\t');
		if (start == std::string::npos)
			continue;	/* the line of the raw string's delimiter */
		if (line[start] == '@') {
			if (noflags)
				continue;
			line.erase(start, 1);
		}
		s += line + "\n";
	}

	replace_all(s, "%1", arg1);
	replace_all(s, "%2", arg2);
	replace_all(s, "%f", noflags ? "jnf" : "jff");
	replace_all(s, "%z", op_size == sz_byte ? "b" : op_size == sz_word ? "w" : "l");
	replace_all(s, "%S", op_size == sz_byte ? "byte" : op_size == sz_word ? "word" : "long");
	replace_all(s, "%n", op_size == sz_byte ? "1" : op_size == sz_word ? "2" : "4");
	replace_all(s, "%B", "(uae_s32) (uae_s8) comp_get_ibyte((m68k_pc_offset += 2) - 2)");
	replace_all(s, "%W", "(uae_s32) (uae_s16) comp_get_iword((m68k_pc_offset += 2) - 2)");
	replace_all(s, "%X", "comp_get_iword((m68k_pc_offset += 2) - 2)");
	replace_all(s, "%L", "comp_get_ilong((m68k_pc_offset += 4) - 4)");
	if (s.find("(m68k_pc_offset +=") != std::string::npos)
		op_flags |= OP_EXTENSION;
	body += s;
}

/********************************************************************
 * Operands. <name> is "src" or "dst": the variable for the operand, *
 * and with an "a" appended the one for its address. <reg> is the    *
 * variable with the register number.                                *
 ********************************************************************/

static bool is_immediate(amodes mode)
{
	return mode == imm || mode == imm0 || mode == imm1 || mode == imm2 || mode == immi;
}

static bool is_memory(amodes mode)
{
	return mode != Dreg && mode != Areg && !is_immediate(mode);
}

/* Is the address in a scratch register, or in the address register itself? */
static bool is_scratch_address(amodes mode)
{
	return is_memory(mode) && mode != Aind && mode != Aipi && mode != Apdi;
}

static std::string increment(const std::string &reg)
{
	return op_size == sz_byte ? "areg_byteinc[" + reg + "]" : op_size == sz_word ? "2" : "4";
}

static void gen_address(const std::string &name, amodes mode, const std::string &reg)
{
	switch (mode) {
	case Aind:
	case Aipi:
	case Apdi:
		emit("\tint %1a = %2 + 8;", name, reg);
		break;
	case Ad16:
		emit(R"(
	int %1a = alloc_scratch();
	lea_l_brr(%1a, 8 + %2, %W);
)", name, reg);
		break;
	case Ad8r:
		emit(R"(
	int %1a = alloc_scratch();
	calc_disp_ea_020(%2 + 8, %X, %1a);
)", name, reg);
		break;
	case PC16:
		emit(R"(
	int %1a = alloc_scratch();
	uae_u32 address = start_pc + ((char *) comp_pc_p - (char *) start_pc_p) + m68k_pc_offset;
	uae_s32 PC16off = %W;
	mov_l_ri(%1a, address + PC16off);
)", name);
		break;
	case PC8r:
		emit(R"(
	int %1a = alloc_scratch();
	int pctmp = alloc_scratch();
	uae_u32 address = start_pc + ((char *) comp_pc_p - (char *) start_pc_p) + m68k_pc_offset;
	mov_l_ri(pctmp, address);
	calc_disp_ea_020(pctmp, %X, %1a);
	release_scratch(pctmp);
)", name);
		break;
	case absw:
		emit(R"(
	int %1a = alloc_scratch();
	mov_l_ri(%1a, %W);
)", name);
		break;
	case absl:
		emit(R"(
	int %1a = alloc_scratch();
	mov_l_ri(%1a, %L); /* absl */
)", name);
		break;
	default:
		assert(0);
	}
}

static void gen_predecrement(amodes mode, const std::string &reg)
{
	if (mode == Apdi)
		emit("\tarm_SUB_l_ri8(%1 + 8, %2);", reg, increment(reg));
}

static void gen_postincrement(amodes mode, const std::string &reg)
{
	if (mode == Aipi)
		emit("\tarm_ADD_l_ri8(%1 + 8, %2);", reg, increment(reg));
}

/* The value of an immediate operand, as a C expression */
static const char *immediate_value(amodes mode)
{
	if (mode == immi)
		return "srcreg";
	if (mode == imm0 || (mode == imm && op_size == sz_byte))
		return "%B";
	if (mode == imm1 || (mode == imm && op_size == sz_word))
		return "%W";
	return "%L";
}

/* An immediate operand as a constant, for the _imm midfuncs */
static void gen_constant(const std::string &name, amodes mode)
{
	emit(("\tuae_s32 " + name + " = " + immediate_value(mode) + ";").c_str());
}

/* Load an operand into <name>. The caller does the postincrement. */
static void gen_operand(const std::string &name, amodes mode, const std::string &reg)
{
	if (mode == Dreg) {
		emit("\tint %1 = %2;", name, reg);
	} else if (mode == Areg) {
		emit("\tint %1 = %2 + 8;", name, reg);
	} else if (is_immediate(mode)) {
		emit(("\tint %1 = alloc_scratch();\n\tmov_l_ri(%1, " + std::string(immediate_value(mode)) + ");").c_str(), name);
	} else {
		gen_address(name, mode, reg);
		gen_predecrement(mode, reg);
		emit("\tint %1 = alloc_scratch();\n\tread%S(%1a, %1);", name);
	}
}

static void gen_source(void)
{
	gen_operand("src", ins->smode, "srcreg");
	gen_postincrement(ins->smode, "srcreg");
}

/* As gen_source(), but an immediate operand is a constant */
static bool gen_source_or_constant(void)
{
	if (!is_immediate(ins->smode)) {
		gen_source();
		return false;
	}
	gen_constant("src", ins->smode);
	return true;
}

static void gen_destination(void)
{
	gen_operand("dst", ins->dmode, "dstreg");
}

/* The end of an instruction that has read its destination */
static void gen_finish_destination(bool store)
{
	if (store && is_memory(ins->dmode))
		emit("\twrite%S(dsta, dst);");
	gen_postincrement(ins->dmode, "dstreg");
}

/* The end of an instruction with one operand, which is called src */
static void gen_finish_source(bool store)
{
	if (store && is_memory(ins->smode))
		emit("\twrite%S(srca, src);");
	gen_postincrement(ins->smode, "srcreg");
}

/* The midfunc set all flags, but only X is needed */
static void gen_drop_flags(void)
{
	emit("\t@if (!(needed_flags & FLAG_CZNV)) dont_care_flags();");
}

/********************************************************************
 * Instructions                                                      *
 ********************************************************************/

/* ADD, AND, EOR, OR, SUB with an immediate, quick or data register source */
static void gen_arithmetic(const char *name, bool sets_x)
{
	const bool constant = gen_source_or_constant();
	gen_destination();
	emit(R"(
	dont_care_flags();
	%f_%1_%z%2(dst, src);
	@live_flags();
)", name, constant ? "_imm" : "");
	if (sets_x)
		gen_drop_flags();
	gen_finish_destination(true);
}

/* ADDA, SUBA */
static void gen_address_arithmetic(const char *name)
{
	const bool constant = gen_source_or_constant();
	gen_destination();
	emit("\tjnf_%1_%z%2(dst, src);", name, constant ? "_imm" : "");
}

/* ADDX, SUBX */
static void gen_extended_arithmetic(const char *name)
{
	op_flags |= OP_ADDX;
	gen_source();
	gen_destination();
	emit(R"(
	dont_care_flags();
	@make_flags_live();
	%f_%1_%z(dst, src);
	@live_flags();
)", name);
	gen_drop_flags();
	gen_finish_destination(true);
}

/* CMP, CMPA, CMPM */
static void gen_compare(const char *name)
{
	const bool constant = gen_source_or_constant();
	gen_destination();
	emit("\tdont_care_flags();");
	if (noflags)
		emit("\t/* Weird --- CMP with noflags ;-) */");
	emit(R"(
	@jff_%1_%z%2(dst, src);
	@live_flags();
)", name, constant ? "_imm" : "");
	gen_drop_flags();
	gen_finish_destination(false);
}

/* BTST, BCHG, BCLR, BSET. They change only Z: without flags there is no
 * dont_care_flags() here, as the other flags can still be needed. */
static void gen_bit(const char *name, bool store)
{
	const bool constant = gen_source_or_constant();
	gen_destination();
	emit("\t@make_flags_live();");
	if (store || !noflags)
		emit("\t%f_%1_%z%2(dst, src);", name, constant ? "_imm" : "");
	emit("\t@live_flags();");
	gen_finish_destination(store);
}

static void gen_ccr(const char *name, const char *x)
{
	emit(R"(
	int src = %W;
	@make_flags_live();
	@jff_%1(ARM_CCR_MAP[src & 0xF], %2);
	@live_flags();
)", name, x);
}

static void gen_move(void)
{
	/* there is no jnf_MOVE_l_imm() */
	if (is_immediate(ins->smode) && ins->dmode == Dreg && !(noflags && op_size == sz_long)) {
		gen_constant("src", ins->smode);
		gen_destination();
		emit(R"(
	dont_care_flags();
	%f_MOVE_%z_imm(dst, src);
	@live_flags();
)");
		return;
	}

	gen_source();
	if (ins->dmode == Dreg) {
		gen_destination();
		emit(R"(
	dont_care_flags();
	%f_MOVE_%z(dst, src);
	@live_flags();
)");
		return;
	}

	if (is_scratch_address(ins->smode))
		emit("\trelease_scratch(srca);");
	if (ins->smode == Areg && (ins->dmode == Aipi || ins->dmode == Apdi))
		emit(R"(
	if (srcreg == (uae_s32) dstreg) {
		src = alloc_scratch();
		mov_l_rr(src, srcreg + 8);
	}
)");
	gen_address("dst", ins->dmode, "dstreg");
	gen_predecrement(ins->dmode, "dstreg");
	emit(R"(
	dont_care_flags();
	@jff_TST_%z(src);
	@live_flags();
	write%S(dsta, src);
)");
	gen_postincrement(ins->dmode, "dstreg");
}

static void gen_movea(void)
{
	gen_source();
	gen_destination();
	emit("\tjnf_MOVEA_%z(dst, src);");
}

static void gen_clr(void)
{
	if (is_memory(ins->smode)) {
		gen_address("src", ins->smode, "srcreg");
		gen_predecrement(ins->smode, "srcreg");
		emit("\tint src = alloc_scratch();");
	} else {
		gen_source();
	}
	emit(R"(
	dont_care_flags();
	%f_CLR_%z(src);
	@live_flags();
)");
	gen_finish_source(true);
}

static void gen_neg(void)
{
	gen_operand("src", ins->smode, "srcreg");
	emit(R"(
	%f_NEG_%z(src);
	@live_flags();
)");
	gen_drop_flags();
	gen_finish_source(true);
}

static void gen_negx(void)
{
	op_flags |= OP_ADDX;
	gen_operand("src", ins->smode, "srcreg");
	emit(R"(
	@make_flags_live();
	%f_NEGX_%z(src);
	@live_flags();
)");
	gen_drop_flags();
	gen_finish_source(true);
}

static void gen_not(void)
{
	gen_operand("src", ins->smode, "srcreg");
	emit(R"(
	dont_care_flags();
	%f_NOT_%z(src);
	@live_flags();
)");
	gen_finish_source(true);
}

static void gen_tst(void)
{
	gen_operand("src", ins->smode, "srcreg");
	emit(R"(
	dont_care_flags();
	@jff_TST_%z(src);
	@live_flags();
)");
	gen_finish_source(false);
}

static void gen_ext(void)
{
	gen_source();
	emit(R"(
	dont_care_flags();
	%f_EXT_%z(src);
	@live_flags();
)");
}

static void gen_swap(void)
{
	gen_source();
	emit(R"(
	dont_care_flags();
	%f_SWAP(src);
	@live_flags();
)");
	gen_drop_flags();
}

static void gen_exg(void)
{
	gen_source();
	gen_destination();
	emit(R"(
	int tmp = alloc_scratch();
	mov_l_rr(tmp, src);
	if (%1 != dst)
		mov_l_rr(%1, dst);
	if (%2 != tmp)
		mov_l_rr(%2, tmp);
)", ins->smode == Areg ? "srcreg + 8" : "srcreg", ins->dmode == Areg ? "dstreg + 8" : "dstreg");
}

/* ASL, ASR, LSL, LSR. nf_name: without flags ASL is LSL. */
static void gen_shift(const char *name, const char *nf_name)
{
	emit(R"(
	dont_care_flags();
	int data = dstreg;
	%f_%1_%z_%2(data, srcreg);
	@live_flags();
)", noflags ? nf_name : name, ins->smode == immi ? "imm" : "reg");
	gen_drop_flags();
}

/* ROL, ROR, ROXL, ROXR */
static void gen_rotate(const char *name, bool extended)
{
	emit("\tdont_care_flags();");
	if (ins->smode == immi)
		emit("\tint cnt = alloc_scratch();\n\tmov_l_ri(cnt, srcreg);");
	else
		emit("\tint cnt = srcreg;");
	emit("\tint data = dstreg;");
	if (extended) {
		op_flags |= OP_ADDX;
		emit("\t@make_flags_live();");
	}
	emit(R"(
	%f_%1_%z(data, cnt);
	@live_flags();
)", name);
}

/* ASLW, ASRW, LSLW, LSRW, ROLW, RORW: a word in memory by one bit */
static void gen_shift_memory(const char *name)
{
	emit("\tdont_care_flags();");
	gen_operand("src", ins->smode, "srcreg");
	emit("\t%f_%1(src);\n\t@live_flags();", name);
	gen_finish_source(true);
}

static void gen_mul(const char *name)
{
	emit("\tdont_care_flags();");
	gen_source();
	op_size = sz_long;
	gen_destination();
	emit("\t%f_%1(dst, src);\n\t@live_flags();", name);
}

/* N, Z and V are kept on an exception or overflow from the 68040 on */
static void gen_save_div_flags(void)
{
	emit("\t@if (currprefs.cpu_model >= 68040) save_flags();\n\tdont_care_flags();");
}

static void gen_div(const char *name)
{
	gen_save_div_flags();
	gen_source();
	op_size = sz_long;
	gen_destination();
	emit(R"(
	register_possible_exception();
	%f_%1(dst, src);
	@live_flags();
)", name);
}

static void gen_mull(void)
{
	emit(R"(
	uae_u16 extra = %X;
	int r2 = (extra >> 12) & 7;
)");
	gen_destination();
	gen_postincrement(ins->dmode, "dstreg");
	emit(R"(
	if (extra & 0x0400) {
		int r3 = (extra & 7);
		if (r2 == r3) {
			int tmp = alloc_scratch();
			mov_l_rr(tmp, r2);
			mov_l_rr(r3, dst);
			if (extra & 0x0800) {
				%f_MULS64(tmp, r3);
			} else {
				%f_MULU64(tmp, r3);
			}
			if (currprefs.cpu_model >= 68040)
				mov_l_rr(r2, tmp);
		} else {
			mov_l_rr(r3, dst);
			if (extra & 0x0800) {
				%f_MULS64(r2, r3);
			} else {
				%f_MULU64(r2, r3);
			}
		}
	} else {
		if (extra & 0x0800) {
			%f_MULS32(r2, dst);
		} else {
			%f_MULU32(r2, dst);
		}
	}
	@live_flags();
)");
}

static void gen_divl(void)
{
	gen_save_div_flags();
	emit(R"(
	uae_u16 extra = %X;
	int r2 = (extra >> 12) & 7;
	int r3 = extra & 7;
	if (%1) {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	}
)", noflags ? "extra & 0x0400"
		: "(extra & 0x0400) && currprefs.cpu_model == 68060 && currprefs.int_no_unimplemented");
	gen_destination();
	gen_postincrement(ins->dmode, "dstreg");
	emit("\tregister_possible_exception();");
	if (noflags)
		emit(R"(
	if (extra & 0x0400) {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	} else {
		if (extra & 0x0800) {
			jnf_DIVLS32(r2, dst, r3);
		} else {
			jnf_DIVLU32(r2, dst, r3);
		}
	}
)");
	else
		emit(R"(
	if (extra & 0x0400) {
		if (extra & 0x0800)
			jff_DIVLS64(r2, dst, r3);
		else
			jff_DIVLU64(r2, dst, r3);
	} else {
		if (extra & 0x0800)
			jff_DIVLS32(r2, dst, r3);
		else
			jff_DIVLU32(r2, dst, r3);
	}
	live_flags();
)");
}

static void gen_lea(void)
{
	gen_address("src", ins->smode, "srcreg");
	gen_destination();
	emit(R"(
	if (dstreg + 8 != srca)
		mov_l_rr(dstreg + 8, srca);
)");
}

/* dodgy: the address is relative to A7, which PEA changes */
static void gen_pea(void)
{
	emit("\tint dodgy = 0;");
	if (ins->smode == Aind || ins->smode == Ad16 || ins->smode == Ad8r)
		emit("\tif (srcreg == 7) dodgy = 1;");
	if (ins->smode == Aind)
		emit(R"(
	int srca = dodgy ? alloc_scratch() : srcreg + 8;
	if (dodgy)
		mov_l_rr(srca, srcreg + 8);
)");
	else
		gen_address("src", ins->smode, "srcreg");
	emit(R"(
	{
		int dsta = dodgy ? alloc_scratch() : 7 + 8;
		arm_SUB_l_ri8(7 + 8, 4);
		if (dodgy)
			mov_l_rr(dsta, 8 + 7);
		writelong(dsta, srca);
	}
)");
}

static void gen_link(void)
{
	emit(R"(
	if (srcreg == 7) {
		m68k_pc_offset = m68k_pc_offset_thisinst;
		FAIL(1);
		return 0;
	}
	int dodgy = 0;
	if (srcreg == 7) dodgy = 1;
	int src = dodgy ? alloc_scratch() : srcreg + 8;
	if (dodgy)
		mov_l_rr(src, srcreg + 8);
)");
	gen_constant("offs", ins->dmode);
	emit(R"(
	sub_l_ri(15, 4);
	writelong_clobber(15, src);
	if (!dodgy)
		mov_l_rr(src, 15);
	arm_ADD_l_ri(15, offs);
	if (srcreg + 8 != src)
		mov_l_rr(srcreg + 8, src);
)");
}

static void gen_unlk(void)
{
	gen_source();
	emit(R"(
	if (src == 15) {
		readlong(15, src);
	} else {
		mov_l_rr(15, src);
		readlong(15, src);
		arm_ADD_l_ri8(15, 4);
	}
	if (srcreg + 8 != src)
		mov_l_rr(srcreg + 8, src);
)");
}

/* MOVEM: the registers to or from memory at srca */
static void gen_movem_start(void)
{
	emit(R"(
	uae_u16 mask = %X;
	int i;
	signed char offset = 0;
)");
	gen_address("src", ins->dmode, "dstreg");
}

static const char *movem_direct(void)
{
	return op_size == sz_long ? "!special_mem && !jit_distrust_size(2)" : "!special_mem";
}

static void gen_movem_to_memory(void)
{
	gen_movem_start();
	if (ins->dmode == Apdi) {
		emit(R"(
	if (%1 && !(mask & (1 << (7 - dstreg)))) {
		int native = alloc_scratch();
		get_n_addr(srca, native);
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
				offset -= %n;
				jnf_MVMLE_%z(native, 15 - i, offset);
			}
		}
		lea_l_brr(8 + dstreg, srca, (uae_s32) offset);
	} else {
		int base = alloc_scratch();
		lea_l_brr(base, srca, -%n);
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
				int value = 15 - i;
				arm_SUB_l_ri8(srca, %n);
				if (value == srca)
					value = base;
				write%S(srca, value);
			}
		}
		mov_l_rr(8 + dstreg, srca);
	}
)", movem_direct());
		return;
	}

	emit(R"(
	if (%1) {
		int native = alloc_scratch();
		get_n_addr(srca, native);
)", movem_direct());
	if (op_size == sz_long)
		emit("\t\temit_mvmle_l_fast(native, mask, &offset);");
	else
		emit(R"(
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
				jnf_MVMLE_w(native, i, offset);
				offset += 2;
			}
		}
)");
	emit(R"(
	} else {
		int tmp = alloc_scratch();
		mov_l_rr(tmp, srca);
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
				write%S(tmp, i);
				arm_ADD_l_ri8(tmp, %n);
			}
		}
	}
)");
}

static void gen_movem_from_memory(void)
{
	const bool postincrement = ins->dmode == Aipi;

	gen_movem_start();
	emit(R"(
	if (%1) {
		int native = alloc_scratch();
		get_n_addr(srca, native);
)", movem_direct());
	if (op_size == sz_long) {
		emit("\t\temit_mvmel_l_fast(native, mask, %1, &offset);", postincrement ? "srca" : "-1");
	} else {
		emit(R"(
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
)");
		if (postincrement)
			emit("\t\t\t\tif (srca != i)\n\t\t\t\t\tjnf_MVMEL_w(i, native, offset);");
		else
			emit("\t\t\t\tjnf_MVMEL_w(i, native, offset);");
		emit(R"(
				offset += 2;
			}
		}
)");
	}
	if (postincrement)
		emit("\t\tjnf_ADD_im8(8 + dstreg, srca, offset);");
	emit(R"(
	} else {
		int tmp = alloc_scratch();
		mov_l_rr(tmp, srca);
		for (i = 0; i < 16; i++) {
			if ((mask >> i) & 1) {
				read%S(tmp, i);
)");
	if (op_size == sz_word)
		emit("\t\t\t\tsign_extend_16_rr(i, i);");
	emit(R"(
				arm_ADD_l_ri8(tmp, %n);
			}
		}
)");
	if (postincrement)
		emit("\t\tmov_l_rr(8 + dstreg, tmp);");
	emit("\t}");
}

static void gen_move16(void)
{
	may_fail = true;
	emit(R"(
	if (special_mem) {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	}
)");
	if (ins->smode == Aipi && ins->dmode == Aipi) {
		emit(R"(
	{
		uae_u16 dstreg = ((%X) >> 12) & 0x07;
		int srca = srcreg + 8;
		int dsta = dstreg + 8;
		jnf_MOVE16(dsta, srca);
		if (srcreg != dstreg)
			jnf_ADD_im8(srcreg + 8, srcreg + 8, 16);
		jnf_ADD_im8(dstreg + 8, dstreg + 8, 16);
	}
)");
		return;
	}
	gen_address("src", ins->smode, "srcreg");
	gen_address("dst", ins->dmode, "dstreg");
	emit("\tjnf_MOVE16(dsta, srca);");
	if (ins->smode == Aipi)
		emit("\tjnf_ADD_im8(srcreg + 8, srcreg + 8, 16);");
	if (ins->dmode == Aipi)
		emit("\tjnf_ADD_im8(dstreg + 8, dstreg + 8, 16);");
}

/* Go to the 68k address in register <address> */
static void gen_jump(const char *address)
{
	emit(R"(
	mov_l_mr((uintptr) &regs.pc, %1);
	get_n_addr_jmp(%1, PC_P);
	mov_l_mr((uintptr) &regs.pc_oldp, PC_P);
	m68k_pc_offset = 0;
)", address);
}

static void gen_push_return_address(void)
{
	emit(R"(
	uae_u32 retadd = start_pc + ((char *) comp_pc_p - (char *) start_pc_p) + m68k_pc_offset;
	int ret = alloc_scratch();
	mov_l_ri(ret, retadd);
	sub_l_ri(15, 4);
	writelong_clobber(15, ret);
)");
}

static void gen_jmp(void)
{
	op_flags |= OP_JUMP;
	gen_address("src", ins->smode, "srcreg");
	if (ins->smode == Aind || ins->smode == Ad16 || ins->smode == Ad8r)
		emit(R"(
	if (try_register_jmp_fast(srca)) {
		m68k_pc_offset = 0;
		return 0;
	}
)");
	gen_jump("srca");
}

static void gen_jsr(void)
{
	op_flags |= OP_JUMP;
	gen_address("src", ins->smode, "srcreg");
	gen_push_return_address();
	if (ins->smode == Aind || ins->smode == Ad16)
		emit(R"(
	if (try_register_jsr_fast(retadd, (uintptr) comp_pc_p + m68k_pc_offset, m68k_pc_offset - m68k_pc_offset_thisinst)) {
		mov_l_mr((uintptr) &regs.scratchregs[0], srca);
		m68k_pc_offset = 0;
		return 0;
	}
)");
	gen_jump("srca");
}

static void gen_rts(void)
{
	op_flags |= OP_JUMP;
	emit(R"(
	if (try_register_rts_fast() || try_register_rts_ras()) {
		int newad = alloc_scratch();
		readlong(15, newad);
		mov_l_mr((uintptr) &regs.scratchregs[0], newad);
		m68k_pc_offset = 0;
		arm_ADD_l_ri8(15, 4);
		return 0;
	}
	int newad = alloc_scratch();
	readlong(15, newad);
)");
	gen_jump("newad");
	emit("\tarm_ADD_l_ri8(15, 4);");
}

static void gen_rtd(void)
{
	op_flags |= OP_JUMP;
	emit(R"(
	uae_s32 offs = %W;
	offs += 4;
	int newad = alloc_scratch();
	readlong(15, newad);
)");
	gen_jump("newad");
	emit("\tarm_ADD_l_ri(15, offs);");
}

/* Load the offset of a branch into src. It is added to a host address, so a
 * long one must be sign-extended to 64 bits too. */
static void gen_branch_offset(void)
{
	if (ins->smode == imm2)
		emit("\tint src = alloc_scratch();\n\tmov_l_ri(src, (uae_s32) %L);");
	else
		gen_source();
}

static void gen_bsr(void)
{
	op_flags |= OP_CONST_JUMP;
	gen_branch_offset();
	gen_push_return_address();
	emit(R"(
	register_bsr_ret_hint(retadd, (uintptr) comp_pc_p + m68k_pc_offset, m68k_pc_offset - m68k_pc_offset_thisinst);
	arm_ADD_l_ri(src, m68k_pc_offset_thisinst + 2);
	m68k_pc_offset = 0;
	arm_ADD_l(PC_P, src);
	comp_pc_p = compemu_host_pc_from_const(get_const(PC_P));
)");
}

static void gen_bcc(void)
{
	emit("\tuintptr v1, v2;");
	gen_branch_offset();
	emit(R"(
	sub_l_ri(src, m68k_pc_offset - m68k_pc_offset_thisinst - 2);
	arm_ADD_l_ri(src, (uintptr) comp_pc_p);
	mov_l_ri(PC_P, (uintptr) comp_pc_p);
	arm_ADD_l_ri(src, m68k_pc_offset);
	arm_ADD_l_ri(PC_P, m68k_pc_offset);
	m68k_pc_offset = 0;
)");
	if (ins->cc == 0) {
		op_flags |= OP_CONST_JUMP;
		emit(R"(
	mov_l_rr(PC_P, src);
	comp_pc_p = compemu_host_pc_from_const(get_const(PC_P));
)");
		return;
	}
	op_flags |= OP_JUMP;
	emit(R"(
	v1 = get_const(PC_P);
	v2 = get_const(src);
	register_branch(v1, v2, %1);
	make_flags_live();
)", std::to_string(cond_codes[ins->cc]));
}

static void gen_dbcc(void)
{
	op_flags |= OP_JUMP;
	gen_source();
	emit(R"(
	int offs = alloc_scratch();
	mov_l_ri(offs, %W);
	sub_l_ri(offs, m68k_pc_offset - m68k_pc_offset_thisinst - 2);
	arm_ADD_l_ri(offs, (uintptr) comp_pc_p);
	arm_ADD_l_ri(offs, m68k_pc_offset);
	arm_ADD_l_ri(PC_P, m68k_pc_offset);
	m68k_pc_offset = 0;
)");
	switch (ins->cc) {
	case 0: /* DBT: never loops */
		break;
	case 1: /* DBF */
		emit(R"(
	sub_w_ri(src, 1);
	uintptr v1 = get_const(PC_P);
	uintptr v2 = get_const(offs);
	register_branch(v1, v2, %1);
)", std::to_string(NATIVE_CC_CS));
		break;
	default:
		emit(R"(
	make_flags_live();
	uintptr v1 = get_const(PC_P);
	uintptr v2 = get_const(offs);
	jff_DBCC(src, %1);
	register_branch(v1, v2, %2);
)", std::to_string(cond_codes[ins->cc]), std::to_string(NATIVE_CC_CS));
	}
}

static void gen_scc(void)
{
	std::string value = "srcreg";

	if (is_memory(ins->smode)) {
		gen_address("src", ins->smode, "srcreg");
		gen_predecrement(ins->smode, "srcreg");
		emit("\tint val = alloc_scratch();");
		value = "val";
	} else {
		gen_source();
	}
	if (ins->cc < 2)
		emit("\tmov_b_ri(%1, %2);", value, ins->cc == 0 ? "0xff" : "0");
	else
		emit("\tmake_flags_live();\n\tjnf_SCC(%1, %2);", value, std::to_string(cond_codes[ins->cc]));
	if (is_memory(ins->smode))
		emit("\twritebyte(srca, val);");
	gen_postincrement(ins->smode, "srcreg");
}

static void gen_bfins(void)
{
	emit(R"(
	dont_care_flags();
	uae_u16 extra = %X;
	int srcreg = (extra >> 12) & 7;
	int offs, width;
	if ((extra & 0x0800) == 0x0000)
		offs = (extra >> 6) & 0x1f;
	else
		offs = (extra >> 6) & 0x07;
	if ((extra & 0x0020) == 0x0000)
		width = ((extra - 1) & 0x1f) + 1;
	else
		width = (extra & 0x07);
)");
	if (ins->dmode == Dreg) {
		gen_destination();
		emit(R"(
	if ((extra & 0x0820) == 0x0000) {
		%f_BFINS_ii(dst, srcreg, offs, width);
	} else if ((extra & 0x0820) == 0x0800) {
		%f_BFINS_di(dst, srcreg, offs, width);
	} else if ((extra & 0x0820) == 0x0020) {
		%f_BFINS_id(dst, srcreg, offs, width);
	} else {
		%f_BFINS_dd(dst, srcreg, offs, width);
	}
	@live_flags();
)");
		return;
	}
	/* The address is changed below: not in the address register itself */
	if (ins->dmode == Aind)
		emit("\tint dsta = alloc_scratch();\n\tmov_l_rr(dsta, dstreg + 8);");
	else
		gen_address("dst", ins->dmode, "dstreg");
	emit(R"(
	if ((extra & 0x0800) == 0x0800) {
		arm_ADD_ldiv8(dsta, offs);
	}
	int dst = alloc_scratch();
	readlong(dsta, dst);
	arm_ADD_l_ri8(dsta, 4);
	int dst2 = alloc_scratch();
	readlong(dsta, dst2);
	if ((extra & 0x0820) == 0x0000) {
		if (32 - offs - width >= 0) {
			%f_BFINS_ii(dst, srcreg, offs, width);
		} else {
			%f_BFINS2_ii(dst, dst2, srcreg, offs, width);
		}
	} else if ((extra & 0x0820) == 0x0800) {
		%f_BFINS2_di(dst, dst2, srcreg, offs, width);
	} else if ((extra & 0x0820) == 0x0020) {
		%f_BFINS2_id(dst, dst2, srcreg, offs, width);
	} else {
		%f_BFINS2_dd(dst, dst2, srcreg, offs, width);
	}
	@live_flags();
	writelong(dsta, dst2);
	arm_SUB_l_ri8(dsta, 4);
	writelong(dsta, dst);
)");
}

static void gen_fpu(const char *call, bool extra)
{
	may_fail = true;
	emit("#ifdef USE_JIT_FPU");
	if (extra)
		emit("\tuae_u16 extra = %X;");
	emit("\t%1;\n#else\n\tfailure = 1;\n#endif", call);
}

/* A call to a function in compemu_helpers_arm.h, which does everything.
 * args: its arguments after the opcode. */
static bool gen_helper_call(const std::string &function, const std::string &args, bool flags_arg, int flags)
{
	op_flags = flags;
	body = "return " + function + "(opcode" + (args.empty() ? "" : ", " + args)
		+ (flags_arg ? noflags ? ", false" : ", true" : "") + ");";
	return true;
}

static bool gen_helper_instruction(void)
{
	const std::string size_arg = op_size == sz_byte ? "0" : op_size == sz_word ? "1" : "2";
	const std::string is_long = op_size == sz_long ? "true" : "false";
	const bool in_memory = ins->smode == Apdi;

	switch (ins->mnemo) {
	case i_BFEXTU: return gen_helper_call("comp_bfread_common", "0", true, OP_EXTENSION);
	case i_BFEXTS: return gen_helper_call("comp_bfread_common", "1", true, OP_EXTENSION);
	case i_BFFFO: return gen_helper_call("comp_bfread_common", "2", true, OP_EXTENSION);
	case i_BFTST: return gen_helper_call("comp_bfread_common", "3", true, OP_EXTENSION);
	case i_BFCHG: return gen_helper_call("comp_bfrmw_common", "0", true, OP_EXTENSION);
	case i_BFCLR: return gen_helper_call("comp_bfrmw_common", "1", true, OP_EXTENSION);
	case i_BFSET: return gen_helper_call("comp_bfrmw_common", "2", true, OP_EXTENSION);
	case i_ROXRW:
	case i_ROXLW:
		return gen_helper_call("comp_roxw_mem_common", ins->mnemo == i_ROXLW ? "true" : "false", true,
			OP_ADDX | (is_scratch_address(ins->smode) ? OP_EXTENSION : 0));
	case i_MVPMR: return gen_helper_call("comp_movep_common", "false, " + is_long, false, OP_JUMP | OP_EXTENSION);
	case i_MVPRM: return gen_helper_call("comp_movep_common", "true, " + is_long, false, OP_JUMP | OP_EXTENSION);
	case i_PACK:
	case i_UNPK:
		return gen_helper_call("comp_pack_unpk_common", std::string(ins->mnemo == i_UNPK ? "true" : "false")
			+ (in_memory ? ", true" : ", false"), false, OP_EXTENSION);
	case i_ABCD:
	case i_SBCD:
		return gen_helper_call(in_memory ? "comp_bcd_mem_pair" : "comp_bcd_reg_pair",
			ins->mnemo == i_SBCD ? "true" : "false", false, OP_ADDX);
	case i_NBCD: return gen_helper_call("comp_nbcd_common", "", false, OP_ADDX);
	case i_CAS: return gen_helper_call("comp_cas_common", size_arg, true, OP_EXTENSION);
	case i_CAS2: return gen_helper_call("comp_cas2_common", size_arg, true, OP_EXTENSION);
	case i_CHK2: return gen_helper_call("comp_chk2_common", size_arg, true, OP_JUMP | OP_EXTENSION);
	default: return false;
	}
}

/* Returns false if the instruction is not compiled */
static bool gen_instruction(void)
{
	switch (ins->mnemo) {
	case i_OR: gen_arithmetic("OR", false); break;
	case i_AND: gen_arithmetic("AND", false); break;
	case i_EOR: gen_arithmetic("EOR", false); break;
	case i_ADD: gen_arithmetic("ADD", true); break;
	case i_SUB: gen_arithmetic("SUB", true); break;
	case i_ADDA: gen_address_arithmetic("ADDA"); break;
	case i_SUBA: gen_address_arithmetic("SUBA"); break;
	case i_ADDX: gen_extended_arithmetic("ADDX"); break;
	case i_SUBX: gen_extended_arithmetic("SUBX"); break;
	case i_CMP: gen_compare("CMP"); break;
	case i_CMPM: gen_compare("CMP"); break;
	case i_CMPA: gen_compare("CMPA"); break;
	case i_BTST: gen_bit("BTST", false); break;
	case i_BCHG: gen_bit("BCHG", true); break;
	case i_BCLR: gen_bit("BCLR", true); break;
	case i_BSET: gen_bit("BSET", true); break;
	case i_ORSR:
	case i_ANDSR:
	case i_EORSR:
		if (op_size != sz_byte) {	/* privileged */
			op_flags = OP_EXTENSION;
			return false;
		}
		if (ins->mnemo == i_ANDSR)
			gen_ccr("ANDSR", "(src & 0x10)");
		else
			gen_ccr(ins->mnemo == i_ORSR ? "ORSR" : "EORSR", "((src & 0x10) >> 4)");
		break;
	case i_MOVE: gen_move(); break;
	case i_MOVEA: gen_movea(); break;
	case i_CLR: gen_clr(); break;
	case i_NEG: gen_neg(); break;
	case i_NEGX: gen_negx(); break;
	case i_NOT: gen_not(); break;
	case i_TST: gen_tst(); break;
	case i_EXT: gen_ext(); break;
	case i_SWAP: gen_swap(); break;
	case i_EXG: gen_exg(); break;
	case i_ASL: gen_shift("ASL", "LSL"); break;
	case i_ASR: gen_shift("ASR", "ASR"); break;
	case i_LSL: gen_shift("LSL", "LSL"); break;
	case i_LSR: gen_shift("LSR", "LSR"); break;
	case i_ROL: gen_rotate("ROL", false); break;
	case i_ROR: gen_rotate("ROR", false); break;
	case i_ROXL: gen_rotate("ROXL", true); break;
	case i_ROXR: gen_rotate("ROXR", true); break;
	case i_ASLW: gen_shift_memory("ASLW"); break;
	case i_ASRW: gen_shift_memory("ASRW"); break;
	case i_LSLW: gen_shift_memory("LSLW"); break;
	case i_LSRW: gen_shift_memory("LSRW"); break;
	case i_ROLW: gen_shift_memory("ROLW"); break;
	case i_RORW: gen_shift_memory("RORW"); break;
	case i_MULU: gen_mul("MULU"); break;
	case i_MULS: gen_mul("MULS"); break;
	case i_DIVU: gen_div("DIVU"); break;
	case i_DIVS: gen_div("DIVS"); break;
	case i_MULL: gen_mull(); break;
	case i_DIVL: gen_divl(); break;
	case i_LEA: gen_lea(); break;
	case i_PEA: gen_pea(); break;
	case i_LINK: gen_link(); break;
	case i_UNLK: gen_unlk(); break;
	case i_MVMLE: gen_movem_to_memory(); break;
	case i_MVMEL: gen_movem_from_memory(); break;
	case i_MOVE16: gen_move16(); break;
	case i_NOP: break;
	case i_JMP: gen_jmp(); break;
	case i_JSR: gen_jsr(); break;
	case i_RTS: gen_rts(); break;
	case i_RTD: gen_rtd(); break;
	case i_BSR: gen_bsr(); break;
	case i_Bcc: gen_bcc(); break;
	case i_DBcc: gen_dbcc(); break;
	case i_Scc: gen_scc(); break;
	case i_BFINS: gen_bfins(); break;
	case i_FPP:
		gen_fpu("comp_fpp_opp(opcode, extra)", true);
		op_flags |= OP_FPU;
		break;
	case i_FScc:
		gen_fpu("comp_fscc_opp(opcode, extra)", true);
		op_flags |= OP_CMOV;
		break;
	case i_FBcc:
		gen_fpu("comp_fbcc_opp(opcode)", false);
		op_flags |= OP_JUMP | OP_CMOV;
		break;

	case i_TAS:
		op_flags = 0;
		return false;
	case i_FSAVE:
	case i_FRESTORE:
		op_flags = OP_FPU;
		return false;
	case i_FDBcc:
	case i_FTRAPcc:
		op_flags = OP_FPU | OP_JUMP;
		return false;
	default:
		op_flags = OP_JUMP;
		return false;
	}
	return true;
}

/********************************************************************
 * Output                                                            *
 ********************************************************************/

static FILE *functions_file;	/* compemu_arm.cpp */
static FILE *table_file;	/* compstbl_arm.cpp */
static FILE *header_file;	/* comptbl_arm.h */

static char *decodeEA (amodes mode, wordsizes size)
{
	static char buffer[80];

	buffer[0] = 0;
	switch (mode){
	case Dreg:
		strcpy (buffer,"Dn");
		break;
	case Areg:
		strcpy (buffer,"An");
		break;
	case Aind:
		strcpy (buffer,"(An)");
		break;
	case Aipi:
		strcpy (buffer,"(An)+");
		break;
	case Apdi:
		strcpy (buffer,"-(An)");
		break;
	case Ad16:
		strcpy (buffer,"(d16,An)");
		break;
	case Ad8r:
		strcpy (buffer,"(d8,An,Xn)");
		break;
	case PC16:
		strcpy (buffer,"(d16,PC)");
		break;
	case PC8r:
		strcpy (buffer,"(d8,PC,Xn)");
		break;
	case absw:
		strcpy (buffer,"(xxx).W");
		break;
	case absl:
		strcpy (buffer,"(xxx).L");
		break;
	case imm:
		switch (size){
		case sz_byte:
			strcpy (buffer,"#<data>.B");
			break;
		case sz_word:
			strcpy (buffer,"#<data>.W");
			break;
		case sz_long:
			strcpy (buffer,"#<data>.L");
			break;
		default:
			break;
		}
		break;
	case imm0:
		strcpy (buffer,"#<data>.B");
		break;
	case imm1:
		strcpy (buffer,"#<data>.W");
		break;
	case imm2:
		strcpy (buffer,"#<data>.L");
		break;
	case immi:
		strcpy (buffer,"#<data>");
		break;

	default:
		break;
	}
	return buffer;
}

static char *outopcode (const char *name, int opcode)
{
	static char out[100];
	struct instr *ins;

	ins = &table68k[opcode];
	strcpy (out, name);
	if (ins->smode == immi)
		strcat (out, "Q");
	if (ins->size == sz_byte)
		strcat (out,".B");
	if (ins->size == sz_word)
		strcat (out,".W");
	if (ins->size == sz_long)
		strcat (out,".L");
	strcat (out," ");
	if (ins->suse)
		strcat (out, decodeEA (ins->smode, ins->size));
	if (ins->duse) {
		if (ins->suse) strcat (out,",");
		strcat (out, decodeEA (ins->dmode, ins->size));
	}
	return out;
}

/* Declare srcreg: the register number or the data in the opcode */
static void gen_srcreg(void)
{
	static const int masks[8] = { 7, 255, 15, 7, 7, 63, 255, 3 };
	const std::string mask = std::to_string(masks[ins->stype]);
	const std::string field = ins->spos ? "((opcode >> " + std::to_string(ins->spos) + ") & " + mask + ")"
		: "(opcode & " + mask + ")";

	if (ins->spos < 0)	/* fixed by the opcode */
		emit("\tuae_s32 srcreg = %1;", std::to_string((uae_s8)ins->sreg));
	else if (ins->stype == 1)
		emit("\tuae_s32 srcreg = (uae_s32) (uae_s8) %1;", field);
	else if (ins->stype == 3)
		emit("\tuae_s32 srcreg = imm8_table[%1];", field);
	else
		emit("\tuae_s32 srcreg = %1;", field);
}

/* Declare dstreg: the register number */
static void gen_dstreg(void)
{
	if (ins->dpos < 0)
		emit("\tuae_s32 dstreg = %1;", std::to_string((uae_s8)ins->dreg));
	else if (ins->dpos)
		emit("\tuae_u32 dstreg = (opcode >> %1) & 7;", std::to_string(ins->dpos));
	else
		emit("\tuae_u32 dstreg = opcode & 7;");
}

static void generate_opcode(int opcode)
{
	const char *table = noflags ? "nf" : "ff";
	const char *name = "";

	ins = &table68k[opcode];
	op_size = ins->size;
	op_flags = 0;
	may_fail = false;
	body.clear();
	for (int i = 0; lookuptab[i].name[0]; i++) {
		if (ins->mnemo == lookuptab[i].mnemo) {
			name = lookuptab[i].name;
			break;
		}
	}

	bool compiled = gen_helper_instruction();
	const bool helper = compiled;
	if (!helper) {
		if (ins->suse && ins->smode != imm && ins->smode != imm0 && ins->smode != imm1 && ins->smode != imm2
			&& ins->smode != absw && ins->smode != absl && ins->smode != PC16 && ins->smode != PC8r)
			gen_srcreg();
		/* dmode can be imm, for LINK and DBcc */
		if (ins->duse && !is_immediate(ins->dmode) && ins->dmode != absw && ins->dmode != absl)
			gen_dstreg();
		emit("\tuae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;\n\tm68k_pc_offset += 2;");
		compiled = gen_instruction();
		emit("\tif (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();");
		if (may_fail)
			emit("\tif (failure) m68k_pc_offset = m68k_pc_offset_thisinst;");
		emit("\treturn 0;");
	}

	if (!compiled) {
		fprintf(table_file, "{ NULL, %d, 0x%08x }, /* %s */\n", opcode, op_flags, name);
		return;
	}
	fprintf(table_file, "{ op_%x_0_comp_%s, %d, 0x%08x }, /* %s */\n", opcode, table, opcode, op_flags, name);
	fprintf(header_file, "extern compop_func op_%x_0_comp_%s;\n", opcode, table);
	fprintf(functions_file, "/* %s */\nuae_u32 REGPARAM2 op_%x_0_comp_%s(uae_u32 opcode) {",
		outopcode(name, opcode), opcode, table);
	fprintf(functions_file, helper ? " %s }\n\n" : "\n%s}\n\n", body.c_str());
}

/* All opcodes, in eight parts that can be compiled on their own */
static void generate_functions(void)
{
	int part = 0;
	int count = 0;

	fprintf(table_file, "extern const struct comptbl op_smalltbl_0_comp_%s[] = {\n", noflags ? "nf" : "ff");
	for (int opcode = 0; opcode < 0x10000; opcode++) {
		if (table68k[opcode].mnemo == i_ILLG || table68k[opcode].handler != -1)
			continue;
		if (count++ == part * nr_cpuop_funcs / 8) {
			if (part)
				fprintf(functions_file, "#endif\n\n");
			fprintf(functions_file, "#ifdef PART_%d\n\n", ++part);
		}
		if (table68k[opcode].clev <= 4)	/* 68040: nothing newer is compiled */
			generate_opcode(opcode);
	}
	assert(count == nr_cpuop_funcs);
	fprintf(functions_file, "#endif\n\n");
	fprintf(table_file, "{ 0, 65536, 0 }};\n");
}

static FILE *open_output(const std::string &directory, const char *name)
{
	const std::string path = directory + "/" + name;
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) {
		perror(path.c_str());
		exit(1);
	}
	return f;
}

static bool close_output(FILE *f)
{
	const bool failed = ferror(f) != 0;
	if (fclose(f) == 0 && !failed)
		return true;
	perror("Could not write the generated files");
	return false;
}

/* Usage: gencomp_arm [output directory] */
int main(int argc, char **argv)
{
	const std::string directory = argc > 1 ? argv[1] : ".";
	const char *notice = "/* Generated by gencomp_arm.cpp: do not edit, see there */\n";

	init_table68k();

	functions_file = open_output(directory, "compemu_arm.cpp");
	table_file = open_output(directory, "compstbl_arm.cpp");
	header_file = open_output(directory, "comptbl_arm.h");

	fprintf(header_file, "%s"
		"extern const struct comptbl op_smalltbl_0_comp_nf[];\n"
		"extern const struct comptbl op_smalltbl_0_comp_ff[];\n", notice);

	fprintf(table_file, "%s%s", notice, R"(#include "sysconfig.h"
#if defined(JIT)
#include "sysdeps.h"
#include "options.h"
#include "uae/memory.h"
#include "readcpu.h"
#include "newcpu.h"
#include "comptbl_arm.h"
#include "debug.h"
)");

	fprintf(functions_file, "%s%s", notice, R"(#include "sysconfig.h"
#if defined(JIT)
#include "sysdeps.h"
#include "options.h"
#include "memory.h"
#include "newcpu.h"
#include "custom.h"
#include "comptbl_arm.h"
#include "compemu_arm.h"

#if !defined(PART_1) && !defined(PART_2) && !defined(PART_3) && !defined(PART_4) && !defined(PART_5) && !defined(PART_6) && !defined(PART_7) && !defined(PART_8)
#define PART_1 1
#define PART_2 1
#define PART_3 1
#define PART_4 1
#define PART_5 1
#define PART_6 1
#define PART_7 1
#define PART_8 1
#endif

#ifdef USE_JIT_FPU
extern void comp_fpp_opp();
extern void comp_fscc_opp();
extern void comp_fbcc_opp();
#endif

#include "compemu_helpers_arm.h"

)");

	noflags = false;
	generate_functions();
	noflags = true;
	generate_functions();

	fprintf(functions_file, "#endif\n");
	fprintf(table_file, "#endif\n");

	bool written = true;
	for (FILE *f : { functions_file, table_file, header_file })
		written = close_output(f) && written;
	return written ? 0 : 1;
}
