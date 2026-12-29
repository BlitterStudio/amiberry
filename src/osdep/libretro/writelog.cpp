/*
 * UAE - The Un*x Amiga Emulator
 *
 * Standard write_log that writes to the console
 *
 * Copyright 2001 Bernd Schmidt
 */
#include <cstdarg>
#include <cstdio>
#include <iostream>
#ifndef _WIN32
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <poll.h>
#endif
#include <clocale>
#include <string>
#include <SDL3/SDL.h>

#include "libretro_shared.h"

#include "sysconfig.h"
#include "sysdeps.h"
#include "options.h"
#include "custom.h"
#include "events.h"
#include "debug.h"
#include "uae.h"
#include "registry.h"
#include "threaddep/thread.h"

#define SHOW_CONSOLE 0

static int nodatestamps = 0;

int consoleopen = 1;
static int realconsole;
static int bootlogmode;

FILE* debugfile = nullptr;
int console_logging = 0;
static int debugger_type = -1;
BOOL debuggerinitializing = false;
extern bool lof_store;
static int console_input_linemode = -1;
int always_flush_log = 1;
TCHAR* conlogfile = nullptr;
static SDL_Window* previousactivewindow;

#define WRITE_LOG_BUF_SIZE 4096

static uae_sem_t log_sem;
static int log_sem_init;

// Startup work such as legacy layout migration runs before logging_init() opens
// the log file. Hold those messages and replay them into the log once it opens.
// retro_load_game() can run amiberry_main() again without reloading the core, so
// each run re-arms the capture with write_log_begin_startup_capture().
static std::string startup_log_buffer;
static bool startup_log_capture = true;
static constexpr size_t STARTUP_LOG_BUFFER_LIMIT = 1024 * 1024;

/* console functions for debugger */


bool is_console_open()
{
	return consoleopen;
}

bool is_interactive_console(void)
{
	return false;
}

static void restore_console_settings()
{
	set_console_input_mode(1);
}

void set_console_input_mode(int line)
{
#ifndef _WIN32
	if (console_input_linemode < 0)
		return;
	if (line == console_input_linemode)
		return;
	struct termios term;
	if (tcgetattr(STDIN_FILENO, &term) == 0) {
		if (line)
			term.c_lflag |= (ICANON | ECHO);
		else
			term.c_lflag &= ~(ICANON | ECHO);
		tcsetattr(STDIN_FILENO, TCSANOW, &term);
		console_input_linemode = line;
	}
#else
	(void)line;
#endif
}

static void getconsole()
{
#ifndef _WIN32
	struct termios term{};
	struct winsize ws{};

	// Get the terminal attributes
	if (tcgetattr(STDIN_FILENO, &term) == 0) {
		// Set the terminal attributes for line input and echo
		term.c_lflag |= (ICANON | ECHO);
		tcsetattr(STDIN_FILENO, TCSANOW, &term);
		console_input_linemode = 1;
		std::atexit(restore_console_settings);
	}

	// Set the console input/output code page to UTF-8
	setlocale(LC_ALL, "en_US.UTF-8");

	// Get the console window size
	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
		// No direct way to set terminal buffer size on Linux like Windows,
		// but we can log that we are initializing.
	}
#else
	setlocale(LC_ALL, "en_US.UTF-8");
#endif
}

void deactivate_console(void)
{
	if (previousactivewindow) {
		SDL_RaiseWindow(previousactivewindow);
		previousactivewindow = NULL;
	}
}

void activate_console()
{
	if (!consoleopen) {
		previousactivewindow = NULL;
		return;
	}
	previousactivewindow = SDL_GetKeyboardFocus();
}

static void open_console_window()
{
	if (!consoleopen) {
		previousactivewindow = SDL_GetKeyboardFocus();
	}
	getconsole();
	consoleopen = -1;
	reopen_console();
}

