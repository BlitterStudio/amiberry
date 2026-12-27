#pragma once

// The WHDLoad splash under a fixed crop. A game's fixed crop is made for the
// game's screen; WHDLoad's splash is on a taller system screen, which the same
// crop cuts off. While the splash phase is on, the picture is auto cropped and
// not centred. The crop preferences are never changed: only presentation asks
// for the phase, so saving, statefiles, the GUI and IPC see the game's crop.

#include <atomic>
#include <cstring>

// The crop preferences when the phase began: a different one is the user's.
struct AmiberryWhdSplashCrop
{
	bool auto_crop;
	bool manual_crop;
	int width;
	int height;
	int x;
	int y;
};

inline bool amiberry_whd_splash_same_crop(const AmiberryWhdSplashCrop& a, const AmiberryWhdSplashCrop& b)
{
	return a.auto_crop == b.auto_crop && a.manual_crop == b.manual_crop
		&& a.width == b.width && a.height == b.height && a.x == b.x && a.y == b.y;
}

// The longest the phase lasts without a takeover: ten minutes at 50 fps. The
// slowest measured takeover, a 65 MB game preloading on a 68020, was under two.
// A loader that fails leaves its requester up, which auto crop shows whole.
constexpr int amiberry_whd_splash_frame_limit = 10 * 60 * 50;

// off -> booting at a reset that starts a WHDBooter title;
// booting -> armed when the loader opens a slave file;
// armed -> off when the machine is taken over.
// Every state goes to off at a reset, on a crop change and at the frame limit.
class AmiberryWhdSplash
{
public:
	enum class Exit { none, crop_changed, frame_limit };

	void start(const AmiberryWhdSplashCrop& crop)
	{
		m_crop = crop;
		m_frames = 0;
		m_phase.store(Phase::booting, std::memory_order_release);
	}

	// False when the phase was already off.
	bool end()
	{
		return m_phase.exchange(Phase::off, std::memory_order_relaxed) != Phase::off;
	}

	bool active() const
	{
		return m_phase.load(std::memory_order_relaxed) != Phase::off;
	}

	bool armed() const
	{
		return m_phase.load(std::memory_order_relaxed) == Phase::armed;
	}

	// The guest opened a file on a mounted directory or archive; runs on the
	// filesystem's thread. True when this armed the takeover detector.
	bool file_opened(const char* name)
	{
		auto expected = Phase::booting;
		if (m_phase.load(std::memory_order_relaxed) != expected || !is_slave(name))
			return false;
		return m_phase.compare_exchange_strong(expected, Phase::armed, std::memory_order_relaxed);
	}

	// Code outside ROM cleared all interrupts or all DMA channels. True when
	// this ended the phase.
	bool takeover()
	{
		auto expected = Phase::armed;
		return m_phase.compare_exchange_strong(expected, Phase::off, std::memory_order_relaxed);
	}

	// Once per emulated frame, with the crop the user last asked for.
	Exit frame(const AmiberryWhdSplashCrop& crop)
	{
		if (!active())
			return Exit::none;
		if (!amiberry_whd_splash_same_crop(crop, m_crop)) {
			end();
			return Exit::crop_changed;
		}
		if (++m_frames >= amiberry_whd_splash_frame_limit) {
			end();
			return Exit::frame_limit;
		}
		return Exit::none;
	}

private:
	enum class Phase { off, booting, armed };

	static bool is_slave(const char* name)
	{
		constexpr char extension[] = ".slave";
		constexpr size_t length = sizeof extension - 1;
		const size_t name_length = name ? std::strlen(name) : 0;
		if (name_length <= length)
			return false;
		const char* tail = name + name_length - length;
		for (size_t i = 0; i < length; i++) {
			const char c = tail[i] >= 'A' && tail[i] <= 'Z' ? static_cast<char>(tail[i] - 'A' + 'a') : tail[i];
			if (c != extension[i])
				return false;
		}
		return true;
	}

	std::atomic<Phase> m_phase{Phase::off};
	AmiberryWhdSplashCrop m_crop{};
	int m_frames = 0;
};

// The emulator's phase (amiberry_whdbooter.cpp).

// After every machine reset: starts the phase when the machine that boots is a
// WHDBooter title with the splash shown and a fixed crop in effect. restored: a
// statefile was loaded, so the game is already past its splash.
void amiberry_whd_splash_reset(bool restored);
void amiberry_whd_splash_end(const char* reason);
bool amiberry_whd_splash_active();
void amiberry_whd_splash_vsync();
void amiberry_whd_splash_file_opened(const char* name);
// The CPU wrote $7FFF to INTENA or DMACON.
void amiberry_whd_splash_chip_cleared();
