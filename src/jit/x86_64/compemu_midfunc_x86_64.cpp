/*
 *  compiler/compemu_midfunc_arm.cpp - Native MIDFUNCS for IA-32 and AMD64
 *
 * Copyright (c) 2014 Jens Heitmann of ARAnyM dev team (see AUTHORS)
 *
 * Inspired by Christian Bauer's Basilisk II
 *
 *  Original 68040 JIT compiler for UAE, copyright 2000-2002 Bernd Meyer
 *
 *  Adaptation for Basilisk II and improvements, copyright 2000-2002
 *    Gwenole Beauchesne
 *
 *  Basilisk II (C) 1997-2002 Christian Bauer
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
 *
 *  Note:
 *  	File is included by compemu_support.cpp
 *
 */

static int f_rmw(int r)
{
	int n;

	f_make_exclusive(r,0);
	if (f_isinreg(r)) {
		n=live.fate[r].realreg;
	}
	else
		n=f_alloc_reg(r,0);
	live.fate[r].status=DIRTY;
	live.fat[n].locked++;
	live.fat[n].touched=touchcnt++;
	return n;
}

static void fflags_into_flags_internal(uae_u32 tmp)
{
	int r;

	clobber_flags();
	r=f_readreg(FP_RESULT);
	if (FFLAG_NREG_CLOBBER_CONDITION) {
		int tmp2=tmp;
		tmp=writereg_specific(tmp,4,FFLAG_NREG);
		raw_fflags_into_flags(r);
		unlock2(tmp);
		forget_about(tmp2);
	}
	else
		raw_fflags_into_flags(r);
	f_unlock(r);
	live_flags();
}


/********************************************************************
 * CPU functions exposed to gencomp. Both CREATE and EMIT time      *
 ********************************************************************/


/*
 *  RULES FOR HANDLING REGISTERS:
 *
 *  * In the function headers, order the parameters
 *     - 1st registers written to
 *     - 2nd read/modify/write registers
 *     - 3rd registers read from
 *  * Before calling raw_*, you must call readreg, writereg or rmw for
 *    each register
 *  * The order for this is
 *     - 1st call remove_offset for all registers written to with size<4
 *     - 2nd call readreg for all registers read without offset
 *     - 3rd call rmw for all rmw registers
 *     - 4th call readreg_offset for all registers that can handle offsets
 *     - 5th call get_offset for all the registers from the previous step
 *     - 6th call writereg for all written-to registers
 *     - 7th call raw_*
 *     - 8th unlock2 all registers that were locked
 */

MIDFUNC(0,live_flags,(void))
{
	live.flags_on_stack=TRASH;
	live.flags_in_flags=VALID;
	live.flags_are_important=1;
}

MIDFUNC(0,dont_care_flags,(void))
{
	live.flags_are_important=0;
}

/*
 * store the state of the x86 carry bit into regflags.x,
 * into the position denoted by FLAGBIT_X
 */
MIDFUNC(0,duplicate_carry,(void))
{
	evict(FLAGX);
	make_flags_live_internal();
	COMPCALL(setcc_m)(JITPTR live.state[FLAGX].mem, NATIVE_CC_CS);
	log_vwrite(FLAGX);
}

MIDFUNC(0,clear_overflow,(void))
{
	make_flags_live_internal();
	raw_pushfl();

	// clear OF flag
	// and dword [esp],~0x0800
	emit_byte(0x81);
	emit_byte(0x24);
	emit_byte(0x24);
	emit_byte(0xff);
	emit_byte(0xf7);
	emit_byte(0xff);
	emit_byte(0xff);

	raw_popfl();
}

// This is complex because x86 shift behavior is different than 680x0.
// - shift count 0: does not modify any flags | clears C, modifies Z and N. Does not modify X.
// - shift count larger or same than data size : C undefined | C always equals last bit shifted out.
// - shift count mask: masked by 31 (except if 64bit data size) | masked by 63.
MIDFUNC(6, setcc_for_cntzero, (RR4 cnt, RR4 data, RR4 odata, int obit, int size, int ov))
{
	uae_u8 *branchadd1, *branchadd2, *branchadd3, *branchadd4;

	evict(FLAGX);
	/* Resolve and pin all operands BEFORE branching so register loads/spills
	   cannot diverge across the conditional paths and X86_CL is guaranteed
	   to hold cnt even when cnt was a compile-time constant. */
	cnt = readreg_specific(cnt, 1, X86_CL);
	data = readreg(data, 4);
	odata = readreg(odata, 4);
	make_flags_live_internal();

	raw_pushfl();

	if (ov) {
		// clear OF flag
		// and dword [esp],~0x0800
		emit_byte(0x81);
		emit_byte(0x24);
		emit_byte(0x24);
		emit_byte(0xff);
		emit_byte(0xf7);
		emit_byte(0xff);
		emit_byte(0xff);
	}

	// Shift count is pinned in CL register.
	// Zero shift count?
	raw_test_b_rr(X86_CL, X86_CL);
	raw_jz_b_oponly();
	branchadd4 = get_target();
	skip_byte();

	// Shift count lower than data size?
	raw_cmp_b_ri(X86_CL, size == 0 ? 7 : (size == 1 ? 15 : 31));
	raw_jcc_b_oponly(NATIVE_CC_LS);
	branchadd2 = get_target();
	skip_byte();

	*branchadd4 = JITPTR get_target() - (JITPTR branchadd4 + 1);
	// Shift count: zero, same or larger than data size
	// Need to update C, N and Z.
	raw_popfl();
	/* Update Z and N (Clears also C). */
	switch (size)
	{
	case 0: raw_test_b_rr(data, data); break;
	case 1: raw_test_w_rr(data, data); break;
	case 2: raw_test_l_rr(data, data); break;
	}
	// Update C (BT does not modify other flags).
	raw_bt_l_ri(odata, obit);
	raw_pushfl();

	// If zero shift count: X must not be modified.
	raw_test_b_rr(X86_CL, X86_CL);
	raw_jz_b_oponly();
	branchadd1 = get_target();
	skip_byte();

	// Non-zero shift count.
	// Do not modify C, N and Z.
	// C -> X
	*branchadd2 = JITPTR get_target() - (JITPTR branchadd2 + 1);
	raw_popfl();
	// Execute "duplicate_carry()"
	COMPCALL(setcc_m)(JITPTR live.state[FLAGX].mem, NATIVE_CC_CS);
	log_vwrite(FLAGX);
	raw_jmp_b_oponly();
	branchadd3 = get_target();
	skip_byte();

	// Zero shift count after CNZ adjustments
	*branchadd1 = JITPTR get_target() - (JITPTR branchadd1 + 1);
	raw_popfl();

	*branchadd3 = JITPTR get_target() - (JITPTR branchadd3 + 1);
	unlock2(odata);
	unlock2(data);
	unlock2(cnt);
}

/*
 * Set the x86 carry flag from regflags.x, from the position
 * denoted by FLAGBIT_X
 */
MIDFUNC(0,restore_carry,(void))
{
	/* raw_load_flagx uses zero-extending MOVZBL, so BT r32, FLAGBIT_X is a
	   single-uop instruction with no partial-register stall on all x86-64 CPUs. */
	bt_l_ri_noclobber(FLAGX, FLAGBIT_X);
}

MIDFUNC(0,start_needflags,(void))
{
	needflags=1;
}

MIDFUNC(0,end_needflags,(void))
{
	needflags=0;
}

MIDFUNC(0,make_flags_live,(void))
{
	make_flags_live_internal();
}

MIDFUNC(1,fflags_into_flags,(W2 tmp))
{
	clobber_flags();
	fflags_into_flags_internal(tmp);
}

#define FPSR_CC_N_BIT	0x08000000
#define FPSR_CC_Z_BIT	0x04000000
#define FPSR_CC_I_BIT	0x02000000
#define FPSR_CC_NAN_BIT	0x01000000

/* After fflags_into_flags: discard the temporary x87 comparison flags, not
   the saved integer CCR. */
MIDFUNC(0,dont_care_flags_x87,(void))
{
	live.flags_in_flags = TRASH;
	live.flags_on_stack = VALID;
}

/* d = all ones if the FPSR condition codes satisfy the predicate in mask
   (bit per N Z I NAN combination), else 0. With FPU_COND_CHECK_RESULT it
   first moves the condition codes of a written-back FP_RESULT
   (fpu_fpsr_cc_written clear) into the FPSR, as fpp_get_fpsr() does. With
   FPU_COND_SIGNAL (a signalling predicate) it sets BSUN and AE_IOP if they
   show a NaN. Integer code: an x87 load of regs.fp_result costs more, and its
   compare could raise IE. */
