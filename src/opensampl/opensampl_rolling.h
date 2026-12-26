// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <juce_core/juce_core.h>

namespace juce { class Graphics; }
struct SurfaceEvent;
class SurfaceLights;
class OpenSamplApp;

// Shares pad assignment between the Main recorder and Rolling Capture.
class RollingCaptureController {
public:
    enum class Stage { Closed, Preparing, Select, Confirm, Saving, Error };

    explicit RollingCaptureController(OpenSamplApp& app);
    Stage stage() const { return reviewStage.load(); }
    bool recording() const { return recorderActive.load(std::memory_order_relaxed); }
    int activePad() const { return recordingPad; }

    void armRecorder(bool enabled, int bank, int sequence);
    bool recorderSurface(const SurfaceEvent&);
    void prepareAssignment(size_t frames);

    bool surface(const SurfaceEvent&);
    bool lights(SurfaceLights&);
    void draw(juce::Graphics&);
    void service();

private:
    OpenSamplApp& app;
    std::atomic<Stage> reviewStage {Stage::Closed};
    struct RollingSlice {
        int pad = -1; // -1 for an unreserved take that can be assigned to any pad
        std::vector<uint32_t> frames;
    };
    std::vector<RollingSlice> slices;
    static int sliceForPad(const std::vector<RollingSlice>&, size_t pad);
    const std::vector<uint32_t>* audioForPad(size_t pad) const;
    std::array<bool, 128> destinations {};
    std::array<bool, 16> consumedPads {};
    uint64_t historyEnd = 0, requestId = 0;
    int reviewBank = 0, reviewSequence = 0;
    std::atomic<bool> recorderActive {false};
    int recordingPad = -1;
    struct MainSampleRecordSlice {
        int pad = -1;
        size_t start = 0;
        size_t end = 0;
        bool closed = false;
        bool micStart = false;
        size_t stopFrame = 0;
        bool micStop = false;
    };
    std::vector<MainSampleRecordSlice> recordedSlices; // guarded by insertAutomationMutex
    bool assigningRecording = false;
    juce::String message;
};
