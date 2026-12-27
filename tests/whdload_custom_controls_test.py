#!/usr/bin/env python3
"""Behavioral test for the WHDLoad game database's custom controls.

A headless emulator with one gamepad (tests/virtual_pad_preload.c) plays a
game whose database entry maps the pad, on a port that held the mouse
before: the mapping must reach the pad, the ports must keep it across a
reset and a replug on another device path, and the next game must not inherit
it. A game's own configuration wins over the database for the controls it
names, and only for those.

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
    ]}
    with open(os.path.join(whdboot, "game-data", "whdload_db.json"), "w") as out:
        json.dump(database, out)
    # A directory with its slave stands in for the archive.
    for name in ("PadKeys", "PadOwn", "PadPlain"):
        os.makedirs(os.path.join(work, name))
        with open(os.path.join(work, name, name + ".slave"), "wb") as out:
            out.write(b"not-really-a-slave")
    os.makedirs(values["config_path"], exist_ok=True)
    with open(os.path.join(values["config_path"], "PadOwn.uae"), "w") as out:
        out.write("joyport0=none\njoyport1=joy0\njoyportname1=JOY0\n"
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
    return 1 if ipc_actions_test.failures else 0


if __name__ == "__main__":
    sys.exit(main())