MIDFUNC(4,fpu_cond_from_fpsr,(W4 d, W4 tmp, IMM mask, IMM flags))
{
	const bool check_result = (flags & FPU_COND_CHECK_RESULT) != 0;
	clobber_flags();
	d = writereg(d, 4);
	tmp = writereg(tmp, 4);
	if (check_result) {
		const uintptr fpr = (uintptr)&regs.fp_result.fp;
		/* double: the exponent and the fraction's top 20 bits in the high word */
		const uae_u32 fhi = 0x000fffff, emask = 0x7ff00000;
		const uintptr eaddr = fpr + 4, saddr = fpr + 7;
		raw_cmp_b_mi((uintptr)&fpu_fpsr_cc_written, 0);
		raw_jnz_l_oponly();
		uae_u8 *skip = get_target();
		skip_long();
		raw_mov_l_rm(tmp, fpr + 4);
		raw_and_l_ri(tmp, fhi);
		raw_or_l_rm(tmp, fpr);			/* fraction without the integer bit */
		raw_mov_l_rm(d, eaddr);
		raw_and_l_ri(d, emask);		/* exponent */
		raw_cmp_l_ri(d, emask);
		raw_jcc_b_oponly(NATIVE_CC_NE);
		uae_u8 *finite = get_target();
		skip_byte();
		raw_mov_l_ri(d, FPSR_CC_I_BIT);	/* a mov: keeps the flags */
		raw_test_l_rr(tmp, tmp);
		raw_jcc_b_oponly(NATIVE_CC_EQ);
		uae_u8 *inf = get_target();
		skip_byte();
		raw_mov_l_ri(d, FPSR_CC_NAN_BIT);
		raw_jmp_b_oponly();
		uae_u8 *nan = get_target();
		skip_byte();
		*finite = get_target() - (finite + 1);
		raw_or_l(tmp, d);
		raw_mov_l_ri(d, 0);
		raw_jcc_b_oponly(NATIVE_CC_NE);
		uae_u8 *nonzero = get_target();
		skip_byte();
		raw_mov_l_ri(d, FPSR_CC_Z_BIT);
		*inf = get_target() - (inf + 1);
		*nan = get_target() - (nan + 1);
		*nonzero = get_target() - (nonzero + 1);
		raw_test_b_mi(saddr, 0x80);		/* sign */
		raw_jcc_b_oponly(NATIVE_CC_EQ);
		uae_u8 *positive = get_target();
		skip_byte();
		raw_or_l_ri(d, FPSR_CC_N_BIT);
		*positive = get_target() - (positive + 1);
		raw_mov_l_rm(tmp, (uintptr)&regs.fpsr);
		raw_and_l_ri(tmp, 0x00fffff8);
		raw_or_l(tmp, d);
		raw_mov_l_mr((uintptr)&regs.fpsr, tmp);
		raw_mov_b_mi((uintptr)&fpu_fpsr_cc_written, 1);
		*(uae_s32 *)skip = (uae_s32)(get_target() - (skip + 4));
	}
	raw_mov_l_rm(tmp, (uintptr)&regs.fpsr);
	raw_shrl_l_ri(tmp, 24);
	raw_and_l_ri(tmp, 15);
	if (flags & FPU_COND_SIGNAL) {
		raw_test_l_ri(tmp, FPSR_CC_NAN_BIT >> 24);
		raw_jz_b_oponly();
		uae_u8 *skip = get_target();
		skip_byte();
		raw_or_l_mi((uintptr)&regs.fpsr, 0x00008080);	/* BSUN | AE_IOP */
		*skip = JITPTR get_target() - (JITPTR skip + 1);
	}
	raw_mov_l_ri(d, mask);
	raw_bt_l_rr(d, tmp);
	raw_sbb_l(d, d);
	unlock2(tmp);
	unlock2(d);
}


MIDFUNC(2,bt_l_ri,(RR4 r, IMM i)) /* This is defined as only affecting C */
{
	int size=4;
	if (i<16)
		size=2;
	CLOBBER_BT;
	r=readreg(r,size);
	raw_bt_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,bt_l_rr,(RR4 r, RR4 b)) /* This is defined as only affecting C */
{
	CLOBBER_BT;
	r=readreg(r,4);
	b=readreg(b,4);
	raw_bt_l_rr(r,b);
	unlock2(r);
	unlock2(b);
}

MIDFUNC(2,btc_l_ri,(RW4 r, IMM i))
{
	int size=4;
	if (i<16)
		size=2;
	CLOBBER_BT;
	r=rmw(r,size,size);
	raw_btc_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,btc_l_rr,(RW4 r, RR4 b))
{
	CLOBBER_BT;
	b=readreg(b,4);
	r=rmw(r,4,4);
	raw_btc_l_rr(r,b);
	unlock2(r);
	unlock2(b);
}

MIDFUNC(2,btr_l_ri,(RW4 r, IMM i))
{
	int size=4;
	if (i<16)
		size=2;
	CLOBBER_BT;
	r=rmw(r,size,size);
	raw_btr_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,btr_l_rr,(RW4 r, RR4 b))
{
	CLOBBER_BT;
	b=readreg(b,4);
	r=rmw(r,4,4);
	raw_btr_l_rr(r,b);
	unlock2(r);
	unlock2(b);
}

MIDFUNC(2,bts_l_ri,(RW4 r, IMM i))
{
	int size=4;
	if (i<16)
		size=2;
	CLOBBER_BT;
	r=rmw(r,size,size);
	raw_bts_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,bts_l_rr,(RW4 r, RR4 b))
{
	CLOBBER_BT;
	b=readreg(b,4);
	r=rmw(r,4,4);
	raw_bts_l_rr(r,b);
	unlock2(r);
	unlock2(b);
}

MIDFUNC(2,mov_l_rm,(W4 d, MEMR s))
{
	CLOBBER_MOV;
	d=writereg(d,4);
	raw_mov_l_rm(d,s);
	unlock2(d);
}

MIDFUNC(1,call_r,(RR4 r)) /* Clobbering is implicit */
{
	r=readreg(r,4);
	raw_dec_sp(STACK_SHADOW_SPACE);
	raw_call_r(r);
	raw_inc_sp(STACK_SHADOW_SPACE);
	unlock2(r);
}

MIDFUNC(2,sub_l_mi,(MEMRW d, IMM s))
{
	CLOBBER_SUB;
	raw_sub_l_mi(d,s) ;
}

MIDFUNC(2,mov_l_mi,(MEMW d, IMM s))
{
	CLOBBER_MOV;
	raw_mov_l_mi(d,s) ;
}

MIDFUNC(2,mov_w_mi,(MEMW d, IMM s))
{
	CLOBBER_MOV;
	raw_mov_w_mi(d,s) ;
}

MIDFUNC(2,mov_b_mi,(MEMW d, IMM s))
{
	CLOBBER_MOV;
	raw_mov_b_mi(d,s) ;
}

MIDFUNC(2,rol_b_ri,(RW1 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROL;
	r=rmw(r,1,1);
	raw_rol_b_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,rol_w_ri,(RW2 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROL;
	r=rmw(r,2,2);
	raw_rol_w_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,rol_l_ri,(RW4 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROL;
	r=rmw(r,4,4);
	raw_rol_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,rol_l_rr,(RW4 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(rol_l_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_ROL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,4,4);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in rol_l_rr",r);
	}
	raw_rol_l_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,rol_w_rr,(RW2 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(rol_w_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_ROL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,2,2);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in rol_w_rr",r);
	}
	raw_rol_w_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,rol_b_rr,(RW1 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(rol_b_ri)(d,(uae_u8)live.state[r].val);
		return;
	}

	CLOBBER_ROL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,1,1);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in rol_b_rr",r);
	}
	raw_rol_b_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}


MIDFUNC(2,shll_l_rr,(RW4 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shll_l_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHLL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,4,4);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shll_l_rr",r);
	}
	raw_shll_l_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shll_w_rr,(RW2 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shll_w_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHLL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,2,2);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shll_w_rr",r);
	}
	raw_shll_w_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shll_b_rr,(RW1 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shll_b_ri)(d,(uae_u8)live.state[r].val);
		return;
	}

	CLOBBER_SHLL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,1,1);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shll_b_rr",r);
	}
	raw_shll_b_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}


