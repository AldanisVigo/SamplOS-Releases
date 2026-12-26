// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace opensampl {

struct PadSelectionState {
    std::atomic<int> currentStep {0}; // sixteenth-note cursor in the active sequence
    // Home SHIFT+ERASE copy gesture; surface thread owns destination mask.
    std::atomic<bool> eraseHeld {false};
    std::array<std::atomic<bool>, 128> erasePadHeld {};
    // Store pad index + 1 until the physical release, even across bank changes.
    std::array<int, 16> erasePadTargets {};
    int64_t eraseLastTick = -1;
    int eraseLastSequence = -1;

    std::atomic<int> clearPadConfirm {-1}; // -1 = closed, otherwise absolute pad index
    std::atomic<int> clearPadStop {-1}; // audio thread owns voice shutdown
    bool padCopyActive = false;
    int padCopySource = -1;
    std::array<bool, 128> padCopyDestinations {};

    std::atomic<int> selectedPad {0}; // absolute pad 0..127
    static constexpr int browserPanelTop = 69;
    static constexpr int browserRowsTop = browserPanelTop + 28;
    static constexpr int browserRowHeight = 23;
    static constexpr int browserVisibleRows = 4;
    static constexpr int soundBrowserVisibleRows = 5;
    std::atomic<int> browserDestinationPad {0}; // selected by tapping a pad in the sound browser
    std::atomic<int> activeBank {0}; // bank A..H
    std::array<std::atomic<int>, 16> physicalPadBank {}; // keep note-off routed to original bank
    std::atomic<int> page {0}; // Pads, Sample, Sequence, Mixer, System, Browser, Recorder, Song, FX
    std::atomic<int> parameter {0};
    std::atomic<float> master {0.8f};
};

} // namespace opensampl
