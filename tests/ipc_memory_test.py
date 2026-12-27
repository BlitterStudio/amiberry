#!/usr/bin/env python3
"""Behavioral test for the IPC block memory and process inspection commands:
READ_MEM_BLOCK, WRITE_MEM_BLOCK, GET_PROCESS_HUNKS and GET_PROCESS_COMMAND.
Starts headless isolated emulators:

- AROS ROM with nothing booted: block reads and writes against READ_MEM,
  malformed requests, the end of chip RAM, ROM and hardware registers;
- a synthetic ROM on a 68020 with its own CPU thread: the process commands on
  exec structures the test builds in chip RAM, valid and broken;
- with AMIBERRY_TEST_KICKSTART set to an A1200 Kickstart 3.x ROM: a program
  run from the boot CLI, without and with the CPU thread.

Usage: ipc_memory_test.py <path-to-amiberry>
"""

import os
import shutil
import struct
import sys
import tempfile
import time

from cpu_thread_live_test import rom_image, words
from ipc_actions_test import HEADLESS_SDL_ENV, Connection, Emulator

failures = []

SCRATCH = 0x60000
CHIP_END = 0x200000
FASTEST_THREADED = ["cpu_speed=max", "cpu_compatible=false", "cpu_memory_cycle_exact=false",
                    "cpu_cycle_exact=false", "cpu_threaded=true", "cachesize=0"]


def check(name, condition, detail=""):
    if len(detail) > 300:
        detail = detail[:300] + "..."
    print(("ok   " if condition else "FAIL ") + name + (f" ({detail})" if detail else ""), flush=True)
    if not condition:
        failures.append(name)


def peek(ipc, address, size):
    """The bytes READ_MEM returns, one request per byte."""
    result = bytearray()
    for start in range(0, size, 128):
        lines = [f"READ_MEM\t{address + i}\t1" for i in range(start, min(size, start + 128))]
        result.extend(int(reply.split("\t")[1]) for reply in ipc.pipeline(lines))
    return bytes(result)


def poke(ipc, address, data):
    for start in range(0, len(data), 16384):
        reply = ipc.request(f"WRITE_MEM_BLOCK\t{address + start:#x}\t{data[start:start + 16384].hex()}")
        if reply != "OK":
            raise AssertionError(f"write at {address + start:#x}: {reply}")


def poke_long(ipc, address, value):
    poke(ipc, address, struct.pack(">I", value & 0xffffffff))