MIDFUNC(2,ror_b_ri,(RR1 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROR;
	r=rmw(r,1,1);
	raw_ror_b_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,ror_w_ri,(RR2 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROR;
	r=rmw(r,2,2);
	raw_ror_w_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,ror_l_ri,(RR4 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_ROR;
	r=rmw(r,4,4);
	raw_ror_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,ror_l_rr,(RR4 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(ror_l_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_ROR;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,4,4);
	raw_ror_l_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,ror_w_rr,(RR2 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(ror_w_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_ROR;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,2,2);
	raw_ror_w_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,ror_b_rr,(RR1 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(ror_b_ri)(d,(uae_u8)live.state[r].val);
		return;
	}

	CLOBBER_ROR;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,1,1);
	raw_ror_b_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shrl_l_rr,(RW4 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shrl_l_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHRL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,4,4);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shrl_l_rr",r);
	}
	raw_shrl_l_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shrl_w_rr,(RW2 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shrl_w_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHRL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,2,2);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shrl_w_rr",r);
	}
	raw_shrl_w_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shrl_b_rr,(RW1 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shrl_b_ri)(d,(uae_u8)live.state[r].val);
		return;
	}

	CLOBBER_SHRL;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,1,1);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shrl_b_rr",r);
	}
	raw_shrl_b_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}



MIDFUNC(2,shll_l_ri,(RW4 r, IMM i))
{
	if (!i && !needflags)
		return;
	if (isconst(r) && !needflags) {
		live.state[r].val = static_cast<uae_u32>(live.state[r].val << (i & 31));
		return;
	}
	CLOBBER_SHLL;
	r=rmw(r,4,4);
	raw_shll_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shll_w_ri,(RW2 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHLL;
	r=rmw(r,2,2);
	raw_shll_w_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shll_b_ri,(RW1 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHLL;
	r=rmw(r,1,1);
	raw_shll_b_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shrl_l_ri,(RW4 r, IMM i))
{
	if (!i && !needflags)
		return;
	if (isconst(r) && !needflags) {
		live.state[r].val = static_cast<uae_u32>(live.state[r].val) >> (i & 31);
		return;
	}
	CLOBBER_SHRL;
	r=rmw(r,4,4);
	raw_shrl_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shrl_w_ri,(RW2 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHRL;
	r=rmw(r,2,2);
	raw_shrl_w_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shrl_b_ri,(RW1 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHRL;
	r=rmw(r,1,1);
	raw_shrl_b_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shra_l_ri,(RW4 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHRA;
	r=rmw(r,4,4);
	raw_shra_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shra_w_ri,(RW2 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHRA;
	r=rmw(r,2,2);
	raw_shra_w_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shra_b_ri,(RW1 r, IMM i))
{
	if (!i && !needflags)
		return;
	CLOBBER_SHRA;
	r=rmw(r,1,1);
	raw_shra_b_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,shra_l_rr,(RW4 d, RR1 r))
{
	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shra_l_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHRA;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,4,4);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shra_l_rr",r);
	}
	raw_shra_l_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shra_w_rr,(RW2 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shra_w_ri)(d,(uae_u8)live.state[r].val);
		return;
	}
	CLOBBER_SHRA;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,2,2);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shra_w_rr",r);
	}
	raw_shra_w_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}

MIDFUNC(2,shra_b_rr,(RW1 d, RR1 r))
{ /* Can only do this with r==1, i.e. cl */

	if (isconst(r) && (uae_u8)live.state[r].val != 0) {
		COMPCALL(shra_b_ri)(d,(uae_u8)live.state[r].val);
		return;
	}

	CLOBBER_SHRA;
	r=readreg_specific(r,1,SHIFTCOUNT_NREG);
	d=rmw(d,1,1);
	Dif (r!=X86_CL) {
		jit_abort("Illegal register %d in shra_b_rr",r);
	}
	raw_shra_b_rr(d,r) ;
	unlock2(r);
	unlock2(d);
}


MIDFUNC(2,setcc,(W1 d, IMM cc))
{
	CLOBBER_SETCC;
	d=writereg(d,1);
	raw_setcc(d,cc);
	unlock2(d);
}

MIDFUNC(2,setcc_m,(MEMW d, IMM cc))
{
	CLOBBER_SETCC;
	raw_setcc_m(d,cc);
}

MIDFUNC(3,cmov_l_rr,(RW4 d, RR4 s, IMM cc))
{
	int dreg=d;
	int sreg=s;
	if (d==s)
		return;
	Dif(sreg == PC_P && dreg != PC_P) {
		jit_abort("Non-PC_P register %d receiving PC_P host pointer in cmov_l_rr", dreg);
	}
	CLOBBER_CMOV;
	s=readreg(s,4);
	d=rmw(d,4,4);
	if (dreg == PC_P || sreg == PC_P) {
		CMOVQrr(cc,s,d);
	} else
	raw_cmov_l_rr(d,s,cc);
	unlock2(s);
	unlock2(d);
}

MIDFUNC(3,cmov_l_rm,(RW4 d, MEMR s, IMM cc))
{
	CLOBBER_CMOV;
	d=rmw(d,4,4);
	raw_cmov_l_rm(d,s,cc);
	unlock2(d);
}

MIDFUNC(2,bsf_l_rr,(W4 d, RR4 s))
{
	CLOBBER_BSF;
	s = readreg(s, 4);
	d = writereg(d, 4);
	raw_bsf_l_rr(d, s);
	unlock2(s);
	unlock2(d);
}

/* Set the Z flag depending on the value in s. Note that the
   value has to be 0 or -1 (or, more precisely, for non-zero
   values, bit 14 must be set)! */
MIDFUNC(2,simulate_bsf,(W4 tmp, RW4 s))
{
	/* raw_flags_set_zero_FLAGREG preserves live N/C/V from host EFLAGS while updating Z */
	make_flags_live_internal();
	s=rmw_specific(s,4,4,FLAG_NREG3);
	tmp=writereg(tmp,4);
	raw_flags_set_zero(s, tmp);
	live.flags_on_stack = TRASH;
	unlock2(tmp);
	unlock2(s);
}

MIDFUNC(2,imul_32_32,(RW4 d, RR4 s))
{
	CLOBBER_MUL;
	s=readreg(s,4);
	d=rmw(d,4,4);
	raw_imul_32_32(d,s);
	unlock2(s);
	unlock2(d);
}

MIDFUNC(2,imul_64_32,(RW4 d, RW4 s))
{
	CLOBBER_MUL;
	s=rmw_specific(s,4,4,MUL_NREG2);
	d=rmw_specific(d,4,4,MUL_NREG1);
	raw_imul_64_32(d,s);
	unlock2(s);
	unlock2(d);
}

MIDFUNC(2,mul_64_32,(RW4 d, RW4 s))
{
	CLOBBER_MUL;
	s=rmw_specific(s,4,4,MUL_NREG2);
	d=rmw_specific(d,4,4,MUL_NREG1);
	raw_mul_64_32(d,s);
	unlock2(s);
	unlock2(d);
}

MIDFUNC(2,mul_32_32,(RW4 d, RR4 s))
{
	CLOBBER_MUL;
	s=readreg(s,4);
	d=rmw(d,4,4);
	raw_mul_32_32(d,s);
	unlock2(s);
	unlock2(d);
}

MIDFUNC(2,sign_extend_32_rr,(W4 d, RR2 s))
{
	int isrmw;

	if (isconst(s)) {
	set_const(d,(uae_s32)live.state[s].val);
	return;
	}

	CLOBBER_SE32;
	isrmw=(s==d);
	if (!isrmw) {
		s=readreg(s,4);
		d=writereg(d,4);
	}
		else {	/* If we try to lock this twice, with different sizes, we
			   are int trouble! */
		s=d=rmw(s,4,4);
	}
	raw_sign_extend_32_rr(d,s);
	if (!isrmw) {
		unlock2(d);
		unlock2(s);
	}
	else {
		unlock2(s);
	}
}

MIDFUNC(2,sign_extend_16_rr,(W4 d, RR2 s))
{
	int isrmw;

	if (isconst(s)) {
		set_const(d,(uae_s32)(uae_s16)live.state[s].val);
		return;
	}

	CLOBBER_SE16;
	isrmw=(s==d);
	if (!isrmw) {
		s=readreg(s,2);
		d=writereg(d,4);
	}
	else {  /* If we try to lock this twice, with different sizes, we
		       are int trouble! */
		s=d=rmw(s,4,2);
	}
	raw_sign_extend_16_rr(d,s);
	if (!isrmw) {
		unlock2(d);
		unlock2(s);
	}
	else {
		unlock2(s);
	}
}

MIDFUNC(2,sign_extend_8_rr,(W4 d, RR1 s))
{
	int isrmw;

	if (isconst(s)) {
		set_const(d,(uae_s32)(uae_s8)live.state[s].val);
		return;
	}

	isrmw=(s==d);
	CLOBBER_SE8;
	if (!isrmw) {
		s=readreg(s,1);
		d=writereg(d,4);
	}
	else {  /* If we try to lock this twice, with different sizes, we
		       are int trouble! */
		s=d=rmw(s,4,1);
	}

	raw_sign_extend_8_rr(d,s);

	if (!isrmw) {
		unlock2(d);
		unlock2(s);
	}
	else {
		unlock2(s);
	}
}


MIDFUNC(2,zero_extend_16_rr,(W4 d, RR2 s))
{
	int isrmw;

	if (isconst(s)) {
		set_const(d,(uae_u32)(uae_u16)live.state[s].val);
		return;
	}

	isrmw=(s==d);
	CLOBBER_ZE16;
	if (!isrmw) {
		s=readreg(s,2);
		d=writereg(d,4);
	}
	else {  /* If we try to lock this twice, with different sizes, we
		       are int trouble! */
		s=d=rmw(s,4,2);
	}
	raw_zero_extend_16_rr(d,s);
	if (!isrmw) {
		unlock2(d);
		unlock2(s);
	}
	else {
		unlock2(s);
	}
}

MIDFUNC(2,zero_extend_8_rr,(W4 d, RR1 s))
{
	int isrmw;
	if (isconst(s)) {
		set_const(d,(uae_u32)(uae_u8)live.state[s].val);
		return;
	}

	isrmw=(s==d);
	CLOBBER_ZE8;
	if (!isrmw) {
		s=readreg(s,1);
		d=writereg(d,4);
	}
	else {  /* If we try to lock this twice, with different sizes, we
		       are int trouble! */
		s=d=rmw(s,4,1);
	}

	raw_zero_extend_8_rr(d,s);

	if (!isrmw) {
		unlock2(d);
		unlock2(s);
	}
	else {
		unlock2(s);
	}
}

MIDFUNC(2,mov_b_rr,(W1 d, RR1 s))
{
	if (d==s)
		return;
	if (isconst(s)) {
		COMPCALL(mov_b_ri)(d,(uae_u8)live.state[s].val);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,1);
	d=writereg(d,1);
	raw_mov_b_rr(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,mov_w_rr,(W2 d, RR2 s))
{
	if (d==s)
		return;
	if (isconst(s)) {
		COMPCALL(mov_w_ri)(d,(uae_u16)live.state[s].val);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,2);
	d=writereg(d,2);
	raw_mov_w_rr(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(4,mov_l_rrm_indexed,(W4 d,RR4 baser, RR4 index, IMM factor))
{
	CLOBBER_MOV;
	baser=readreg(baser,4);
	index=readreg(index,4);
	d=writereg(d,4);

	raw_mov_l_rrm_indexed(d,baser,index,factor);
	unlock2(d);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(4,mov_w_rrm_indexed,(W2 d, RR4 baser, RR4 index, IMM factor))
{
	CLOBBER_MOV;
	baser=readreg(baser,4);
	index=readreg(index,4);
	d=writereg(d,2);

	raw_mov_w_rrm_indexed(d,baser,index,factor);
	unlock2(d);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(4,mov_b_rrm_indexed,(W1 d, RR4 baser, RR4 index, IMM factor))
{
	CLOBBER_MOV;
	baser=readreg(baser,4);
	index=readreg(index,4);
	d=writereg(d,1);

	raw_mov_b_rrm_indexed(d,baser,index,factor);

	unlock2(d);
	unlock2(baser);
	unlock2(index);
}


MIDFUNC(4,mov_l_mrr_indexed,(RR4 baser, RR4 index, IMM factor, RR4 s))
{
	CLOBBER_MOV;
	baser=readreg(baser,4);
	index=readreg(index,4);
	s=readreg(s,4);

	Dif (baser==s || index==s)
		jit_abort("mov_l_mrr_indexed");


	raw_mov_l_mrr_indexed(baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(4,mov_w_mrr_indexed,(RR4 baser, RR4 index, IMM factor, RR2 s))
{
	CLOBBER_MOV;
	baser=readreg(baser,4);
	index=readreg(index,4);
	s=readreg(s,2);

	raw_mov_w_mrr_indexed(baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(4,mov_b_mrr_indexed,(RR4 baser, RR4 index, IMM factor, RR1 s))
{
	CLOBBER_MOV;
	s=readreg(s,1);
	baser=readreg(baser,4);
	index=readreg(index,4);

	raw_mov_b_mrr_indexed(baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}


MIDFUNC(5,mov_l_bmrr_indexed,(IMM base, RR4 baser, RR4 index, IMM factor, RR4 s))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	s=readreg(s,4);
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);

	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);

	raw_mov_l_bmrr_indexed(base,baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(5,mov_w_bmrr_indexed,(IMM base, RR4 baser, RR4 index, IMM factor, RR2 s))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	s=readreg(s,2);
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);

	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);

	raw_mov_w_bmrr_indexed(base,baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}

MIDFUNC(5,mov_b_bmrr_indexed,(IMM base, RR4 baser, RR4 index, IMM factor, RR1 s))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	s=readreg(s,1);
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);

	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);

	raw_mov_b_bmrr_indexed(base,baser,index,factor,s);
	unlock2(s);
	unlock2(baser);
	unlock2(index);
}



/* Read a long from base+baser+factor*index */
MIDFUNC(5,mov_l_brrm_indexed,(W4 d, IMM base, RR4 baser, RR4 index, IMM factor))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);
	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);
	d=writereg(d,4);
	raw_mov_l_brrm_indexed(d,base,baser,index,factor);
	unlock2(d);
	unlock2(baser);
	unlock2(index);
}


MIDFUNC(5,mov_w_brrm_indexed,(W2 d, IMM base, RR4 baser, RR4 index, IMM factor))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	remove_offset(d,-1);
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);
	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);
	d=writereg(d,2);
	raw_mov_w_brrm_indexed(d,base,baser,index,factor);
	unlock2(d);
	unlock2(baser);
	unlock2(index);
}


