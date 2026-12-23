# GDB remote debugging

Amiberry can expose the emulated 68k CPU to a GDB client through the GDB
remote serial protocol. The server is part of the built-in debugger and is off
by default. It comes from WinUAE.

## Enabling the server

In the settings window, open the Miscellaneous panel, tick **GDB server** and
set the **Port**. Save the configuration to keep the setting. While the
emulation runs, the panel shows whether the server is listening, has a client,
or could not open the port. A change made while the emulation runs applies when
it resumes. The native macOS, iOS, Android and Windows apps have no such
control; use the configuration options below there.

In a `.uae` configuration the same settings are:

```ini
debugging_features=gdbserver
gdb_port=2345
```

or on the command line:

```sh
amiberry -s debugging_features=gdbserver -s gdb_port=2345
```

A controller can also switch the server on and off while Amiberry runs, over
IPC (see [IPC](#ipc)). That needs no settings window and no restart:

```text
GDB_SERVER_ENABLE 2345
GDB_SERVER_STATUS
```

Like the checkbox, this changes the running preference only; save the
configuration to keep it.

`gdb_port` defaults to 2345. Amiberry logs
`WinUAE GDB: listening on 127.0.0.1:<port>` when the server starts.

The standalone application and libretro core build the server when both
`DEBUGGER` and `GDBSERVER` are defined. Both call `gdb_server_poll()` from
`handle_events()`, so the server never accesses emulated state from a socket
thread.

While the server is enabled, the CPU emulation runs on the main thread
instead of a CPU thread of its own (see [Multi-threaded CPU](cpu-threading.md)).
Enabling it at run time restarts the CPU loop that way before the server
listens.

The server listens on `127.0.0.1` only and accepts one client at a time. It is
unauthenticated: any local process that connects gets full control of the
guest. When it is enabled but no client is attached, the only cost is a
non-blocking `accept()` once per frame; nothing traces the CPU.

## Connecting

Use any GDB that supports m68k, for example `m68k-elf-gdb`, `m68k-amigaos-gdb`
or `gdb-multiarch`:

```text
(gdb) set endian big
(gdb) set architecture m68k
(gdb) target remote 127.0.0.1:2345
```

`gdb-multiarch` needs `set endian big` when no m68k executable is loaded;
otherwise it shows every register byte-swapped.

The CPU stops at the next debugger boundary when a client attaches. If the
emulator is paused in Amiberry, unpause it first, because the CPU has to run to
reach that boundary. While the CPU is stopped, the Amiberry window does not
update.

## What is supported

- The 18 integer registers (D0-D7, A0-A7, SR, PC), read and write. GDB also
  lists the FPU registers for m68k; they read as `<unavailable>`.
- Reads of RAM and ROM, and writes to RAM. ROM writes fail.
- Custom chip registers at `$DFF000-$DFF1FF`: reads return Amiberry's saved
  register snapshot, and aligned word writes use the debugger's hardware write
  path. Other I/O areas are not accessible.
- Single step, PC breakpoints and CPU data watchpoints (`watch`, `rwatch`,
  `awatch`), using the built-in debugger's breakpoint and memwatch tables.
- Range stepping (`vCont;r`): execution continues until the PC leaves the
  range. At least one instruction runs; an empty range single-steps.
- The memory map (`info mem`), listing RAM and ROM regions.

Memory addresses are physical; guest MMU translation is not applied. A
watchpoint range must end at or below the watch limit: `$01000000` with
24-bit addressing, `$7FFF0000` otherwise. GDB data watchpoints, `watch
range`, and `dma-watch` spans are at most 64 KiB long; `watch add` accepts
sizes of 1, 2, or 4 bytes only. Watchpoints are unavailable while the
debugger's MMU mode is enabled.

Because the target provides a memory map, GDB refuses to access addresses
outside the listed RAM and ROM regions. To read custom chip registers, allow
access to unlisted regions first:

```text
(gdb) set mem inaccessible-by-default off
(gdb) x/2xh 0xdff004
```

## Monitor commands

Amiberry-specific operations use GDB `monitor` (`qRcmd`) commands. Replies are
hex-encoded text, usually JSON. Numeric arguments are hexadecimal unless a
command says otherwise. Commands require a stopped CPU except `capabilities`,
`execution-status`, and `input` commands. Input events and frame-scheduled
input sequences may be submitted while the guest runs.

- `monitor capabilities` lists commands available in the current build and
  configuration. `monitor execution-status` reports CPU, host-pause, frame,
  beam and cycle state without stopping the guest.
- `monitor disasm ADDRESS DECIMAL-COUNT` disassembles 1–100 instructions.
  `monitor screenshot NATIVE-HOST-PATH` writes a PNG without changing
  screenshot preferences or showing a status-line message.
- `monitor memory-map` returns the debugger memory map as JSON. `monitor
  memory-check ADDRESS LENGTH` checks that a physical RAM range is writable
  and reports whether it is chip or fast RAM.
- `monitor process-break name NAME` or `process-break address TASK` arms a
  one-shot stop at an AmigaDOS program entry. `process-break status` and
  `process-break clear` inspect or cancel it.
- `monitor tasks` returns the current, ready and waiting Exec tasks in `tasks`;
  its `truncated` flag is true if the reply reached the remote packet limit.
  `monitor segments [PROCESS]` reports loaded AmigaDOS segments. `monitor
  history on|off` and `history read COUNT` use the existing debugger history;
  history replies may set `truncated`. `monitor condition add`, `condition
  list`, `condition remove`, and `step-over` use the existing breakpoint and
  trace controls.
- `monitor exception-mask MASK` chooses CPU exception vectors; `monitor
  exception` reports the selected exception with its pre-frame register
  snapshot.
- `monitor dma-watch add ADDRESS LENGTH MODE MASK`, `dma-watch list`, and
  `dma-watch remove ID` manage DMA watches. `monitor watch add` and `watch
  range` create CPU/DMA watch predicates; `watch list`, `watch remove`,
  `watch events`, `watch last`, and `watch clear-events` inspect them.
- `monitor guest-output on|off|read|clear` captures uaelib function 86 debug
  messages. It retains bounded payload and record counts.
- `monitor checkpoint save NATIVE-HOST-PATH` saves at the next frame start,
  then stops. `monitor checkpoint restore NATIVE-HOST-PATH` follows the
  normal reset/restore lifecycle and keeps the client connection. Restore
  clears remote breakpoints, watches, conditions, exception selection,
  entry/range state, history recording, the watch event log, captured
  output, and held input.
- `monitor input event KIND PORT CODE VALUE` injects keyboard, relative mouse,
  or joystick input through the shared input handlers. `monitor input
  sequence` accepts frame-delayed events; `input status` and `input release`
  inspect or cancel the sequence.

`monitor capabilities` is the authoritative command list. It omits commands
that are unavailable in the active build or configuration.

## IPC

`GDB_SERVER_STATUS`, `GDB_SERVER_ENABLE [port]` and `GDB_SERVER_DISABLE` turn
the server on and off and report whether it is listening and has a client.
Poll `GDB_SERVER_STATUS` for `listening=1` after enabling, because the
listener opens on the next server poll. `GDB_SERVER_DISABLE` disconnects an
attached client and resumes the emulation. If the port is taken,
`GDB_SERVER_STATUS` shows `listening=0` and an `error=` field. The commands
are in `docs/ipc.md`.

The same monitor text is available on the IPC socket as `MONITOR`, without a
GDB client. The command, the stop behaviour, and the ownership rule are
described in `docs/ipc.md`. IPC refuses `step-over` and `checkpoint` and names
`DEBUG_STEP_OVER`, `SAVESTATE`, and `LOADSTATE` (saving state requires resuming
or pausing first if the debugger has the CPU stopped). A GDB connection is
refused
while IPC holds monitor state, and IPC will not change that state while a GDB
client is connected.

## Detaching

`detach`, or closing the client, resumes the emulation and removes the
breakpoints and watchpoints that the client set, along with monitor
conditions, exception selection, entry state, history recording, the watch
event log, captured output, and held input. Breakpoints and watchpoints set
from Amiberry's own debugger stay in place. A hard reset of the emulated
machine closes the connection.

## Quitting while stopped

A state file describes the machine at the start of a frame, so every save is
taken there. If Amiberry quits while a client holds the CPU stopped and
`statefile_quit` is set, the emulation leaves the stop, runs the rest of the
current frame and writes the file at the next frame start. The saved CPU and
memory state is then up to one frame later than the state the client last
read. The same applies to a stop in Amiberry's own debugger.

To keep a state that matches what the client shows, use `monitor checkpoint
save` before quitting: it stops again right after the save, so the registers
and memory read afterwards are the ones in the file.
