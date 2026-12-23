"""Execute production FPU exception/branch/frame handlers without a guest."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class FpuExceptionRegressions(unittest.TestCase):
    def test_prefetch_abort_and_fnop_fpiar(self):
        source = (ROOT / "src/fpp.cpp").read_text()

        def function(signature):
            start = source.index(signature)
            return source[start:source.index("\n}", start) + 2]

        production = "\n".join(function(signature) for signature in (
            "static bool fp_exception_pending_slow(bool pre, bool source_ea_completed)",
            "static inline bool fp_exception_pending(bool pre, bool source_ea_completed)",
            "static void fp_unimp_instruction_exception_pending(",
            "void fpuop_trapcc (", "void fpuop_bcc(",
            "static uae_u32 fpsr_get_vector(",
            "static void fsave_set_exponent_bit15(", "static void fsave_derive_68040_fields(",
            "static void fpu_restore_68040_frame(", "void fpuop_restore (",
        ))
        driver = r"""
#include <cassert>
#include <cstdint>
using uae_u16 = uint16_t;
using uae_u32 = uint32_t;
using uae_s16 = int16_t;
using uae_s32 = int32_t;
using uaecptr = uint32_t;
#define write_log(...) ((void)0)
#define _T(x) x
#define M68K_GETPC pc
#define m68k_areg(r, n) ((r).a[n])
struct fpdata { int value; };
struct {
    int fpu_model = 68882, cpu_model = 68030;
    bool fpu_no_unimplemented = true;
} currprefs;
struct {
    bool fp_exception, fpu_exp_pre, fp_unimp_ins, fp_branch, fp_ea_set;
    int fp_exp_pend, fp_unimp_pend, fpu_state, fpu_exp_state;
    uae_u32 instruction_pc, fpiar, fpsr, fpcr, fp_ea, fp_opword, a[8];
    fpdata fp[8];
} regs;
struct { int reg; uae_u32 value; } mmufixup[1];
struct {
    uae_u32 ccr, eo[3], v, fpiarcu, cmdreg3b, cmdreg1b, stag, dtag, e1, e3, t;
    uae_u32 fpt[3], et[3], wbt[3], grs, wbte15, wbtm66, fpte15, ete15, u, nmexc, fpsr_shadow;
} fsave_data;
#define FPSR_OVFL 0x00001000
#define FPSR_UNFL 0x00000800
#define NMEXC_UNSUPP 0x0210
#define NMEXC_E3_OVFL 0x0040
static void reset_fsave_data() { fsave_data = {}; }
static bool support_exceptions = true, fpu_mmu_fixup;
static int warned, vector, condition;
static uae_u32 pc = 0x200, frame[0x64 / 4];
static void Exception(int v) { assert(regs.fp_exception); vector = v; }
static void Exception_cpu_oldpc(int v, uaecptr) { Exception(v); }
static bool fault_if_no_fpu_u(uae_u32, uae_u16, uaecptr, bool, uaecptr) { return false; }
static bool fault_if_no_fpu(uae_u32, uae_u16, uaecptr, bool, uaecptr) { return false; }
static bool fault_if_no_6888x(uae_u32, uae_u16, uaecptr) { return false; }
static void maybe_idle_state() {}
static int fpp_cond(int) { return condition; }
static void fpu_op_illg(uae_u32, uaecptr, bool, uaecptr) { assert(false); }
static void m68k_setpc(uaecptr p) { pc = p; }
static uaecptr m68k_getpc() { return pc; }
static int get_fp_ad(uae_u32, uaecptr *ad, bool *) { *ad = 0x100; return 1; }
static uae_u32 x_cp_get_long(uaecptr ad)
{
    assert(ad >= 0x100 && ad < 0x100 + sizeof(frame));
    return frame[(ad - 0x100) / 4];
}
static int get_fpu_version(int model) { return model == 68040 ? 0x40 : 0x1f; }
static void fpu_null() { regs.fpu_state = 0; }
static void fpp_to_exten_fmovem(fpdata *, uae_u32, uae_u32, uae_u32) {}
static void fpp_denormalize(fpdata *, uae_u32) {}
static void fpsr_clear_status() {}
static bool fp_arithmetic(fpdata *, fpdata *, int) { return false; }
static bool fpsr_check_arithmetic_exception(
    uae_u32, fpdata *, uae_u32, uae_u16, uae_u32, bool, uaecptr) { return false; }
