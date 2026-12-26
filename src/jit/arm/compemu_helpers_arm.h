#pragma once
/*
 * Hand-written bodies of the opcode compilers that share one function for all
 * addressing modes. compemu_arm.cpp, which gencomp_arm.cpp generates, calls
 * them.
 */

static void emit_mvmle_l_fast(int native, uae_u16 mask, signed char* out_offset)
{
	int rlist[16];
	int n = 0;
	for (int i = 0; i < 16; i++) {
		if ((mask >> i) & 1)
			rlist[n++] = i;
	}
	signed char offset = 0;
	for (int k = 0; k < n; ) {
		if (k + 1 < n) {
			jnf_MVMLE_l2(native, rlist[k], rlist[k + 1], offset);
			offset += 8;
			k += 2;
		} else {
			jnf_MVMLE_l(native, rlist[k], offset);
			offset += 4;
			k += 1;
		}
	}
	if (out_offset)
		*out_offset = offset;
}

static void emit_mvmel_l_fast(int native, uae_u16 mask, int skip_reg, signed char* out_offset)
{
	int rlist[16];
	int n = 0;
	for (int i = 0; i < 16; i++) {
		if ((mask >> i) & 1)
			rlist[n++] = i;
	}
	signed char offset = 0;
	for (int k = 0; k < n; ) {
		if (rlist[k] == skip_reg) {
			offset += 4;
			k += 1;
		} else if (k + 1 < n && rlist[k + 1] != skip_reg) {
			jnf_MVMEL_l2(rlist[k], rlist[k + 1], native, offset);
			offset += 8;
			k += 2;
		} else {
			jnf_MVMEL_l(rlist[k], native, offset);
			offset += 4;
			k += 1;
		}
	}
	if (out_offset)
		*out_offset = offset;
}

