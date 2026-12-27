#!/usr/bin/env python3
"""Behavioral test for the WHDLoad game database's custom controls.

A headless emulator with one gamepad (tests/virtual_pad_preload.c) plays a
game whose database entry maps the pad, on a port that held the mouse
before: the mapping must reach the pad, the ports must keep it across a
reset and a replug on another device path, and the next game must not inherit
it. A game's own configuration wins over the database for the controls it
names, and only for those. Controls that wait for the port's joystick, here
the on-screen one in a second emulator, are taken back as well.

Usage: whdload_custom_controls_test.py <path-to-amiberry> <virtual-pad.so>
"""

import json
import os
import subprocess
import sys
import tempfile
import time

import ipc_actions_test
from ipc_actions_test import HEADLESS_SDL_ENV, Connection, Emulator, check


def game(name, controls):
    entry = {"filename": name, "name": name, "subpath": name, "slave_count": 1,
             "slave_default": name + ".slave", "slave_libraries": False,
             "slaves": [{"filename": name + ".slave", "datapath": ""}],
             "hardware": {"primary_control": "joystick", "port0": "joy", "port1": "joy"}}
    if controls:
        entry["custom_controls"] = controls
    return entry


def check_deferred(binary, env, work):
    """A game whose configuration leaves port 1 empty: the database's and the
    configuration's lines wait for the on-screen joystick."""
    emu = Emulator(binary, env, options=("amiberry.onscreen_joystick=true",))
    try:
        control = Connection(emu.endpoint, 30)

        def controls():
            return [control.request("SETTINGS_CUSTOM_CONTROL_GET\t1\tnone\tdp" + direction)
                    for direction in ("left", "right")]

        def insert(name):
            reply = control.request("INSERT_WHDLOAD\t" + os.path.join(work, name))
            check("INSERT_WHDLOAD " + name, reply.startswith("OK"), reply)
            time.sleep(2)

        # The configuration to leave the game with: the machine as it started,
        # naming no custom controls.
        base = os.path.join(work, "base.uae")
        control.request("SAVE_CONFIG\t" + base)
        with open(base) as saved:
            lines = [line for line in saved if "_amiberry_custom_" not in line]
        with open(base, "w") as out:
            out.writelines(lines)

        insert("PadLater")
        waiting = controls()
        check("waiting: port 1 has no joystick", all(reply.startswith("ERROR") for reply in waiting),
              waiting[0])
        # A new window assigns the on-screen joystick to port 1.
        for _ in range(2):
            control.request("TOGGLE_FULLSCREEN")
            time.sleep(2)
        left, right = controls()
        check("on-screen joystick: D-pad left is Space", left.startswith("OK\tdpleft=Space\t"), left)
        check("on-screen joystick: D-pad right is Return", right.startswith("OK\tdpright=Return\t"), right)
        # Not another game: building one would restart the input devices,
        # which forgets the on-screen joystick.
        reply = control.request("LOAD_CONFIG\t" + base)
        check("LOAD_CONFIG", reply.startswith("OK"), reply)
        time.sleep(2)
        left, right = controls()
        check("next content: the on-screen joystick's D-pad left is the default",
              left.startswith("OK\tdpleft=\t"), left)
        check("next content: the game configuration's own line stays",
              right.startswith("OK\tdpright=Return\t"), right)
        control.close()
    finally:
        emu.kill()


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    binary, preload = sys.argv[1], sys.argv[2]
    work = tempfile.mkdtemp(prefix="amiberry-whd-controls-")
    env = dict(os.environ)
    env.update({"HOME": work, "XDG_RUNTIME_DIR": work, "XDG_CONFIG_HOME": os.path.join(work, "config"),
                "XDG_DATA_HOME": os.path.join(work, "data"), "AMIBERRY_HOME_DIR": os.path.join(work, "home"),
                **HEADLESS_SDL_ENV})
    env.pop("AMIBERRY_CONFIG_DIR", None)

    paths = subprocess.run([binary, "--dump-paths"], env=env, capture_output=True, text=True,
                           check=True).stdout
    values = dict(line.split("=", 1) for line in paths.splitlines() if "=" in line)
    if values.get("portable_mode") == "1":
        print("skipped: a portable install keeps WHDBoot in its own tree")
        return 0
    whdboot = values["whdboot_path"]
    if not whdboot.startswith(work):
        sys.exit("WHDBoot path escaped the scratch directory: " + whdboot)
    os.makedirs(os.path.join(whdboot, "game-data"), exist_ok=True)
    database = {"schema_version": 2, "generated": "2999-01-01T00:00:00Z", "games": [
        game("PadKeys", ["joyport1_amiberry_custom_none_dpleft=Space"]),
        game("PadOwn", ["joyport1_amiberry_custom_none_dpleft=Space",
                        "joyport1_amiberry_custom_none_dpright=Space"]),
        game("PadPlain", []),
        game("PadLater", ["joyport1_amiberry_custom_none_dpleft=Space"]),
    ]}
    with open(os.path.join(whdboot, "game-data", "whdload_db.json"), "w") as out:
        json.dump(database, out)
    # A directory with its slave stands in for the archive.
    for name in ("PadKeys", "PadOwn", "PadPlain", "PadLater"):
        os.makedirs(os.path.join(work, name))
        with open(os.path.join(work, name, name + ".slave"), "wb") as out:
            out.write(b"not-really-a-slave")
    os.makedirs(values["config_path"], exist_ok=True)
    with open(os.path.join(values["config_path"], "PadOwn.uae"), "w") as out:
        out.write("joyport0=none\njoyport1=joy0\njoyportname1=JOY0\n"
                  "joyport1_amiberry_custom_none_dpright=Return\n")
    with open(os.path.join(values["config_path"], "PadLater.uae"), "w") as out:
        out.write("joyport0=none\njoyport1=none\namiberry.onscreen_joystick=true\n"
                  "joyport1_amiberry_custom_none_dpright=Return\n")

    env["LD_PRELOAD"] = preload
    replug = env["VIRTUAL_PAD_REPLUG"] = os.path.join(work, "replug")
    emu = Emulator(binary, env, options=("joyport0=none", "joyport1=mouse"))
    try:
        control = Connection(emu.endpoint, 30)

        def expect(step, mapping, direction="left"):
            port = control.request("SETTINGS_GET\tjoyport1")
            check(step + ": the pad is on port 1", port == "OK\tjoyport1=joy0", port)
            reply = control.request("SETTINGS_CUSTOM_CONTROL_GET\t1\tnone\tdp" + direction)
            check(step + ": D-pad " + direction + " is " + (mapping or "the default"),
                  reply.startswith("OK\tdp" + direction + "=" + mapping + "\t"), reply)

        def play(name):
            reply = control.request("INSERT_WHDLOAD\t" + os.path.join(work, name))
            check("INSERT_WHDLOAD " + name, reply.startswith("OK"), reply)
            control.request("RESET\tHARD")
            time.sleep(3)

        play("PadKeys")
        expect("game with controls", "Space")
        control.request("RESET\tHARD")
        time.sleep(3)
        expect("after a reset", "Space")
        open(replug, "w").close()
        time.sleep(3)
        check("the pad was replugged", "REMOVED" in emu.text() and not os.path.exists(replug))
        expect("after a replug", "Space")
        play("PadPlain")
        expect("next game", "")
        # Last: a configuration this small replaces the machine, and the
        # emulator does not survive building another game over it.
        play("PadOwn")
        expect("own configuration", "Space")
        expect("own configuration", "Return", "right")
        control.close()
    finally:
        emu.kill()
    check_deferred(binary, env, work)
    return 1 if ipc_actions_test.failures else 0


if __name__ == "__main__":
    sys.exit(main())