static void openconsole ()
{
	if (realconsole) {
		if (debugger_type == 2) {
			consoleopen = 1;
		} else {
			consoleopen = -1;
		}
		return;
	}
	if (debugger_active && (debugger_type < 0 || debugger_type == 2)) {
		if (consoleopen > 0 || debuggerinitializing)
			return;
		if (debugger_type < 0) {
			regqueryint (NULL, _T("DebuggerType"), &debugger_type);
			if (debugger_type <= 0)
				debugger_type = 1;
			openconsole();
			return;
		}
		close_console ();
		open_console_window ();
	} else {
		if (consoleopen < 0)
			return;
		close_console ();
		open_console_window ();
	}
}

void debugger_change (int mode)
{
	if (mode < 0)
		debugger_type = debugger_type == 2 ? 1 : 2;
	else
		debugger_type = mode;
	if (debugger_type != 1 && debugger_type != 2)
		debugger_type = 2;
	regsetint (NULL, _T("DebuggerType"), debugger_type);
	openconsole ();
}

void update_debug_info() {
	// used to update debug info in debugger UI , currently Amiberry only supports
	// using console debugging on Linux/Mac OS X.
}

void open_console()
{
	if (!log_sem_init) {
		uae_sem_init(&log_sem, 0, 1);
		log_sem_init = 1;
	}
	if (!consoleopen) {
		openconsole();
	}
}


void reopen_console ()
{
	// No console management needed in libretro builds
}

void close_console ()
{
	if (realconsole)
		return;
	consoleopen = 0;
}

int read_log()
{
	if (consoleopen >= 0)
		return -1;
#ifndef _WIN32
	if (console_isch()) {
		unsigned char ch;
		if (read(STDIN_FILENO, &ch, 1) == 1)
			return ch;
	}
#endif
	return -1;
}


static void writeconsole_2 (const TCHAR *buffer)
{
	if (!consoleopen)
		openconsole ();

	if (consoleopen > 0) {
		SDL_Log("%s", buffer);
	}
	else if (realconsole) {
		fprintf(stdout, "%s", buffer);
		fflush(stdout);
	}
	else if (consoleopen < 0) {
		SDL_Log("%s", buffer);
	}
}

static void writeconsole (const TCHAR *buffer)
{
	if (_tcslen (buffer) > 256) {
		TCHAR *p = my_strdup (buffer);
		TCHAR *p2 = p;
		while (_tcslen (p) > 256) {
			TCHAR tmp = p[256];
			p[256] = 0;
			writeconsole_2 (p);
			p[256] = tmp;
			p += 256;
		}
		writeconsole_2 (p);
		xfree (p2);
	} else {
		writeconsole_2 (buffer);
	}
}

static void flushconsole()
{
	if (consoleopen != 0) {
		fflush(stdout);
	}
	else if (realconsole) {
		fflush(stdout);
	}
}

static TCHAR* console_buffer;
static int console_buffer_size;

TCHAR *setconsolemode (TCHAR *buffer, const int maxlen)
{
	TCHAR *ret = nullptr;
	if (buffer) {
		console_buffer = buffer;
		console_buffer_size = maxlen;
	} else {
		ret = console_buffer;
		console_buffer = nullptr;
	}
	return ret;
}

static void console_put (const TCHAR *buffer)
{
	if (console_buffer) {
		if (_tcslen (console_buffer) + _tcslen (buffer) < console_buffer_size)
			_tcscat (console_buffer, buffer);
	} else if (consoleopen) {
		openconsole ();
		writeconsole (buffer);
	}
}

static int console_buf_len = 100000;

void console_out_f (const TCHAR *format,...)
{
	va_list arg_ptr;
	va_start(arg_ptr, format);
	vprintf(format, arg_ptr);
	va_end(arg_ptr);
}

void console_out(const TCHAR* txt)
{
	console_put(txt);
}

bool console_isch ()
{
#if defined(_WIN32) || defined(LIBRETRO)
	// No interactive console in libretro or simplified Windows builds
	return false;
#else
	if (console_buffer)
		return false;
	struct pollfd fds;
	fds.fd = STDIN_FILENO;
	fds.events = POLLIN;
	return poll(&fds, 1, 0) == 1;
#endif
}