static uae_u32 comp_bfread_common(uae_u32 opcode, int kind, bool need_flags)
{
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;
	uae_u16 extra = comp_get_iword((m68k_pc_offset += 2) - 2);
	int dstreg = (extra >> 12) & 7;
	bool dyn_off = (extra & 0x0800) != 0;
	int offs = dyn_off ? ((extra >> 6) & 7) : ((extra >> 6) & 0x1f);
	bool dyn_wid = (extra & 0x0020) != 0;
	int wid = dyn_wid ? (extra & 7) : (((extra - 1) & 0x1f) + 1);
	uae_u8 mode = (uae_u8)(kind | (need_flags ? 0x04 : 0) | (dyn_off ? 0x08 : 0) | (dyn_wid ? 0x10 : 0));

	int ea_mode = opcode & 0x38;
	int ea_reg  = opcode & 7;
	if (ea_mode == 0x00) { // Dn
		if (kind == 3 && !need_flags) {
			if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
			return 0;
		}
		if (need_flags) dont_care_flags();
		j_BFREAD_reg(dstreg, ea_reg, offs, wid, mode);
		if (need_flags) live_flags();
	} else {
		if ((dyn_off || dyn_wid) && ((special_mem & S_READ) || jit_distrust_size(0))) {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}
		int dsta = alloc_scratch();
		if (ea_mode == 0x10) { // (An)
			mov_l_rr(dsta, ea_reg + 8);
		} else if (ea_mode == 0x28) { // (d16,An)
			lea_l_brr(dsta, 8 + ea_reg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x30) { // (d8,An,Xn)
			calc_disp_ea_020(ea_reg + 8, comp_get_iword((m68k_pc_offset += 2) - 2), dsta);
		} else if (ea_mode == 0x38 && ea_reg == 0) { // (xxx).W
			mov_l_ri(dsta, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x38 && ea_reg == 1) { // (xxx).L
			mov_l_ri(dsta, comp_get_ilong((m68k_pc_offset += 4) - 4));
		} else if (ea_mode == 0x38 && ea_reg == 2) { // (d16,PC)
			uae_u32 address = start_pc + ((char *)comp_pc_p - (char *)start_pc_p) + m68k_pc_offset;
			uae_s32 PC16off = (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2);
			mov_l_ri(dsta, address + PC16off);
		} else if (ea_mode == 0x38 && ea_reg == 3) { // (d8,PC,Xn)
			int pctmp = alloc_scratch();
			uae_u32 address = start_pc + ((char *)comp_pc_p - (char *)start_pc_p) + m68k_pc_offset;
			mov_l_ri(pctmp, address);
			calc_disp_ea_020(pctmp, comp_get_iword((m68k_pc_offset += 2) - 2), dsta);
			release_scratch(pctmp);
		} else {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}

		if (dyn_off || dyn_wid) {
			if (need_flags) dont_care_flags();
			j_BFREAD_mem_dyn(dstreg, dsta, offs, wid, mode);
			if (need_flags) live_flags();
		} else {
			if (offs >= 8)
				arm_ADD_l_ri8(dsta, offs >> 3);

			int src1 = alloc_scratch();
			int src2 = src1;
			int nbytes = ((offs & 7) + wid + 7) >> 3;
			if (nbytes == 1) {
				readbyte(dsta, src1);
				mode |= 0x80;
			} else if (nbytes == 2) {
				readword(dsta, src1);
				mode |= 0x40;
			} else if (nbytes == 3) {
				readword(dsta, src1);
				arm_ADD_l_ri8(dsta, 2);
				src2 = alloc_scratch();
				readbyte(dsta, src2);
				mode |= 0xe0; // has_src2 (0x20) + size_sel=3 (0xc0)
			} else if (nbytes == 4) {
				readlong(dsta, src1);
			} else {
				readlong(dsta, src1);
				arm_ADD_l_ri8(dsta, 4);
				src2 = alloc_scratch();
				readbyte(dsta, src2);
				mode |= 0x20;
			}
			if (need_flags) dont_care_flags();
			j_BFREAD_mem(dstreg, src1, src2, offs, wid, mode);
			if (need_flags) live_flags();
		}
	}
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_bfrmw_common(uae_u32 opcode, int kind, bool need_flags)
{
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;
	uae_u16 extra = comp_get_iword((m68k_pc_offset += 2) - 2);
	bool dyn_off = (extra & 0x0800) != 0;
	int offs = dyn_off ? ((extra >> 6) & 7) : ((extra >> 6) & 0x1f);
	bool dyn_wid = (extra & 0x0020) != 0;
	int wid = dyn_wid ? (extra & 7) : (((extra - 1) & 0x1f) + 1);
	uae_u8 mode = (uae_u8)(kind | (need_flags ? 0x04 : 0) | (dyn_off ? 0x08 : 0) | (dyn_wid ? 0x10 : 0));

	int ea_mode = opcode & 0x38;
	int ea_reg  = opcode & 7;
	if (ea_mode == 0x00) {
		if (need_flags) dont_care_flags();
		j_BFRMW_reg(ea_reg, offs, wid, mode);
		if (need_flags) live_flags();
	} else {
		if (special_mem || jit_distrust_size(0) || jit_distrust_size(1) || jit_distrust_size(2) || currprefs.address_space_24) {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}
		int dsta = alloc_scratch();
		if (ea_mode == 0x10) {
			mov_l_rr(dsta, ea_reg + 8);
		} else if (ea_mode == 0x28) {
			lea_l_brr(dsta, 8 + ea_reg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x30) {
			calc_disp_ea_020(ea_reg + 8, comp_get_iword((m68k_pc_offset += 2) - 2), dsta);
		} else if (ea_mode == 0x38 && ea_reg == 0) {
			mov_l_ri(dsta, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x38 && ea_reg == 1) {
			mov_l_ri(dsta, comp_get_ilong((m68k_pc_offset += 4) - 4));
		} else {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}
		if (need_flags) dont_care_flags();
		j_BFRMW_mem(dsta, offs, wid, mode);
		if (need_flags) live_flags();
	}
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_roxw_mem_common(uae_u32 opcode, bool left, bool need_flags)
{
	uae_s32 srcreg = opcode & 7;
	int ea_mode = opcode & 0x38;
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;

	int srca;
	if (ea_mode == 0x10 || ea_mode == 0x18) {
		srca = srcreg + 8;
	} else if (ea_mode == 0x20) {
		srca = srcreg + 8;
		arm_SUB_l_ri8(srca, 2);
	} else if (ea_mode == 0x28) {
		srca = alloc_scratch();
		lea_l_brr(srca, 8 + srcreg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x30) {
		srca = alloc_scratch();
		calc_disp_ea_020(8 + srcreg, comp_get_iword((m68k_pc_offset += 2) - 2), srca);
	} else if (ea_mode == 0x38 && srcreg == 0) {
		srca = alloc_scratch();
		mov_l_ri(srca, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x38 && srcreg == 1) {
		srca = alloc_scratch();
		mov_l_ri(srca, comp_get_ilong((m68k_pc_offset += 4) - 4));
	} else {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	}

	int src = alloc_scratch();
	readword(srca, src);
	int cnt = alloc_scratch();
	mov_l_ri(cnt, 1);
	if (need_flags) {
		dont_care_flags();
		if (left) jff_ROXL_w(src, cnt);
		else jff_ROXR_w(src, cnt);
		live_flags();
	} else {
		if (left) jnf_ROXL_w(src, cnt);
		else jnf_ROXR_w(src, cnt);
	}
	release_scratch(cnt);
	writeword(srca, src);
	if (ea_mode == 0x18)
		arm_ADD_l_ri8(srcreg + 8, 2);
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_movep_common(uae_u32 opcode, bool to_mem, bool is_long)
{
	if ((currprefs.cpu_model == 68060 && currprefs.int_no_unimplemented)
		|| special_mem || jit_distrust_size(0)) {
		FAIL(1);
		return 0;
	}
	int dx = (opcode >> 9) & 7;
	int ay = opcode & 7;
	m68k_pc_offset += 2;
	uae_s32 disp = (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2);
	int ea = alloc_scratch();
	lea_l_brr(ea, 8 + ay, disp);

	if (!to_mem) {
		int acc = alloc_scratch();
		int tmp = alloc_scratch();
		readbyte(ea, acc);
		if (!is_long) {
			jnf_LSL_l_imm(acc, 8);
			arm_ADD_l_ri8(ea, 2);
			readbyte(ea, tmp);
			jnf_OR_l(acc, tmp);
			jnf_MOVE_w(dx, acc);
		} else {
			jnf_LSL_l_imm(acc, 24);
			arm_ADD_l_ri8(ea, 2);
			readbyte(ea, tmp);
			jnf_LSL_l_imm(tmp, 16);
			jnf_OR_l(acc, tmp);
			arm_ADD_l_ri8(ea, 2);
			readbyte(ea, tmp);
			jnf_LSL_l_imm(tmp, 8);
			jnf_OR_l(acc, tmp);
			arm_ADD_l_ri8(ea, 2);
			readbyte(ea, tmp);
			jnf_OR_l(acc, tmp);
			jnf_MOVE_l(dx, acc);
		}
	} else {
		int tmp = alloc_scratch();
		if (!is_long) {
			mov_l_rr(tmp, dx);
			jnf_LSR_l_imm(tmp, 8);
			writebyte(ea, tmp);
			arm_ADD_l_ri8(ea, 2);
			writebyte(ea, dx);
		} else {
			mov_l_rr(tmp, dx);
			jnf_LSR_l_imm(tmp, 24);
			writebyte(ea, tmp);
			arm_ADD_l_ri8(ea, 2);
			mov_l_rr(tmp, dx);
			jnf_LSR_l_imm(tmp, 16);
			writebyte(ea, tmp);
			arm_ADD_l_ri8(ea, 2);
			mov_l_rr(tmp, dx);
			jnf_LSR_l_imm(tmp, 8);
			writebyte(ea, tmp);
			arm_ADD_l_ri8(ea, 2);
			writebyte(ea, dx);
		}
	}
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_pack_unpk_common(uae_u32 opcode, bool is_unpk, bool is_mem)
{
	if (is_mem && (special_mem || jit_distrust_size(0) || jit_distrust_size(1))) {
		FAIL(1);
		return 0;
	}
	int srcreg = opcode & 7;
	int dstreg = (opcode >> 9) & 7;
	m68k_pc_offset += 2;
	uae_u16 adj = (uae_u16)comp_get_iword((m68k_pc_offset += 2) - 2);
	int val = alloc_scratch();
	int tmp = alloc_scratch();

	if (!is_unpk) {
		if (!is_mem) {
			mov_l_rr(val, srcreg);
		} else {
			arm_SUB_l_ri8(8 + srcreg, 2);
			readword(8 + srcreg, val);
		}
		if (adj) jnf_ADD_l_imm(val, adj);
		mov_l_rr(tmp, val);
		jnf_LSR_l_imm(tmp, 4);
		jnf_AND_l_imm(tmp, 0xf0);
		jnf_AND_l_imm(val, 0x0f);
		jnf_OR_l(val, tmp);
		if (!is_mem) {
			jnf_MOVE_b(dstreg, val);
		} else {
			arm_SUB_l_ri8(8 + dstreg, (dstreg == 7) ? 2 : 1);
			writebyte(8 + dstreg, val);
		}
	} else {
		if (!is_mem) {
			mov_l_rr(val, srcreg);
		} else {
			arm_SUB_l_ri8(8 + srcreg, (srcreg == 7) ? 2 : 1);
			readbyte(8 + srcreg, val);
		}
		mov_l_rr(tmp, val);
		jnf_LSL_l_imm(tmp, 4);
		jnf_AND_l_imm(tmp, 0xf00);
		jnf_AND_l_imm(val, 0x0f);
		jnf_OR_l(val, tmp);
		if (adj) jnf_ADD_l_imm(val, adj);
		if (!is_mem) {
			jnf_MOVE_w(dstreg, val);
		} else {
			arm_SUB_l_ri8(8 + dstreg, 2);
			writeword(8 + dstreg, val);
		}
	}
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_bcd_reg_pair(uae_u32 opcode, bool is_sub)
{
	int srcreg = opcode & 7;
	int dstreg = (opcode >> 9) & 7;
	m68k_pc_offset += 2;
	make_flags_live();
	if (is_sub) jff_SBCD_b(dstreg, srcreg);
	else jff_ABCD_b(dstreg, srcreg);
	live_flags();
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_bcd_mem_pair(uae_u32 opcode, bool is_sub)
{
	if (special_mem || jit_distrust_size(0)) {
		FAIL(1);
		return 0;
	}
	int srcreg = opcode & 7;
	int dstreg = (opcode >> 9) & 7;
	m68k_pc_offset += 2;
	int src = alloc_scratch();
	int dst = alloc_scratch();
	arm_SUB_l_ri8(8 + srcreg, (srcreg == 7) ? 2 : 1);
	readbyte(8 + srcreg, src);
	arm_SUB_l_ri8(8 + dstreg, (dstreg == 7) ? 2 : 1);
	readbyte(8 + dstreg, dst);
	make_flags_live();
	if (is_sub) jff_SBCD_b(dst, src);
	else jff_ABCD_b(dst, src);
	live_flags();
	writebyte(8 + dstreg, dst);
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_nbcd_common(uae_u32 opcode)
{
	int ea_mode = opcode & 0x38;
	int ea_reg = opcode & 7;
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;
	if (ea_mode == 0x00) {
		make_flags_live();
		jff_NBCD_b(ea_reg);
		live_flags();
	} else {
		if (special_mem || jit_distrust_size(0)) {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}
		int ea;
		int inc = (ea_reg == 7) ? 2 : 1;
		if (ea_mode == 0x10 || ea_mode == 0x18) {
			ea = ea_reg + 8;
		} else if (ea_mode == 0x20) {
			ea = ea_reg + 8;
			arm_SUB_l_ri8(ea, inc);
		} else if (ea_mode == 0x28) {
			ea = alloc_scratch();
			lea_l_brr(ea, 8 + ea_reg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x30) {
			ea = alloc_scratch();
			calc_disp_ea_020(8 + ea_reg, comp_get_iword((m68k_pc_offset += 2) - 2), ea);
		} else if (ea_mode == 0x38 && ea_reg == 0) {
			ea = alloc_scratch();
			mov_l_ri(ea, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
		} else if (ea_mode == 0x38 && ea_reg == 1) {
			ea = alloc_scratch();
			mov_l_ri(ea, comp_get_ilong((m68k_pc_offset += 4) - 4));
		} else {
			FAIL(1);
			m68k_pc_offset = m68k_pc_offset_thisinst;
			return 0;
		}
		int val = alloc_scratch();
		readbyte(ea, val);
		make_flags_live();
		jff_NBCD_b(val);
		live_flags();
		writebyte(ea, val);
		if (ea_mode == 0x18)
			arm_ADD_l_ri8(ea_reg + 8, inc);
	}
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_cas_common(uae_u32 opcode, int sz, bool need_flags)
{
	if ((sz > 0 && currprefs.cpu_model == 68060 && currprefs.int_no_unimplemented)
		|| special_mem || jit_distrust_size(sz)) {
		FAIL(1);
		return 0;
	}
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;
	uae_u16 extra = comp_get_iword((m68k_pc_offset += 2) - 2);
	int rc = extra & 7;
	int ru = (extra >> 6) & 7;
	int ea_mode = opcode & 0x38;
	int ea_reg = opcode & 7;
	int inc = (sz == 0) ? ((ea_reg == 7) ? 2 : 1) : ((sz == 1) ? 2 : 4);
	int ea = alloc_scratch();
	if (ea_mode == 0x10) {
		mov_l_rr(ea, ea_reg + 8);
	} else if (ea_mode == 0x18) {
		mov_l_rr(ea, ea_reg + 8);
		arm_ADD_l_ri8(ea_reg + 8, inc);
	} else if (ea_mode == 0x20) {
		arm_SUB_l_ri8(ea_reg + 8, inc);
		mov_l_rr(ea, ea_reg + 8);
	} else if (ea_mode == 0x28) {
		lea_l_brr(ea, 8 + ea_reg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x30) {
		calc_disp_ea_020(8 + ea_reg, comp_get_iword((m68k_pc_offset += 2) - 2), ea);
	} else if (ea_mode == 0x38 && ea_reg == 0) {
		mov_l_ri(ea, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x38 && ea_reg == 1) {
		mov_l_ri(ea, comp_get_ilong((m68k_pc_offset += 4) - 4));
	} else {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	}
	dont_care_flags();
	j_CAS(rc, ru, ea, (uae_u8)(sz | (need_flags ? 4 : 0)));
	if (need_flags) live_flags();
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_cas2_common(uae_u32 opcode, int sz, bool need_flags)
{
	(void)opcode;
	if ((currprefs.cpu_model == 68060 && currprefs.int_no_unimplemented)
		|| special_mem || jit_distrust_size(sz)) {
		FAIL(1);
		return 0;
	}
	m68k_pc_offset += 2;
	uae_u32 extra = comp_get_ilong((m68k_pc_offset += 4) - 4);
	int rn1 = (extra >> 28) & 15;
	int rn2 = (extra >> 12) & 15;
	int dc1 = (extra >> 16) & 7;
	int dc2 = extra & 7;
	int du1 = (extra >> 22) & 7;
	int du2 = (extra >> 6) & 7;
	dont_care_flags();
	j_CAS2(dc1, dc2, du1, du2, rn1, rn2, (uae_u8)(sz | (need_flags ? 4 : 0)));
	if (need_flags) live_flags();
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}

static uae_u32 comp_chk2_common(uae_u32 opcode, int sz, bool need_flags)
{
	if ((currprefs.cpu_model == 68060 && currprefs.int_no_unimplemented)
		|| (need_flags && currprefs.cpu_model != 68040)
		|| special_mem || jit_distrust_size(sz)) {
		FAIL(1);
		return 0;
	}
	uae_u32 m68k_pc_offset_thisinst = m68k_pc_offset;
	m68k_pc_offset += 2;
	uae_u16 extra = comp_get_iword((m68k_pc_offset += 2) - 2);
	int reg = (extra >> 12) & 15;
	bool is_areg = (extra & 0x8000) != 0;
	bool is_chk2 = (extra & 0x0800) != 0;
	int ea_mode = opcode & 0x38;
	int ea_reg = opcode & 7;
	int ea = alloc_scratch();
	if (ea_mode == 0x10) {
		mov_l_rr(ea, ea_reg + 8);
	} else if (ea_mode == 0x28) {
		lea_l_brr(ea, 8 + ea_reg, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x30) {
		calc_disp_ea_020(8 + ea_reg, comp_get_iword((m68k_pc_offset += 2) - 2), ea);
	} else if (ea_mode == 0x38 && ea_reg == 0) {
		mov_l_ri(ea, (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2));
	} else if (ea_mode == 0x38 && ea_reg == 1) {
		mov_l_ri(ea, comp_get_ilong((m68k_pc_offset += 4) - 4));
	} else if (ea_mode == 0x38 && ea_reg == 2) {
		uae_u32 address = start_pc + ((char *)comp_pc_p - (char *)start_pc_p) + m68k_pc_offset;
		uae_s32 PC16off = (uae_s32)(uae_s16)comp_get_iword((m68k_pc_offset += 2) - 2);
		mov_l_ri(ea, address + PC16off);
	} else if (ea_mode == 0x38 && ea_reg == 3) {
		int pctmp = alloc_scratch();
		uae_u32 address = start_pc + ((char *)comp_pc_p - (char *)start_pc_p) + m68k_pc_offset;
		mov_l_ri(pctmp, address);
		calc_disp_ea_020(pctmp, comp_get_iword((m68k_pc_offset += 2) - 2), ea);
		release_scratch(pctmp);
	} else {
		FAIL(1);
		m68k_pc_offset = m68k_pc_offset_thisinst;
		return 0;
	}
	if (need_flags) make_flags_live();
	else dont_care_flags();
	j_CHK2(reg, ea, (uae_u8)(sz | (is_areg ? 4 : 0) | (is_chk2 ? 8 : 0) | (need_flags ? 16 : 0)));
	if (need_flags) live_flags();
	if (is_chk2) may_raise_exception = true;
	if (m68k_pc_offset > SYNC_PC_OFFSET) sync_m68k_pc();
	return 0;
}
