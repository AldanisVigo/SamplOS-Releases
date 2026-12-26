// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <memory>

struct SurfaceEvent;
class OpenSamplApp;

// Browses, creates and recalls channel insert presets for the arranger mixer.
class MixerPresetsController {
public:
    explicit MixerPresetsController(OpenSamplApp& app);
    ~MixerPresetsController();
    MixerPresetsController(const MixerPresetsController&) = delete;
    MixerPresetsController& operator=(const MixerPresetsController&) = delete;

    bool surface(const SurfaceEvent& event);
    void draw(juce::Graphics& g);

    bool isOpen() const;
    bool naming() const;
    bool confirming() const;
    void close();

private:
    void scanMixerPresets();
    bool saveMixerPreset();
    bool recallMixerPreset();

    struct Impl;
    OpenSamplApp& app;
    std::unique_ptr<Impl> impl;
};
