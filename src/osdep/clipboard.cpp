/*
 * Clipboard sharing, emulation side.
 *
 * The guest half (the clipboard.device handshake with the boot ROM's
 * clipboard task, and the IFF FTXT and ILBM conversions) is WinUAE's shared
 * code in clipboard_common.cpp. The host clipboard is only touched on the
 * main thread, in clipboard_host.cpp; this file hands content between the two
 * under a mutex, because the trap handlers below can run on a trap thread.
 * It has no host dependencies, so the libretro core builds it too.
 */

#include "sysconfig.h"
#include "sysdeps.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#include "traps.h"
#include "keybuf.h"
#include "clipboard.h"

extern bool filesys_heartbeat(void);

static clipboard_transfer transfer;
static std::atomic<bool> clip_disabled;
static std::mutex content_mutex;
// What the host clipboard holds, kept for paste-to-keyboard.
static clipboard_content host_content;
// host_content still has to be offered to the guest.
static bool host_content_pending;
// host_content answers the snapshot taken when the guest's clipboard task
// started, which is offered with the smaller startup size limits. Content
// the host reports later always gets the normal limits.
static bool host_content_initial;
static bool snapshot_answer_due;
// A guest copy or SET_CLIPBOARD text arrived while the snapshot was being
// read: the snapshot is older.
static bool snapshot_stale;
// What the guest's clipboard holds as far as this side knows: the last
// content offered to it or copied there. Host content equal to it is not
// offered, so the guest's own copies are not sent back to it.
static clipboard_content guest_clipboard;
// What the guest copied, waiting for the main thread.
static clipboard_content guest_content;
static bool guest_content_pending;
static bool host_snapshot_wanted;
// The guest's clipboard task is running and can take content.
static bool guest_task_ready;
// Frames SET_CLIPBOARD keeps reporting the transfer as pending once the
// guest has fetched the data: its clipboard task still has to write it to
// clipboard.device.
static constexpr int CLIP_SETTLE_FRAMES = 25;
static int settle_frames;

static bool same_content(const clipboard_content &a, const clipboard_content &b)
{
	if (a.type != b.type)
		return false;
	if (a.type == clipboard_content::kind::text)
		return a.text == b.text;
	if (a.type == clipboard_content::kind::bitmap)
		return a.bitmap.width == b.bitmap.width && a.bitmap.height == b.bitmap.height
			&& a.bitmap.pixels == b.bitmap.pixels;
	return true;
}

// UTF-8 to ISO-8859-1, the Amiga's character set. Typographic punctuation
// becomes its ASCII look-alike. Other characters outside Latin-1 and invalid
// UTF-8 bytes become `unmappable`, or are left out when that is 0.
static std::string utf8_to_latin1(const std::string &utf8, char unmappable)
{
	std::string out;
	out.reserve(utf8.size());
	const auto skipped = [&]() {
		if (unmappable)
			out.push_back(unmappable);
	};
	for (size_t i = 0; i < utf8.size();) {
		const uae_u8 c = utf8[i];
		uae_u32 cp = c;
		size_t length = 1;
		if (c >= 0xf8 || (c >= 0x80 && c < 0xc0)) {
			skipped();
			i++;
			continue;
		} else if (c >= 0xf0) {
			cp = c & 0x07; length = 4;
		} else if (c >= 0xe0) {
			cp = c & 0x0f; length = 3;
		} else if (c >= 0xc0) {
			cp = c & 0x1f; length = 2;
		}
		bool valid = i + length <= utf8.size();
		for (size_t j = 1; valid && j < length; j++) {
			const uae_u8 next = utf8[i + j];
			valid = (next & 0xc0) == 0x80;
			cp = (cp << 6) | (next & 0x3f);
		}
		if (!valid) {
			skipped();
			i++;
			continue;
		}
		i += length;
		switch (cp) {
		case 0x2018: case 0x2019: case 0x201a:
			out.push_back('\'');
			break;
		case 0x201c: case 0x201d: case 0x201e:
			out.push_back('"');
			break;
		case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014:
			out.push_back('-');
			break;
		case 0x2026:
			out += "...";
			break;
		case 0xa0:
			out.push_back(' ');
			break;
		case 0:
			break;
		default:
			if (cp < 0x100)
				out.push_back((char)cp);
			else
				skipped();
			break;
		}
	}
	return out;
}