TCHAR console_getch()
{
	fflush(stdout);
	if (console_buffer)
	{
		return 0;
	}
	if (realconsole)
	{
		return getchar();
	}
#ifndef _WIN32
	if (consoleopen < 0)
	{
		set_console_input_mode(0);
		char ch;
		if (read(STDIN_FILENO, &ch, 1) == 1) {
			return ch;
		}
	}
#endif
	return 0;
}

int console_get (TCHAR *out, int maxlen)
{
	set_console_input_mode(1);
	TCHAR *res = fgets(out, maxlen, stdin);
	if (res == nullptr) {
		return -1;
	}
	int len = strlen(out);
	while (len > 0 && (out[len - 1] == '\r' || out[len - 1] == '\n')) {
		out[len - 1] = 0;
		len--;
	}
	return len;
}


FILE *log_open (const TCHAR *name, int append, int bootlog, TCHAR *outpath)
{
	FILE *f = nullptr;

	if (!log_sem_init) {
		uae_sem_init(&log_sem, 0, 1);
		log_sem_init = 1;
	}

	if (name != nullptr) {
		if (bootlog >= 0) {
			_tcscpy (outpath, name);
			f = fopen(name, append ? _T("a") : _T("w"));
			if (!f && bootlog) {
				TCHAR tmp[MAX_DPATH];
				const char* tmpdir = getenv("TMPDIR");
				if (!tmpdir) tmpdir = getenv("TMP");
				if (!tmpdir) tmpdir = getenv("TEMP");
				if (!tmpdir) tmpdir = ".";
				_sntprintf(tmp, MAX_DPATH, _T("%s/amiberry_log.txt"), tmpdir);
				_tcscpy (outpath, tmp);
				f = fopen(tmp, append ? _T("a") : _T("w"));
			}
		}
	} else {
		// Check for console flag? In Amiberry we usually just check console_logging
	}
	bootlogmode = bootlog;
	return f;
}

void console_flush (void)
{
	flushconsole();
}

static int lfdetected = 1;

TCHAR* write_log_get_ts(void)
{
	static char out[100];
	static char lastts[100];
	char curts[100];

	if (bootlogmode)
		return nullptr;
	if (nodatestamps)
		return nullptr;
	const int hpos = current_hpos_safe();
	if (vsync_counter == 0 && hpos == 0)
		return nullptr;

	uint64_t ticks = SDL_GetTicks();
	time_t seconds = ticks / 1000;
	int milliseconds = ticks % 1000;

	struct tm* t = localtime(&seconds);
	strftime(curts, sizeof(curts), "%Y-%m-%d %H:%M:%S\n", t);

	char* p = out;
	*p = 0;
	if (strncmp(curts, lastts, strlen(curts) - 3)) { // "xx\n"
		strcat(p, curts);
		p += strlen(p);
		strcpy(lastts, curts);
	}
	strftime(p, sizeof(out) - (p - out), "%S-", t);
	p += strlen(p);
	_sntprintf(p, 10, "%03d", milliseconds);
	p += strlen(p);
	if (vsync_counter != 0xffffffff)
		_sntprintf(p, 50, " [%u %03d%s%03d/%03d]", vsync_counter, hpos, lof_store ? "-" : "=", vpos, linear_vpos_start);
	strcat(p, ": ");
	return out;
}


