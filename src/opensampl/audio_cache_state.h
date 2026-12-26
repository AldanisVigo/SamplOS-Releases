// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace opensampl {

struct AudioCacheState {
    // Disk-backed playback cache. Worker performs all file I/O; callback only
    // reads an immutable, bounded PCM window. Supports long recordings.
    struct AudioWindow {
        uint64_t clipId = 0;
        int64_t firstFrame = 0;
        uint64_t sourceFrames = 0;
        uint32_t sampleRate = 0;
        std::string source;
        std::shared_ptr<const std::vector<float>> pcm;
    };
    std::shared_ptr<const std::vector<AudioWindow>> audioWindows;
    std::atomic<bool> audioWorkerStop {false};
    std::atomic<int64_t> audioWantedTick {0};
    std::thread audioWorker;
};

} // namespace opensampl
