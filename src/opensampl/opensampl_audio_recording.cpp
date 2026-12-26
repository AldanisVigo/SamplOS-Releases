// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"


void OpenSamplApp::publishCapturedFrames(bool captureArrangerForBlock, size_t takeFrames, const int16_t* streamBlock,
                                           size_t streamFrames, bool padTakeFinished) {
    if (captureArrangerForBlock) {
        if (streamFailed.load(std::memory_order_relaxed) || !streamRing.push(streamBlock, streamFrames)) {
            streamFailed.store(true, std::memory_order_release);
            captureState.store(3, std::memory_order_release);
        } else {
            capturedFrames.store(takeFrames + streamFrames, std::memory_order_relaxed);
        }
    } else if (padTakeFinished) {
        captureState.store(3, std::memory_order_release);
    }
}