static std::string latin1_to_utf8(const std::string &latin1)
{
	std::string out;
	out.reserve(latin1.size());
	for (const char c : latin1) {
		const uae_u8 b = c;
		if (b < 0x80) {
			out.push_back(c);
		} else {
			out.push_back((char)(0xc0 | (b >> 6)));
			out.push_back((char)(0x80 | (b & 0x3f)));
		}
	}
	return out;
}

// A guest copy or SET_CLIPBOARD text arrived: the startup snapshot of the host
// clipboard, if it is still requested or being read, is older than it.
static void snapshot_obsolete()
{
	host_snapshot_wanted = false;
	if (snapshot_answer_due)
		snapshot_stale = true;
}

// What the host clipboard holds (host_content) and what is on its way to or
// from the guest are ordered by arrival, the newest wins:
// - a copy in the guest replaces host_content and cancels host content still
//   waiting to be offered to the guest (queue_for_host);
// - the host clipboard changing, or the startup snapshot of it, replaces
//   host_content and a guest copy that has not been written to the host
//   clipboard yet: writing that older copy would overwrite the newer content
//   (clipboard_set_host_content);
// - the startup snapshot is a read of the host clipboard, requested when the
//   guest's clipboard task starts. Any guest copy or SET_CLIPBOARD text that
//   arrives before the answer makes it obsolete, whether the read has started
//   or not: a request not taken yet is cancelled, one in progress is dropped
//   when it answers (snapshot_obsolete). Only a new clipboard task requests
//   one again (amiga_clipboard_init);
// - text from SET_CLIPBOARD replaces host_content and is offered to the guest,
//   but it never touches the host clipboard, so a guest copy still waiting is
//   written there and does not cancel the text (clipboard_ipc_set_text).
// Taking the guest's copy therefore only hands it over for writing; it does
// not change host_content.
void clipboard_set_host_content(clipboard_content &&content)
{
	std::lock_guard<std::mutex> lock(content_mutex);
	const bool snapshot = snapshot_answer_due;
	const bool stale = snapshot_stale;
	snapshot_answer_due = false;
	snapshot_stale = false;
	if (snapshot && stale)
		return;
	host_content = std::move(content);
	host_content_pending = host_content.type != clipboard_content::kind::none
		&& !same_content(host_content, guest_clipboard);
	host_content_initial = snapshot;
	guest_content = clipboard_content();
	guest_content_pending = false;
}

bool clipboard_take_guest_content(clipboard_content *content)
{
	std::lock_guard<std::mutex> lock(content_mutex);
	if (!guest_content_pending)
		return false;
	*content = std::move(guest_content);
	guest_content = clipboard_content();
	guest_content_pending = false;
	return true;
}

bool clipboard_host_snapshot_wanted()
{
	std::lock_guard<std::mutex> lock(content_mutex);
	const bool wanted = host_snapshot_wanted;
	host_snapshot_wanted = false;
	// The main thread reads the host clipboard next; that is the answer.
	if (wanted)
		snapshot_answer_due = true;
	return wanted;
}

static void queue_for_host(clipboard_content &&content)
{
	std::lock_guard<std::mutex> lock(content_mutex);
	// The guest's copy is newer than any host content still waiting. It is
	// the host clipboard from now on, also for paste-to-keyboard, whether or
	// not the main thread has written it to the host clipboard yet.
	guest_clipboard = content;
	host_content = content;
	snapshot_obsolete();
	host_content_pending = false;
	guest_content = std::move(content);
	guest_content_pending = true;
}

