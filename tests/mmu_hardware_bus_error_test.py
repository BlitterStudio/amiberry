#!/usr/bin/env python3
"""Behavioral test for MMU hardware bus errors on 68030, 68040 and 68060.

Boots tests/data/mmu_buserr/bus_error_030.bin or bus_error_040.bin as the
Kickstart of a machine with MMU emulation, once with cpu_compatible off and
once on. The ROM turns on Fat Gary's bus error on non-existing memory and maps
the logical page $600000 to the unclaimed physical page $D01000. Supervisor
and user reads and writes of every size, MOVES, MOVE16 (68040/68060) and an
instruction fetch then end in a hardware bus error. Checks that the access
error frame carries the logical fault address, not the translated physical
one, with the access direction, size and function code the CPU reports.

Usage: mmu_hardware_bus_error_test.py <path-to-amiberry-binary>
"""
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

from ipc_actions_test import HEADLESS_SDL_ENV

IS_WINDOWS = sys.platform == "win32"
DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "mmu_buserr")
ROM_SIZE = 512 * 1024
RESULTS = 0x2000
SLOTS = RESULTS + 0x10
FAULTPG = 0x600000
failures = []

# Case: (name, logical address, write, size in bytes, function code); the
# 68040/68060 ROM has two more cases than the 68030 ROM (MOVE16).
SIZES = {1: "byte", 2: "word", 4: "long"}
CASES_030 = [
    ("supervisor read.b", FAULTPG + 0x013, False, 1, 5),
    ("supervisor read.w", FAULTPG + 0x022, False, 2, 5),
    ("supervisor read.l", FAULTPG + 0x034, False, 4, 5),
    ("supervisor write.b", FAULTPG + 0x043, True, 1, 5),
    ("supervisor write.w", FAULTPG + 0x052, True, 2, 5),
    ("supervisor write.l", FAULTPG + 0x064, True, 4, 5),
    ("user read.l", FAULTPG + 0x078, False, 4, 1),
    ("MOVES write.l (DFC 5)", FAULTPG + 0x084, True, 4, 5),
    ("MOVES read.l (SFC 1)", FAULTPG + 0x090, False, 4, 1),
]
CASES_040 = CASES_030 + [
    ("MOVE16 read", FAULTPG + 0x0A0, False, 16, 5),
    ("MOVE16 write", FAULTPG + 0x0B0, True, 16, 5),
]
IFETCH = FAULTPG + 0x0C0
# A table search that hits a bus error: the descriptor is in unclaimed memory
WALK = 0x02000010
# Slots after the cases above: instruction fetch, table walk, (68040 only,
# PTEST has no frame) and a clean access. A frame there is a stale error flag.
SLOT_IFETCH_030, SLOT_WALK_030, SLOT_CLEAN_030 = 9, 10, 11
SLOT_IFETCH_040, SLOT_WALK_040, SLOT_CLEAN_040 = 11, 12, 14


def check(name, condition, detail=""):
    print(("ok   " + name) if condition else (f"FAIL {name} ({detail})" if detail else f"FAIL {name}"), flush=True)
    if not condition:
        failures.append(name)


def kickstart_checksum(rom):
    total = 0
    for (value,) in struct.iter_unpack(">I", rom):
        total += value
        if total > 0xFFFFFFFF:
            total = (total & 0xFFFFFFFF) + 1
    return total


def make_rom(code_path, path):
    with open(code_path, "rb") as f:
        rom = bytearray(f.read())
    rom += bytes(ROM_SIZE - len(rom))
    struct.pack_into(">I", rom, ROM_SIZE - 20, ROM_SIZE)
    struct.pack_into(">I", rom, ROM_SIZE - 24, ~kickstart_checksum(rom) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(rom)


class Connection:
    def __init__(self, endpoint, timeout=30.0):
        self._buffer = b""
        deadline = time.monotonic() + timeout
        while True:
            try:
                if IS_WINDOWS:
                    self._pipe = open(endpoint, "r+b", buffering=0)
                else:
                    self._sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    try:
                        self._sock.connect(endpoint)
                    except OSError:
                        self._sock.close()
                        raise
                    self._sock.settimeout(timeout)
                return
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)

    def request(self, line):
        data = (line + "\n").encode()
        if IS_WINDOWS:
            self._pipe.write(data)
        else:
            self._sock.sendall(data)
        buffer = self._buffer
        while b"\n" not in buffer:
            chunk = self._pipe.read(65536) if IS_WINDOWS else self._sock.recv(65536)
            if not chunk:
                break
            buffer += chunk
        reply, _, self._buffer = buffer.partition(b"\n")
        return reply.decode(errors="replace").split("\t")

    def read_long(self, address):
        reply = self.request(f"READ_MEM\t{address:#x}\t4")
        return int(reply[1]) if reply[0] == "OK" and len(reply) > 1 else None

    def close(self):
        (self._pipe if IS_WINDOWS else self._sock).close()