MIDFUNC(5,mov_b_brrm_indexed,(W1 d, IMM base, RR4 baser, RR4 index, IMM factor))
{
	int basereg=baser;
	int indexreg=index;

	CLOBBER_MOV;
	remove_offset(d,-1);
	baser=readreg_offset(baser,4);
	index=readreg_offset(index,4);
	base+=get_offset(basereg);
	base+=factor*get_offset(indexreg);
	d=writereg(d,1);
	raw_mov_b_brrm_indexed(d,base,baser,index,factor);
	unlock2(d);
	unlock2(baser);
	unlock2(index);
}

/* Read a long from base+factor*index */
MIDFUNC(4,mov_l_rm_indexed,(W4 d, MEMR base, RR4 index, IMM factor))
{
	int indexreg=index;

	if (isconst(index)) {
		/* Match raw_mov_l_rm_indexed: load full 64-bit pointer from pointer table.
		   Compute the address before writereg(d,4), which zeroes live.state[d].val
		   when d == index. */
		const uintptr addr = base + static_cast<uintptr>(factor) * live.state[index].val;
		CLOBBER_MOV;
		d=writereg(d,4);
		MOVQir(addr, d);
		MOVQmr(0, d, X86_NOREG, 1, d);
		unlock2(d);
		return;
	}

	CLOBBER_MOV;
	index=readreg_offset(index,4);
	base+=get_offset(indexreg)*factor;
	d=writereg(d,4);

	raw_mov_l_rm_indexed(d,base,index,factor);
	unlock2(index);
	unlock2(d);
}

/* read the long at the address contained in s+offset and store in d */
MIDFUNC(3,mov_l_rR,(W4 d, RR4 s, IMM offset))
{
	CLOBBER_MOV;
	s=readreg(s,4);
	d=writereg(d,4);

	raw_mov_l_rR(d,s,offset);
	unlock2(d);
	unlock2(s);
}

/* read a 64-bit (pointer-width) value at the address contained in s+offset and store in d.
   Used for reading function pointers from addrbank structs on x86-64. */
MIDFUNC(3,mov_q_rR,(W4 d, RR4 s, IMM offset))
{
	CLOBBER_MOV;
	s=readreg(s,4);
	d=writereg(d,4);

	raw_mov_q_rR(d,s,offset);
	unlock2(d);
	unlock2(s);
}

/* read the word at the address contained in s+offset and store in d */
MIDFUNC(3,mov_w_rR,(W2 d, RR4 s, IMM offset))
{
	CLOBBER_MOV;
	s=readreg(s,4);
	d=writereg(d,2);

	raw_mov_w_rR(d,s,offset);
	unlock2(d);
	unlock2(s);
}

