"""Absolute IPC jumps must update the virtual driver without moving JOY0DAT."""
import json
import os
from pathlib import Path
import sys
import tempfile
import time

from fpu_jit_loads_live_test import make_rom
from ipc_actions_test import Connection, Emulator, HEADLESS_SDL_ENV


def wait_frames(ipc, count):
    def frame():
        return json.loads(request(ipc, "MONITOR\texecution-status")[0])["frame"]

    end = frame() + count
    deadline = time.monotonic() + 10
    while frame() < end:
        if time.monotonic() >= deadline:
            raise AssertionError("guest frames stopped")
        time.sleep(.01)


def request(ipc, command):
    reply = ipc.request(command).split("\t")
    if reply[0] != "OK":
        raise AssertionError(reply)
    return reply[1:]


def sample(ipc, command):
    reply = request(ipc, command)
    if command.startswith("SEND_MOUSE_ABS_GUARDED") and "applied=true" not in reply:
        raise AssertionError(reply)
    # Allow the hardware counters to consume any queued relative motion.
    wait_frames(ipc, 4)
    # MH_ABSX/Y in RTAREA_MOUSEHACK and the chipset mouse counters.
    position = int(request(ipc, "READ_MEM\t0xf07e28\t4")[0])
    counters = int(request(ipc, "READ_MEM\t0xdff00a\t2")[0])
    return position >> 16, position & 0xffff, counters


def run(binary, work):
    # Minimal filesys.asm mousehack_task: register the shared data area,
    # announce the driver, then keep it awake via RTAREA_INTREQ + 3.
    rom = work / "mouse.rom"
    rom.write_bytes(make_rom(bytes.fromhex(
        "203c 00f0 7e00 7205 4eb9 00f0 ff38 "  # D0=buffer, D1=5, JSR
        "7200 4eb9 00f0 ff38 "                 # D1=0, JSR
        "13fc 0001 00f0 ffff 60f6")))          # MOVE.B #1,...; BRA.S
    env = dict(os.environ, HOME=str(work), XDG_RUNTIME_DIR=str(work),
               XDG_CONFIG_HOME=str(work), XDG_DATA_HOME=str(work),
               AMIBERRY_HOME_DIR=str(work), **HEADLESS_SDL_ENV)
    emu = Emulator(binary, env, model="A1200", options=(
        f"kickstart_rom_file={rom}", "absolute_mouse=mousehack", "cachesize=0",
        "cpu_speed=max", "cpu_cycle_exact=false", "cpu_memory_cycle_exact=false"))
    try:
        ipc = Connection(emu.endpoint)
        try:
            # mousehack_wakeup starts a 100-frame activation countdown.
            wait_frames(ipc, 101)
            state = dict(field.split("=", 1) for field in request(ipc, "GET_GUI_AUTOMATION_STATE"))
            guard = "\t".join(state[k] for k in (
                "runtime_id", "geometry_revision", "monitor_id", "input_config_revision"))
            start = sample(ipc, "SEND_MOUSE_ABS\t200\t200\t0")
            end = sample(ipc, "SEND_MOUSE_ABS_GUARDED\t240\t220\t0\t" + guard)
            back = sample(ipc, "SEND_MOUSE_ABS\t200\t200\t0")
            if not (end[0] > start[0] and end[1] > start[1] and back[:2] == start[:2]):
                raise AssertionError(f"absolute positions: {start}, {end}, {back}")
            if not start[2] == end[2] == back[2]:
                raise AssertionError(f"JOY0DAT changed: {start[2]:04x}, {end[2]:04x}, {back[2]:04x}")
            request(ipc, "QUIT")
            if emu.proc.wait(10):
                raise AssertionError("emulator failed to shut down")
        finally:
            ipc.close()
    finally:
        emu.kill()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        run(sys.argv[1], Path(directory))
