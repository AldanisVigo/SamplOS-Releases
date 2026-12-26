// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "dsp/stereo_frame_queue.h"
#include <thread>
#include <string>
#include <vector>

namespace opensampl {

struct CaptureState {
    // 0 idle, 1 recording, 2 stop requested, 3 stopped and ready to write.
    // Only audio thread transitions 2 -> 3, preventing capture buffer write races.
    std::atomic<int> captureState {0};
    std::atomic<size_t> capturedFrames {0};
    // Arranger capture: UI confirms first; audio callback starts after count-in.
    std::atomic<bool> arrangerRecordWarning {false};
    std::atomic<const char*> arrangerRecordError {nullptr};
    std::atomic<bool> arrangerCapture {false};
    std::atomic<int> arrangerCaptureTrack {0};
    std::atomic<int64_t> arrangerCaptureTick {0};
    std::atomic<int64_t> arrangerCaptureEndTick {0}; // exclusive, zero for an unbounded take
    std::atomic<float> arrangerCaptureBpm {120};
    // SPSC ring: audio callback writes PCM, worker streams WAV to SD card.
    dsp::StereoFrameQueue<int16_t> streamRing {1u << 19};
    std::atomic<bool> streamStop {false}, streamFailed {false};
    std::thread streamThread;
    std::string streamPath;
    uint64_t streamWritten = 0; // Read by the service thread after joining the writer.

    std::vector<float> captureBuffer; // allocated once, written only by audio thread
};

} // namespace opensampl