def run(binary, rom, work, cpu, compatible, ncases):
    home = os.path.join(work, f"{cpu}-{'compat' if compatible else 'fast'}")
    env = dict(os.environ)
    env.update({"HOME": home, "XDG_RUNTIME_DIR": home, "XDG_CONFIG_HOME": os.path.join(home, "config"),
                "XDG_DATA_HOME": os.path.join(home, "data"), "AMIBERRY_HOME_DIR": os.path.join(home, "home"),
                "LOCALAPPDATA": os.path.join(home, "local"), "APPDATA": os.path.join(home, "roaming"),
                **HEADLESS_SDL_ENV})
    env.pop("AMIBERRY_CONFIG_DIR", None)
    os.makedirs(home)
    args = [binary, "--model", "A4000", "-G"]
    for setting in (f"cpu_model={cpu}", f"mmu_model={cpu}", "fpu_model=0", "cpu_24bit_addressing=false",
                    "cachesize=0", "cpu_speed=max", "cycle_exact=false", "fastmem_size=0", "z3mem_size=0",
                    "cpu_compatible=" + ("true" if compatible else "false"),
                    "kickstart_rom_file=" + rom, "kickstart_ext_rom_file="):
        args += ["-s", setting]
    output = []
    proc = subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL)
    threading.Thread(target=lambda: [output.append(line.decode(errors="replace")) for line in proc.stdout],
                     daemon=True).start()
    results = {}
    try:
        endpoint = None
        deadline = time.monotonic() + 60
        while endpoint is None and time.monotonic() < deadline and proc.poll() is None:
            for line in list(output):
                match = re.search(r"IPC: Listening on (\S+)", line)
                if match:
                    endpoint = match.group(1)
            time.sleep(0.05)
        if endpoint is None:
            sys.exit("IPC endpoint never reported; output:\n" + "".join(output[-40:]))
        control = Connection(endpoint)
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and control.read_long(RESULTS) not in (0x444F4E45, 0x4641494C):
            time.sleep(0.1)
        results["magic"] = control.read_long(RESULTS)
        results["unexp"] = control.read_long(RESULTS + 4)
        results["mmusr"] = control.read_long(RESULTS + 8)
        results["frames"] = [[control.read_long(SLOTS + 16 * n + 4 * i) for i in range(4)]
                             for n in range(ncases)]
        control.request("QUIT")
        control.close()
        proc.wait(15)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    return results


def hexs(value):
    return "None" if value is None else f"{value:#x}"


def check_030(p, frames):
    for (name, address, write, size, fc), (fmt, ssw, dcfa, _) in zip(CASES_030, frames):
        # A write at an instruction boundary gets the short format A frame
        check(f"{p}: {name}: short or long bus fault frame", fmt in (0xA008, 0xB008),
              f"format word {hexs(fmt)}")
        if ssw is None or dcfa is None:
            check(f"{p}: {name}: frame read", False)
            continue
        check(f"{p}: {name}: fault address is the logical address", dcfa == address,
              f"frame has {hexs(dcfa)}, expected {hexs(address)}")
        wanted = {1: 0x10, 2: 0x20, 4: 0x00}[size]
        check(f"{p}: {name}: SSW data fault, direction, size and function code",
              (ssw & 0x0100) != 0 and (ssw & 0x0040) == (0 if write else 0x40)
              and (ssw & 0x0030) == wanted and (ssw & 7) == fc and not ssw & 0x0080,
              f"SSW {hexs(ssw)}")


def check_walk_030(p, r):
    fmt, ssw, dcfa, _ = r["frames"][SLOT_WALK_030]
    check(f"{p}: table search bus error: bus fault frame", fmt in (0xA008, 0xB008), f"format word {hexs(fmt)}")
    check(f"{p}: table search bus error: fault address is the logical address", dcfa == WALK,
          f"frame has {hexs(dcfa)}, expected {hexs(WALK)}")
    check(f"{p}: table search bus error: data read fault", ssw is not None and ssw & 0x0100 and ssw & 0x0040,
          f"SSW {hexs(ssw)}")
    mmusr = r["mmusr"]
    check(f"{p}: PTEST of the unreadable table reports a bus error",
          mmusr is not None and (mmusr & 0xFFFF) != 0xFFFF and mmusr & 0x8000, f"MMUSR {hexs(mmusr)}")
    check(f"{p}: no bus error left pending for the next access", r["frames"][SLOT_CLEAN_030][0] == 0,
          f"frame {[hexs(v) for v in r['frames'][SLOT_CLEAN_030]]}")


