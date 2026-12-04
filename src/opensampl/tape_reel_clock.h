// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>

namespace opensampl_fx {

class TapeReelClock {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int framesPerTurn = 48;

    int update(Clock::time_point now, bool running, float delaySeconds = .1f) noexcept {
        if (running && wasRunning) {
            const float elapsed = std::min(.1f, std::chrono::duration<float>(now - lastFrame).count());
            const float turnSeconds = .55f + 2.2f * std::clamp(delaySeconds, .02f, 8.f);
            phase = std::fmod(phase + elapsed / turnSeconds, 1.f);
        }
        wasRunning = running;
        lastFrame = now;
        return int(phase * framesPerTurn);
    }

private:
    Clock::time_point lastFrame {};
    float phase = 0.f;
    bool wasRunning = false;
};

} // namespace opensampl_fx
