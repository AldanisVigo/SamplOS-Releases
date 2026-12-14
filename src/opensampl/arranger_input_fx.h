#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "opensampl/arranger_advanced_fx.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/shared_fx_dynamics.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_processor.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/vocal_pitch_correction.h"

namespace opensampl_input_fx {
enum class Type : int { Off, HighPass, Compressor, Saturation, Gate, DeEsser, Delay, Reverb, Limiter, Eq6, PitchCorrection = opensampl_fx::arrangerPitchEffect };
struct Slot {
    Type type = Type::Off;
    bool bypass = false;
    float amount = 0.5f;
    float mix = 1.f;
    float ratio = 4.f;
    float kneeDb = 0.f;
    float makeup = 1.f;
    float attackMs = 8.f;
    float releaseMs = 120.f;
    std::array<float,3> timeExtra {{0.5f,0.5f,0.5f}};
    std::array<float,20> eq6 {};
    opensampl_fx::AdvancedControls advanced {};
    std::array<float,4> pitchControls = opensampl_pitch::defaultControls;
};
struct Biquad {
    std::array<float, 5> coefficients {{1.f, 0.f, 0.f, 0.f, 0.f}};
    std::array<float, 5> target = coefficients;
    int framesRemaining = 0;
    std::array<float, 5> increment {};
    float z1L=0.f,z2L=0.f,z1R=0.f,z2R=0.f;
    void setCoefficients(const std::array<float, 5>& next, int transitionFrames) noexcept {
        if (next == target) return;
        target = next;
        framesRemaining = transitionFrames;
        if (transitionFrames == 0) coefficients = next;
        else {
            const float scale = 1.f / float(transitionFrames);
            for (size_t i = 0; i < coefficients.size(); ++i)
                increment[i] = (next[i] - coefficients[i]) * scale;
        }
    }

