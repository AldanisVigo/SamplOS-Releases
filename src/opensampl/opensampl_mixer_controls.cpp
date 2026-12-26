// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/analog_insert_panel.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/shared_fx_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl_fx::applyEq6Preset;
using opensampl_fx::arrangerFactoryPreset;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

OpenSamplApp::SavedArrangerInsert OpenSamplApp::makeChannelFactoryInsert(int type, int index) {
    SavedArrangerInsert result;
    result.type = type;
    const auto preset = arrangerFactoryPreset(type, index);
    result.amount = preset.amount;
    result.mix = preset.mix;
    if (type == 9) {
        std::array<std::atomic<float>, 20> bands {};
        applyEq6Preset(bands, index);
        for (size_t p = 0; p < bands.size(); ++p) result.eq[p] = bands[p].load();
    } else if (type == 2) {
        std::copy_n(preset.extra, result.compressor.size(), result.compressor.begin());
    } else if (type == 6 || type == 7) {
        std::copy_n(preset.extra, result.time.size(), result.time.begin());
    } else if (type == opensampl_fx::arrangerPitchEffect) {
        std::copy_n(preset.extra, result.pitch.size(), result.pitch.begin());
    } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
        result.advanced = opensampl_fx::defaultAdvancedControls(type);
        const auto count = std::min(6, opensampl_fx::advancedParameterCount(type) - 2);
        std::copy_n(preset.extra, count, result.advanced.begin());
    }
    return result;
}

void OpenSamplApp::applyArrangerPreset(int channel, int slot, int type) {
    const bool input = channel == 32;
    const size_t index = input ? size_t(33) : mixerInsertEditorIndex(channel);
    const int target = (channel * inputSlotCount + slot) * opensampl_fx::arrangerEffectCount + type;
    const int count = type == 9 ? 8 : 4;
    arrangerPresetIndex = target == arrangerPresetTarget ? (arrangerPresetIndex + 1) % count : 0;
    arrangerPresetTarget = target;
    const auto preset = arrangerFactoryPreset(type, std::min(arrangerPresetIndex,3));
    const auto apply = [&](auto& dest, const auto& values, size_t count, int parameter) {
        for (size_t i = 0; i < count; ++i) {
            dest[i].store(values[i]);
            captureInsertAutomation(channel, slot, parameter + int(i), values[i]);
        }
    };
    auto& mix = input ? arrangerInputFxMix[slot] : arrangerChannelFxMix[index][slot];
    mix.store(preset.mix);
    if (type == 9) {
        auto& eq = arrangerEq6Params[index][slot];
        applyEq6Preset(eq, arrangerPresetIndex);
        for (int parameter = 0; parameter < int(eq.size()); ++parameter)
            captureInsertAutomation(channel, slot, parameter, eq[size_t(parameter)].load());
        return;
    }
    auto& amount = input ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[index][slot];
    amount.store(preset.amount);
    captureInsertAutomation(channel, slot, 0, preset.amount);
    captureInsertAutomation(channel, slot, 1, preset.mix);
    if (type == 2) apply(arrangerCompressorParams[index][slot], preset.extra, 5, 2);
    else if (type == 5 || type == 6 || type == 7) apply(arrangerTimeFxParams[index][slot], preset.extra, 3, 2);
    else if (type == opensampl_fx::arrangerPitchEffect) apply(arrangerPitchParams[index][slot], preset.extra, 4, 2);
    else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
        auto values = opensampl_fx::defaultAdvancedControls(type);
        const int extra = opensampl_fx::advancedParameterCount(type) - 2;
        std::copy_n(preset.extra, std::min(extra,6), values.begin());
        apply(arrangerAdvancedParams[index][slot], values, size_t(extra), 2);
    }
}
void OpenSamplApp::startPitchKeyAnalysis(int channel, int slot) {
    if (pitchKeyAnalysis.valid()) return;
    pitchKeyChannel = channel;
    pitchKeySlot = slot;
    pitchKeyInstrumentSequence = channel == instrumentFxChannel ? activePattern.load() : -1;
    if (!playing.load()) {
        pitchKeyMessage = "PLAY THE BACKING TRACK";
        return;
    }
    const auto& parameters = arrangerPitchParams[channel == 32 ? 33 : mixerInsertEditorIndex(channel)][size_t(slot)];
    pitchKeyOriginalRoot = parameters[0].load();
    pitchKeyOriginalScale = parameters[1].load();
    const auto through = rollingAudio.latest();
    pitchKeyAnalysis = std::async(std::launch::async, [this, through] {
        std::vector<uint32_t> frames;
        opensampl_sample_analysis::Result result;
        if (!rollingAudio.copy(through, frames)) return result;
        const size_t count = std::min(frames.size(), size_t(audio_rate * 8));
        std::vector<float> audio;
        audio.reserve(count * 2);
        for (size_t i = frames.size() - count; i < frames.size(); ++i) {
            audio.push_back(float(int16_t(frames[i] & 0xffffu)) / 32768.f);
            audio.push_back(float(int16_t(frames[i] >> 16)) / 32768.f);
        }
        opensampl_sample_analysis::detectKey(audio, 0, count, audio_rate, result);
        return result;
    });
    pitchKeyMessage = "LISTENING TO MIX...";
}