/* read the word at the address contained in s+offset and store in d */
MIDFUNC(3,mov_b_rR,(W1 d, RR4 s, IMM offset))
{
	CLOBBER_MOV;
	s=readreg(s,4);
	d=writereg(d,1);

	raw_mov_b_rR(d,s,offset);
	unlock2(d);
	unlock2(s);
}

/* read the long at the address contained in s+offset and store in d */
MIDFUNC(3,mov_l_brR,(W4 d, RR4 s, IMPTR offset))
{
	int sreg=s;
	CLOBBER_MOV;
	s=readreg_offset(s,4);
	/* R_MEMSTART already holds natmem_offset, so strip only MEMBaseDiff
	   while preserving the caller's displacement (for example vector
	   offsets such as MEMBaseDiff + trapno * 4). */
	offset=offset - MEMBaseDiff + get_offset(sreg);
	d=writereg(d,4);

	raw_mov_l_brR(d,s,(IMM)offset);
	unlock2(d);
	unlock2(s);
}

/* read the word at the address contained in s+offset and store in d */
MIDFUNC(3,mov_w_brR,(W2 d, RR4 s, IMPTR offset))
{
	int sreg=s;
	CLOBBER_MOV;
	remove_offset(d,-1);
	s=readreg_offset(s,4);
	offset=offset - MEMBaseDiff + get_offset(sreg);
	d=writereg(d,2);

	if ((IMM)offset != 0) {
		/* Wrap s+offset in 32 bits via an allocator scratch register so we
		   never clobber d's live upper 16 bits and never compute an
		   out-of-natmem 64-bit effective address. */
		const int scratch = get_unlocked_scratch_nreg_excluding(d, s);
		free_nreg(scratch);
		log_isused(scratch);
		raw_lea_l_brr(scratch, s, (IMM)offset);
		raw_mov_w_brR(d, scratch, 0);
	} else {
		raw_mov_w_brR(d, s, 0);
	}
	unlock2(d);
	unlock2(s);
}

/* read the byte at the address contained in s+offset and store in d */
MIDFUNC(3,mov_b_brR,(W1 d, RR4 s, IMPTR offset))
{
	int sreg=s;
	CLOBBER_MOV;
	remove_offset(d,-1);
	s=readreg_offset(s,4);
	offset=offset - MEMBaseDiff + get_offset(sreg);
	d=writereg(d,1);

	if ((IMM)offset != 0) {
		/* See mov_w_brR for the 32-bit scratch LEAL rationale. */
		const int scratch = get_unlocked_scratch_nreg_excluding(d, s);
		free_nreg(scratch);
		log_isused(scratch);
		raw_lea_l_brr(scratch, s, (IMM)offset);
		raw_mov_b_brR(d, scratch, 0);
	} else {
		raw_mov_b_brR(d, s, 0);
	}
	unlock2(d);
	unlock2(s);
}

MIDFUNC(3,mov_l_Ri,(RR4 d, IMM i, IMM offset))
{
	int dreg=d;

	CLOBBER_MOV;
	d=readreg_offset(d,4);
	offset+=get_offset(dreg);
	raw_mov_l_Ri(d,i,offset);
	unlock2(d);
}

MIDFUNC(3,mov_w_Ri,(RR4 d, IMM i, IMM offset))
{
	int dreg=d;

	CLOBBER_MOV;
	d=readreg_offset(d,4);
	offset+=get_offset(dreg);
	raw_mov_w_Ri(d,i,offset);
	unlock2(d);
}

MIDFUNC(3,mov_b_Ri,(RR4 d, IMM i, IMM offset))
{
	int dreg=d;

	CLOBBER_MOV;
	d=readreg_offset(d,4);
	offset+=get_offset(dreg);
	raw_mov_b_Ri(d,i,offset);
	unlock2(d);
}