    void process(float& l,float& r) noexcept {
        if (framesRemaining > 0) {
            if (--framesRemaining == 0) coefficients = target;
            else for (size_t i = 0; i < coefficients.size(); ++i)
                coefficients[i] += increment[i];
        }
        const auto [b0, b1, b2, a1, a2] = coefficients;
        const float outL=b0*l+z1L, outR=b0*r+z1R;
        z1L=b1*l-a1*outL+z2L; z2L=b2*l-a2*outL;
        z1R=b1*r-a1*outR+z2R; z2R=b2*r-a2*outR;
        l=outL; r=outR;
    }
};
inline std::array<float, 5> eq6Coefficients(const std::array<float, 20>& v, int band, float sr) noexcept {
    const float hz=std::min(30.f*std::pow(600.f,std::clamp(v[size_t(band*3)],0.f,1.f)),sr*.45f);
    const float db=(v[size_t(band*3+1)]-.5f)*36.f;
    const float q=.35f*std::pow(28.f,std::clamp(v[size_t(band*3+2)],0.f,1.f));
    const float w=6.28318530718f*hz/sr, cs=std::cos(w), sn=std::sin(w);
    const float a=std::pow(10.f,db/40.f);
    const int shape=(band==0 || band==5) ? std::clamp(int(v[size_t(band==0?18:19)]*3.f),0,2):0;
    float b0,b1,b2,a0,a1,a2;
    if (shape==2) {
        const float alpha=sn/(2.f*q);
        if (band==0) { b0=(1+cs)*.5f;b1=-(1+cs);b2=b0; }
        else { b0=(1-cs)*.5f;b1=1-cs;b2=b0; }
        a0=1+alpha;a1=-2*cs;a2=1-alpha;
    } else if (shape==1) {
        const float slope=std::clamp(q,.35f,1.f);
        const float alpha=sn*.5f*std::sqrt(std::max(0.f,(a+1.f/a)*(1.f/slope-1.f)+2.f));
        const float root=2.f*std::sqrt(a)*alpha;
        if (band==0) {
            b0=a*((a+1)-(a-1)*cs+root);b1=2*a*((a-1)-(a+1)*cs);b2=a*((a+1)-(a-1)*cs-root);
            a0=(a+1)+(a-1)*cs+root;a1=-2*((a-1)+(a+1)*cs);a2=(a+1)+(a-1)*cs-root;
        } else {
            b0=a*((a+1)+(a-1)*cs+root);b1=-2*a*((a-1)+(a+1)*cs);b2=a*((a+1)+(a-1)*cs-root);
            a0=(a+1)-(a-1)*cs+root;a1=2*((a-1)-(a+1)*cs);a2=(a+1)-(a-1)*cs-root;
        }
    } else {
        const float alpha=sn/(2.f*q);
        b0=1+alpha*a;b1=-2*cs;b2=1-alpha*a;
        a0=1+alpha/a;a1=-2*cs;a2=1-alpha/a;
    }
    const float inv=1.f/a0;
    return {b0*inv, b1*inv, b2*inv, a1*inv, a2*inv};
}

struct PadEq6 {
    explicit PadEq6(const std::array<float, 20>& values, float rate)
        : parameters(values), preparedRate(rate), preparedFilters(makeFilters(rate)) {}
    std::array<float, 20> parameters;
    std::array<Biquad, 6> filters(float rate) const noexcept {
        return rate == preparedRate ? preparedFilters : makeFilters(rate);
    }
private:
    float preparedRate;
    std::array<Biquad, 6> preparedFilters;
    std::array<Biquad, 6> makeFilters(float rate) const noexcept {
        std::array<Biquad, 6> result {};
        for (int band = 0; band < 6; ++band)
            result[size_t(band)].setCoefficients(eq6Coefficients(parameters, band, rate), 0);
        return result;
    }
};

inline float limiterCeilingDb(float amount) noexcept {
    return -18.f * std::clamp(amount, 0.f, 1.f);
}

struct State {
    std::array<Biquad,6> eqBands {};
    std::array<float,20> eqSettings {};
    float eqRate = 0.f;
    float hpL=0.f,hpR=0.f,prevL=0.f,prevR=0.f;
    float envelope=0.f;
    float detectorL=0.f,detectorR=0.f;
    float dynamicsRate = 0.f;
    float deEsserCoeff = 0.f, limiterRelease = 0.f;
    float insertInput = 0.f, insertWet = 0.f, insertReduction = 0.f;
    float limiterAmount = -1.f, limiterCeiling = 1.f;
    float driveAmount = -1.f;
    opensampl_fx::DriveCoefficients drive;
    float compressorRate = 0.f, attackMs = 0.f, releaseMs = 0.f;
    float attackCoeff = 0.f, releaseCoeff = 0.f;
    float compInputPeak=0.f,compOutputPeak=0.f,compReductionDb=0.f;
    static constexpr unsigned length = 16384;
    std::array<float,length> left {}, right {};
    float lowL=0.f,lowR=0.f;
    size_t cursor=0;
    unsigned timeHistory = 0;
    opensampl_pitch::Corrector pitch;
    opensampl_fx::AdvancedInsert advanced;
    bool pitchEnabled = false;
};
inline constexpr size_t trackSlots = 4;
inline constexpr size_t inputSlots = 8;

struct ExternalFrameInsert {
    using Process = void (*)(void*, float&, float&, float, float, bool) noexcept;
    void* context = nullptr;
    Process process = nullptr;
};

template<size_t SlotCount>
struct InsertChain {
    std::array<Slot, SlotCount> slots {};
    std::array<State, SlotCount> states {};
    bool hasActiveSlots = false;
    uint32_t activeSlots = 0, configuredSlots = 0, sidechainSources = 0, silenceSensitiveSlots = 0;
    static_assert(SlotCount <= 32);
    void preparePitchInsert(size_t slot, float rate) {
        states[slot].pitch.prepare(rate);
    }

    void setExternalInsert(size_t slot, ExternalFrameInsert insert) noexcept { external[slot] = insert; }
    float tempo = 120.f;
    bool transportPlaying = false;
    int visualizedSlot = -1; // Set at the audio block boundary.

    void clearTails() noexcept {
        for (auto& state : states) {
            state.eqRate = 0.f;
            state.hpL = state.hpR = state.prevL = state.prevR = 0.f;
            state.envelope = state.detectorL = state.detectorR = 0.f;
            state.insertInput = state.insertWet = state.insertReduction = 0.f;
            state.compInputPeak = state.compOutputPeak = state.compReductionDb = 0.f;
            state.lowL = state.lowR = 0.f;
            state.timeHistory = 0;
            if (state.pitchEnabled) state.pitch.clearMeter();
            state.pitchEnabled = false;
            state.advanced.configure(int(Type::Off), 0.f, tempo, 0.f, {});
        }
    }