void OpenSamplApp::servicePitchKeyAnalysis() {
    if (!pitchKeyAnalysis.valid() ||
        pitchKeyAnalysis.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    opensampl_sample_analysis::Result result;
    try { result = pitchKeyAnalysis.get(); }
    catch (const std::exception&) {}
    const int channel = mixerInsertEditorChannel();
    const bool input = channel == 32;
    const int slot = (input ? arrangerInputFxSlot : arrangerChannelFxSlot).load();
    if (page.load() != 3 || !mixerInsertEditorOpen() ||
        !arrangerFxDetailOpen.load() || channel != pitchKeyChannel || slot != pitchKeySlot ||
        (channel == instrumentFxChannel && activePattern.load() != pitchKeyInstrumentSequence)) {
        pitchKeyMessage.clear();
        return;
    }
    const size_t index = mixerInsertEditorIndex(channel);
    auto& parameters = arrangerPitchParams[input ? 33 : index][size_t(slot)];
    const int type = (input ? arrangerInputFxType[slot] : arrangerChannelFxType[index][slot]).load();
    if (type != opensampl_fx::arrangerPitchEffect || parameters[0].load() != pitchKeyOriginalRoot ||
        parameters[1].load() != pitchKeyOriginalScale) {
        pitchKeyMessage.clear();
        return;
    }
    using Tonality = opensampl_sample_analysis::Result::Tonality;
    if (result.root < 0 || result.tonality == Tonality::Note) {
        pitchKeyMessage = "NO CLEAR KEY | PLAY MORE OF THE SONG";
        return;
    }
    EditHistoryScope history(*this, !editTakeActive());
    const float key = (float(result.root) + .5f) / 12.f;
    const float scale = result.tonality == Tonality::Major ? .5f : 1.f;
    parameters[0].store(key);
    parameters[1].store(scale);
    captureInsertAutomation(channel, slot, 2, key);
    captureInsertAutomation(channel, slot, 3, scale);
    publishInstrumentInsertEdits();
    pitchKeyMessage = "KEY AND SCALE SET FROM MIX";
}
opensampl_fx::AnalogReadout OpenSamplApp::analogReadout(int type, int meterType) const {
    opensampl_fx::AnalogReadout result;
    if (insertVisualMeterType.load(std::memory_order_acquire) == (meterType < 0 ? type : meterType)) {
        result.input = insertVisualMeters[0].load(std::memory_order_relaxed);
        result.wet = insertVisualMeters[1].load(std::memory_order_relaxed);
        result.reduction = insertVisualMeters[2].load(std::memory_order_relaxed);
        if (type == opensampl_fx::arrangerAutoFilterEffect)
            result.frequencyOverride = insertVisualFilterFrequency.load(std::memory_order_relaxed);
        for (size_t band = 0; band < opensampl_fx::multibandBandCount; ++band) {
            result.bandInput[band] = insertVisualMeters[3 + band].load(std::memory_order_relaxed);
            result.bandReduction[band] = insertVisualMeters[3 + opensampl_fx::multibandBandCount + band].load(std::memory_order_relaxed);
        }
    }
    if (type != 1 && type != 5 && type != opensampl_fx::padLowPassPanel && type != opensampl_fx::padTiltPanel &&
        type != opensampl_fx::arrangerNotchEffect &&
        type != opensampl_fx::arrangerBandPassEffect && type != opensampl_fx::arrangerAutoFilterEffect) return result;
    const unsigned end = eqAnalyzerWrite.load(std::memory_order_acquire);
    if (end < eqAnalyzerSize) return result;
    constexpr float pi = juce::MathConstants<float>::pi;
    std::array<float, eqAnalyzerSize> samples {};
    for (unsigned i = 0; i < eqAnalyzerSize; ++i) {
        const float window = .5f - .5f * std::cos(2.f * pi * float(i) / float(eqAnalyzerSize - 1));
        samples[i] = window * eqAnalyzerAudio[(end - eqAnalyzerSize + i) & (eqAnalyzerSize - 1)].load(std::memory_order_relaxed);
    }
    for (size_t bin = 0; bin < result.spectrum.size(); ++bin) {
        const float frequency = 40.f * std::pow(400.f, float(bin) / float(result.spectrum.size() - 1));
        const float coefficient = 2.f * std::cos(2.f * pi * frequency / float(audio_rate));
        float previous = 0.f, before = 0.f;
        for (const float reading : samples) {
            const float current = reading + coefficient * previous - before;
            before = previous;
            previous = current;
        }
        const float power = std::max(0.f, previous * previous + before * before - coefficient * previous * before);
        const float amplitude = 4.f * std::sqrt(power) / float(eqAnalyzerSize);
        result.spectrum[bin] = std::clamp((20.f * std::log10(std::max(amplitude, 1.e-5f)) + 72.f) / 72.f, 0.f, 1.f);
    }
    return result;
}
void OpenSamplApp::resetInputInserts(bool useDefaults) {
    using T = opensampl_input_fx::Type;
    constexpr std::array<T, inputSlotCount> types {
        T::Eq6, T::DeEsser, T::PitchCorrection, T::Reverb, T::Delay,
        T::Off, T::Off, T::Off
    };
    constexpr std::array<float, inputSlotCount> mixes {1.f, 1.f, 1.f, .15f, .10f, 1.f, 1.f, 1.f};
    constexpr std::array<float, 6> frequencies {80.f, 220.f, 600.f, 1700.f, 4700.f, 12000.f};
    arrangerInputFxSlot.store(0);
    for (size_t slot = 0; slot < types.size(); ++slot) {
        arrangerInputFxAmount[slot].store(.5f);
        arrangerInputFxMix[slot].store(mixes[slot]);
        arrangerInputFxBypass[slot].store(false);
        for (auto& value : arrangerCompressorParams[33][slot]) value.store(.5f);
        for (auto& value : arrangerTimeFxParams[33][slot]) value.store(.5f);
        for (auto& value : arrangerAdvancedParams[33][slot]) value.store(0.f);
        for (size_t p = 0; p < opensampl_pitch::defaultControls.size(); ++p)
            arrangerPitchParams[33][slot][p].store(opensampl_pitch::defaultControls[p]);
        auto& eq = arrangerEq6Params[33][slot];
        for (size_t b = 0; b < frequencies.size(); ++b) {
            eq[b * 3].store(std::log(frequencies[b] / 30.f) / std::log(600.f));
            eq[b * 3 + 1].store(.5f);
            eq[b * 3 + 2].store(.4f);
        }
        eq[18].store(0.f);
        eq[19].store(0.f);
        arrangerInputFxType[slot].store(int(useDefaults ? types[slot] : T::Off));
    }
}