// Cycle-exact FPU timing does not take part in these checks.
static void fpu_timing_begin() {}
static void fpu_timing_cond(int, int) {}
static void fpu_timing_save_restore(bool, bool) {}
"""
        assertions = r"""
int main()
{
    for (int model : {68882, 68040, 68060}) {
        currprefs.fpu_model = model;
        currprefs.cpu_model = model == 68882 ? 68030 : model;
        for (int pending : {48, 49, 50, 51, 52, 53, 54}) {
            regs = {};
            vector = 0;
            regs.fp_exp_pend = pending;
            assert(fp_exception_pending(true, false));
            assert(vector == pending && regs.fp_exception && regs.fpu_exp_pre);
            assert(regs.fp_exp_pend == (model == 68882 ? pending : 0));
        }
        regs = {};
        regs.fp_unimp_pend = 1;
        assert(fp_exception_pending(false, false));
        // The 68040 and 68060 take it as a pre-instruction exception of the
        // next instruction, except for FMOVE out.
        assert(vector == 55 && regs.fp_exception && regs.fpu_exp_pre == (model != 68882));
        assert(regs.instruction_pc == (model != 68882 ? pc : 0));
        assert(!regs.fp_unimp_pend);
        regs = {};
        regs.fp_unimp_pend = 1;
        fsave_data.t = 1;
        assert(fp_exception_pending(false, false));
        assert(vector == 55 && !regs.fpu_exp_pre);
        fsave_data = {};
        if (model == 68060) {
            // A consumed source EA keeps its An update for a mid-instruction
            // trap; a pre-instruction trap and an unconsumed EA roll it back.
            fpu_mmu_fixup = true;
            for (bool pre : {false, true}) {
                for (bool completed : {false, true}) {
                    regs = {};
                    regs.fp_unimp_pend = 3;
                    regs.a[3] = 0x2000;
                    mmufixup[0] = {3, 0x1000};
                    assert(fp_exception_pending(pre, completed));
                    assert(regs.a[3] == ((!pre && completed) ? 0x2000u : 0x1000u));
                    assert(mmufixup[0].reg == -1);
                }
            }
            fpu_mmu_fixup = false;
        }
        regs = {};
        regs.fp_unimp_ins = true;
        fp_unimp_instruction_exception_pending();
        assert(vector == 11 && regs.fp_exception && !regs.fp_unimp_ins);
        regs = {};
        condition = 1;
        fpuop_trapcc(0xf27c, 0x200, 1);
        assert(vector == 7 && regs.fp_exception);
        regs = {};
        vector = condition = 0;
        fpuop_trapcc(0xf27c, 0x200, 0);
        assert(!vector && !regs.fp_exception);
    }
    struct BadFrame { int model; uae_u32 frame; };
    for (BadFrame bad : {BadFrame{68882, 0x99000000},
                         BadFrame{68882, 0x1f010000},
                         BadFrame{68040, 0x99000000},
                         BadFrame{68040, 0x40010000},
                         BadFrame{68060, 0x00000100}}) {
        currprefs.fpu_model = bad.model;
        regs = {};
        vector = 0;
        frame[0] = bad.frame;
        fpuop_restore(0xf350);
        assert(vector == 14 && regs.fp_exception);
    }

    // FRESTORE of a 68040 frame: E1 and E3 make the exception pending again.
    enum { E1 = 0x04000000, E3 = 0x02000000, U = 0x00200000, UNSUPP = 0x02100000 };
    struct Frame040 {
        uae_u32 header, fpsr, fpcr, shadow, nmexc, e;
        bool no_unimplemented;
        int state, exp_pend, unimp_pend;
    };
    currprefs.fpu_model = currprefs.cpu_model = 68040;
    for (Frame040 t : {
             // enabled overflow, from the FPSR and from the shadow FPSR
             Frame040{0x40600000, 0x1000, 0x1000, 0, 0, E3, true, 2, 53, 0},
             Frame040{0x40600000, 0, 0x1000, 0x1000, 0, E3, true, 2, 53, 0},
             // the shadow FPSR is ignored without E3
             Frame040{0x40600000, 0, 0x1000, 0x1000, 0, E1, true, 2, 0, 0},
             // disabled overflow: nonmaskable only with fpu_no_unimplemented
             Frame040{0x40600000, 0x1000, 0, 0, 0, E3, true, 2, 53, 0},
             Frame040{0x40600000, 0x1000, 0, 0, 0, E3, false, 2, 0, 0},
             // the handler cleared E1 and E3
             Frame040{0x40600000, 0x1000, 0x1000, 0x1000, 0, 0, true, 0, 0, 0},
             // unimplemented data type
             Frame040{0x40600000, 0, 0, 0, UNSUPP, E1, true, 2, 0, 1},
             Frame040{0x40600000, 0, 0, 0, UNSUPP, 0, true, 0, 0, 0},
             // unimplemented instruction, both frame sizes
             Frame040{0x40280000, 0x1000, 0x1000, 0, 0, U, true, 1, 0, 0},
             Frame040{0x40300000, 0x1000, 0x1000, 0, 0, U, true, 1, 0, 0},
             Frame040{0x40280000, 0x2000, 0x2000, 0, 0, E1, true, 1, 52, 0},
             // idle and null frames cancel a pending exception
             Frame040{0x40000000, 0x1000, 0x1000, 0, 0, 0, true, 0, 0, 0}}) {
        const unsigned size = (t.header >> 16) & 0xff;
        uae_u32 busy[0x64 / 4] = {};
        busy[0x24 / 4] = t.shadow;
        busy[0x38 / 4] = t.nmexc;
        busy[0x40 / 4] = 0x54230000;
        busy[0x48 / 4] = t.e;
        busy[0x60 / 4] = 0x12345678;
        frame[0] = t.header;
        for (unsigned i = 0; i < size / 4; i++) {
            frame[1 + i] = busy[(0x64 - size) / 4 + i];
        }
        regs = {};
        regs.fpsr = t.fpsr;
        regs.fpcr = t.fpcr;
        regs.fp_exp_pend = 49;
        regs.fp_unimp_pend = 1;
        currprefs.fpu_no_unimplemented = t.no_unimplemented;
        fpuop_restore(0xf358);
        assert(!regs.fp_exception && regs.fpu_state == 1);
        assert(regs.fpu_exp_state == t.state);
        assert(regs.fp_exp_pend == t.exp_pend && regs.fp_unimp_pend == t.unimp_pend);
        assert(regs.a[0] == 0x104 + size);
        if (size) {
            assert(fsave_data.cmdreg1b == 0x5423 && fsave_data.et[2] == 0x12345678);
        }
    }
    currprefs.fpu_no_unimplemented = true;

    // The 68040 frame fields derived when loading a state file.
    struct Derived040 {
        int state;
        uae_u32 e1, e3, stag, fpsr, u, nmexc;
    };
    for (Derived040 t : {
             Derived040{1, 0, 0, 0, 0, 1, 0},               // unimplemented instruction
             Derived040{1, 1, 0, 7, 0, 1, 0},               // the same, packed operand
             Derived040{1, 1, 0, 0, 0x2000, 0, 0},          // E1 operand error
             Derived040{2, 1, 0, 5, 0, 0, NMEXC_UNSUPP},    // unimplemented data type
             Derived040{2, 0, 1, 0, 0x1000, 0, NMEXC_E3_OVFL},
             Derived040{2, 0, 1, 0, 0x0800, 0, 0}}) {       // E3 underflow
        regs = {};
        regs.fpu_exp_state = t.state;
        regs.fpsr = t.fpsr;
        fsave_data = {};
        fsave_data.e1 = t.e1;
        fsave_data.e3 = t.e3;
        fsave_data.stag = t.stag;
        fsave_data.et[0] = 0x3fff0000;
        fsave_data.fpt[0] = 0x40000000;
        fsave_derive_68040_fields();
        assert(fsave_data.u == t.u && fsave_data.nmexc == t.nmexc);
        assert(fsave_data.ete15 == 1 && fsave_data.fpte15 == 0);
    }
    currprefs.fpu_model = 68060;
    regs = {};
    condition = 0;
    regs.fpiar = 0xc0ffee;
    fpuop_bcc(0xf280, 0x202, 0);
    assert(regs.fpiar == 0xc0ffee && !regs.fp_exception && !regs.fp_branch);
    regs.fp_exp_pend = 52;
    fpuop_bcc(0xf280, 0x202, 0);
    assert(vector == 52 && regs.fp_exception && regs.fpiar == 0xc0ffee);
}
"""
        with tempfile.TemporaryDirectory(prefix=".fpu-exceptions-", dir=ROOT / "tests") as directory:
            directory = Path(directory)
            cpp = directory / "driver.cpp"
            binary = directory / "exceptions"
            cpp.write_text("#include <initializer_list>\n" + driver + production + assertions)
            subprocess.run(
                ["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
                 str(cpp), "-o", str(binary)],
                env=dict(os.environ, TMPDIR=str(directory)), check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
