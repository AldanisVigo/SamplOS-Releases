// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_highpass.h"

namespace opensampl_fx {
// Shared audio-rate dispatch for effects already migrated to canonical DSP.
// Caller retains independent state and handles routing, bypass and wet/dry.
struct ProcessorState { float envelope = 0.f; float reductionDb = 0.f;
    float filterLowL = 0.f, filterLowR = 0.f; };
struct ProcessorParameters {
    float amount = 0.5f;
    CompressorSettings compressor {};
    float ceiling = 0.95f;
    float limiterAttack = 0.01f;
    float limiterRelease = 0.001f;
    float highPassCoefficient = 0.1f;
};
inline bool processShared(Effect effect, float& left, float& right,
                          ProcessorState& state, const ProcessorParameters& p) noexcept {
    switch (effect) {
        case Effect::HighPass:
            processHighPass(left, right, state.filterLowL, state.filterLowR, p.highPassCoefficient);
            return true;
        case Effect::Drive:
            processDrive(left, right, p.amount);
            return true;
        case Effect::Compressor:
            state.reductionDb = processCompressor(left, right, state.envelope, p.compressor).reductionDb;
            return true;
        case Effect::Limiter:
            processLimiter(left, right, state.envelope, p.ceiling,
                           p.limiterAttack, p.limiterRelease);
            return true;
        default: return false;
    }
}
} // namespace opensampl_fx