static void from_iff(TrapContext *ctx, uaecptr data, uae_u32 len)
{
	if (len < 12 || !trap_valid_address(ctx, data, len))
		return;
	std::vector<uae_u8> buffer(len);
	trap_get_bytes(ctx, buffer.data(), data, len);
	if (clipboard_debug)
		clipboard_debug_dump(ctx, _T("clipboard_a2p"), data, len);
	if (memcmp(buffer.data(), "FORM", 4))
		return;

	clipboard_content content;
	if (!memcmp(buffer.data() + 8, "FTXT", 4)) {
		// SDL converts line endings for the host, so the text stays LF.
		if (!clipboard_decode_text(buffer.data(), len, &content.text, false))
			return;
		content.text = latin1_to_utf8(content.text);
		content.type = clipboard_content::kind::text;
	} else if (!memcmp(buffer.data() + 8, "ILBM", 4)) {
		// Keep HAM8's low colour bits and accept RGB images with fewer than
		// 24 planes, as Amiberry's earlier Windows-only decoder did.
		if (!clipboard_decode_bitmap(buffer.data(), len, &content.bitmap, true, true)) {
			write_log(_T("clipboard: unsupported ILBM from the guest\n"));
			return;
		}
		content.type = clipboard_content::kind::bitmap;
	} else {
		return;
	}
	queue_for_host(std::move(content));
}

static void delivery_failed()
{
	std::lock_guard<std::mutex> lock(content_mutex);
	settle_frames = 0;
}

static void offer_host_content()
{
	clipboard_content content;
	bool initial;
	{
		std::lock_guard<std::mutex> lock(content_mutex);
		if (!host_content_pending)
			return;
		host_content_pending = false;
		settle_frames = CLIP_SETTLE_FRAMES;
		content = host_content;
		initial = host_content_initial;
	}
	const size_t limit = initial ? CLIP_SIZE_LIMIT_INIT : CLIP_SIZE_LIMIT;
	if (content.type == clipboard_content::kind::text) {
		if (content.text.size() > limit) {
			delivery_failed();
			return;
		}
		// The host's text is UTF-8, the guest's ISO-8859-1. The host side
		// (host_content, guest_clipboard) stays UTF-8, so what is compared
		// to detect the guest's own copies is always host text.
		transfer.pending = clipboard_encode_text(utf8_to_latin1(content.text, '?'));
	} else if (!clipboard_encode_bitmap(content.bitmap, initial, &transfer.pending)) {
		write_log(_T("clipboard: host image %dx%d is too large for the guest\n"),
			content.bitmap.width, content.bitmap.height);
		delivery_failed();
		return;
	}
	{
		std::lock_guard<std::mutex> lock(content_mutex);
		guest_clipboard = std::move(content);
	}
	transfer.start();
}

void clipboard_vsync()
{
	if (!filesys_heartbeat() || !transfer.guest_data)
		return;
	// Like WinUAE on Windows, nothing is sent while the periodic signal
	// that wakes the guest's clipboard task is counting down.
	transfer.vsync(true);
	if (transfer.initialized && !transfer.phase && !clip_disabled)
		offer_host_content();
	std::lock_guard<std::mutex> lock(content_mutex);
	if (transfer.phase || !transfer.pending.empty())
		settle_frames = CLIP_SETTLE_FRAMES;
	else if (settle_frames > 0)
		settle_frames--;
}

void clipboard_unsafeperiod()
{
	transfer.unsafe_period();
}

void clipboard_disable(bool disabled)
{
	clip_disabled = disabled;
}

void clipboard_reset()
{
	write_log(_T("clipboard: reset (%08x)\n"), transfer.guest_data);
	transfer.reset();
	clip_disabled = false;
	std::lock_guard<std::mutex> lock(content_mutex);
	guest_task_ready = false;
	settle_frames = 0;
	guest_content = clipboard_content();
	guest_content_pending = false;
	guest_clipboard = clipboard_content();
	host_content_pending = false;
	host_snapshot_wanted = false;
	snapshot_answer_due = false;
	snapshot_stale = false;
	host_content_initial = false;
}

uaecptr amiga_clipboard_proc_start(TrapContext *ctx)
{
	write_log(_T("clipboard process init: %08x\n"), transfer.guest_data);
	transfer.signaling = true;
	return transfer.guest_data;
}

void amiga_clipboard_task_start(TrapContext *ctx, uaecptr data)
{
	transfer.guest_data = data;
	transfer.signaling = true;
	write_log(_T("clipboard task init: %08x\n"), transfer.guest_data);
}

void amiga_clipboard_die(TrapContext *ctx)
{
	transfer.signaling = false;
	{
		std::lock_guard<std::mutex> lock(content_mutex);
		guest_task_ready = false;
	}
	write_log(_T("clipboard not initialized\n"));
}

