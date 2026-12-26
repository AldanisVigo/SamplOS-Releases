// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/opensampl_browser_search.h"
#include <juce_graphics/juce_graphics.h>
#include <memory>

struct SurfaceEvent;
class OpenSamplApp;

// Finds samples in a folder or browser search results that match the current
// project key and tempo, caching analysed tags between sessions.
class SampleMatchController {
public:
    explicit SampleMatchController(OpenSamplApp& app);
    ~SampleMatchController();
    SampleMatchController(const SampleMatchController&) = delete;
    SampleMatchController& operator=(const SampleMatchController&) = delete;

    bool active() const;
    bool surface(const SurfaceEvent& event);
    void draw(juce::Graphics& g);
    void service();
    void close();
    void shutdown();

private:
    struct Scan;
    struct Cache;
    static void scanSampleMatches(juce::File folder, juce::File root,
                                  std::shared_ptr<const BrowserSearchController::Results>,
                                  std::shared_ptr<Scan>, std::shared_ptr<Cache>);
    void begin();
    void filter();
    void audition(bool automatic);

    struct Impl;
    OpenSamplApp& app;
    std::unique_ptr<Impl> impl;
};
