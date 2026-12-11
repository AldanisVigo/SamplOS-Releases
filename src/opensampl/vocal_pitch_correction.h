// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/musical_scales.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

namespace opensampl_pitch {

inline constexpr std::array<float, 4> defaultControls {{0.f, 0.f, 0.82f, 0.5f}};

inline int key(float value) noexcept { return std::clamp(int(value * 12.f), 0, 11); }
// Legacy controls used exact 7-bit hardware positions. Extended selections use
// the midpoint between positions so saved projects and presets retain their scale.
inline int scale(float value) noexcept {
    const float code = value * 127.f;
    const int slot = int(code);
    if (slot >= 3 && slot < int(opensampl_scales::selectableLevelScales.size()) &&
        std::abs(code - (float(slot) + .5f)) < .001f) return slot;
    return std::clamp(int(value * 3.f), 0, 2);
}

inline float scaleControl(float position) noexcept {
    const auto count = int(opensampl_scales::selectableLevelScales.size());
    const int slot = std::clamp(int(position * float(count)), 0, count - 1);
    constexpr std::array<float, 3> original {0.f, .5f, 1.f};
    return slot < 3 ? original[size_t(slot)] : (float(slot) + .5f) / 127.f;
}

inline const auto& scaleDefinition(float value) noexcept {
    return opensampl_scales::levelScales[opensampl_scales::selectableLevelScales[size_t(scale(value))]];
}
// Physical knob order for the normal and shifted rows.
inline constexpr std::array<int, 6> panelParameters {{2, 4, 5, 3, 1, 0}};

inline float panelControl(int parameter, float position, float previous) noexcept {
    if (parameter == 2 || parameter == 3) {
        const bool root = parameter == 2;
        const int old = root ? key(previous) : scale(previous);
        const int count = root ? 12 : int(opensampl_scales::selectableLevelScales.size());
        const int next = std::min(int(position * float(count)), count - 1);
        if (next == old) return previous;
        // Require a physical step past the boundary to reject CC jitter.
        constexpr float margin = 1.f / 127.f;
        if (next > old && position < 1.f && position < float(old + 1) / count + margin)
            return previous;
        if (next < old && position > 0.f && position > float(old) / count - margin)
            return previous;
        return root ? (float(next) + .5f) / count : scaleControl(position);
    }
    return position > 0.f && position < 1.f && std::abs(position - previous) < 1.5f / 127.f
        ? previous : position;
}

inline float speedMs(float value) noexcept {
    const float slow = 1.f - std::clamp(value, 0.f, 1.f);
    return 200.f * slow * slow;
}
inline float formantSemitones(float value) noexcept {
    const float offset = std::clamp(value, 0.f, 1.f) - 0.5f;
    return std::abs(offset) < 0.004f ? 0.f : 12.f * offset;
}

struct MeterReading {
    int inputNote = -1;
    int targetNote = -1;
    int cents = 0;
};

class Corrector {
public:
    // Only the control thread allocates an engine. Once published, it
    // remains at the same address until the app and audio thread shut down.
    void prepare(float rate);
    bool isPrepared() const noexcept { return backend.load(std::memory_order_acquire) != nullptr; }

    void configure(float strength, float mix, const std::array<float, 4>& controls) noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire))
            effect->configure(strength, mix, controls);
    }
    void reset() noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire)) effect->reset();
    }
    void process(float& left, float& right) noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire)) effect->process(left, right);
    }
    MeterReading meter() const noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire)) return effect->meter();
        return {};
    }
    void clearMeter() noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire)) effect->clearMeter();
    }
    int latencySamples() const noexcept {
        if (auto* effect = backend.load(std::memory_order_acquire)) return effect->latencySamples();
        return 0;
    }

    class Backend {
    public:
        virtual ~Backend() = default;
        virtual void configure(float strength, float mix, const std::array<float, 4>& controls) noexcept = 0;
        virtual void reset() noexcept = 0;
        virtual void process(float& left, float& right) noexcept = 0;
        virtual MeterReading meter() const noexcept = 0;
        virtual void clearMeter() noexcept = 0;
        virtual int latencySamples() const noexcept = 0;
    };

private:
    std::unique_ptr<Backend> owner;
    std::atomic<Backend*> backend {nullptr};
};

} // namespace opensampl_pitch
