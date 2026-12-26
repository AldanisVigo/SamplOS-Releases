// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

void OpenSamplApp::drawPadFxPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto panel = paint.panel;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto blue = paint.blue;
    paint.box(9,69,302,121,panel);
    paint.text("DRIVE",18,80,100,22,13,fg);paint.text(juce::String(drive.load(),2),243,80,55,22,13,accent,juce::Justification::centredRight);
    paint.meter(18,107,282,drive.load(),accent);
    paint.text("LOW PASS",18,125,100,22,13,fg);paint.text(juce::String(cutoff.load(),2),243,125,55,22,13,accent,juce::Justification::centredRight);
    paint.meter(18,152,282,cutoff.load(),blue);
    paint.text("PUSH: SELECT  /  WHEEL: EDIT",18,172,284,17,11,dim);
}
