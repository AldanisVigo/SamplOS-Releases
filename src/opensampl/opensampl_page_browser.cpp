// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

namespace {
constexpr const char* browserRootNames[] = {"FACTORY SOUNDS", "INTERNAL USER", "SD CARD"};
}

void OpenSamplApp::drawBrowserPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto& files = frame.files;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const bool sources = browserDirectory == juce::File();
    const auto browserRoots = browserStorageRoots();
    drawFileList(paint, true, *files, browserIndex.load(), sources ? juce::String("STORAGE") : browserDirectory.getFileName(),
        "EMPTY FOLDER", [&](const juce::File& file) {
            if (sources) for (int root = 0; root < 3; ++root)
                if (file == browserRoots[root]) return juce::String(browserRootNames[root]);
            return file.getFileName();
        });
    const int statusY = browserRowsTop + soundBrowserVisibleRows * browserRowHeight + 2;
    if (browserForAudioTrack.load()) {
        paint.text(audioClipImportError ? juce::String(audioClipImportError) :
                 juce::String("PUSH OR B3 TO INSERT AT PLAYHEAD"),
             17, statusY, 285, 12, 10, accent);
        paint.text("S+B1 SEARCH  |  S+B3 MATCH  |  PAD 8 ORIGINAL", 17, statusY + 12, 285, 10, 9, dim);
    } else {
        const int destination = browserDestinationPad.load();
        const int result = browserAssignmentNotice.load();
        const auto padName = [](int p) {
            return "PAD " + juce::String(p % 16 + 1) + " / " +
                juce::String::charToString(juce::juce_wchar('A' + p / 16));
        };
        paint.text(padName(destination) + "  |  S+B2 EXPANSIONS", 17, statusY, 286, 12, 11, accent);
        if (!result) paint.text("S+B1 SEARCH  |  S+B3 MATCH SAMPLES", 17, statusY + 12, 286, 10, 9, dim);
        if (result)
            paint.text(padName(std::abs(result) - 1) + (result > 0 ? "  LOADED" : "  LOAD FAILED"),
                 17, statusY + 12, 286, 10, 9, result > 0 ? fg : juce::Colour(0xffff7777));
    }
}
