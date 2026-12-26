#!/usr/bin/env python3
"""Check that FSAVE sees the FPU used by a compiled block that loops to itself.

FRESTORE of a null frame resets the FPU, and FSAVE stores a null frame until
the next FPU instruction. The OS saves FP0-FP7 at a task switch only if the
frame is not null, so compiled FPU code must set regs.fpu_state too. The ARM64
JIT emits a block that branches back to its own start a second time, with the
registers kept across the loop, and that copy must set the state as well.

An original synthetic ROM restores a null frame, runs an FADD loop and saves a
frame, often enough for the loop to be compiled. The frame's first long must
equal the interpreter's.

Usage: python3 tests/fpu_jit_self_loop_live_test.py <path-to-amiberry>
"""

import os
from pathlib import Path
import platform
import sys
import tempfile
import time

from ipc_actions_test import HEADLESS_SDL_ENV, Connection, Emulator
from fpu_jit_loads_live_test import assemble, make_rom

OUT = 0x1000
DONE = 0x3000
FRAME_END = 0x4000
NULL_FRAME = 0x5000
LOOPS = ("SUBQ/BNE", "DBRA")


def test_code():
    code = []
    words = code.extend

    def back_to(target):  # the displacement word, relative to its own address
        return (2 * (target - len(code))) & 65535

    words([0x42B9, 0, NULL_FRAME])  # CLR.L NULL_FRAME
    words([0x3E3C, 400])  # MOVE.W #400,D7
    top = len(code)
    for index, name in enumerate(LOOPS):
        words([0xF379, 0, NULL_FRAME])  # FRESTORE NULL_FRAME
        words([0x203C, 0, 300])  # MOVE.L #300,D0
        # The loop must be a block of its own: a conditional branch ends the
        # block before it, while the JIT follows an unconditional one, and the
        # first FADD would then be compiled outside the loop.
        words([0x6602, 0x4E71])  # BNE.S loop; NOP
        loop = len(code)
        words([0xF200, 0x0422])  # loop: FADD.X FP1,FP0
        # The JIT keeps registers across the loop only if the block sets all
        # the integer flags before it reads them, which DBRA does not.
        if name == "DBRA":
            words([0x5281, 0x51C8])  # ADDQ.L #1,D1; DBRA D0
        else:
            words([0x5380, 0x6600])  # SUBQ.L #1,D0; BNE.W
        words([back_to(loop)])
        words([0x207C, 0, FRAME_END])  # MOVEA.L #FRAME_END,A0
        words([0xF320])  # FSAVE -(A0)
        words([0x23D0, 0, OUT + 4 * index])  # MOVE.L (A0),OUT
    words([0x51CF])  # DBRA D7,top
    words([back_to(top)])
    words([0x23FC, 0x1234, 0x5678, 0, DONE])  # MOVE.L #$12345678,DONE
    words([0x60FE])  # BRA *
    payload = assemble(code)
    return payload + bytes(-len(payload) % 4)


def frame_headers(binary, env, rom, cache):
    emu = Emulator(binary, env, model="A1200", options=(
        f"kickstart_rom_file={rom}", "cpu_model=68020", "fpu_model=68882",
        "cpu_compatible=false", "cpu_memory_cycle_exact=false",
        "cpu_cycle_exact=false", "cpu_speed=max", "cpu_threaded=false",
        "fpu_softfloat=false", "fpu_core=host", "comp_fpu=true", f"cachesize={cache}",
    ))
    control = None
    try:
        control = Connection(emu.endpoint)
        deadline = time.monotonic() + 60
        while control.request(f"READ_MEM\t{DONE:#x}\t4") != "OK\t305419896":
            if time.monotonic() >= deadline:
                raise AssertionError(f"Guest did not finish (cache={cache})\n{emu.text()}")
            time.sleep(0.05)
        if cache:
            assert f"JIT=CPU/FPU={cache}." in emu.text(), emu.text()
        headers = []
        for index in range(len(LOOPS)):
            reply = control.request(f"READ_MEM\t{OUT + 4 * index:#x}\t4")
            assert reply.startswith("OK\t"), reply
            headers.append(int(reply.split("\t")[1]))
        return headers
    finally:
        if control:
            control.close()
        emu.kill()


def main(binary):
    if platform.machine().lower() not in ("x86_64", "amd64", "aarch64", "arm64"):
        # Only the x86-64 and AArch64 JITs have inline FPU code.
        print("FPU JIT self-loop test skipped: not an x86-64 or AArch64 host", flush=True)
        return
    binary = os.path.abspath(binary)
    with tempfile.TemporaryDirectory(prefix="amiberry-fpu-loop-") as directory:
        work = Path(directory)
        rom = work / "loop.rom"
        rom.write_bytes(make_rom(test_code()))
        env = dict(os.environ)
        env.update({
            "HOME": directory, "XDG_RUNTIME_DIR": directory,
            "XDG_CONFIG_HOME": str(work / "config"), "XDG_DATA_HOME": str(work / "data"),
            "AMIBERRY_HOME_DIR": str(work / "home"), "LOCALAPPDATA": str(work / "local"),
            "APPDATA": str(work / "roaming"),
            **HEADLESS_SDL_ENV,
        })
        env.pop("AMIBERRY_CONFIG_DIR", None)
        interpreted = frame_headers(binary, env, rom, 0)
        compiled = frame_headers(binary, env, rom, 8192)
        for name, want, got in zip(LOOPS, interpreted, compiled):
            assert want >> 24, f"{name} loop: the interpreter stored a null frame ({want:#010x})"
            assert got == want, f"{name} loop: frame {got:#010x} with the JIT, expected {want:#010x}"
            print(f"{name} loop: frame {got:#010x} in the interpreter and JIT", flush=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