void amiga_clipboard_init(TrapContext *ctx)
{
	transfer.signaling = false;
	transfer.initialized = true;
	write_log(_T("clipboard initialized\n"));
	// A new clipboard task starts with an empty clipboard. The main thread
	// reads the host clipboard on its next pass and the next vsync offers
	// it, even when it equals what an earlier task received.
	std::lock_guard<std::mutex> lock(content_mutex);
	guest_task_ready = true;
	guest_clipboard = clipboard_content();
	host_content_pending = false;
	host_snapshot_wanted = true;
	snapshot_answer_due = false;
	snapshot_stale = false;
}

void amiga_clipboard_got_data(TrapContext *ctx, uaecptr data, uae_u32 size, uae_u32 actual)
{
	if (!transfer.initialized) {
		write_log(_T("clipboard: got_data() before initialized!?\n"));
		return;
	}
	from_iff(ctx, data, actual);
}

int amiga_clipboard_want_data(TrapContext *ctx)
{
	return transfer.want_data(ctx);
}

void target_paste_to_keyboard()
{
	std::string text;
	{
		std::lock_guard<std::mutex> lock(content_mutex);
		if (host_content.type != clipboard_content::kind::text)
			return;
		text.reserve(host_content.text.size());
		for (size_t i = 0; i < host_content.text.size(); i++) {
			const char c = host_content.text[i];
			if (c != '\r') {
				text.push_back(c);
			} else if (i + 1 >= host_content.text.size() || host_content.text[i + 1] != '\n') {
				text.push_back('\n');
			}
		}
	}
	text = utf8_to_latin1(text, 0);
	if (!text.empty())
		keybuf_inject(text.c_str());
}

static bool base64_decode(const std::string &in, std::string *out)
{
	if (in.empty() || in.size() % 4)
		return false;
	const auto value = [](char c) {
		if (c >= 'A' && c <= 'Z') return c - 'A';
		if (c >= 'a' && c <= 'z') return c - 'a' + 26;
		if (c >= '0' && c <= '9') return c - '0' + 52;
		return c == '+' ? 62 : c == '/' ? 63 : -1;
	};
	out->clear();
	out->reserve(in.size() / 4 * 3);
	for (size_t i = 0; i < in.size(); i += 4) {
		int v[4];
		int padding = 0;
		for (int j = 0; j < 4; j++) {
			const char c = in[i + j];
			if (c == '=') {
				// Padding only ends the last group.
				if (i + 4 != in.size() || j < 2)
					return false;
				padding++;
				v[j] = 0;
			} else if (padding || (v[j] = value(c)) < 0) {
				return false;
			}
		}
		const uae_u32 n = ((uae_u32)v[0] << 18) | ((uae_u32)v[1] << 12) | ((uae_u32)v[2] << 6) | (uae_u32)v[3];
		out->push_back((char)(n >> 16));
		if (padding < 2)
			out->push_back((char)(n >> 8));
		if (!padding)
			out->push_back((char)n);
	}
	return true;
}

clipboard_set_result clipboard_ipc_set_text(const std::string &base64, bool sharing_enabled)
{
	clipboard_content content;
	content.type = clipboard_content::kind::text;
	if (!base64_decode(base64, &content.text))
		return clipboard_set_result::invalid_base64;
	if (content.text.size() > CLIP_SIZE_LIMIT)
		return clipboard_set_result::too_large;
	std::lock_guard<std::mutex> lock(content_mutex);
	if (!sharing_enabled || clip_disabled)
		return clipboard_set_result::sharing_disabled;
	if (!guest_task_ready)
		return clipboard_set_result::not_ready;
	// Same as the host clipboard reporting this text.
	host_content = std::move(content);
	host_content_pending = !same_content(host_content, guest_clipboard);
	host_content_initial = false;
	snapshot_obsolete();
	return clipboard_set_result::ok;
}

clipboard_guest_state clipboard_ipc_state(bool sharing_enabled)
{
	std::lock_guard<std::mutex> lock(content_mutex);
	clipboard_guest_state state;
	state.ready = sharing_enabled && guest_task_ready && !clip_disabled;
	state.pending = state.ready && (host_content_pending || settle_frames > 0);
	return state;
}