def rows(size, width, modulo):
    """Offsets of a block that skips modulo bytes after every width bytes."""
    return [i + i // width * modulo for i in range(size)]


def block_tests(ipc):
    seed = bytes((i * 7 + 3) & 0xff for i in range(256))
    check("contiguous write", ipc.request(f"WRITE_MEM_BLOCK\t{SCRATCH:#x}\t{seed.hex()}") == "OK")
    check("contiguous write stored the bytes", peek(ipc, SCRATCH, 256) == seed)
    check("contiguous read", ipc.request(f"READ_MEM_BLOCK\t{SCRATCH:#x}\t256") == "OK\t" + seed.hex())
    for address in (str(SCRATCH), f"0{SCRATCH:o}", f"0X{SCRATCH:X}"):
        check(f"address spelled {address}",
              ipc.request(f"READ_MEM_BLOCK\t{address}\t0x10") == "OK\t" + seed[:16].hex())
    check("upper case hex data",
          ipc.request(f"WRITE_MEM_BLOCK\t{SCRATCH:#x}\tABCDEF") == "OK"
          and peek(ipc, SCRATCH, 3) == b"\xab\xcd\xef")
    poke(ipc, SCRATCH, seed)

    for size, width, modulo in ((8, 2, 2), (9, 3, 1), (12, 4, 4), (6, 16, 4), (8, 1, 7), (8, 4, 0)):
        expected = bytes(seed[o] for o in rows(size, width, modulo))
        reply = ipc.request(f"READ_MEM_BLOCK\t{SCRATCH:#x}\t{size}\t{width}\t{modulo}")
        check(f"read {size} bytes, width {width}, modulo {modulo}", reply == "OK\t" + expected.hex(), reply)

        data = bytes(0xa0 + i for i in range(size))
        memory = bytearray(seed)
        for offset, value in zip(rows(size, width, modulo), data):
            memory[offset] = value
        reply = ipc.request(f"WRITE_MEM_BLOCK\t{SCRATCH:#x}\t{data.hex()}\t{width}\t{modulo}")
        check(f"write {size} bytes, width {width}, modulo {modulo}",
              reply == "OK" and peek(ipc, SCRATCH, 256) == memory, reply)
        poke(ipc, SCRATCH, seed)

    data = bytes((0xff - i * 11) & 0xff for i in range(12))
    for mask in ("f0", "0f", "ff", "00", "ff00", "00ff5a", "ffffffffffffffffffffffffffffffff"):
        pattern = bytes.fromhex(mask)
        for width, modulo in ((None, 0), (3, 2)):
            memory = bytearray(seed)
            offsets = rows(12, width, modulo) if width else range(12)
            for i, offset in enumerate(offsets):
                bits = pattern[i % len(pattern)]
                memory[offset] = (memory[offset] & ~bits | data[i] & bits) & 0xff
            geometry = f"{width or 12}\t{modulo}"
            reply = ipc.request(f"WRITE_MEM_BLOCK\t{SCRATCH:#x}\t{data.hex()}\t{geometry}\t{mask}")
            check(f"masked write {mask}, width {width or 12}, modulo {modulo}",
                  reply == "OK" and peek(ipc, SCRATCH, 256) == memory, reply)
            poke(ipc, SCRATCH, seed)


def malformed_tests(ipc):
    seed = bytes(range(0x40, 0x80))
    poke(ipc, SCRATCH, seed)
    low = peek(ipc, 0, 16)
    a = f"{SCRATCH:#x}"
    reads = [
        "", a, f"{a}\t4\t2", f"{a}\t4\t2\t2\t9",
        "zz\t4", "-1\t4", "+1\t4", " 1\t4", "0x\t4", "0x1ffffffff\t4", "4294967296\t4", "09\t4",
        f"{a}\tzz", f"{a}\t0", f"{a}\t-1", f"{a}\t4abc", f"{a}\t4.9", f"{a}\t 4", f"{a}\t65537",
        f"{a}\t4294967295", f"{a}\t4294967297",
        f"{a}\t4\t0\t2", f"{a}\t4\t-1\t2", f"{a}\t4\t2\t-1", f"{a}\t4\tzz\t2", f"{a}\t4\t2\t2x",
        f"{a}\t4\t4294967296\t0",
        "0xfffffff0\t17", "0\t2\t1\t0xffffffff",
    ]
    writes = [
        "", a, f"{a}\tAABB\t2", f"{a}\tAABB\t2\t2\tff\tff",
        f"{a}\t\t1\t0", f"{a}\tAAB", f"{a}\tA", f"{a}\tZZ", f"{a}\tAAZZ", f"{a}\tAA1Z", f"{a}\t0x12",
        f"{a}\t-1", f"{a}\t 1 2",
        "zz\tAA", "-1\tAA", f"{a}junk\tAA",
        f"{a}\tAABB\t0\t2", f"{a}\tAABB\tzz\t2", f"{a}\tAABB\t2\tzz", f"{a}\tAABB\t-1\t0", f"{a}\tAABB\t2\t-1",
        f"{a}\tAABB\t2\t2\tf0f", f"{a}\tAABB\t2\t2\tzz", f"{a}\tAABB\t2\t2\tfffz",
        "0xffffffff\tAABB", f"{a}\tAABB\t1\t0xffffffff",
    ]
    for command, cases in (("READ_MEM_BLOCK", reads), ("WRITE_MEM_BLOCK", writes)):
        for case in cases:
            line = command + ("\t" + case if case else "")
            reply = ipc.request(line)
            check(f"refused: {line!r}", reply.startswith("ERROR\t"), reply)
            check(f"nothing changed: {line!r}",
                  peek(ipc, SCRATCH, len(seed)) == seed and peek(ipc, 0, 16) == low)


def bank_tests(ipc):
    # The last bytes of 2 MB chip RAM, and past them.
    tail = bytes(range(1, 17))
    poke(ipc, CHIP_END - 16, tail)
    check("read up to the end of chip RAM",
          ipc.request(f"READ_MEM_BLOCK\t{CHIP_END - 16:#x}\t16") == "OK\t" + tail.hex())
    low = peek(ipc, 0, 64)
    reply = ipc.request(f"READ_MEM_BLOCK\t{CHIP_END - 16:#x}\t48")
    check("read across the end of chip RAM matches READ_MEM",
          reply == "OK\t" + peek(ipc, CHIP_END - 16, 48).hex(), reply)
    data = bytes(0xc0 + i % 32 for i in range(48))
    check("write across the end of chip RAM",
          ipc.request(f"WRITE_MEM_BLOCK\t{CHIP_END - 16:#x}\t{data.hex()}") == "OK")
    check("only the bytes inside chip RAM were written there",
          peek(ipc, CHIP_END - 16, 16) == data[:16] and peek(ipc, 0, 64) == low)
    reply = ipc.request(f"READ_MEM_BLOCK\t{CHIP_END - 1:#x}\t4\t1\t0x100000")
    check("rows that jump out of chip RAM", reply.startswith("OK\t" + data[15:16].hex()) and len(reply) == 11, reply)

    rom = peek(ipc, 0xf80000, 32)
    check("ROM read", ipc.request("READ_MEM_BLOCK\t0xf80000\t32") == "OK\t" + rom.hex())
    check("ROM write is answered like WRITE_MEM and ignored",
          ipc.request(f"WRITE_MEM_BLOCK\t0xf80000\t{bytes(32).hex()}") == "OK"
          and ipc.request("WRITE_MEM_BLOCK\t0xf80000\t00000000\t4\t0\tf0") == "OK"
          and peek(ipc, 0xf80000, 32) == rom)

    for address, size in ((0xdff000, 512), (0xbfe001, 1), (0xa00000, 64), (0xfffffff0, 16)):
        reply = ipc.request(f"READ_MEM_BLOCK\t{address:#x}\t{size}")
        check(f"read at {address:#x} is answered", reply.startswith("OK\t") and len(reply) == 3 + size * 2, reply)
    check("still answering after the hardware reads",
          ipc.request("PING") == "OK\tPONG" and ipc.request("GET_FPS").startswith("OK\t"))


def limit_tests(ipc):
    reply = ipc.request("READ_MEM_BLOCK\t0\t65536")
    check("largest read", reply.startswith("OK\t") and len(reply) == 3 + 2 * 65536
          and reply[3:131] == peek(ipc, 0, 64).hex(), f"{len(reply)} characters")
    # The largest write the 64 KiB request line carries comes close to this.
    data = bytes((i * 13) & 0xff for i in range(32000))
    check("large write", ipc.request(f"WRITE_MEM_BLOCK\t0x100000\t{data.hex()}") == "OK"
          and ipc.request(f"READ_MEM_BLOCK\t0x100000\t{len(data)}") == "OK\t" + data.hex())


def booted_aros_tests(ipc):
    # Exec is up but no program runs: whatever task is current, the reply is
    # either empty or a well-formed result.
    time.sleep(2)
    for command in ("GET_PROCESS_HUNKS", "GET_PROCESS_COMMAND"):
        reply = ipc.request(command)
        check(f"{command} with nothing booted", reply == "OK" or reply.startswith("OK\t"), reply)


def bstr(ipc, address, text):
    poke(ipc, address, bytes([len(text)]) + text)


def segment(ipc, address, next_address, size):
    """An allocation at address holding a segment with size data bytes."""
    poke(ipc, address, struct.pack(">II", size + 8, (next_address + 4) >> 2 if next_address else 0))


def fake_process_tests(ipc):
    def expect(name, command, reply):
        actual = ipc.request(command)
        check(name, actual == reply if reply != "ERROR" else actual.startswith("ERROR\t"), actual)

    def nothing(name):
        expect(f"{name}: no hunks", "GET_PROCESS_HUNKS", "OK")
        expect(f"{name}: no command", "GET_PROCESS_COMMAND", "OK")

    execbase, process, cli, name, array = 0x40000, 0x41000, 0x42000, 0x43000, 0x44000
    first, second, third = 0x50000, 0x50100, 0x50200

    nothing("no exec, address 4 is zero")
    poke_long(ipc, 4, 0x00f80000)
    nothing("address 4 points into ROM")
    poke_long(ipc, 4, CHIP_END - 16)
    nothing("ExecBase would cross the end of chip RAM")
    poke_long(ipc, 4, 0x00a00001)
    nothing("address 4 is odd")

    poke_long(ipc, 4, execbase)
    poke_long(ipc, execbase + 38, ~execbase)
    poke_long(ipc, execbase + 276, 0)
    nothing("no current task")
    poke_long(ipc, execbase + 276, 0x00a00000)
    nothing("current task is unmapped")
    poke_long(ipc, execbase + 276, process)
    poke(ipc, process + 8, b"\x01")
    nothing("current task is not a process")
    poke(ipc, process + 8, b"\x0d")
    poke_long(ipc, execbase + 38, 0)
    nothing("ChkBase does not match")
    poke_long(ipc, execbase + 38, ~execbase)

    poke_long(ipc, process + 128, array >> 2)
    poke_long(ipc, process + 172, cli >> 2)
    poke_long(ipc, cli + 16, name >> 2)
    poke_long(ipc, cli + 60, (first + 4) >> 2)
    bstr(ipc, name, b"dir")
    segment(ipc, first, second, 16)
    segment(ipc, second, third, 24)
    segment(ipc, third, 0, 0)
    expect("CLI command", "GET_PROCESS_COMMAND", "OK\tdir")
    hunks = "OK\t50008\t16\t50108\t24\t50208\t0"
    expect("CLI hunks exclude both header longwords", "GET_PROCESS_HUNKS", hunks)

    bstr(ipc, name, b"a\tb\nc\x85\xe9\x00\xff")
    expect("name is one UTF-8 field", "GET_PROCESS_COMMAND", "OK\ta?b?c?\u00e9?\u00ff")
    for length in (128, 255):
        bstr(ipc, name, b"x" * length)
        expect(f"name of {length} bytes", "GET_PROCESS_COMMAND", "OK\t" + "x" * length)
    bstr(ipc, name, b"")
    expect("empty name", "GET_PROCESS_COMMAND", "OK")
    poke_long(ipc, cli + 16, 0)
    expect("null name pointer", "GET_PROCESS_COMMAND", "OK")
    for label, bptr in (("unmapped", 0x00a00000 >> 2), ("a register", 0xdff000 >> 2), ("not a BPTR", 0x40000000 | name >> 2)):
        poke_long(ipc, cli + 16, bptr)
        expect(f"name pointer is {label}", "GET_PROCESS_COMMAND", "ERROR")
    poke_long(ipc, cli + 16, (CHIP_END - 4) >> 2)
    poke(ipc, CHIP_END - 4, b"\xc8abc")
    expect("name runs past the end of chip RAM", "GET_PROCESS_COMMAND", "ERROR")

    poke_long(ipc, cli + 60, 0)
    expect("CLI without a loaded command", "GET_PROCESS_HUNKS", "OK")
    for label, bptr in (("unmapped", 0x00a00000 >> 2), ("not a BPTR", 0xffffffff)):
        poke_long(ipc, cli + 60, bptr)
        expect(f"cli_Module is {label}", "GET_PROCESS_HUNKS", "ERROR")
        poke_long(ipc, process + 172, bptr)
        expect(f"pr_CLI is {label}: hunks", "GET_PROCESS_HUNKS", "ERROR")
        expect(f"pr_CLI is {label}: command", "GET_PROCESS_COMMAND", "ERROR")
        poke_long(ipc, process + 172, cli >> 2)

    poke_long(ipc, cli + 60, (first + 4) >> 2)
    for label, size in (("smaller than its header", 4), ("huge", 0xfffffff0), ("past chip RAM", CHIP_END)):
        poke_long(ipc, second, size)
        expect(f"segment size {label}", "GET_PROCESS_HUNKS", "ERROR")
    segment(ipc, second, third, 24)
    poke_long(ipc, third + 4, 0x00a00000 >> 2)
    expect("next segment is unmapped", "GET_PROCESS_HUNKS", "ERROR")
    segment(ipc, third, third, 0)
    expect("segment that points at itself", "GET_PROCESS_HUNKS", "ERROR")
    segment(ipc, third, first, 0)
    expect("cyclic segment list", "GET_PROCESS_HUNKS", "ERROR")
    segment(ipc, third, 0, 0)
    expect("repaired list", "GET_PROCESS_HUNKS", hunks)

    chain = 0x70000
    for count in (4096, 4097):
        poke(ipc, chain, b"".join(
            struct.pack(">II", 8, (chain + 8 * (i + 1) + 4) >> 2 if i + 1 < count else 0)
            for i in range(count)))
        poke_long(ipc, cli + 60, (chain + 4) >> 2)
        reply = ipc.request("GET_PROCESS_HUNKS")
        if count == 4096:
            check("4096 segments are listed", reply.startswith("OK\t70008\t0\t") and len(reply.split("\t")) == 8193,
                  reply)
        else:
            check("4097 segments are refused", reply.startswith("ERROR\t"), reply)

    poke_long(ipc, process + 172, 0)
    expect("process without a CLI has no command", "GET_PROCESS_COMMAND", "OK")
    poke_long(ipc, array, 4)
    poke_long(ipc, array + 12, (first + 4) >> 2)
    expect("process without a CLI: hunks from pr_SegList", "GET_PROCESS_HUNKS", hunks)
    poke_long(ipc, array + 12, 0)
    expect("no program segment", "GET_PROCESS_HUNKS", "OK")
    poke_long(ipc, process + 128, 0)
    expect("null pr_SegList", "GET_PROCESS_HUNKS", "OK")
    poke_long(ipc, process + 128, 0x00a00000 >> 2)
    expect("pr_SegList is unmapped", "GET_PROCESS_HUNKS", "ERROR")


# A program with three hunks whose code loops forever, so that its CLI is the
# current process almost all the time.
CODE = bytes.fromhex("60fe4e714e754e754e714e714afc4afc")
DATA = b"amiberry IPC test data \x00"
BSS_SIZE = 40


def hunk_program():
    def longs(*values):
        return struct.pack(">" + "I" * len(values), *values)
    return (longs(0x3f3, 0, 3, 0, 2, len(CODE) // 4, len(DATA) // 4, BSS_SIZE // 4)
            + longs(0x3e9, len(CODE) // 4) + CODE + longs(0x3f2)
            + longs(0x3ea, len(DATA) // 4) + DATA + longs(0x3f2)
            + longs(0x3eb, BSS_SIZE // 4) + longs(0x3f2))


def kickstart_tests(ipc, label):
    deadline = time.monotonic() + 90
    reply = ""
    while time.monotonic() < deadline:
        reply = ipc.request("GET_PROCESS_COMMAND")
        if reply == "OK\tbusy":
            break
        time.sleep(0.2)
    check(f"{label}: command of the booted CLI", reply == "OK\tbusy", reply)
    # Another task can be current for a moment.
    for _ in range(50):
        fields = ipc.request("GET_PROCESS_HUNKS").split("\t")
        if len(fields) > 1:
            break
        time.sleep(0.05)
    check(f"{label}: hunk sizes are the loaded sizes",
          fields[0] == "OK" and fields[2::2] == [str(len(CODE)), str(len(DATA)), str(BSS_SIZE)], repr(fields))
    if len(fields) == 7:
        for index, expected in enumerate((CODE, DATA, bytes(BSS_SIZE))):
            reply = ipc.request(f"READ_MEM_BLOCK\t0x{fields[1 + 2 * index]}\t{len(expected)}")
            check(f"{label}: hunk {index} holds the program", reply == "OK\t" + expected.hex(), reply)


def run(binary, work, label, model, options, tests):
    home = os.path.join(work, label)
    env = dict(os.environ)
    env.update({"HOME": home, "XDG_RUNTIME_DIR": home, "XDG_CONFIG_HOME": os.path.join(home, "config"),
                "XDG_DATA_HOME": os.path.join(home, "data"), "AMIBERRY_HOME_DIR": os.path.join(home, "home"),
                "LOCALAPPDATA": os.path.join(home, "local"), "APPDATA": os.path.join(home, "roaming"),
                **HEADLESS_SDL_ENV})
    env.pop("AMIBERRY_CONFIG_DIR", None)
    os.makedirs(home)
    emu = Emulator(binary, env, model=model, options=options, log_file=os.path.join(home, "amiberry.log"))
    try:
        ipc = Connection(emu.endpoint, 30)
        try:
            if "cpu_threaded=true" in options:
                reply = ipc.request("SETTINGS_GET_ACTIVE\tcpu_threaded")
                check(f"{label}: the CPU has its own thread", reply == "OK\tcpu_threaded=true", reply)
            tests(ipc)
            check(f"{label}: still answering", ipc.request("PING") == "OK\tPONG" and emu.proc.poll() is None)
        finally:
            ipc.close()
    finally:
        emu.kill()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    binary = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="amiberry-ipc-memory-", ignore_cleanup_errors=True) as work:
        def aros(ipc):
            booted_aros_tests(ipc)
            # Nothing else may change the memory under test.
            check("PAUSE", ipc.request("PAUSE") == "OK")
            block_tests(ipc)
            malformed_tests(ipc)
            bank_tests(ipc)
            limit_tests(ipc)

        run(binary, work, "aros", "A500", ["chipmem_size=4"], aros)

        rom = os.path.join(work, "synthetic.rom")
        with open(rom, "wb") as f:
            # Interrupts off, then count in RAM for ever.
            f.write(rom_image(words(0x46fc, 0x2700, 0x52b9, 0, 0x8004, 0x60f8)))

        def fake(ipc):
            fake_process_tests(ipc)
            before = peek(ipc, 0x8004, 4)
            time.sleep(0.1)
            check("the guest still runs", peek(ipc, 0x8004, 4) != before)

        run(binary, work, "threaded", "A1200",
            [f"kickstart_rom_file={rom}", "cpu_model=68020", "fpu_model=0", *FASTEST_THREADED], fake)

        kickstart = os.environ.get("AMIBERRY_TEST_KICKSTART")
        if not kickstart:
            print("skip Kickstart process tests (AMIBERRY_TEST_KICKSTART is not set)", flush=True)
        else:
            drive = os.path.join(work, "drive")
            os.makedirs(os.path.join(drive, "s"))
            with open(os.path.join(drive, "busy"), "wb") as f:
                f.write(hunk_program())
            with open(os.path.join(drive, "s", "startup-sequence"), "wb") as f:
                f.write(b"busy\n")
            copy = os.path.join(work, "kickstart.rom")
            shutil.copy(kickstart, copy)
            boot = [f"kickstart_rom_file={copy}", f"filesystem2=rw,DH0:Work:{drive},0"]
            run(binary, work, "kickstart", "A1200", boot, lambda ipc: kickstart_tests(ipc, "Kickstart"))
            run(binary, work, "kickstart-threaded", "A1200", boot + FASTEST_THREADED,
                lambda ipc: kickstart_tests(ipc, "Kickstart, CPU thread"))

    if failures:
        sys.exit(f"{len(failures)} memory check(s) failed: {failures[:10]}")
    print("All IPC memory checks passed")


if __name__ == "__main__":
    main()
