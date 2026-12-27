//
// Unified IPC interface for Amiberry
// Listens on a Unix domain socket (Linux, macOS, FreeBSD) or a named pipe (Windows)
//

#pragma once

#ifdef USE_IPC_SOCKET

#include <string>
#include <vector>
#include <functional>

namespace Amiberry::IPC {

// Command names
constexpr char const* CMD_QUIT = "QUIT";
constexpr char const* CMD_PAUSE = "PAUSE";
constexpr char const* CMD_RESUME = "RESUME";
constexpr char const* CMD_RESET = "RESET";
constexpr char const* CMD_SCREENSHOT = "SCREENSHOT";
constexpr char const* CMD_SAVESTATE = "SAVESTATE";
constexpr char const* CMD_LOADSTATE = "LOADSTATE";
constexpr char const* CMD_DISKSWAP = "DISKSWAP";
constexpr char const* CMD_QUERYDISKSWAP = "QUERYDISKSWAP";
constexpr char const* CMD_INSERTFLOPPY = "INSERTFLOPPY";
constexpr char const* CMD_INSERTCD = "INSERTCD";
constexpr char const* CMD_GET_STATUS = "GET_STATUS";
constexpr char const* CMD_GET_CONFIG = "GET_CONFIG";
constexpr char const* CMD_SET_CONFIG = "SET_CONFIG";
constexpr char const* CMD_LOAD_CONFIG = "LOAD_CONFIG";
constexpr char const* CMD_SAVE_CONFIG = "SAVE_CONFIG";
constexpr char const* CMD_HOST_SETTINGS_LIST = "HOST_SETTINGS_LIST";
constexpr char const* CMD_HOST_SETTINGS_GET = "HOST_SETTINGS_GET";
constexpr char const* CMD_HOST_SETTINGS_SET = "HOST_SETTINGS_SET";
constexpr char const* CMD_HOST_SETTINGS_SAVE = "HOST_SETTINGS_SAVE";
constexpr char const* CMD_SEND_KEY = "SEND_KEY";
constexpr char const* CMD_SET_CLIPBOARD = "SET_CLIPBOARD";
constexpr char const* CMD_GET_CLIPBOARD_STATE = "GET_CLIPBOARD_STATE";
constexpr char const* CMD_READ_MEM = "READ_MEM";
constexpr char const* CMD_WRITE_MEM = "WRITE_MEM";
constexpr char const* CMD_READ_MEM_BLOCK = "READ_MEM_BLOCK";
constexpr char const* CMD_WRITE_MEM_BLOCK = "WRITE_MEM_BLOCK";

constexpr char const* CMD_EJECT_FLOPPY = "EJECT_FLOPPY";
constexpr char const* CMD_EJECT_CD = "EJECT_CD";
constexpr char const* CMD_SET_VOLUME = "SET_VOLUME";
constexpr char const* CMD_GET_VOLUME = "GET_VOLUME";
constexpr char const* CMD_MUTE = "MUTE";
constexpr char const* CMD_UNMUTE = "UNMUTE";
constexpr char const* CMD_TOGGLE_FULLSCREEN = "TOGGLE_FULLSCREEN";
constexpr char const* CMD_OPEN_SETTINGS = "OPEN_SETTINGS";
constexpr char const* CMD_CHOOSE_MEDIA = "CHOOSE_MEDIA";
constexpr char const* CMD_SET_WARP = "SET_WARP";
constexpr char const* CMD_GET_WARP = "GET_WARP";
constexpr char const* CMD_GET_VERSION = "GET_VERSION";
constexpr char const* CMD_LIST_FLOPPIES = "LIST_FLOPPIES";
constexpr char const* CMD_LIST_CONFIGS = "LIST_CONFIGS";
constexpr char const* CMD_FRAME_ADVANCE = "FRAME_ADVANCE";
constexpr char const* CMD_SET_MOUSE_SPEED = "SET_MOUSE_SPEED";
constexpr char const* CMD_SEND_MOUSE = "SEND_MOUSE";
constexpr char const* CMD_SEND_JOYSTICK = "SEND_JOYSTICK";
constexpr char const* CMD_SEND_MOUSE_ABS = "SEND_MOUSE_ABS";
constexpr char const* CMD_GET_GUI_AUTOMATION_STATE = "GET_GUI_AUTOMATION_STATE";
constexpr char const* CMD_SET_GUI_AUTOMATION_CONFIG = "SET_GUI_AUTOMATION_CONFIG";
constexpr char const* CMD_SEND_MOUSE_ABS_GUARDED = "SEND_MOUSE_ABS_GUARDED";
constexpr char const* CMD_RELEASE_MOUSE_BUTTONS = "RELEASE_MOUSE_BUTTONS";
constexpr char const* CMD_PING = "PING";

// Settings edit session (one session owned by the IPC server)
constexpr char const* CMD_SETTINGS_GET = "SETTINGS_GET";
constexpr char const* CMD_SETTINGS_SET = "SETTINGS_SET";
constexpr char const* CMD_SETTINGS_VALIDATE = "SETTINGS_VALIDATE";
constexpr char const* CMD_SETTINGS_COMMIT = "SETTINGS_COMMIT";
constexpr char const* CMD_SETTINGS_RESET_SESSION = "SETTINGS_RESET_SESSION";
constexpr char const* CMD_SETTINGS_GET_ACTIVE = "SETTINGS_GET_ACTIVE";
constexpr char const* CMD_SETTINGS_LIST = "SETTINGS_LIST";
constexpr char const* CMD_SETTINGS_DESCRIBE = "SETTINGS_DESCRIBE";
constexpr char const* CMD_SETTINGS_APPLY = "SETTINGS_APPLY";
constexpr char const* CMD_LIST_MEDIA = "LIST_MEDIA";
constexpr char const* CMD_GET_FOLDER = "GET_FOLDER";
constexpr char const* CMD_SET_FOLDER = "SET_FOLDER";
constexpr char const* CMD_SETTINGS_MOUNTS = "SETTINGS_MOUNTS";
constexpr char const* CMD_SETTINGS_MOUNT_ADD = "SETTINGS_MOUNT_ADD";
constexpr char const* CMD_SETTINGS_MOUNT_REPLACE = "SETTINGS_MOUNT_REPLACE";
constexpr char const* CMD_SETTINGS_MOUNT_REMOVE = "SETTINGS_MOUNT_REMOVE";
constexpr char const* CMD_SETTINGS_BOARDS = "SETTINGS_BOARDS";
constexpr char const* CMD_SETTINGS_BOARD_DESCRIBE = "SETTINGS_BOARD_DESCRIBE";
constexpr char const* CMD_SETTINGS_BOARD_GET = "SETTINGS_BOARD_GET";
constexpr char const* CMD_SETTINGS_BOARD_SET = "SETTINGS_BOARD_SET";
constexpr char const* CMD_SETTINGS_CUSTOM_CONTROLS = "SETTINGS_CUSTOM_CONTROLS";
constexpr char const* CMD_SETTINGS_INPUT_EVENTS = "SETTINGS_INPUT_EVENTS";
constexpr char const* CMD_SETTINGS_CUSTOM_CONTROL_GET = "SETTINGS_CUSTOM_CONTROL_GET";
constexpr char const* CMD_SETTINGS_CUSTOM_CONTROL_SET = "SETTINGS_CUSTOM_CONTROL_SET";
constexpr char const* CMD_HELP = "HELP";

// Joystick, Quicksave, LED status, etc.
constexpr char const* CMD_QUICKSAVE = "QUICKSAVE";
constexpr char const* CMD_QUICKLOAD = "QUICKLOAD";
constexpr char const* CMD_GET_JOYPORT_MODE = "GET_JOYPORT_MODE";
constexpr char const* CMD_SET_JOYPORT_MODE = "SET_JOYPORT_MODE";
constexpr char const* CMD_GET_AUTOFIRE = "GET_AUTOFIRE";
constexpr char const* CMD_SET_AUTOFIRE = "SET_AUTOFIRE";
constexpr char const* CMD_GET_LED_STATUS = "GET_LED_STATUS";
constexpr char const* CMD_LIST_HARDDRIVES = "LIST_HARDDRIVES";
constexpr char const* CMD_SET_DISPLAY_MODE = "SET_DISPLAY_MODE";
constexpr char const* CMD_GET_DISPLAY_MODE = "GET_DISPLAY_MODE";
constexpr char const* CMD_SET_NTSC = "SET_NTSC";
constexpr char const* CMD_GET_NTSC = "GET_NTSC";
constexpr char const* CMD_SET_SOUND_MODE = "SET_SOUND_MODE";
constexpr char const* CMD_GET_SOUND_MODE = "GET_SOUND_MODE";

// Mouse, CPU, RTG, Floppy, Chipset, Memory
constexpr char const* CMD_TOGGLE_MOUSE_GRAB = "TOGGLE_MOUSE_GRAB";
constexpr char const* CMD_GET_MOUSE_SPEED = "GET_MOUSE_SPEED";
constexpr char const* CMD_SET_CPU_SPEED = "SET_CPU_SPEED";
constexpr char const* CMD_GET_CPU_SPEED = "GET_CPU_SPEED";
constexpr char const* CMD_TOGGLE_RTG = "TOGGLE_RTG";
constexpr char const* CMD_SET_FLOPPY_SPEED = "SET_FLOPPY_SPEED";
constexpr char const* CMD_GET_FLOPPY_SPEED = "GET_FLOPPY_SPEED";
constexpr char const* CMD_DISK_WRITE_PROTECT = "DISK_WRITE_PROTECT";
constexpr char const* CMD_GET_DISK_WRITE_PROTECT = "GET_DISK_WRITE_PROTECT";
constexpr char const* CMD_TOGGLE_STATUS_LINE = "TOGGLE_STATUS_LINE";
constexpr char const* CMD_SET_CHIPSET = "SET_CHIPSET";
constexpr char const* CMD_GET_CHIPSET = "GET_CHIPSET";
constexpr char const* CMD_GET_MEMORY_CONFIG = "GET_MEMORY_CONFIG";
constexpr char const* CMD_GET_FPS = "GET_FPS";

// Memory configuration and Window control
constexpr char const* CMD_SET_CHIP_MEM = "SET_CHIP_MEM";
constexpr char const* CMD_SET_FAST_MEM = "SET_FAST_MEM";
constexpr char const* CMD_SET_SLOW_MEM = "SET_SLOW_MEM";
constexpr char const* CMD_SET_Z3_MEM = "SET_Z3_MEM";
constexpr char const* CMD_GET_CPU_MODEL = "GET_CPU_MODEL";
constexpr char const* CMD_SET_CPU_MODEL = "SET_CPU_MODEL";
constexpr char const* CMD_SET_WINDOW_SIZE = "SET_WINDOW_SIZE";
constexpr char const* CMD_GET_WINDOW_SIZE = "GET_WINDOW_SIZE";
constexpr char const* CMD_SET_SCALING = "SET_SCALING";
constexpr char const* CMD_GET_SCALING = "GET_SCALING";
constexpr char const* CMD_SET_LINE_MODE = "SET_LINE_MODE";
constexpr char const* CMD_GET_LINE_MODE = "GET_LINE_MODE";
constexpr char const* CMD_SET_RESOLUTION = "SET_RESOLUTION";
constexpr char const* CMD_GET_RESOLUTION = "GET_RESOLUTION";

// Autocrop and WHDLoad
constexpr char const* CMD_SET_AUTOCROP = "SET_AUTOCROP";
constexpr char const* CMD_GET_AUTOCROP = "GET_AUTOCROP";
constexpr char const* CMD_INSERT_WHDLOAD = "INSERT_WHDLOAD";
constexpr char const* CMD_EJECT_WHDLOAD = "EJECT_WHDLOAD";
constexpr char const* CMD_GET_WHDLOAD = "GET_WHDLOAD";

// Debugging and diagnostics
constexpr char const* CMD_DEBUG_ACTIVATE = "DEBUG_ACTIVATE";
constexpr char const* CMD_DEBUG_DEACTIVATE = "DEBUG_DEACTIVATE";
constexpr char const* CMD_DEBUG_STATUS = "DEBUG_STATUS";
constexpr char const* CMD_DEBUG_STEP = "DEBUG_STEP";
constexpr char const* CMD_DEBUG_STEP_OVER = "DEBUG_STEP_OVER";
constexpr char const* CMD_DEBUG_CONTINUE = "DEBUG_CONTINUE";
constexpr char const* CMD_MONITOR = "MONITOR";
constexpr char const* CMD_GDB_SERVER_STATUS = "GDB_SERVER_STATUS";
constexpr char const* CMD_GDB_SERVER_ENABLE = "GDB_SERVER_ENABLE";
constexpr char const* CMD_GDB_SERVER_DISABLE = "GDB_SERVER_DISABLE";
constexpr char const* CMD_GET_CPU_REGS = "GET_CPU_REGS";
constexpr char const* CMD_GET_CUSTOM_REGS = "GET_CUSTOM_REGS";
constexpr char const* CMD_DISASSEMBLE = "DISASSEMBLE";
constexpr char const* CMD_SET_BREAKPOINT = "SET_BREAKPOINT";
constexpr char const* CMD_CLEAR_BREAKPOINT = "CLEAR_BREAKPOINT";
constexpr char const* CMD_LIST_BREAKPOINTS = "LIST_BREAKPOINTS";
constexpr char const* CMD_GET_COPPER_STATE = "GET_COPPER_STATE";
constexpr char const* CMD_GET_BLITTER_STATE = "GET_BLITTER_STATE";
constexpr char const* CMD_GET_DRIVE_STATE = "GET_DRIVE_STATE";
constexpr char const* CMD_GET_AUDIO_STATE = "GET_AUDIO_STATE";
constexpr char const* CMD_GET_DMA_STATE = "GET_DMA_STATE";
constexpr char const* CMD_GET_PROCESS_HUNKS = "GET_PROCESS_HUNKS";
constexpr char const* CMD_GET_PROCESS_COMMAND = "GET_PROCESS_COMMAND";

// Response status
constexpr char const* RESPONSE_OK = "OK";
constexpr char const* RESPONSE_ERROR = "ERROR";

// IPC Setup and cleanup
void IPCSetup();
void IPCCleanUp();

// Call from main loop to handle incoming connections
void IPCHandle();

// Check if IPC is active
bool IPCIsActive();

// Instance number of this process's socket (0 for the default path), which
// distinguishes emulator instances running on the same host
int IPCInstance();

} // namespace Amiberry::IPC

#endif // USE_IPC_SOCKET
