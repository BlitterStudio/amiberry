#include <iostream>

#include "amiberry_whd_splash.h"

static int failures;

static void expect(const bool condition, const char* message)
{
	if (!condition) {
		std::cerr << message << '\n';
		failures++;
	}
}

static const AmiberryWhdSplashCrop fixed_crop{false, true, 640, 400, 76, 38};
using Exit = AmiberryWhdSplash::Exit;

static void test_takeover_needs_an_open_slave()
{
	AmiberryWhdSplash splash;
	expect(!splash.active() && !splash.armed(), "a new phase is off");
	expect(!splash.file_opened("Game.slave") && !splash.takeover(), "nothing happens while off");

	splash.start(fixed_crop);
	expect(splash.active() && !splash.armed(), "the phase starts unarmed");
	expect(!splash.takeover() && splash.active(), "a clear before the slave is open does nothing");
	expect(!splash.file_opened("startup-sequence") && !splash.file_opened("Game.slave.info")
		&& !splash.file_opened("slave") && !splash.file_opened(".slave") && !splash.file_opened(nullptr),
		"only a slave file arms the detector");
	expect(splash.file_opened("Game.Slave") && splash.armed(), "the slave arms it, in any case");
	expect(!splash.file_opened("Game.slave"), "it is armed once");
	expect(splash.takeover() && !splash.active(), "the takeover ends the phase");
	expect(!splash.takeover(), "and only once");
	expect(!splash.file_opened("Game.slave") && !splash.active(), "a later slave open starts nothing");
}

static void test_reset_and_reload_end_it()
{
	AmiberryWhdSplash splash;
	splash.start(fixed_crop);
	expect(splash.end() && !splash.active(), "ending a booting phase");
	expect(!splash.end(), "ending an ended phase reports nothing");
	splash.start(fixed_crop);
	splash.file_opened("Game.slave");
	expect(splash.end() && !splash.takeover(), "an armed phase ends too");
}

static void test_the_users_crop_wins()
{
	const AmiberryWhdSplashCrop changes[] = {
		{true, true, 640, 400, 76, 38}, {false, false, 640, 400, 76, 38},
		{false, true, 642, 400, 76, 38}, {false, true, 640, 402, 76, 38},
		{false, true, 640, 400, 78, 38}, {false, true, 640, 400, 76, 40},
	};
	for (const auto& changed : changes) {
		AmiberryWhdSplash splash;
		splash.start(fixed_crop);
		expect(splash.frame(fixed_crop) == Exit::none && splash.active(), "the same crop keeps the phase");
		expect(splash.frame(changed) == Exit::crop_changed && !splash.active(), "a changed crop ends it");
		expect(splash.frame(changed) == Exit::none, "an ended phase has no further exit");
	}
}

static void test_frame_limit()
{
	AmiberryWhdSplash splash;
	for (const bool armed : {false, true}) {
		splash.start(fixed_crop);
		if (armed)
			splash.file_opened("Game.slave");
		bool early = false;
		for (int i = 1; i < amiberry_whd_splash_frame_limit; i++)
			early |= splash.frame(fixed_crop) != Exit::none;
		expect(!early && splash.active(), "the phase lasts to the frame limit");
		expect(splash.frame(fixed_crop) == Exit::frame_limit && !splash.active(),
			"the frame limit ends it, armed or not, and a restart counts anew");
	}
}

int main()
{
	test_takeover_needs_an_open_slave();
	test_reset_and_reload_end_it();
	test_the_users_crop_wins();
	test_frame_limit();
	if (failures == 0)
		std::cout << "whd_splash_test: all passed\n";
	return failures == 0 ? 0 : 1;
}
