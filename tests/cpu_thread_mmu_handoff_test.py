#!/usr/bin/env python3
"""Behavioral regression test for CPU-thread switches with an active 68030 MMU."""

import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

from ipc_actions_test import Connection as IpcConnection, HEADLESS_SDL_ENV


ROM_CODE = Path(__file__).resolve().parent / "data/mmu030/cpu_thread_handoff.bin"
ROM_SIZE = 512 * 1024
LOOP_START = 0x80030000
LOOP_SIZE = 10


def make_rom(path):
    rom = bytearray(ROM_CODE.read_bytes())
    rom.extend(bytes(ROM_SIZE - len(rom)))
    checksum = 0
    for (value,) in struct.iter_unpack(">I", rom):
        checksum += value
        checksum = (checksum & 0xFFFFFFFF) + (checksum >> 32)
    struct.pack_into(">I", rom, ROM_SIZE - 4, ~checksum & 0xFFFFFFFF)
    path.write_bytes(rom)


class Connection(IpcConnection):
    def request(self, line):
        fields = super().request(line).split("\t")
        if not fields or fields[0] != "OK":
            raise RuntimeError(f"IPC command failed: {fields}")
        return fields

    def cpu_regs(self):
        reply = "\t".join(self.request("GET_CPU_REGS"))
        d1 = re.search(r"\bD1=([0-9A-Fa-f]{8})\b", reply)
        pc = re.search(r"\bPC=([0-9A-Fa-f]{8})\b", reply)
        if not d1 or not pc:
            raise RuntimeError(f"GET_CPU_REGS response missing D1 or PC: {reply}")
        return int(d1.group(1), 16), int(pc.group(1), 16)


def wait_for(predicate, timeout, description):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(0.05)
    raise RuntimeError(f"Timed out waiting for {description}")


def wait_for_cpu_text(output, text, count, timeout):
    return wait_for(lambda: "".join(output).count(text) >= count, timeout, repr(text))


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    binary = str(Path(sys.argv[1]).resolve())
    work = Path(tempfile.mkdtemp(prefix="amiberry-cpu-thread-mmu-"))
    output = []
    try:
        rom = work / "handoff.rom"
        make_rom(rom)
        env = dict(os.environ, HOME=str(work), XDG_RUNTIME_DIR=str(work),
                   XDG_CONFIG_HOME=str(work / "config"), XDG_DATA_HOME=str(work / "data"),
                   AMIBERRY_HOME_DIR=str(work / "home"), LOCALAPPDATA=str(work / "local"),
                   APPDATA=str(work / "roaming"), AMIBERRY_CPU_THREAD_DIAGNOSTICS="1",
                   **HEADLESS_SDL_ENV)
        env.pop("AMIBERRY_CONFIG_DIR", None)
        args = [
            binary, "--model", "A3000", "-G", "--log",
            "-s", f"kickstart_rom_file={rom}",
            "-s", "kickstart_ext_rom_file=",
            "-s", "cpu_model=68030",
            "-s", "mmu_model=68030",
            "-s", "fpu_model=0",
            "-s", "cachesize=0",
            "-s", "cpu_compatible=false",
            "-s", "cpu_cycle_exact=false",
            "-s", "cpu_memory_cycle_exact=false",
            "-s", "cpu_speed=max",
            "-s", "cpu_threaded=true",
            "-s", "fastmem_size=64",
        ]
        process = subprocess.Popen(args, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        threading.Thread(
            target=lambda: [output.append(line.decode(errors="replace")) for line in process.stdout],
            daemon=True).start()
        endpoint = None
        deadline = time.monotonic() + 30
        while endpoint is None and time.monotonic() < deadline and process.poll() is None:
            for line in list(output):
                match = re.search(r"IPC: Listening on (\S+)", line)
                if match:
                    endpoint = match.group(1)
            time.sleep(0.05)
        if endpoint is None:
            raise RuntimeError("IPC endpoint never appeared:\n" + "".join(output[-40:]))

        control = Connection(endpoint)
        try:
            usable_cpus = wait_for(
                lambda: (match.group(1) if (match := re.search(
                    r"CPU thread: (\d+) usable host CPU", "".join(output))) else None),
                5, "usable CPU count")
            if int(usable_cpus) < 2:
                control.request("QUIT")
                process.wait(10)
                print("SKIP 68030 MMU CPU-thread handoff: fewer than two usable host CPUs")
                return

            wait_for(
                lambda: (pair if LOOP_START <= (pair := control.cpu_regs())[1] < LOOP_START + LOOP_SIZE
                         else None),
                10, "ROM to reach translated loop")
            wait_for_cpu_text(output, "CPU emulation runs on the CPU thread.", 1, 5)

            for threaded in (False, True):
                target = "true" if threaded else "false"
                main_before = "".join(output).count("CPU emulation runs on the main thread.")
                worker_before = "".join(output).count("CPU emulation runs on the CPU thread.")
                start_before = "".join(output).count('uae_start_thread "cpu"')
                control.request(f"SETTINGS_SET\tcpu_threaded\t{target}")
                commit = control.request("SETTINGS_COMMIT")
                if not any(field == "apply=live" for field in commit[1:]):
                    raise RuntimeError(f"CPU-thread commit was not live: {commit}")

                if threaded:
                    wait_for_cpu_text(output, "CPU emulation runs on the CPU thread.",
                                      worker_before + 1, 5)
                    wait_for(lambda: "".join(output).count('uae_start_thread "cpu"') >
                             start_before, 5, "CPU worker restart")
                else:
                    wait_for_cpu_text(output, "CPU emulation runs on the main thread.",
                                      main_before + 1, 5)

                before_d1, before_pc = control.cpu_regs()
                time.sleep(0.5)
                after_d1, after_pc = control.cpu_regs()
                if not all(LOOP_START <= pc < LOOP_START + LOOP_SIZE
                           for pc in (before_pc, after_pc)):
                    raise RuntimeError(
                        f"PC left logical loop after cpu_threaded={target} handoff "
                        f"(PCs={before_pc:#x}, {after_pc:#x})")
                if after_d1 == before_d1:
                    regs = "\t".join(control.request("GET_CPU_REGS"))
                    status = "\t".join(control.request("GET_STATUS"))
                    raise RuntimeError(
                        f"CPU stopped after cpu_threaded={target} handoff "
                        f"(D1={before_d1:#x}, {regs}, {status}):\n"
                        + "".join(output[-80:]))
        finally:
            try:
                control.request("QUIT")
            except OSError:
                pass
            control.close()
        process.wait(10)
        if process.returncode != 0:
            raise RuntimeError(f"Amiberry exited with {process.returncode}:\n"
                               + "".join(output[-80:]))
        deadline = time.monotonic() + 1
        while "END DIAGNOSTICS REPORT" not in "".join(output) and time.monotonic() < deadline:
            time.sleep(0.01)
        if "CPU threading: Yes;" not in "".join(output):
            raise RuntimeError("The CPU worker was not active:\n" + "".join(output[-80:]))
        print("68030 MMU CPU-thread handoff behavioral test passed")
    finally:
        if "process" in locals() and process.poll() is None:
            process.kill()
            process.wait()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
