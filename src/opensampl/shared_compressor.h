// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
namespace opensampl_fx {
struct CompressorResult { float gain; float reductionDb; };
struct CompressorSettings {
    float thresholdDb = -24.f;
    float ratio = 4.f;
    float kneeDb = 0.f;
    float makeup = 1.f;
    float attackCoeff = 0.01f;
    float releaseCoeff = 0.001f;
};
// Shared stereo-linked compressor transfer function used by pad and track buses.
inline CompressorResult compressorGain(float envelope, float thresholdDb, float ratio,
                                       float kneeDb, float makeup) noexcept {
    const float envDb = 20.f * std::log10(std::max(envelope, 1.e-8f));
    const float above = envDb - thresholdDb;
    ratio = std::max(ratio, 1.f);
    const float compressedDb = kneeDb > 0.01f && above > -kneeDb*.5f && above < kneeDb*.5f
        ? (1.f/ratio-1.f)*std::pow(above+kneeDb*.5f,2.f)/(2.f*kneeDb)
        : (above>0.f ? (1.f/ratio-1.f)*above : 0.f);
    return {std::pow(10.f, compressedDb/20.f)*makeup, -compressedDb};
}
// The same envelope follower and gain kernel for pad voices and arranger tracks.
inline CompressorResult processCompressor(float& left, float& right, float& envelope,
                                          const CompressorSettings& settings) noexcept {
    const float peak = std::max(std::abs(left), std::abs(right));
    envelope += (peak-envelope)*(peak>envelope ? settings.attackCoeff : settings.releaseCoeff);
    const auto result = compressorGain(envelope, settings.thresholdDb, settings.ratio,
                                       settings.kneeDb, settings.makeup);
    left *= result.gain;
    right *= result.gain;
    return result;
}
}
