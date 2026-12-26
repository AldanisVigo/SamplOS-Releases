// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <memory>

struct SurfaceEvent;
class OpenSamplApp;

// Owns the AI sample generation workflow: prompt entry, context summary,
// background generator process, confirmation and pad assignment.
class GenerateController {
public:
    explicit GenerateController(OpenSamplApp& app);
    ~GenerateController();
    GenerateController(const GenerateController&) = delete;
    GenerateController& operator=(const GenerateController&) = delete;

    bool surface(const SurfaceEvent& event);
    void open();
    void draw(juce::Graphics& g);
    void service();
    void shutdown();

    bool closed() const;
    bool active() const;
    bool promptOpen() const;
    bool confirmOpen() const;
    bool busy() const;

private:
    juce::String generationContext() const;
    const char* generationProgressionGenre() const;
    void startGeneration();

    struct Impl;
    OpenSamplApp& app;
    std::unique_ptr<Impl> impl;
};