void write_log(const char* format, ...)
{
	int count;
	TCHAR buffer[WRITE_LOG_BUF_SIZE], * ts;
	int bufsize = WRITE_LOG_BUF_SIZE;
	TCHAR* bufp;
	va_list parms;
	const bool has_libretro_log = log_cb != NULL;

	if (!has_libretro_log && !amiberry_options.write_logfile && !console_logging && !debugfile
		&& !startup_log_capture)
		return;

	if (log_sem_init) uae_sem_wait(&log_sem);

	va_start(parms, format);
	bufp = buffer;
	for (;;) {
		count = _vsntprintf(bufp, bufsize - 1, format, parms);
		if (count < 0) {
			bufsize *= 10;
			if (bufp != buffer)
				xfree(bufp);
			bufp = xmalloc(TCHAR, bufsize);
			continue;
		}
		break;
	}
	bufp[bufsize - 1] = 0;
	if (!_tcsncmp(bufp, _T("write "), 6))
		bufsize--;
	ts = write_log_get_ts();
	if (bufp[0] == '*')
		count++;
	if (log_cb)
		log_cb(RETRO_LOG_INFO, "%s", bufp);
	if (SHOW_CONSOLE || console_logging) {
		if (lfdetected && ts)
			writeconsole(ts);
		writeconsole(bufp);
	}
	if (debugfile) {
		if (lfdetected && ts)
			fprintf(debugfile, "%s", ts);
		fprintf(debugfile, "%s", bufp);
	}
	if (startup_log_capture && !debugfile
		&& startup_log_buffer.size() + _tcslen(bufp) <= STARTUP_LOG_BUFFER_LIMIT)
		startup_log_buffer += bufp;
	lfdetected = 0;
	if (bufp[0] != '\0' && bufp[_tcslen(bufp) - 1] == '\n')
		lfdetected = 1;
	va_end(parms);
	if (bufp != buffer)
		xfree(bufp);
	if (always_flush_log)
		flush_log();

	if (log_sem_init) uae_sem_post(&log_sem);
}

void write_log_begin_startup_capture()
{
	if (log_sem_init) uae_sem_wait(&log_sem);
	startup_log_capture = true;
	if (log_sem_init) uae_sem_post(&log_sem);
}

void write_log_end_startup_capture()
{
	if (log_sem_init) uae_sem_wait(&log_sem);
	if (startup_log_capture)
	{
		if (debugfile && !startup_log_buffer.empty())
		{
			fputs(startup_log_buffer.c_str(), debugfile);
			if (always_flush_log)
				fflush(debugfile);
		}
		startup_log_capture = false;
		std::string().swap(startup_log_buffer);
	}
	if (log_sem_init) uae_sem_post(&log_sem);
}

void write_dlog(const TCHAR* format, ...)
{
	va_list parms;
	va_start(parms, format);
	TCHAR buffer[WRITE_LOG_BUF_SIZE];
	_vsntprintf(buffer, WRITE_LOG_BUF_SIZE - 1, format, parms);
	write_log("%s", buffer);
	va_end(parms);
}

void write_logx(const TCHAR* format, ...)
{
	va_list parms;
	va_start(parms, format);
	TCHAR buffer[WRITE_LOG_BUF_SIZE];
	_vsntprintf(buffer, WRITE_LOG_BUF_SIZE - 1, format, parms);
	write_log("%s", buffer);
	va_end(parms);
}


void flush_log()
{
	if (debugfile)
		fflush(debugfile);
	flushconsole();
}

void f_out(FILE* f, const TCHAR* format, ...)
{
	TCHAR buffer[WRITE_LOG_BUF_SIZE];
	va_list parms;
	va_start(parms, format);

	if (f == nullptr || !consoleopen)
		return;
	_vsntprintf(buffer, WRITE_LOG_BUF_SIZE - 1, format, parms);
	openconsole();
	writeconsole(buffer);
	va_end(parms);
}

TCHAR* buf_out(TCHAR* buffer, int* bufsize, const TCHAR* format, ...)
{
	va_list parms;
	va_start(parms, format);

	if (buffer == nullptr)
		return nullptr;
	_vsntprintf(buffer, (*bufsize) - 1, format, parms);
	va_end(parms);
	*bufsize -= _tcslen(buffer);
	return buffer + _tcslen(buffer);
}

void log_close(FILE* f)
{
	if (f)
		fclose(f);
}

void jit_abort(const TCHAR* format, ...)
{
	static bool happened = false;
	TCHAR buffer[WRITE_LOG_BUF_SIZE];
	va_list parms;
	va_start(parms, format);

	auto count = vsnprintf(buffer, WRITE_LOG_BUF_SIZE - 1, format, parms);
	buffer[count] = '\0'; // Ensure null termination
	va_end(parms);

	if (!happened)
	{
		gui_message("JIT: Serious error:\n%s", buffer);
		happened = true;
	}

	write_log("%s", buffer); // Use format specifier to prevent potential format string vulnerabilities
	uae_reset(1, 0);
}
