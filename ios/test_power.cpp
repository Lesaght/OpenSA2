#include "power.h"
#include "cadence.h"
#include "pace.h"
#include <cassert>
#include <cmath>

int main() {
    using M = FrameMode;
    using H = Heat;
    assert(powerProfile(M::Auto, H::Normal, false).fps == 60);
    assert(powerProfile(M::Auto, H::Warm, false).fps == 30);
    assert(powerProfile(M::Auto, H::Normal, true).fps == 30);
    for (bool lowPower : {false, true}) {
        for (auto heat : {H::Normal, H::Warm, H::Hot, H::Critical}) {
            auto manual = powerProfile(M::Smooth, heat, lowPower);
            assert(manual.fps == 60);
            assert(manual.shortSide == (heat == H::Normal ? 720 : heat == H::Warm ? 648 : 540));
            assert(powerProfile(M::Eco, heat, lowPower).fps == 30);
            if (heat >= H::Hot) {
                for (auto mode : {M::Auto, M::Eco}) {
                    auto profile = powerProfile(mode, heat, lowPower);
                    assert(profile.fps == 30 && profile.shortSide == 540);
                }
            }
        }
    }

    // One-tick menus keep every update and only draw the selected rate.
    DisplayCadence menu;
    uint64_t us = 0;
    for (int fps : {60, 30, 60}) {
        int shown = 0;
        for (int n = 0; n < 600; ++n) {
            us += 16666;
            shown += menu.drawNext(us, fps);
        }
        assert(shown == fps * 10);
    }

    // Level pacing uses virtual time. Test switching both ways and ensure
    // a 30 Hz producer does not get halved again by the menu limiter.
    Sa2Pace clock(1.0, .055);
    DisplayCadence level;
    int64_t debt = 0;
    double now = 0;
    us = 0;
    clock.schedule(us, now);
    for (int fps : {60, 30, 60, 30}) {
        const double start = now;
        int n = 60 / fps;
        for (int i = 0; i < fps * 10; ++i) {
            us += n * 16666;
            assert(level.drawNext(us, fps));
            auto slot = clock.schedule(us, now + .008);
            const auto dt = std::llround((slot.target - now) * 1e9);
            now = slot.target;
            n = std::max(60 / fps, ios_stage_ticks(&debt, dt, n, 16666000, 3));
        }
        assert(std::abs(now - start - 10) < .001);
    }
    puts("power profiles and pacing OK");
}
