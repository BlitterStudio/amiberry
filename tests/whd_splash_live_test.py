#!/usr/bin/env python3
"""Behavioral test for the WHDLoad splash phase under a fixed crop.

A headless AROS machine that boots from the WHDBooter's temporary directory
runs a small program in the loader's place: it clears the interrupts before
any slave is open, opens a slave, and takes the machine over. The presented
crop is auto crop from the reset until the takeover and the fixed crop after
it, while the preferences keep the fixed crop throughout. WHDLoad itself and
its splash are not involved.

Usage: whd_splash_live_test.py <path-to-amiberry>
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

import ipc_actions_test
from ipc_actions_test import HEADLESS_SDL_ENV, Connection, Emulator, check

FIXED = {"width": 600, "height": 360, "x": 90, "y": 50}


def guest_program():
    """A hunk executable. Each left mouse click starts the next step, and a
    file named after a step tells the host that it is done."""
    code = bytearray()
    labels = {}
    fixups = []

    def words(*values):
        for value in values:
            code.extend(struct.pack(">H", value))

    def pc_relative(label):
        fixups.append((len(code), label))
        words(0)

    def mark(name):
        words(0x41FA)                       # lea name(pc),a0
        pc_relative(name)
        words(0x6100)                       # bsr mark
        pc_relative("mark")

    words(0x2C78, 0x0004)                   # movea.l 4.w,a6
    words(0x43FA)                           # lea dos(pc),a1
    pc_relative("dos")
    words(0x7000, 0x4EAE, 0xFDD8, 0x2C40)   # OpenLibrary -> a6
    words(0x4BF9, 0x00DF, 0xF000)           # lea $dff000,a5
    mark("ready")
    words(0x6100)                           # bsr click
    pc_relative("click")
    words(0x362D, 0x001C)                   # move.w intenar(a5),d3
    words(0x3B7C, 0x7FFF, 0x009A)           # move.w #$7fff,intena(a5)
    words(0x0043, 0x8000, 0x3B43, 0x009A)   # and put it back
    mark("cleared")
    words(0x6100)
    pc_relative("click")
    words(0x41FA)                           # lea slave(pc),a0
    pc_relative("slave")
    words(0x2208, 0x243C, 0x0000, 0x03ED)   # d1 = name, d2 = MODE_OLDFILE
    words(0x4EAE, 0xFFE2, 0x2200, 0x6704, 0x4EAE, 0xFFDC)   # Open, Close
    mark("opened")
    words(0x6100)
    pc_relative("click")
    words(0x3B7C, 0x7FFF, 0x009A)           # move.w #$7fff,intena(a5)
    words(0x3B7C, 0x7FFF, 0x0096)           # move.w #$7fff,dmacon(a5)
    words(0x60FE)                           # bra.s *

    labels["click"] = len(code)
    for wait in (0x66F6, 0x67F6):           # until pressed, then released
        words(0x0839, 0x0006, 0x00BF, 0xE001, wait)
    words(0x4E75)

    labels["mark"] = len(code)
    words(0x2208, 0x243C, 0x0000, 0x03EE)   # d1 = a0, d2 = MODE_NEWFILE
    words(0x4EAE, 0xFFE2, 0x2200, 0x6704, 0x4EAE, 0xFFDC)
    words(0x4E75)

    for label, text in (("dos", "dos.library"), ("slave", "DH0:Probe.slave"),
                        ("ready", "DH0:ready"), ("cleared", "DH0:cleared"),
                        ("opened", "DH0:opened")):
        labels[label] = len(code)
        code.extend(text.encode() + b"\0")
    for at, label in fixups:
        code[at:at + 2] = struct.pack(">h", labels[label] - at)
    code.extend(b"\0" * (-len(code) % 4))

    longs = len(code) // 4
    return (struct.pack(">6I", 0x3F3, 0, 1, 0, 0, longs) + struct.pack(">2I", 0x3E9, longs)
            + bytes(code) + struct.pack(">I", 0x3F2))


def machine(boot, *extra):
    return ("chipmem_size=2", "filesystem2=rw,DH0:DH0:" + boot + ",10",
            "amiberry.gfx_auto_crop=false", "amiberry.gfx_manual_crop=true",
            "amiberry.gfx_manual_crop_width=%d" % FIXED["width"],
            "amiberry.gfx_manual_crop_height=%d" % FIXED["height"],
            "amiberry.gfx_horizontal_offset=%d" % FIXED["x"],
            "amiberry.gfx_vertical_offset=%d" % FIXED["y"]) + extra


class Machine:
    def __init__(self, binary, env, work, boot, *extra):
        self.boot = boot
        self.shot = os.path.join(work, "presented.png")
        self.log = os.path.join(work, "amiberry.log")
        self.clear_marks()
        self.emu = Emulator(binary, env, options=machine(boot, *extra), log_file=self.log)
        self.control = Connection(self.emu.endpoint, 30)

    def clear_marks(self):
        for name in ("ready", "cleared", "opened"):
            path = os.path.join(self.boot, name)
            if os.path.exists(path):
                os.remove(path)

    def request(self, line):
        reply = self.control.request(line)
        if not reply.startswith("OK"):
            check(line, False, reply)
        return reply

    def presented(self):
        """The part of the Amiga picture that is shown."""
        fields = dict(field.split("=", 1) for field in
                      self.request("SCREENSHOT\t" + self.shot + "\tACTIONABLE").split("\t")[1:]
                      if "=" in field)
        return {"width": int(fields["source_width"]), "height": int(fields["source_height"]),
                "x": int(fields["source_x"]), "y": int(fields["source_y"])}

    def settles_on(self, expected, timeout=10):
        deadline = time.monotonic() + timeout
        while True:
            shown = self.presented()
            if shown == expected or time.monotonic() > deadline:
                return shown == expected, str(shown)
            time.sleep(0.2)

    def stays_auto(self, step):
        time.sleep(1)
        shown = self.presented()
        check(step + ": auto crop is presented", shown != FIXED, str(shown))

    def is_fixed(self, step, expected=FIXED):
        ok, shown = self.settles_on(expected)
        check(step + ": the fixed crop is presented", ok, shown)

    def wait_mark(self, name, timeout=60):
        deadline = time.monotonic() + timeout
        path = os.path.join(self.boot, name)
        while not os.path.exists(path) and time.monotonic() < deadline:
            time.sleep(0.2)
        check("the guest reached '%s'" % name, os.path.exists(path))

    def click(self):
        self.request("SEND_MOUSE\t0\t0\t1")
        time.sleep(0.5)
        self.request("SEND_MOUSE\t0\t0\t0")
        time.sleep(0.5)

    def reset(self):
        self.clear_marks()
        self.request("RESET\tHARD")
        self.wait_mark("ready")

    def logged(self, text):
        with open(self.log, encoding="utf-8", errors="replace") as log:
            return text in log.read()

    def close(self):
        self.control.close()
        self.emu.kill()


def check_takeover(binary, env, work, boot):
    amiga = Machine(binary, env, work, boot)
    try:
        amiga.wait_mark("ready")
        amiga.stays_auto("boot")
        check("the preferences keep the fixed crop",
              amiga.request("GET_CONFIG\tgfx_manual_crop") == "OK\ttrue"
              and amiga.request("GET_CONFIG\tgfx_auto_crop") == "OK\tfalse"
              and amiga.request("GET_CONFIG\tgfx_vertical_offset") == "OK\t%d" % FIXED["y"])
        saved = os.path.join(work, "during.uae")
        amiga.request("SAVE_CONFIG\t" + saved)
        with open(saved) as config:
            lines = config.read().splitlines()
        check("a configuration saved now has the fixed crop",
              "amiberry.gfx_manual_crop=true" in lines
              and "amiberry.gfx_vertical_offset=%d" % FIXED["y"] in lines
              and "amiberry.gfx_auto_crop=true" not in lines)

        amiga.click()
        amiga.wait_mark("cleared")
        amiga.stays_auto("interrupts cleared before a slave is open")
        amiga.click()
        amiga.wait_mark("opened")
        amiga.stays_auto("slave open")
        amiga.click()
        amiga.is_fixed("takeover")
        check("the takeover is logged", amiga.logged("the machine was taken over"))

        amiga.reset()
        amiga.stays_auto("after a reset")
        amiga.request("SET_CONFIG\tgfx_vertical_offset\t60")
        amiga.is_fixed("offset changed by the user", dict(FIXED, y=60))
        amiga.request("SET_CONFIG\tgfx_vertical_offset\t%d" % FIXED["y"])
        amiga.is_fixed("and changed back")

        amiga.reset()
        amiga.stays_auto("another reset")
        state = os.path.join(work, "during.uss")
        amiga.request("SAVESTATE\t" + state + "\t" + os.path.join(work, "state.uae"))
        time.sleep(2)
        amiga.request("LOADSTATE\t" + state)
        amiga.is_fixed("statefile loaded")
    finally:
        amiga.close()


def check_unaffected(binary, env, work, boot, label, *extra):
    amiga = Machine(binary, env, work, boot, *extra)
    try:
        amiga.wait_mark("ready")
        amiga.is_fixed(label)
        check(label + ": no splash phase", not amiga.logged("WHDBooter - Splash"))
    finally:
        amiga.close()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    binary = sys.argv[1]
    work = tempfile.mkdtemp(prefix="amiberry-whd-splash-")
    env = dict(os.environ)
    env.update({"HOME": work, "XDG_RUNTIME_DIR": work, "XDG_CONFIG_HOME": os.path.join(work, "config"),
                "XDG_DATA_HOME": os.path.join(work, "data"), "AMIBERRY_HOME_DIR": os.path.join(work, "home"),
                "LOCALAPPDATA": os.path.join(work, "local"), "APPDATA": os.path.join(work, "roaming"),
                **HEADLESS_SDL_ENV})
    env.pop("AMIBERRY_CONFIG_DIR", None)

    paths = subprocess.run([binary, "--dump-paths"], env=env, capture_output=True, text=True,
                           check=True).stdout
    values = dict(line.split("=", 1) for line in paths.splitlines() if "=" in line)
    if values.get("portable_mode") == "1":
        print("skipped: a portable install keeps WHDBoot in its own tree")
        return 0
    boot = os.path.join(values["whdboot_path"], "tmp")
    if not boot.startswith(work):
        sys.exit("WHDBoot path escaped the scratch directory: " + boot)
    elsewhere = os.path.join(work, "harddrive")
    for directory in (boot, elsewhere):
        os.makedirs(os.path.join(directory, "s"), exist_ok=True)
        with open(os.path.join(directory, "s", "startup-sequence"), "w", newline="\n") as out:
            out.write("probe\n")
        with open(os.path.join(directory, "probe"), "wb") as out:
            out.write(guest_program())
        os.chmod(os.path.join(directory, "probe"), 0o755)
        with open(os.path.join(directory, "Probe.slave"), "wb") as out:
            out.write(b"not-really-a-slave")

    check_takeover(binary, env, work, boot)
    check_unaffected(binary, env, work, elsewhere, "a machine WHDBooter did not build")
    check_unaffected(binary, env, work, boot, "splash switched off", "whdload_showsplash=false")

    if not ipc_actions_test.failures:
        shutil.rmtree(work, ignore_errors=True)
    return 1 if ipc_actions_test.failures else 0


if __name__ == "__main__":
    sys.exit(main())