/* Warning! OFFSET is byte sized only! */
MIDFUNC(3,mov_l_Rr,(RR4 d, RR4 s, IMM offset))
{
	if (isconst(s)) {
		COMPCALL(mov_l_Ri)(d,live.state[s].val,offset);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,4);
	d=readreg(d,4);

	raw_mov_l_Rr(d,s,offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(3,mov_w_Rr,(RR4 d, RR2 s, IMM offset))
{
	if (isconst(s)) {
		COMPCALL(mov_w_Ri)(d,(uae_u16)live.state[s].val,offset);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,2);
	d=readreg(d,4);
	raw_mov_w_Rr(d,s,offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(3,mov_b_Rr,(RR4 d, RR1 s, IMM offset))
{
	if (isconst(s)) {
		COMPCALL(mov_b_Ri)(d,(uae_u8)live.state[s].val,offset);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,1);
	d=readreg(d,4);
	raw_mov_b_Rr(d,s,offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(3,lea_l_brr,(W4 d, RR4 s, IMM offset))
{
	if (isconst(s)) {
		COMPCALL(mov_l_ri)(d,live.state[s].val+offset);
		return;
	}
#if USE_OFFSET
	if (d==s) {
		add_offset(d,offset);
		return;
	}
#endif
	CLOBBER_LEA;
	s=readreg(s,4);
	d=writereg(d,4);
	raw_lea_l_brr(d,s,offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(5,lea_l_brr_indexed,(W4 d, RR4 s, RR4 index, IMM factor, IMM offset))
{
	if (!offset) {
		COMPCALL(lea_l_rr_indexed)(d,s,index,factor);
		return;
	}
	CLOBBER_LEA;
	s=readreg(s,4);
	index=readreg(index,4);
	d=writereg(d,4);

	raw_lea_l_brr_indexed(d,s,index,factor,offset);
	unlock2(d);
	unlock2(index);
	unlock2(s);
}

MIDFUNC(4,lea_l_rr_indexed,(W4 d, RR4 s, RR4 index, IMM factor))
{
	CLOBBER_LEA;
	s=readreg(s,4);
	index=readreg(index,4);
	d=writereg(d,4);

	raw_lea_l_rr_indexed(d,s,index,factor);
	unlock2(d);
	unlock2(index);
	unlock2(s);
}

/* write s to the long at the address contained in d+offset */
MIDFUNC(3,mov_l_bRr,(RR4 d, RR4 s, IMPTR offset))
{
	int dreg=d;

	CLOBBER_MOV;
	s=readreg(s,4);
	d=readreg_offset(d,4);
	offset=offset - MEMBaseDiff + get_offset(dreg);

	raw_mov_l_bRr(d,s,(IMM)offset);
	unlock2(d);
	unlock2(s);
}

/* write s to the word at the address contained in d+offset */
MIDFUNC(3,mov_w_bRr,(RR4 d, RR2 s, IMPTR offset))
{
	int dreg=d;

	CLOBBER_MOV;
	s=readreg(s,2);
	d=readreg_offset(d,4);
	offset=offset - MEMBaseDiff + get_offset(dreg);
	raw_mov_w_bRr(d,s,(IMM)offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(3,mov_b_bRr,(RR4 d, RR1 s, IMPTR offset))
{
	int dreg=d;

	CLOBBER_MOV;
	s=readreg(s,1);
	d=readreg_offset(d,4);
	offset=offset - MEMBaseDiff + get_offset(dreg);
	raw_mov_b_bRr(d,s,(IMM)offset);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(1,mid_bswap_32,(RW4 r))
{

	if (isconst(r)) {
		uae_u32 oldv=live.state[r].val;
		live.state[r].val=reverse32(oldv);
		return;
	}

	CLOBBER_SW32;
	r=rmw(r,4,4);
	raw_bswap_32(r);
	unlock2(r);
}

MIDFUNC(1,mid_bswap_16,(RW2 r))
{
	if (isconst(r)) {
		uae_u32 oldv=live.state[r].val;
		live.state[r].val=((oldv>>8)&0xff) | ((oldv<<8)&0xff00) | (oldv&0xffff0000);
		return;
	}

	CLOBBER_SW16;
	r=rmw(r,2,2);

	raw_bswap_16(r);
	unlock2(r);
}



MIDFUNC(2,mov_l_rr,(W4 d, RR4 s))
{
	int olds;

	if (d==s) { /* How pointless! */
		return;
	}
	if (isconst(s)) {
		Dif(s == PC_P && d != PC_P) {
			jit_abort("Non-PC_P register %d receiving constant PC_P host pointer in mov_l_rr", d);
		}
		if (s == PC_P) {
			CLOBBER_MOV;
			d=writereg(d,4);
			raw_mov_q_ri(d,live.state[s].val);
			unlock2(d);
			return;
		}
		COMPCALL(mov_l_ri)(d,live.state[s].val);
		return;
	}
	Dif(s == PC_P && d != PC_P) {
		jit_abort("Non-PC_P register %d receiving PC_P host pointer in mov_l_rr", d);
	}
	if (d == PC_P || s == PC_P) {
		CLOBBER_MOV;
		s=readreg(s,4);
		d=writereg(d,4);
		MOVQrr(s,d);
		unlock2(d);
		unlock2(s);
		return;
	}
	olds=s;
	disassociate(d);
	s=readreg_offset(s,4);
	live.state[d].realreg=s;
	live.state[d].realind=live.nat[s].nholds;
	live.state[d].val=live.state[olds].val;
	live.state[d].validsize=4;
	live.state[d].dirtysize=4;
	set_status(d,DIRTY);

	live.nat[s].holds[live.nat[s].nholds]=d;
	live.nat[s].nholds++;
	log_clobberreg(d);
	jit_log2("Added %d to nreg %d(%d), now holds %d regs", d,s,live.state[d].realind,live.nat[s].nholds);
	unlock2(s);
}

MIDFUNC(2,mov_l_mr,(MEMW d, RR4 s))
{
	if (s == PC_P) {
		/* PC_P holds a 64-bit host pointer and needs allocator-aware scratch use. */
		if (isconst(s)) {
			store_const_q_mi(d, live.state[s].val);
		} else {
			CLOBBER_MOV;
			s=readreg(s,4);
			raw_mov_q_mr(d, s);
			unlock2(s);
		}
		return;
	}
	if (isconst(s)) {
		COMPCALL(mov_l_mi)(d,live.state[s].val);
		return;
	}
	CLOBBER_MOV;
	s=readreg(s,4);

	raw_mov_l_mr(d,s);
	unlock2(s);
}


MIDFUNC(2,mov_w_mr,(MEMW d, RR2 s))
{
	if (isconst(s)) {
		COMPCALL(mov_w_mi)(d,(uae_u16)live.state[s].val);
		return;
	}
	CLOBBER_MOV;
	s=readreg(s,2);

	raw_mov_w_mr(d,s);
	unlock2(s);
}

MIDFUNC(2,mov_w_rm,(W2 d, MEMR s))
{
	CLOBBER_MOV;
	d=writereg(d,2);

	raw_mov_w_rm(d,s);
	unlock2(d);
}

MIDFUNC(2,zero_extend_16_rm,(W4 d, MEMR s))
{
	CLOBBER_MOV;
	d=writereg(d,4);

	raw_zero_extend_16_rm(d,s);
	unlock2(d);
}

/* d = hi << 32 | lo as one 64-bit store; hi and lo are clobbered */
MIDFUNC(3,mov_q_mrr_pair,(MEMW d, RW4 hi, RW4 lo))
{
	CLOBBER_OR;
	hi=rmw(hi,4,4);
	lo=rmw(lo,4,4);

	raw_mov_q_mrr_pair(d,hi,lo);
	unlock2(lo);
	unlock2(hi);
}

MIDFUNC(2,mov_b_mr,(MEMW d, RR1 s))
{
	if (isconst(s)) {
		COMPCALL(mov_b_mi)(d,(uae_u8)live.state[s].val);
		return;
	}

	CLOBBER_MOV;
	s=readreg(s,1);

	raw_mov_b_mr(d,s);
	unlock2(s);
}

MIDFUNC(2,mov_b_rm,(W1 d, MEMR s))
{
	CLOBBER_MOV;
	d=writereg(d,1);

	raw_mov_b_rm(d,s);
	unlock2(d);
}

MIDFUNC(2,mov_l_ri,(W4 d, IMPTR s))
{
	set_const(d,s);
	return;
}

MIDFUNC(2,mov_w_ri,(W2 d, IMM s))
{
	CLOBBER_MOV;
	d=writereg(d,2);

	raw_mov_w_ri(d,s);
	unlock2(d);
}

MIDFUNC(2,mov_b_ri,(W1 d, IMM s))
{
	CLOBBER_MOV;
	d=writereg(d,1);

	raw_mov_b_ri(d,s);
	unlock2(d);
}

MIDFUNC(2,add_l_mi,(MEMRW d, IMM s))
{
	CLOBBER_ADD;
	raw_add_l_mi(d,s);
}

MIDFUNC(2,add_w_mi,(MEMRW d, IMM s))
{
	CLOBBER_ADD;
	raw_add_w_mi(d,s);
}

MIDFUNC(2,add_b_mi,(MEMRW d, IMM s))
{
	CLOBBER_ADD;
	raw_add_b_mi(d,s);
}

MIDFUNC(2,test_l_ri,(RR4 d, IMM i))
{
	CLOBBER_TEST;
	d=readreg(d,4);

	raw_test_l_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,test_l_rr,(RR4 d, RR4 s))
{
	CLOBBER_TEST;
	d=readreg(d,4);
	s=readreg(s,4);

	raw_test_l_rr(d,s);;
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,test_w_rr,(RR2 d, RR2 s))
{
	CLOBBER_TEST;
	d=readreg(d,2);
	s=readreg(s,2);

	raw_test_w_rr(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,test_b_rr,(RR1 d, RR1 s))
{
	CLOBBER_TEST;
	d=readreg(d,1);
	s=readreg(s,1);

	raw_test_b_rr(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,test_b_mi,(MEMR d, IMM s))
{
	CLOBBER_TEST;
	raw_test_b_mi(d,s);
}

MIDFUNC(2,and_l_ri,(RW4 d, IMM i))
{
	if (isconst(d) && !needflags) {
		live.state[d].val = static_cast<uae_u32>(live.state[d].val & static_cast<uae_u32>(i));
		return;
	}

	CLOBBER_AND;
	d=rmw(d,4,4);

	raw_and_l_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,and_l,(RW4 d, RR4 s))
{
	CLOBBER_AND;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_and_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,and_w,(RW2 d, RR2 s))
{
	CLOBBER_AND;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_and_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,and_b,(RW1 d, RR1 s))
{
	CLOBBER_AND;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_and_b(d,s);
	unlock2(d);
	unlock2(s);
}

// gb-- used for making an fpcr value in compemu_fpp.cpp
MIDFUNC(2,or_l_rm,(RW4 d, MEMR s))
{
	CLOBBER_OR;
	d=rmw(d,4,4);

	raw_or_l_rm(d,s);
	unlock2(d);
}

MIDFUNC(2,or_l_ri,(RW4 d, IMM i))
{
	if (isconst(d) && !needflags) {
		live.state[d].val = static_cast<uae_u32>(live.state[d].val | static_cast<uae_u32>(i));
		return;
	}
	CLOBBER_OR;
	d=rmw(d,4,4);

	raw_or_l_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,or_l,(RW4 d, RR4 s))
{
	if (isconst(d) && isconst(s) && !needflags) {
		live.state[d].val|=live.state[s].val;
		return;
	}
	CLOBBER_OR;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_or_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,or_w,(RW2 d, RR2 s))
{
	CLOBBER_OR;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_or_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,or_b,(RW1 d, RR1 s))
{
	CLOBBER_OR;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_or_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,adc_l,(RW4 d, RR4 s))
{
	CLOBBER_ADC;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_adc_l(d,s);

	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,adc_w,(RW2 d, RR2 s))
{
	CLOBBER_ADC;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_adc_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,adc_b,(RW1 d, RR1 s))
{
	CLOBBER_ADC;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_adc_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,add_l,(RW4 d, RR4 s))
{
	int dreg=d;
	if (isconst(s)) {
		COMPCALL(add_l_ri)(d,live.state[s].val);
		return;
	}

	CLOBBER_ADD;
	s=readreg(s,4);
	d=rmw(d,4,4);

	if (dreg == PC_P) {
		const int scratch = get_unlocked_scratch_nreg_excluding(d, s);
		free_nreg(scratch);
		raw_sign_extend_32_rr(scratch,s);
		ADDQrr(scratch,d);
	} else
	raw_add_l(d,s);

	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,add_w,(RW2 d, RR2 s))
{
	if (isconst(s)) {
		COMPCALL(add_w_ri)(d,(uae_u16)live.state[s].val);
		return;
	}

	CLOBBER_ADD;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_add_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,add_b,(RW1 d, RR1 s))
{
	if (isconst(s)) {
		COMPCALL(add_b_ri)(d,(uae_u8)live.state[s].val);
		return;
	}

	CLOBBER_ADD;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_add_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sub_l_ri,(RW4 d, IMM i))
{
	if (!i && !needflags)
		return;
	if (isconst(d) && !needflags) {
		live.state[d].val = (d == PC_P)
			? (live.state[d].val - static_cast<uintptr>(static_cast<uae_s64>(i)))
			: static_cast<uae_u32>(live.state[d].val - static_cast<uae_u32>(i));
		return;
	}
#if USE_OFFSET
	if (!needflags) {
		add_offset(d,-i);
		return;
	}
#endif

	CLOBBER_SUB;
	d=rmw(d,4,4);

	raw_sub_l_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,sub_w_ri,(RW2 d, IMM i))
{
	if (!i && !needflags)
		return;

	CLOBBER_SUB;
	d=rmw(d,2,2);

	raw_sub_w_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,sub_b_ri,(RW1 d, IMM i))
{
	if (!i && !needflags)
		return;

	CLOBBER_SUB;
	d=rmw(d,1,1);

	raw_sub_b_ri(d,i);

	unlock2(d);
}

static inline uintptr sign_extend_pc_disp(uintptr i)
{
	if (i <= static_cast<uintptr>(0xffffffffULL) && (i & static_cast<uintptr>(0x80000000ULL)))
		return static_cast<uintptr>(static_cast<uae_s64>(static_cast<uae_s32>(i)));
	return i;
}

MIDFUNC(2,add_l_ri,(RW4 d, IMPTR i))
{
	int dreg=d;
	if (!i && !needflags)
		return;
	if (isconst(d) && !needflags) {
		if (d == PC_P) {
			live.state[d].val += sign_extend_pc_disp(static_cast<uintptr>(i));
		} else if (i > static_cast<IMPTR>(0xffffffffULL) ||
			live.state[d].val > static_cast<uintptr>(0xffffffffULL)) {
			uintptr val = live.state[d].val;
			if (val <= static_cast<uintptr>(0xffffffffULL) &&
				i > static_cast<IMPTR>(0xffffffffULL)) {
				val = static_cast<uintptr>(static_cast<uae_s64>(static_cast<uae_s32>(val)));
			}
			live.state[d].val = val + i;
		} else
		{
			live.state[d].val=static_cast<uae_u32>(live.state[d].val + i);
		}
		return;
	}
#if USE_OFFSET
	if (!needflags) {
		add_offset(d, (d == PC_P) ? sign_extend_pc_disp(static_cast<uintptr>(i)) : static_cast<uintptr>(i));
		return;
	}
#endif
	CLOBBER_ADD;
	d=rmw(d,4,4);
	if (dreg == PC_P) {
		x86_add_q_ri_ptr(d, sign_extend_pc_disp(static_cast<uintptr>(i)));
	} else if (i > static_cast<IMPTR>(0xffffffffULL)) {
		raw_sign_extend_32_rr(d,d);
		x86_add_q_ri_ptr(d, static_cast<uintptr>(i));
	} else
	raw_add_l_ri(d,(IMM)i);
	unlock2(d);
}

MIDFUNC(2,add_w_ri,(RW2 d, IMM i))
{
	if (!i && !needflags)
		return;

	CLOBBER_ADD;
	d=rmw(d,2,2);

	raw_add_w_ri(d,i);
	unlock2(d);
}

MIDFUNC(2,add_b_ri,(RW1 d, IMM i))
{
	if (!i && !needflags)
		return;

	CLOBBER_ADD;
	d=rmw(d,1,1);

	raw_add_b_ri(d,i);

	unlock2(d);
}

MIDFUNC(2,sbb_l,(RW4 d, RR4 s))
{
	CLOBBER_SBB;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_sbb_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sbb_w,(RW2 d, RR2 s))
{
	CLOBBER_SBB;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_sbb_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sbb_b,(RW1 d, RR1 s))
{
	CLOBBER_SBB;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_sbb_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sub_l,(RW4 d, RR4 s))
{
	if (isconst(s)) {
		COMPCALL(sub_l_ri)(d,live.state[s].val);
		return;
	}

	CLOBBER_SUB;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_sub_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sub_w,(RW2 d, RR2 s))
{
	if (isconst(s)) {
		COMPCALL(sub_w_ri)(d,(uae_u16)live.state[s].val);
		return;
	}

	CLOBBER_SUB;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_sub_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,sub_b,(RW1 d, RR1 s))
{
	if (isconst(s)) {
		COMPCALL(sub_b_ri)(d,(uae_u8)live.state[s].val);
		return;
	}

	CLOBBER_SUB;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_sub_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,cmp_l,(RR4 d, RR4 s))
{
	CLOBBER_CMP;
	s=readreg(s,4);
	d=readreg(d,4);

	raw_cmp_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,cmp_l_ri,(RR4 r, IMM i))
{
	CLOBBER_CMP;
	r=readreg(r,4);

	raw_cmp_l_ri(r,i);
	unlock2(r);
}

MIDFUNC(2,cmp_w,(RR2 d, RR2 s))
{
	CLOBBER_CMP;
	s=readreg(s,2);
	d=readreg(d,2);

	raw_cmp_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,cmp_b,(RR1 d, RR1 s))
{
	CLOBBER_CMP;
	s=readreg(s,1);
	d=readreg(d,1);

	raw_cmp_b(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2, cmp_b_ri, (RR1 r, IMM i))
{
	CLOBBER_CMP;
	r = readreg(r, 1);

	raw_cmp_b_ri(r, i);
	unlock2(r);
}


MIDFUNC(2,xor_l,(RW4 d, RR4 s))
{
	CLOBBER_XOR;
	s=readreg(s,4);
	d=rmw(d,4,4);

	raw_xor_l(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,xor_w,(RW2 d, RR2 s))
{
	CLOBBER_XOR;
	s=readreg(s,2);
	d=rmw(d,2,2);

	raw_xor_w(d,s);
	unlock2(d);
	unlock2(s);
}

MIDFUNC(2,xor_b,(RW1 d, RR1 s))
{
	CLOBBER_XOR;
	s=readreg(s,1);
	d=rmw(d,1,1);

	raw_xor_b(d,s);
	unlock2(d);
	unlock2(s);
}

#ifdef UAE
MIDFUNC(5,call_r_11,(W4 out1, RR4 r, RR4 in1, IMM osize, IMM isize))
{
	clobber_flags();
	remove_all_offsets();
	if (osize==4) {
		if (out1!=in1 && out1!=r) {
			COMPCALL(forget_about)(out1);
		}
	}
	else {
		tomem_c(out1);
	}

	in1=readreg_specific(in1,isize,REG_PAR1);
	r=readreg(r,4);
	prepare_for_call_1();  /* This should ensure that there won't be
				              any need for swapping nregs in prepare_for_call_2
			                */
#if USE_NORMAL_CALLING_CONVENTION
	raw_push_l_r(in1);
#endif
	unlock2(in1);
	unlock2(r);

	prepare_for_call_2();
	raw_dec_sp(STACK_SHADOW_SPACE);
	raw_call_r(r);
	raw_inc_sp(STACK_SHADOW_SPACE);

#if USE_NORMAL_CALLING_CONVENTION
	raw_inc_sp(4);
#endif


	if (isinreg(out1))
		disassociate(out1);
	live.nat[REG_RESULT].holds[0]=out1;
	live.nat[REG_RESULT].nholds=1;
	live.nat[REG_RESULT].touched=touchcnt++;

	live.state[out1].realreg=REG_RESULT;
	live.state[out1].realind=0;
	live.state[out1].val=0;
	live.state[out1].validsize=osize;
	live.state[out1].dirtysize=osize;
	set_status(out1,DIRTY);
}
#endif

#if defined(UAE)
MIDFUNC(4,fpu_native_call,(IMM instruction, RR4 ea, IMM pc, IMM nextpc))
{
	clobber_flags();
	remove_all_offsets();
	// The helper can read/write any architectural register (including EA
	// updates and conversion destinations), not just caller-saved registers.
	for (int i = 0; i < 16; ++i)
		flush_reg(i);
	ea = readreg_specific(ea, 4, REG_PAR2);
	prepare_for_call_1();
#if USE_NORMAL_CALLING_CONVENTION
	raw_push_l_r(ea);
	raw_push_l_i(instruction);
#endif
	unlock2(ea);
	prepare_for_call_2();
	for (int i = 0; i < 16; ++i) {
		if (isinreg(i))
			disassociate(i);
		live.state[i].val = 0;
		set_status(i, INMEM);
	}
	if (isinreg(PC_P))
		disassociate(PC_P);
	live.state[PC_P].val = 0;
	set_status(PC_P, INMEM);
	raw_mov_l_ri(REG_PAR1, instruction);
	raw_mov_l_mi((uintptr)&regs.instruction_pc, pc);
	raw_mov_l_mi((uintptr)&regs.pc, nextpc);
	raw_mov_w_mi((uintptr)&regs.opcode, instruction >> 16);
	raw_mov_w_mi((uintptr)&regs.ir, instruction >> 16);
	raw_dec_sp(STACK_SHADOW_SPACE);
	compemu_raw_call((uintptr)fpuop_arithmetic_jit);
	raw_inc_sp(STACK_SHADOW_SPACE);
#if USE_NORMAL_CALLING_CONVENTION
	raw_inc_sp(8);
#endif
	raw_cmp_b_mi((uintptr)&regs.fp_exception, 0);
	raw_jz_b_oponly();
	uae_u8 *resume = get_target();
	skip_byte();
	compemu_raw_jmp((uintptr)popall_do_nothing);
	*resume = get_target() - (resume + 1);
}

MIDFUNC(5,call_r_02,(RR4 r, RR4 in1, RR4 in2, IMM isize1, IMM isize2))
{
	clobber_flags();
	remove_all_offsets();
	in1=readreg_specific(in1,isize1,REG_PAR1);
	in2=readreg_specific(in2,isize2,REG_PAR2);
	r=readreg(r,4);
	prepare_for_call_1();  /* This should ensure that there won't be
				              any need for swapping nregs in prepare_for_call_2
			                */
#if USE_NORMAL_CALLING_CONVENTION
	raw_push_l_r(in2);
	raw_push_l_r(in1);
#endif
	unlock2(r);
	unlock2(in1);
	unlock2(in2);
	prepare_for_call_2();
	raw_dec_sp(STACK_SHADOW_SPACE);
	raw_call_r(r);
	raw_inc_sp(STACK_SHADOW_SPACE);
#if USE_NORMAL_CALLING_CONVENTION
	raw_inc_sp(8);
#endif
}
#endif

/* forget_about() takes a mid-layer register */
MIDFUNC(1,forget_about,(W4 r))
{
	if (isinreg(r))
		disassociate(r);
	live.state[r].val=0;
	set_status(r,UNDEF);
}

MIDFUNC(0,nop,(void))
{
	raw_emit_nop();
}

MIDFUNC(1,f_forget_about,(FW r))
{
	if (f_isinreg(r))
		f_disassociate(r);
	live.fate[r].status=UNDEF;
}

MIDFUNC(2,fmov_rm,(FW r, MEMPTRR m))
{
	r=f_writereg(r);
	raw_fmov_rm(r,m);
	f_unlock(r);
}

MIDFUNC(2,fmovi_rm,(FW r, MEMPTRR m))
{
	r=f_writereg(r);
	raw_fmovi_rm(r,m);
	f_unlock(r);
}

MIDFUNC(3,fmovi_mrb,(MEMPTRW m, FR r, double *bounds))
{
	/* raw_fmovi_mrb uses FCOMI, which overwrites host EFLAGS (ZF/PF/CF). */
	clobber_flags();
	r=f_readreg(r);
	raw_fmovi_mrb(m,r,bounds);
	f_unlock(r);
}

MIDFUNC(2,fmovs_rm,(FW r, MEMPTRR m))
{
	r=f_writereg(r);
	raw_fmovs_rm(r,m);
	f_unlock(r);
}

MIDFUNC(2,fmovs_mr,(MEMPTRW m, FR r))
{
	r=f_readreg(r);
	raw_fmovs_mr(m,r);
	f_unlock(r);
}

MIDFUNC(1,fcuts_r,(FRW r))
{
	r=f_rmw(r);
	raw_fcuts_r(r);
	f_unlock(r);
}

MIDFUNC(1,fcut_r,(FRW r))
{
	r=f_rmw(r);
	raw_fcut_r(r);
	f_unlock(r);
}

MIDFUNC(2,fmov_ext_mr,(MEMPTRW m, FR r))
{
	r=f_readreg(r);
	raw_fmov_ext_mr(m,r);
	f_unlock(r);
}

MIDFUNC(2,fmov_mr,(MEMPTRW m, FR r))
{
	r=f_readreg(r);
	raw_fmov_mr(m,r);
	f_unlock(r);
}

MIDFUNC(2,fmov_ext_rm,(FW r, MEMPTRR m))
{
	r=f_writereg(r);
	raw_fmov_ext_rm(r,m);
	f_unlock(r);
}

MIDFUNC(2,fmov_rr,(FW d, FR s))
{
	if (d==s) { /* How pointless! */
		return;
	}
#if USE_F_ALIAS
	f_disassociate(d);
	s=f_readreg(s);
	live.fate[d].realreg=s;
	live.fate[d].realind=live.fat[s].nholds;
	live.fate[d].status=DIRTY;
	live.fat[s].holds[live.fat[s].nholds]=d;
	live.fat[s].nholds++;
	f_unlock(s);
#else
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fmov_rr(d,s);
	f_unlock(s);
	f_unlock(d);
#endif
}

MIDFUNC(2,fldcw_m_indexed,(RR4 index, MEMR base))
{
	index=readreg(index,4);

	raw_fldcw_m_indexed(index,base);
	unlock2(index);
}

MIDFUNC(3,fmov_rm_indexed,(FW r, RR4 index, MEMR base))
{
	index=readreg(index,4);
	r=f_writereg(r);
	raw_fmov_rm_indexed(r,index,base);
	f_unlock(r);
	unlock2(index);
}

MIDFUNC(1,ftst_r,(FR r))
{
	r=f_readreg(r);
	raw_ftst_r(r);
	f_unlock(r);
}

MIDFUNC(0,dont_care_fflags,(void))
{
	f_disassociate(FP_RESULT);
}

MIDFUNC(2,fsqrt_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fsqrt_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fabs_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fabs_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,ftan_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_ftan_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(3,fsincos_rr,(FW d, FW c, FR s))
{
	s=f_readreg(s);  /* s for source */
	d=f_writereg(d); /* d for sine   */
	c=f_writereg(c); /* c for cosine */
	raw_fsincos_rr(d,c,s);
	f_unlock(s);
	f_unlock(d);
	f_unlock(c);
}

MIDFUNC(2,fscale_rr,(FRW d, FR s))
{
	s=f_readreg(s);
	d=f_rmw(d);
	raw_fscale_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,frndint_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_frndint_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fetoxM1_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fetoxM1_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,ftentox_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_ftentox_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,flogN_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_flogN_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,flogNP1_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_flogNP1_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,flog10_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_flog10_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fasin_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fasin_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,facos_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_facos_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fatan_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fatan_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fatanh_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fatanh_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fsinh_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fsinh_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fcosh_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fcosh_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,ftanh_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_ftanh_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fneg_rr,(FW d, FR s))
{
	s=f_readreg(s);
	d=f_writereg(d);
	raw_fneg_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fadd_rr,(FRW d, FR s))
{
	s=f_readreg(s);
	d=f_rmw(d);
	raw_fadd_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fsub_rr,(FRW d, FR s))
{
	s=f_readreg(s);
	d=f_rmw(d);
	raw_fsub_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(4,fcmp_cc_rrr,(W4 r, FR d, FR s, IMM signed_nan))
{
	clobber_flags();
	d=f_readreg(d);
	s=f_readreg(s);
	r=writereg(r,4);
	raw_fcmp_cc_rrr(r,d,s,signed_nan);
	unlock2(r);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fcmp_rr,(FR d, FR s))
{
	d=f_readreg(d);
	s=f_readreg(s);
	raw_fcmp_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fdiv_rr,(FRW d, FR s))
{
	s=f_readreg(s);
	d=f_rmw(d);
	raw_fdiv_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

MIDFUNC(2,fmul_rr,(FRW d, FR s))
{
	s=f_readreg(s);
	d=f_rmw(d);
	raw_fmul_rr(d,s);
	f_unlock(s);
	f_unlock(d);
}

/* x86-64 maintains hardware I-cache coherency for self-modifying code;
   flushing modified lines out to DRAM with clflush is unnecessary and costly. */
static inline void flush_cpu_icache(void *start, void *stop)
{
	UNUSED(start);
	UNUSED(stop);
}

static inline void write_jmp_target(uae_u32 *jmpaddr, cpuop_func* a) {
	uintptr rel = (uintptr) a - ((uintptr) jmpaddr + 4);
	*(jmpaddr) = (uae_u32) rel;
	flush_cpu_icache((void *) jmpaddr, (void *) &jmpaddr[1]);
}

static inline void emit_jmp_target(uae_u32 a) {
	emit_long(a-(JITPTR target+4));
}


void compemu_bkpt(void)
{
	emit_byte(0xcc);
}
