// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/sample.h"
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <vector>

struct SurfaceEvent;
class OpenSamplApp;

// Owns the SmartKit workflow: source selection, background hit analysis,
// kit rendering and kit installation into a free sequence.
class SmartKitController {
public:
    explicit SmartKitController(OpenSamplApp& app);
    ~SmartKitController();
    SmartKitController(const SmartKitController&) = delete;
    SmartKitController& operator=(const SmartKitController&) = delete;

    bool surface(const SurfaceEvent& event);
    void open();
    void draw(juce::Graphics& g);
    void service();
    void shutdown();

    bool closed() const { return smartKitStage == SmartKitStage::Closed; }
    bool active() const { return smartKitStage != SmartKitStage::Closed; }
    bool review() const { return smartKitStage == SmartKitStage::Review; }
    bool separating() const { return smartKitStage == SmartKitStage::Separating; }
    bool busy() const;
    int padLightCount() const { return smartKitPadLights.load(); }
    int stemMask() const;

    void stemCanceled();
    void stemFailed(const juce::String& message);
    void stemCompleted(std::array<std::shared_ptr<const opensampl::Sample>, 4> samples);

private:
    enum class SmartKitStage { Closed, Setup, Separating, Analyzing, Review, Saving };
    enum class SmartKitMode { Drums, Bass, Melodic, Vocals, Full, Chromatic, Count };
    struct SmartHit {
        std::shared_ptr<const opensampl::Sample> sample;
        int category = 0;
        std::array<float, 25> peaks {};
    };

    void startAnalysis();
    void startSave();
    void close();

    OpenSamplApp& app;
    SmartKitMode smartKitMode = SmartKitMode::Drums;
    SmartKitStage smartKitStage = SmartKitStage::Closed;
    std::atomic<int> smartKitPadLights {-1};
    juce::String smartKitStatus;
    int smartKitSensitivity = 2, smartKitPad = 0, smartKitSequence = 0, smartKitTarget = -1;
    std::array<bool, 16> smartKitConsumed {};
    std::array<std::shared_ptr<const opensampl::Sample>, 4> smartKitStems;
    std::vector<SmartHit> smartKitHits;
    std::future<std::vector<SmartHit>> smartKitAnalysis;
    std::future<juce::File> smartKitSave;
    std::shared_ptr<std::atomic<bool>> smartKitCancel = std::make_shared<std::atomic<bool>>(false);
};
