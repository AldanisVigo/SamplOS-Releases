// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/sample_flatten.h"
#include <juce_graphics/juce_graphics.h>
#include <future>
#include <memory>

struct SurfaceEvent;
class OpenSamplApp;

// Bakes a pad's sample edits, envelope, EQ and LFO into a new WAV on the SD card.
class FlattenController {
public:
    explicit FlattenController(OpenSamplApp& app);
    ~FlattenController();
    FlattenController(const FlattenController&) = delete;
    FlattenController& operator=(const FlattenController&) = delete;

    bool active() const;
    bool busy() const;
    void openForSelectedPad();
    bool surface(const SurfaceEvent& event);
    void draw(juce::Graphics& g);
    void service();
    void shutdown();

private:
    using Settings = opensampl_sample_flatten::Settings;
    Settings flattenParameters(unsigned pad) const;
    void startFlatten();

    struct Impl;
    OpenSamplApp& app;
    std::unique_ptr<Impl> impl;
};
