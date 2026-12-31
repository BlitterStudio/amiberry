"""Execute production FPU exception/branch/frame handlers without a guest."""

import os
from pathlib import Path
import re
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

        def defines(pattern, text):
            return "".join(line + "\n" for line in re.findall(
                rf"^#define (?:{pattern}).*$", text, re.MULTILINE))

        end = source.index("} fsave_data;") + len("} fsave_data;")
        declarations = (
            defines(r"FPSR_(?:OVFL|UNFL|INEX2)\b", (ROOT / "src/include/fpp.h").read_text())
            + defines(r"(?:NMEXC|STATE)_", source)
            + source[source.rindex("static struct {", 0, end):end] + "\n"
        )

        production = "\n".join(function(signature) for signature in (
            "static int get_fpu_version (int model)",
            "static uae_u32 fsave_68040_nmcexc(", "static void reset_fsave_data(void)",
            "static uae_u32 get_ftag(", "STATIC_INLINE bool fp_is_dyadic(",
            "static bool fp_exception_pending_slow(bool pre, bool source_ea_completed)",
            "static inline bool fp_exception_pending(bool pre, bool source_ea_completed)",
            "static void fp_unimp_instruction_exception_pending(",
            "void fpuop_trapcc (", "void fpuop_bcc(",
            "static uae_u32 fpsr_get_vector(",
            "static void fsave_set_exponent_bit15(", "static uae_u32 fsave_nmcexc_to_state(",
            "static void fsave_derive_68040_fields(",
            "static bool fpsr_check_arithmetic_exception_slow(",
            "static inline bool fpsr_check_arithmetic_exception(",
            "void fpuop_save (",
            "static void fpu_restore_68040_frame(", "void fpuop_restore (",
            "uae_u8 *restore_fpu (", "uae_u8 *save_fpu(",
        ))
        driver = r"""
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
using uae_u8 = uint8_t;
using uae_u16 = uint16_t;
using uae_u32 = uint32_t;
using uae_s16 = int16_t;
using uae_s32 = int32_t;
using uaecptr = uint32_t;
#define write_log(...) ((void)0)
#define _T(x) x
#define M68K_GETPC pc
#define m68k_areg(r, n) ((r).a[n])
#define STATIC_INLINE static inline
#define xmalloc(T, n) static_cast<T *>(std::malloc(sizeof(T) * (n)))
static void save_be(uae_u8 *&p, uae_u32 v, int bytes)
{
    while (bytes--) *p++ = uae_u8(v >> (bytes * 8));
}
static uae_u32 restore_be(uae_u8 *&p, int bytes)
{
    uae_u32 v = 0;
    while (bytes--) v = (v << 8) | *p++;
    return v;
}
#define save_u32(x) save_be(dst, (x), 4)
#define save_u16(x) save_be(dst, (x), 2)
#define restore_u32() restore_be(src, 4)
#define restore_u16() restore_be(src, 2)
struct fpdata { uae_u32 w[3]; };
struct {
    int fpu_model = 68882, cpu_model = 68030, fpu_revision = 0x40, mmu_model = 0;
    bool fpu_no_unimplemented = true;
} currprefs;
struct { int fpu_model; } changed_prefs;
struct {
    bool fp_exception, fpu_exp_pre, fp_unimp_ins, fp_branch, fp_ea_set;
    uae_u32 fp_exp_pend, fp_unimp_pend;
    int fpu_state, fpu_exp_state;
    uae_u32 instruction_pc, fpiar, fpsr, fpcr, fp_ea, fp_opword, a[8];
    fpdata fp[8];
} regs;
struct { int reg; uae_u32 value; } mmufixup[1];
// PRODUCTION DECLARATIONS
static bool support_exceptions = true, fpu_mmu_fixup;
static int warned, condition;
static uae_u32 vector;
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
static void x_cp_put_long(uaecptr ad, uae_u32 v)
{
    assert(ad >= 0x100 && ad < 0x100 + sizeof(frame));
    frame[(ad - 0x100) / 4] = v;
}
static void fpu_null() { regs.fpu_state = 0; }
static void fpu_reset() { regs = {}; }
static void fpu_jit_sync() {}
static void fpu_jit_fpcr_changed() {}
static void fpsr_make_status() {}
static void trace_t0_68040() {}
static void fpp_to_exten_fmovem(fpdata *f, uae_u32 a, uae_u32 b, uae_u32 c) { *f = {{a, b, c}}; }
static void fpp_from_exten_fmovem(fpdata *f, uae_u32 *a, uae_u32 *b, uae_u32 *c)
{
    *a = f->w[0];
    *b = f->w[1];
    *c = f->w[2];
}
static void fpp_get_internal(fpdata *f) { *f = {}; }
static void fpp_get_internal_overflow(fpdata *f) { *f = {}; }
static void fpp_get_internal_underflow(fpdata *f) { *f = {}; }
static void fpp_get_internal_round(fpdata *f) { *f = {}; }
static void fpp_get_internal_round_exten(fpdata *f) { *f = {}; }
static void fpp_get_internal_round_all(fpdata *f) { *f = {}; }
static uae_u32 fpp_get_internal_grs() { return 0; }
static bool fpp_is_init(fpdata *) { return false; }
static bool fpp_is_snan(fpdata *) { return false; }
static bool fpp_unset_snan(fpdata *) { return false; }
static bool fpp_is_zero(fpdata *) { return false; }
static bool fpp_is_denormal_or_unnormal(fpdata *) { return false; }
static bool fpp_is_nan(fpdata *) { return false; }
static bool fpp_is_infinity(fpdata *) { return false; }
static void fpp_denormalize(fpdata *, uae_u32) {}
static void fpsr_clear_status() {}
static bool fp_arithmetic(fpdata *, fpdata *, int) { return false; }
// Cycle-exact FPU timing does not take part in these checks.
static void fpu_timing_begin() {}
static void fpu_timing_cond(int, int) {}
static void fpu_timing_wait(int) {}
static void fpu_timing_save_restore(bool, bool) {}
"""
        assertions = r"""
// A longword of the 68040 frame at $100, by its offset in the busy frame layout.
static uae_u32 &frame_word(uae_u32 offset)
{
    return frame[1 + (offset - (0x64 - ((frame[0] >> 16) & 0xff))) / 4];
}

static void state_file_roundtrip()
{
    size_t len;
    uae_u8 *stream = save_fpu(&len, nullptr);
    std::memset(&fsave_data, 0xff, sizeof(fsave_data));
    assert(restore_fpu(stream) == stream + len);
    std::free(stream);
    // only E3 states have a FPSR_SHADOW
    assert(fsave_data.e3 || !fsave_data.fpsr_shadow);
}

int main()
{
    for (int model : {68882, 68040, 68060}) {
        currprefs.fpu_model = model;
        currprefs.cpu_model = model == 68882 ? 68030 : model;
        for (uae_u32 pending : {48, 49, 50, 51, 52, 53, 54}) {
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
    enum { E1 = 0x04000000, E3 = 0x02000000, S = 0x01000000, X = 0x00800000, U = 0x00200000 };
    enum { UNSUPP = 0x02100000 };
    enum { E1_OVFL = 0x00020000, E1_UNFL = 0x00010000 };
    enum { OVFL = 0x00400000, UNFL = 0x00200000 };
    struct Frame040 {
        uae_u32 header, fpsr, fpcr, shadow, nmexc, e;
        bool no_unimplemented;
        int state;
        uae_u32 exp_pend, unimp_pend;
    };
    currprefs.fpu_model = currprefs.cpu_model = 68040;
    for (Frame040 t : {
             // enabled overflow, from the FPSR and from the shadow FPSR
             Frame040{0x40600000, 0x1000, 0x1000, 0, 0, E3, true, 2, 53, 0},
             Frame040{0x40600000, 0, 0x1000, 0x1000, 0, E3, true, 2, 53, 0},
             // the shadow FPSR is ignored without E3
             Frame040{0x40600000, 0, 0x1000, 0x1000, 0, E1, true, 2, 0, 0},
             // disabled overflow: nonmaskable only with fpu_no_unimplemented
             Frame040{0x40600000, 0x1000, 0, 0, OVFL, E3, true, 2, 53, 0},
             Frame040{0x40600000, 0x1000, 0, 0, OVFL, E3, false, 2, 0, 0},
             // the same after the handler cleared NMCEXC
             Frame040{0x40600000, 0x1000, 0, 0, 0, E3, true, 2, 0, 0},
             // an E1 frame has a second pair of bits, which does not count
             Frame040{0x41300000, 0x1200, 0x0200, 0, OVFL | E1_OVFL, E1, true, 1, 53, 0},
             Frame040{0x41300000, 0x0a00, 0x0200, 0, UNFL | E1_UNFL, E1, true, 1, 51, 0},
             Frame040{0x41300000, 0x1200, 0x0200, 0, OVFL, E1, true, 1, 53, 0},
             Frame040{0x41300000, 0x0a00, 0x0200, 0, UNFL, E1, true, 1, 51, 0},
             Frame040{0x41300000, 0x1200, 0x0200, 0, E1_OVFL, E1, true, 1, 49, 0},
             Frame040{0x41300000, 0x0a00, 0x0200, 0, E1_UNFL, E1, true, 1, 49, 0},
             Frame040{0x41300000, 0x1200, 0x0200, 0, 0, E1, true, 1, 49, 0},
             // an overflow or underflow of an E3 frame that is not taken is
             // reported as inexact: with OVFL in the shadow FPSR as the FPSP
             // leaves it, S set or clear, and for an exact result
             Frame040{0x40600000, 0x1048, 0x0200, 0x1048, 0, E3 | S | X, true, 2, 49, 0},
             Frame040{0x40600000, 0x1048, 0x0200, 0x1048, 0, E3 | X, true, 2, 49, 0},
             Frame040{0x40600000, 0x0800, 0x0200, 0, 0, E3, true, 2, 49, 0},
             Frame040{0x40600000, 0x0800, 0, 0, 0, E3, true, 2, 0, 0},
             Frame040{0x40600000, 0x0800, 0x0200, 0, 0, E3, false, 2, 0, 0},
             Frame040{0x40600000, 0, 0x0200, 0x1048, 0, E1 | S | X, true, 2, 0, 0},
             // a $28 frame has no NMCEXC, a $30 frame has
             Frame040{0x40280000, 0x1000, 0, 0, 0, E1, true, 1, 53, 0},
             Frame040{0x40280000, 0x0800, 0, 0, 0, E1, true, 1, 51, 0},
             Frame040{0x40280000, 0x1000, 0, 0, 0, E1, false, 1, 0, 0},
             Frame040{0x41300000, 0x1000, 0, 0, 0, E1, true, 1, 0, 0},
             Frame040{0x41300000, 0x1000, 0, 0, OVFL | E1_OVFL, E1, true, 1, 53, 0},
             // disabled underflow and enabled inexact: NMCEXC selects the vector
             Frame040{0x40600000, 0x0a00, 0x0200, 0, UNFL, E3, true, 2, 51, 0},
             Frame040{0x40600000, 0x0a00, 0x0200, 0, 0, E3, true, 2, 49, 0},
             Frame040{0x40600000, 0x0a00, 0x0200, 0, 0, E1, true, 2, 49, 0},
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
        currprefs.fpu_revision = t.header >> 24;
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
             Derived040{2, 0, 1, 0, 0x1000, 0, NMEXC_OVFL},
             Derived040{2, 0, 1, 0, 0x0800, 0, NMEXC_UNFL},
             Derived040{1, 1, 0, 0, 0x1000, 0, NMEXC_OVFL | NMEXC_E1_OVFL},
             Derived040{1, 1, 0, 0, 0x0800, 0, NMEXC_UNFL | NMEXC_E1_UNFL}}) {
        regs = {};
        regs.fpu_exp_state = t.state;
        regs.fpsr = t.fpsr;
        fsave_data = {};
        fsave_data.e1 = t.e1;
        fsave_data.e3 = t.e3;
        fsave_data.stag = t.stag;
        fsave_data.et[0] = 0x3fff0000;
        fsave_data.fpt[0] = 0x40000000;
        // a state file without NMCEXC, with the pending exception and the state set
        fsave_derive_68040_fields(0x00330021);
        assert(fsave_data.u == t.u && fsave_data.nmexc == t.nmexc);
        assert(fsave_data.ete15 == 1 && fsave_data.fpte15 == 0);
    }

    // An arithmetic exception through FSAVE, FRESTORE and state files, with the
    // handler leaving or clearing NMCEXC.
    struct Trap040 {
        uae_u16 extra;
        uae_u32 fpsr, e, nmexc, vector;
    };
    currprefs.fpu_revision = 0x41;  // $30 unimplemented frames have NMCEXC
    for (Trap040 t : {
             Trap040{0x0023, 0x1200, E3, 0x0040, 53},  // FMUL
             Trap040{0x0023, 0x0a00, E3, 0x0020, 51},
             Trap040{0x0018, 0x1200, E1, 0x0042, 53},  // FABS
             Trap040{0x0018, 0x0a00, E1, 0x0021, 51}}) {
        for (bool cleared : {false, true}) {
            regs = {};
            regs.fpu_state = 1;
            regs.fpcr = 0x0200;  // only INEX2 enabled
            regs.fpsr = t.fpsr;
            fpdata src = {};
            assert(fpsr_check_arithmetic_exception(0, &src, 0xf200, t.extra, 0, false, 0xffffffff));
            state_file_roundtrip();
            assert(regs.fp_exp_pend == t.vector);
            fpuop_save(0xf310);
            assert((frame_word(0x48) & (E1 | E3)) == t.e);
            assert(frame_word(0x38) >> 16 == t.nmexc);
            const uae_u32 nmexc = cleared ? 0 : t.nmexc;
            frame_word(0x38) = nmexc << 16;
            for (int pass = 0; pass < 2; pass++) {
                fpuop_restore(0xf358);
                assert(regs.fp_exp_pend == (cleared ? 49 : t.vector));
                state_file_roundtrip();
                fpuop_save(0xf310);
                assert((frame_word(0x48) & (E1 | E3)) == t.e);
                assert(frame_word(0x38) >> 16 == nmexc);
            }
        }
    }

    // The NMCEXC bits of an unimplemented data type survive a state file.
    regs = {};
    regs.fpu_exp_state = 2;
    fsave_data = {};
    fsave_data.e1 = 1;
    fsave_data.nmexc = NMEXC_UNSUPP;
    state_file_roundtrip();
    assert(regs.fpu_exp_state == 2 && fsave_data.nmexc == NMEXC_UNSUPP);

    // S and FPSR_SHADOW of an E3 frame survive state files and resaves.
    regs = {};
    regs.fpcr = 0x0200;
    std::memset(frame, 0, sizeof(frame));
    frame[0] = 0x41600000;
    frame[0x24 / 4] = 0x08001048;
    frame[0x48 / 4] = E3 | S | X;
    for (int pass = 0; pass < 3; pass++) {
        fpuop_restore(0xf358);
        assert(regs.fp_exp_pend == 49);
        state_file_roundtrip();
        fpuop_save(0xf310);
        assert(frame_word(0x24) == 0x08001048 && !frame_word(0x38));
        assert((frame_word(0x48) & (E1 | E3 | S)) == (E3 | S));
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
            cpp.write_text("#include <initializer_list>\n"
                           + driver.replace("// PRODUCTION DECLARATIONS\n", declarations)
                           + production + assertions)
            subprocess.run(
                ["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
                 str(cpp), "-o", str(binary)],
                env=dict(os.environ, TMPDIR=str(directory)), check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=10)

    def test_native_packed_decimal_digits_above_nine(self):
        source = (ROOT / "src/fpp_native.cpp").read_text()
        start = source.index("static void fp_to_pack (")
        production = source[start:source.index("\n}", start) + 2]
        driver = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
using uae_u32 = uint32_t;
using uae_u64 = uint64_t;
using uae_s32 = int32_t;
using uae_s64 = int64_t;
using fptype = double;
struct fpdata { double value; };
static void fpp_to_exten(fpdata *, uae_u32, uae_u32, uae_u32) { assert(false); }
static void fp_from_native(fptype value, fpdata *f) { f->value = value; }
"""
        assertions = r"""
static double unpack(uae_u32 w0, uae_u32 w1, uae_u32 w2)
{
    uae_u32 wrd[3] = {w0, w1, w2};
    fpdata result = {-1.0};
    fp_to_pack(&result, wrd, 0);
    return result.value;
}

int main()
{
    assert(unpack(0x00020001, 0x50000000, 0) == 150.0);
    assert(unpack(0xc0020001, 0x50000000, 0) == -0.015);
    // a digit above 9 counts with its value: integer, fraction, exponent
    assert(unpack(0x0000000a, 0, 0) == 10.0);
    assert(unpack(0x00000001, 0xf0000000, 0) == 2.5);
    assert(unpack(0x000a0001, 0, 0) == 1e10);
    assert(std::isinf(unpack(0x09990001, 0, 0)));
    assert(unpack(0x49990001, 0, 0) == 0.0);
}
"""
        with tempfile.TemporaryDirectory(prefix=".fpu-packed-", dir=ROOT / "tests") as directory:
            directory = Path(directory)
            cpp = directory / "driver.cpp"
            binary = directory / "packed"
            cpp.write_text(driver + production + assertions)
            subprocess.run(
                ["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                 str(cpp), "-o", str(binary)],
                env=dict(os.environ, TMPDIR=str(directory)), check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
