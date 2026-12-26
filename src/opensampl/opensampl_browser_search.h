// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/lyrics_editor.h"
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <vector>

struct SurfaceEvent;
class OpenSamplApp;

// Owns the sample/keygroup text search screen: phone-keypad query entry,
// background index scan and result browsing.
class BrowserSearchController {
public:
    struct Item {
        juce::File file, root;
    };
    using Results = std::vector<Item>;

    explicit BrowserSearchController(OpenSamplApp& app);
    ~BrowserSearchController();
    BrowserSearchController(const BrowserSearchController&) = delete;
    BrowserSearchController& operator=(const BrowserSearchController&) = delete;

    bool active() const;
    bool editing() const;
    bool pending() const;
    bool busy() const;
    std::shared_ptr<const Results> results() const;
    juce::String query() const;

    bool surface(const SurfaceEvent& event);
    void draw(juce::Graphics& g);
    void service();
    void close();
    void requestRefresh();
    void audition(bool automatic, double rate = 1.0);
    void shutdown();

private:
    struct Impl;
    OpenSamplApp& app;
    std::unique_ptr<Impl> impl;
};