def check_walk_040(p, cpu, r):
    fmt, ea, word, fa = r["frames"][SLOT_WALK_040]
    check(f"{p}: table walk bus error: access error frame", fmt == (0x7008 if cpu == 68040 else 0x4008),
          f"format word {hexs(fmt)}")
    if cpu == 68040:
        check(f"{p}: table walk bus error: fault address is the logical address", fa == WALK,
              f"frame has {hexs(fa)}, expected {hexs(WALK)}")
        ssw = word >> 16 if word is not None else 0
        check(f"{p}: table walk bus error: SSW read with the supervisor data function code",
              ssw & 0x0100 and (ssw & 7) == 5, f"SSW {hexs(ssw)}")
        mmusr = r["mmusr"]
        check(f"{p}: PTEST of the unreadable table reports a bus error",
              mmusr is not None and mmusr != 0xFFFFFFFF and mmusr & 0x0800, f"MMUSR {hexs(mmusr)}")
    else:
        check(f"{p}: table walk bus error: fault address is the logical address", ea == WALK,
              f"frame has {hexs(ea)}, expected {hexs(WALK)}")
        check(f"{p}: table walk bus error: FSLW read with the table walk error bit",
              word is not None and word & 0x01000000 and word & 0x40 and ((word >> 16) & 7) == 5,
              f"FSLW {hexs(word)}")
    check(f"{p}: no bus error left pending for the next access", r["frames"][SLOT_CLEAN_040][0] == 0,
          f"frame {[hexs(v) for v in r['frames'][SLOT_CLEAN_040]]}")


def check_040(p, cpu, frames):
    for (name, address, write, size, fc), (fmt, ea, word, fa) in zip(CASES_040, frames):
        want_fmt = 0x7008 if cpu == 68040 else 0x4008
        check(f"{p}: {name}: access error frame format", fmt == want_fmt, f"format word {hexs(fmt)}")
        if ea is None or word is None or fa is None:
            check(f"{p}: {name}: frame read", False)
            continue
        if cpu == 68040:
            check(f"{p}: {name}: fault address is the logical address", fa == address,
                  f"frame has {hexs(fa)}, expected {hexs(address)}")
            size_bits = {1: 0x20, 2: 0x40, 4: 0x00, 16: 0x60}[size]
            ssw = word >> 16  # the SSW is the word at $c(sp), WB3S follows it
            check(f"{p}: {name}: SSW is a bus error with the right direction, size and function code",
                  not ssw & 0x0400 and (ssw & 0x0100) == (0 if write else 0x100)
                  and (ssw & 0x0060) == size_bits and (ssw & 7) == fc,
                  f"SSW {hexs(ssw)}")
        else:
            check(f"{p}: {name}: fault address is the logical address", ea == address,
                  f"frame has {hexs(ea)}, expected {hexs(address)}")
            size_bits = {1: 0x00200000, 2: 0x00400000, 4: 0, 16: 0x00600000}[size]
            direction = 0x00800000 if write else 0x01000000
            check(f"{p}: {name}: FSLW has the bus error bit, direction, size and function code",
                  (word & (0x00800000 | 0x01000000)) == direction
                  and (word & (0x10 | 0x20)) == (0x10 if write else 0x20)
                  and (word & 0x00600000) == size_bits and ((word >> 16) & 7) == fc,
                  f"FSLW {hexs(word)}")
    fmt, ea, word, fa = frames[SLOT_IFETCH_040]
    if cpu == 68040:
        check(f"{p}: instruction fetch: logical page in the fault address",
              fa is not None and (fa & ~0xFFF) == FAULTPG, f"frame has {hexs(fa)}")
    else:
        check(f"{p}: instruction fetch: bus error bit and instruction function code",
              word is not None and word & 0x20 and ((word >> 16) & 7) == 6, f"FSLW {hexs(word)}")
    check(f"{p}: instruction fetch: access error frame", fmt == (0x7008 if cpu == 68040 else 0x4008),
          f"format word {hexs(fmt)}")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    binary = sys.argv[1]
    work = tempfile.mkdtemp(prefix="amiberry-mmu-buserr-")
    try:
        roms = {}
        for model, code in ((68030, "bus_error_030.bin"), (68040, "bus_error_040.bin")):
            roms[model] = os.path.join(work, code[:-4] + ".rom")
            make_rom(os.path.join(DATA, code), roms[model])
        for cpu in (68030, 68040, 68060):
            for compatible in (False, True):
                p = f"{cpu} cpu_compatible={'on' if compatible else 'off'}"
                ncases = SLOT_CLEAN_030 + 1 if cpu == 68030 else SLOT_CLEAN_040 + 1
                r = run(binary, roms[68030 if cpu == 68030 else 68040], work, cpu, compatible, ncases)
                check(f"{p}: test ROM finished", r["magic"] == 0x444F4E45 and r["unexp"] == 0xFFFF,
                      f"magic {hexs(r['magic'])} unexpected vector {hexs(r['unexp'])}")
                if cpu == 68030:
                    check_030(p, r["frames"])
                    fmt, ssw, dcfa, _ = r["frames"][SLOT_IFETCH_030]
                    check(f"{p}: instruction fetch: bus error frame", fmt in (0xA008, 0xB008),
                          f"format word {hexs(fmt)}")
                    check_walk_030(p, r)
                else:
                    check_040(p, cpu, r["frames"])
                    check_walk_040(p, cpu, r)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    if failures:
        sys.exit(f"{len(failures)} check(s) failed")
    print("MMU hardware bus error behavioral test passed")


main()
