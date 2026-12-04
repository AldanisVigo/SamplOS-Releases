#pragma once
#include "opensampl/arranger_input_fx.h"
#include <algorithm>
#include <cstdint>

namespace opensampl_input_capture {
struct Frame { float monitorL, monitorR; int16_t recordL, recordR; };
// A single DSP pass feeds both monitoring and the streaming WAV writer.
// Recording stays pre-pan/pre-monitor-mute. Dry PCM preserves the original ADC bits.
template<size_t SlotCount>
inline Frame process(int32_t adcL, int32_t adcR, float inputGain,
                     bool wetRecording, opensampl_input_fx::InsertChain<SlotCount>& fx,
                     float sampleRate, bool processInserts = true, bool preparedInserts = false) noexcept {
    float l = float(double(adcL) / 2147483648.0) * inputGain;
    float r = float(double(adcR) / 2147483648.0) * inputGain;
    if (processInserts) {
        if (preparedInserts) fx.processPrepared(l,r,sampleRate);
        else fx.process(l,r,sampleRate);
    }
    const auto pcm=[](float x) noexcept -> int16_t {
        return static_cast<int16_t>(std::clamp(x,-1.f,1.f)*32767.f);
    };
    return {l,r,wetRecording?pcm(l):static_cast<int16_t>(adcL>>16),
                 wetRecording?pcm(r):static_cast<int16_t>(adcR>>16)};
}
}