    void updateEqCoefficients(float rate) noexcept {
        const float sr=std::max(rate,1.f);
        const auto previous = configuredSlots;
        configuredSlots = activeSlots = sidechainSources = silenceSensitiveSlots = 0;
        for (size_t slot=0;slot<slots.size();++slot) {
            const auto& settings = slots[slot];
            const uint32_t bit = uint32_t(1) << slot;
            if (external[slot].process && !settings.bypass && settings.mix > 0.f) {
                activeSlots |= bit;
                silenceSensitiveSlots |= bit;
            }
            if (settings.type != Type::Off) {
                configuredSlots |= bit;
                if (!settings.bypass) {
                    activeSlots |= bit;
                    if (settings.type != Type::Saturation && int(settings.type) != opensampl_fx::arrangerUtilityEffect)
                        silenceSensitiveSlots |= bit;
                    if (int(settings.type) == opensampl_fx::arrangerSidechainEffect)
                        sidechainSources |= uint32_t(1) << opensampl_fx::sidechainTrack(settings.advanced[0]);
                }
            } else if (!(previous & bit)) continue;
            auto& state = states[slot];
            if (settings.type == Type::DeEsser)
                state.deEsserCoeff = opensampl_fx::deEsserCoefficient(sr, opensampl_fx::deEsserFrequency(settings.timeExtra[0]));
            state.advanced.configure(int(settings.type), sr, std::clamp(tempo, 30.f, 300.f),
                                     settings.amount, settings.advanced, settings.bypass);
            const bool pitchEnabled = settings.type == Type::PitchCorrection &&
                !settings.bypass && settings.mix > 0.f && state.pitch.isPrepared();
            if (pitchEnabled) {
                state.pitch.configure(settings.amount, settings.mix, settings.pitchControls);
                if (!state.pitchEnabled) state.pitch.reset();
            } else if (state.pitchEnabled) {
                state.pitch.clearMeter();
            }
            state.pitchEnabled = pitchEnabled;
            if (settings.type != Type::Eq6) {
                state.eqRate = 0.f;
                continue;
            }
            if (state.eqRate == sr && state.eqSettings == settings.eq6) continue;
            const int transitionFrames = state.eqRate == sr ? std::max(1, int(sr * .005f)) : 0;
            if (!transitionFrames) state.eqBands = {};
            state.eqRate = sr;
            state.eqSettings = settings.eq6;
            for (int band=0;band<6;++band) {
                auto& filter = state.eqBands[size_t(band)];
                filter.setCoefficients(eq6Coefficients(settings.eq6, band, sr), transitionFrames);
            }
        }
        hasActiveSlots = activeSlots != 0;
    }
    void process(float& l,float& r,float rate) noexcept {
        uint32_t mask = 0;
        for (size_t i=0;i<slots.size();++i)
            if (!slots[i].bypass && (slots[i].type != Type::Off || external[i].process))
                mask |= uint32_t(1) << i;
        processSlots(l, r, rate, mask);
    }
    using SidechainFrame = std::array<float, 32>;
    void setSidechainFrame(const SidechainFrame* frame) noexcept { sidechain = frame; }

    bool needsSilentFrames() const noexcept {
        if (visualizedSlot >= 0 && (activeSlots & (uint32_t(1) << visualizedSlot))) return true;
        for (uint32_t pending = silenceSensitiveSlots; pending; pending &= pending - 1) {
            const auto i = size_t(__builtin_ctz(pending));
            const auto& st = states[i];
            switch (slots[i].type) {
                case Type::HighPass:
                    if (st.hpL != 0.f || st.hpR != 0.f || st.prevL != 0.f || st.prevR != 0.f) return true;
                    break;
                case Type::Eq6:
                    for (const auto& band : st.eqBands)
                        if (band.framesRemaining || band.z1L != 0.f || band.z2L != 0.f ||
                            band.z1R != 0.f || band.z2R != 0.f) return true;
                    break;
                default:
                    // Delays, generators, dynamics and modulation can still
                    // produce output or advance meaningful state in silence.
                    return true;
            }
        }
        return false;
    }

