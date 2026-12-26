// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/mix_export.h"
#include "opensampl/project_preview_capture.h"
#include <juce_core/juce_core.h>

namespace opensampl {

struct MixExportState {
    opensampl_preview::Capture mixExportCapture {};
    opensampl_export::MixWriter mixWriter;
    opensampl_export::AlignedWriter alignedWriter;
    std::atomic<bool> alignedExport {false}, exportOptionsOpen {false};
    bool alignedWriteFailed = false;
    std::atomic<bool> mixExportRequested {false}, mixExportActive {false};
    std::atomic<bool> mixExportPreview {false};
    std::atomic<bool> mixExportStart {false}, mixExportCancel {false};
    std::atomic<uint64_t> mixExportFramesLeft {0};
    uint64_t mixExportTotalFrames = 0;
    std::atomic<int> mixExportTrack {-1}; // -1 renders the full mix.
    std::atomic<uint64_t> bounceLeadFrames {0};
    std::atomic<int> bounceConfirmTrack {-1};
    std::atomic<uint32_t> bounceSelection {0}, mixBounceTracks {0};
    std::atomic<float> mixBouncePeak {0.f};
    static constexpr float mixBounceHeadroom = 256.f;

    std::atomic<bool> bounceReplaceOriginal {false};
    int bounceEmptyTrack = -1;
    int64_t bounceStartTick = 0, bounceLengthTicks = 0;
    juce::File bounceDirectory;

    std::shared_ptr<const juce::String> mixExportResult;
    bool waitingForExportAudio = false;
    std::chrono::steady_clock::time_point mixExportStartDeadline {};
};

} // namespace opensampl
