#!/usr/bin/env python3
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class FramePacingProductionTest(unittest.TestCase):
    def test_production_wait(self):
        source = (ROOT / "src/custom.cpp").read_text()
        start = source.index("\t\tif (!cpu_threaded_run) {", source.index("static bool framewait(void)"))
        end = source.index("\n\t\tevt_t tnow =", start)
        wait = source[start:end]
        advance = source[source.index("\t\tvsyncmintime = curr_time;", end):
                         source.index("\n\t\tif (frame_rendered)", end)]
        split = source.index("\t\tvsynctimeperline = (vstb - t", end)
        line_budget = source[split:source.index("\n\t\tframe_shown", split)]
        fixture = r"""
#include <cassert>
#include <cstdint>
#include <iostream>
#include "amiberry_frame_pacing.h"
#define AMIBERRY 1
using frame_time_t = int64_t;
static constexpr int64_t syncbase = 1000000;
static struct { bool turbo_emulation, cpu_memory_cycle_exact; } currprefs;
static bool cpu_threaded_run;
static int64_t now, deadline;
static int sleeps, audio_calls, rtg_calls, audio_cost, overshoot;
static bool sleep_fails;
static frame_time_t read_processor_time() { now += 5; return now; }
static frame_time_t rpt_vsync(int) { return read_processor_time() - deadline; }
static void rtg_vsynccheck() { ++rtg_calls; }
static void maybe_process_pull_audio() { ++audio_calls; now += audio_cost; }
static int target_sleep_nanos(int us) {
    assert(us >= 50 && us <= 1000);
    ++sleeps;
    if (sleep_fails) return -1;
    now += us + overshoot;
    return 0;
}
static int cpu_sleep_millis(int ms) {
    assert(ms == 1);
    return target_sleep_nanos(1000);
}
static void production_wait() {
    const int clockadjust = 0;
"""
        fixture += wait
        fixture += r"""
}
static frame_time_t advance_deadline(frame_time_t vstb, frame_time_t t = 0) {
    const frame_time_t curr_time = now;
    frame_time_t vsyncmintime, vsyncmaxtime, vsynctimeperline;
    constexpr int FRAMEWAIT_SPLIT = 4;
    auto& vsyncwaittime = deadline;
"""
        fixture += advance + line_budget
        fixture += r"""
    assert(vsyncmintime == now && vsyncmaxtime == deadline);
    return vsynctimeperline;
}
static void reset(int period) {
    now = 0; deadline = period;
    sleeps = audio_calls = rtg_calls = audio_cost = overshoot = 0;
    sleep_fails = false;
    currprefs = {};
    cpu_threaded_run = false;
}
int main() {
    for (int period : {16683, 20032}) {
        reset(period);
        production_wait();
        assert(now >= deadline && now <= deadline + 20);
        assert(sleeps >= 10 && audio_calls >= sleeps && rtg_calls >= sleeps);

        reset(period);
        audio_cost = 400;
        production_wait();
        assert(now >= deadline && now <= deadline + 20);

        reset(period);
        overshoot = 900;
        production_wait();
        assert(now >= deadline && now <= deadline + 20);

        reset(period);
        sleep_fails = true;
        production_wait();
        assert(sleeps == 1 && now >= deadline && now <= deadline + 20);

        reset(period);
        currprefs.turbo_emulation = true;
        production_wait();
        assert(sleeps == 0 && audio_calls == 0);

        // A threaded CPU (fastest speed only) paces the frame itself.
        reset(period);
        cpu_threaded_run = true;
        production_wait();
        assert(sleeps == 0 && now == 0);

        reset(period);
        now = deadline + 100;
        production_wait();
        assert(sleeps == 0 && audio_calls == 0 && rtg_calls == 0);

        // Repeated small overruns must not move the software clock.
        reset(period);
        for (int i = 1; i <= 100; ++i) {
            now = i * period + 125;
            production_wait();
            advance_deadline(period);
            assert(deadline == (i + 1) * period);
        }
        // Recover a short overrun, then wait for the original next deadline.
        reset(period);
        now = deadline + 2000;
        advance_deadline(period);
        production_wait();
        assert(now >= 2 * period && now <= 2 * period + 20);

        // Rebase on long stalls, clock resets and externally paced frames.
        for (int delta : {2001, 5000, -100}) {
            reset(period);
            now = deadline + delta;
            advance_deadline(period);
            assert(deadline == now + period);
        }
        for (bool threaded : {false, true}) {
            reset(period);
            now = deadline + 125;
            cpu_threaded_run = threaded;
            currprefs.turbo_emulation = !threaded;
            advance_deadline(period);
            assert(deadline == now + period);
        }
        reset(1000);
        now = deadline + 500;
        advance_deadline(1000);
        assert(deadline == now + 1000);

        // A cycle-exact CPU keeps PAL/NTSC on cadence after a scheduler stall.
        reset(period);
        currprefs.cpu_memory_cycle_exact = true;
        now = deadline + 5000;
        assert(advance_deadline(period, 300) == (period - 5000 - 300) / 4);
        assert(deadline == 2 * period);

        // If a frame was missed, catch up without a negative line budget.
        now = deadline + 2 * period;
        assert(advance_deadline(period) == 1);
        assert(deadline == 3 * period);

        // A host clock discontinuity is not time to catch up.
        now = deadline + syncbase;
        assert(advance_deadline(period) == period / 4);
        assert(deadline == now + period);
    }
    std::cout << "Production frame pacing tests passed\n";
}
"""
        with tempfile.TemporaryDirectory(prefix="amiberry-frame-pacing-") as directory:
            path = Path(directory)
            cpp = path / "wait.cpp"
            binary = path / "wait"
            cpp.write_text(fixture)
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=undefined", "-fno-sanitize-recover=all",
                 f"-I{ROOT / 'src/osdep'}", str(cpp), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
