// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/opensampl_app.h"

struct OpenSamplApp::RenderStageTimer {
    explicit RenderStageTimer(OpenSamplApp& app)
        : app(app), stageStart(std::chrono::steady_clock::now()) {}
    void record(unsigned path, unsigned stage) {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - stageStart).count();
        const uint64_t us = static_cast<uint64_t>(std::max<int64_t>(0, elapsed));
        app.stageTotalUs[path][stage].fetch_add(us, std::memory_order_relaxed);
        auto peak = app.stagePeakUs[path][stage].load(std::memory_order_relaxed);
        while (us > peak && !app.stagePeakUs[path][stage].compare_exchange_weak(
            peak, us, std::memory_order_relaxed, std::memory_order_relaxed)) {}
        stageStart = now;
    }

private:
    OpenSamplApp& app;
    std::chrono::steady_clock::time_point stageStart;
};


struct OpenSamplApp::LegacyTransportStart {
    unsigned requestedStop;
    bool startingVocal;
    std::shared_ptr<LooperTake> looperForBlock;
    bool startingLooperArrangement;
    int64_t position;
    bool midiOutputStopped;
};

struct OpenSamplApp::VoiceInsertSnapshot {
    int type;
    float amount, wet;
    const InsertCoeffs* prepared;
    std::array<float, 3> timeExtras;
    opensampl_fx::AdvancedControls advanced {};
    opensampl_input_fx::ExternalFrameInsert plugin;
};

struct OpenSamplApp::VoicePadControl {
    float attack, decay, sustain, release, gain, pan, stretch;
    float fadeIn, fadeOut;
    bool loop, gated;
};

struct OpenSamplApp::VoiceInsertMeters {
    int analyzedPad, analyzedSlot, analyzedType;
    bool trackFxAnalyzing, instrumentFxAnalyzing;
    float compInput = 0.f, compReduction = 0.f, compOutput = 0.f;
    float padInsertInput = 0.f, padInsertWet = 0.f, padInsertReduction = 0.f;
    float limiterReduction = 0.f;

    bool focused(unsigned pad, unsigned fx) const {
        return int(pad) == analyzedPad && int(fx) == analyzedSlot;
    }
    void measure(float dryL, float dryR, float wetL, float wetR, float mix) {
        const float input = std::max(std::abs(dryL), std::abs(dryR));
        const float output = std::max(std::abs(wetL), std::abs(wetR));
        padInsertInput = std::max(padInsertInput, input);
        const bool reflection = analyzedType == 13 || analyzedType == 14;
        const float displayed = reflection ? output * mix :
            std::max(std::abs(dryL + (wetL - dryL) * mix), std::abs(dryR + (wetR - dryR) * mix));
        padInsertWet = std::max(padInsertWet, displayed);
        if (analyzedType != 5 && input > 1.e-5f)
            padInsertReduction = std::max(padInsertReduction, mix * (1.f - output / input));
    }
};

struct OpenSamplApp::ReadyAudioClip { const opensampl_playlist::Clip* clip; const AudioWindow* window; };

struct OpenSamplApp::InstrumentVoiceRoute {
    const opensampl_instruments::Assignment* instrument = nullptr;
    int track = -2;
    int bus = -1;
    bool inserts = false;
};


namespace opensampl_audio {
inline constexpr int ratchetDivisions[] {1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 80, 96, 112, 128};
}