    void processPrepared(float& l,float& r,float rate) noexcept {
        processSlots(l, r, rate, activeSlots);
    }

private:
    std::array<ExternalFrameInsert, SlotCount> external {};
    const SidechainFrame* sidechain = nullptr;
    void processSlots(float& l,float& r,float rate,uint32_t mask) noexcept {
        const float sampleRate=std::max(rate,1.f);
        for (;mask;mask &= mask - 1) {
            const size_t i = size_t(__builtin_ctz(mask));
            const auto& s=slots[i];
            if (const auto& plugin = external[i]; plugin.process) {
                plugin.process(plugin.context, l, r, s.mix, tempo, transportPlaying);
                continue;
            }
            float x=l,y=r;
            const float amount=std::clamp(s.amount,0.f,1.f);
            auto& st=states[i];
            if (s.type == Type::Limiter && st.dynamicsRate != sampleRate) {
                st.dynamicsRate = sampleRate;
                st.limiterRelease = 1.f - std::exp(-1.f / (0.050f * sampleRate));
            }
            switch(s.type) {
                case Type::PitchCorrection:
                    if (st.pitchEnabled) {
                        st.pitch.process(l, r);
                        if (int(i) == visualizedSlot) {
                            st.insertInput = std::max(std::max(std::abs(x), std::abs(y)), st.insertInput * .9998f);
                            st.insertWet = std::max(std::max(std::abs(l), std::abs(r)), st.insertWet * .9998f);
                        }
                    }
                    continue;
                case Type::HighPass: {
                    const float hz=40.f+amount*460.f;
                    const float alpha=1.f/(1.f+6.2831853f*hz/sampleRate);
                    // Preserve the legacy arranger filter's state and coefficient
                    // while using the common stereo high-pass DSP operation.
                    opensampl_fx::ProcessorState sharedState {};
                    sharedState.filterLowL = st.prevL - st.hpL;
                    sharedState.filterLowR = st.prevR - st.hpR;
                    opensampl_fx::ProcessorParameters params {};
                    params.highPassCoefficient = 1.f-alpha;
                    opensampl_fx::processShared(opensampl_fx::Effect::HighPass,x,y,sharedState,params);
                    st.hpL=x;st.hpR=y;
                    st.prevL=x+sharedState.filterLowL;
                    st.prevR=y+sharedState.filterLowR;
                    break;
                }
                case Type::Compressor: {
                    const float inputPeak=std::max(std::abs(x),std::abs(y));
                    if (st.compressorRate != sampleRate || st.attackMs != s.attackMs ||
                        st.releaseMs != s.releaseMs) {
                        st.compressorRate = sampleRate;
                        st.attackMs = s.attackMs;
                        st.releaseMs = s.releaseMs;
                        st.attackCoeff = 1.f - std::exp(-1.f / (std::max(s.attackMs, 0.1f) * .001f * sampleRate));
                        st.releaseCoeff = 1.f - std::exp(-1.f / (std::max(s.releaseMs, 0.1f) * .001f * sampleRate));
                    }
                    const opensampl_fx::CompressorSettings settings {
                        -48.f+amount*42.f, s.ratio, s.kneeDb, s.makeup, st.attackCoeff, st.releaseCoeff
                    };
                    const auto result = opensampl_fx::processCompressor(x, y, st.envelope, settings);
                    const float outputPeak=std::max(std::abs(x),std::abs(y));
                    st.compInputPeak=std::max(inputPeak,st.compInputPeak*.9995f);
                    st.compOutputPeak=std::max(outputPeak,st.compOutputPeak*.9995f);
                    st.compReductionDb=std::max(result.reductionDb,st.compReductionDb*.995f);
                    break;
                }
                case Type::Eq6: {
                    for (auto& band : st.eqBands) band.process(x,y);
                    break;
                }
                case Type::Saturation: {
                    if (st.driveAmount != amount) {
                        st.driveAmount = amount;
                        st.drive = opensampl_fx::driveCoefficients(amount);
                    }
                    opensampl_fx::processDrive(x, y, st.drive);
                    break;
                }
                case Type::Gate: {
                    opensampl_fx::GateState gate {st.envelope};
                    opensampl_fx::processGate(x, y, gate, amount);
                    st.envelope = gate.envelope;
                    break;
                }
                case Type::DeEsser: {
                    opensampl_fx::DeEsserState detector {st.detectorL, st.detectorR};
                    opensampl_fx::processDeEsserWithCoefficient(x, y, detector, st.deEsserCoeff, amount);
                    st.detectorL = detector.lowL;
                    st.detectorR = detector.lowR;
                    break;
                }
                case Type::Limiter: {
                    // Route arranger limiting through the same stereo-linked
                    // kernel as Pad Mixer; keep envelope state per insert slot.
                    opensampl_fx::ProcessorState sharedState {};
                    sharedState.envelope = st.envelope;
                    opensampl_fx::ProcessorParameters params {};
                    if (st.limiterAmount != amount) {
                        st.limiterAmount = amount;
                        st.limiterCeiling = std::pow(10.f, limiterCeilingDb(amount) / 20.f);
                    }
                    params.ceiling = st.limiterCeiling;
                    params.limiterAttack = 1.f;
                    params.limiterRelease = st.limiterRelease;
                    opensampl_fx::processShared(opensampl_fx::Effect::Limiter,
                                                x, y, sharedState, params);
                    st.envelope = sharedState.envelope;
                    break;
                }
                case Type::Delay:
                case Type::Reverb: {
                    opensampl_fx::processTimeFx(s.type==Type::Delay,x,y,st,sampleRate,amount,
                        s.timeExtra[0], s.timeExtra[1], s.timeExtra[2]);
                    break;
                }
                default:
                    if (int(s.type) == opensampl_fx::arrangerSidechainEffect) {
                        const float key = sidechain ? (*sidechain)[size_t(opensampl_fx::sidechainTrack(s.advanced[0]))] : 0.f;
                        st.advanced.processSidechain(x, y, key);
                        break;
                    }
                    if (!opensampl_fx::isAdvancedArrangerEffect(int(s.type)) ||
                        (opensampl_fx::needsAdvancedHistory(int(s.type)) && !st.advanced.delayReady()))
                        continue;
                    // Tape aligns the dry leg with its nominal capstan delay.
                    // At zero mix it returns the input directly.
                    if (int(s.type) == opensampl_fx::arrangerTapeEffect) {
                        st.advanced.process(l, r, st, std::clamp(s.mix, 0.f, 1.f));
                        continue;
                    }
                    st.advanced.process(x, y, st);
                    break;
            }
            const float wet=std::clamp(s.mix,0.f,1.f);
            if (int(i) == visualizedSlot) {
                const float input = std::max(std::abs(l), std::abs(r));
                const float processed = std::max(std::abs(x), std::abs(y));
                st.insertInput = std::max(input, st.insertInput * .9998f);
                const bool reflection = s.type == Type::Delay || s.type == Type::Reverb ||
                    int(s.type) == opensampl_fx::arrangerSpringReverbEffect || opensampl_fx::isAdvancedDelay(int(s.type)) || int(s.type) == opensampl_fx::arrangerConvolutionEffect;
                const float displayed = reflection ? processed * wet :
                    std::max(std::abs(l + (x - l) * wet), std::abs(r + (y - r) * wet));
                st.insertWet = std::max(displayed, st.insertWet * .9998f);
                float reduction = input > 1.e-5f ? wet * (1.f - std::min(1.f, processed / input)) : 0.f;
                if (s.type == Type::Saturation) {
                    reduction = std::max(opensampl_fx::saturationLoad(l * st.drive.boost, x * st.drive.normalization, wet),
                                         opensampl_fx::saturationLoad(r * st.drive.boost, y * st.drive.normalization, wet));
                }
                st.insertReduction = std::max(reduction, st.insertReduction * .9997f);
            }
            l=l*(1.f-wet)+x*wet;r=r*(1.f-wet)+y*wet;
        }
    }
};
using Chain = InsertChain<inputSlots>;
using InputChain = InsertChain<inputSlots>;
}
