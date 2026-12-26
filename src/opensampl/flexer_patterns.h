// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace opensampl_flexer {

struct Pattern {
    bool populated = false;
    unsigned fader = 0;
    std::array<float, 16> platter {};
};

// Banks A-D start with factory patterns. Atomic controls allow audio reads
// during surface edits and while a project publishes its saved patterns.
class PatternBank {
public:
    static constexpr size_t size = 128;

    struct Slot {
        std::array<std::atomic<float>, 16> platter {};
        std::atomic<unsigned> fader {0};
        std::atomic<bool> populated {false};
    };

    PatternBank();
    Slot& slot(size_t index) { return slots[index]; }
    Pattern snapshot(size_t index) const;
    void replace(size_t index, const Pattern& pattern);
    void copy(int source, int destination);
    float platterAt(int pad, float position) const noexcept;
    float faderAt(int pad, float position) const noexcept;

private:
    std::array<Slot, size> slots;
};

// Preserve the lifetime of the preexisting shared Flexer pattern bank.
extern PatternBank flexerPatterns;

} // namespace opensampl_flexer
