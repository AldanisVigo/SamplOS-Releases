// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

void OpenSamplApp::drawSamplerPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const auto fg = paint.fg;
    const auto panel = paint.panel;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    paint.box(9,69,302,121,panel);
    const int state=captureState.load();
    const bool recordingPad = state == 1 && rollingCapture.recording() && rollingCapture.activePad() >= 0;
    paint.text(recordingPad ? "RECORDING PAD " + juce::String(rollingCapture.activePad() % 16 + 1) :
         state==1?"RECORDING INPUT":state==0?"READY TO SAMPLE":"PROCESSING TAKE",18,80,284,32,17,state==1?juce::Colour(0xffed5754):fg);
    paint.text(juce::String(double(capturedFrames.load())/double(audio_rate),1)+" SEC",18,123,284,34,25,accent);
    paint.text(rollingCapture.recording()
             ? (state == 0 ? "TAP A PAD TO START  |  B1 CANCEL"
                           : state == 1 ? (rollingCapture.activePad() >= 0
                                ? juce::String("TAP ANOTHER TO CHOP  |  SAME PAD OR STOP")
                                : juce::String("PUSH WHEEL, STOP OR SAMPLE REC"))
                                : juce::String("PREPARING PAD ASSIGNMENT"))
             : "PUSH WHEEL: START / STOP",18,169,284,16,11,dim);
}
