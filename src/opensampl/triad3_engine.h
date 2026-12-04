// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Triad-3 native synthesizer foundation. Audio-thread-owned state; no allocations in render().
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "opensampl/wavetable_synth.h"
#include "opensampl/brasslab_engine.h"
#include "opensampl/windpipe_engine.h"
#include "opensampl/cathedral_engine.h"
#include "opensampl/room_keys_voice.h"

namespace triad3 {
constexpr float pi = 3.14159265358979323846f;
inline float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
enum class Wave : uint8_t { Sine, Triangle, Saw, Pulse };
struct Oscillator {
    Wave wave = Wave::Saw;
    float level = .65f, semitones = 0, detuneCents = 0, pulseWidth = .5f;
};
struct Envelope {
    float attack = .008f, decay = .22f, sustain = .65f, release = .38f;
};
struct Lfo {
    Wave wave = Wave::Sine;
    float hz = 2.0f, depth = 0;
};
struct PhaseModulation {
    bool enabled = false;
    bool stacked = false;
    float velocityDepth = 0;
    std::array<float,2> index {}, envelopeDepth {}, feedback {};
};
struct BassDrum {
    bool enabled = false;
    float sweep = 0.f, duration = 1.f, drive = 0.f;
};

struct Patch {
    std::array<Oscillator,3> osc {};
    Envelope amp {}, filter {};
    std::array<Lfo,3> lfo {};
    float cutoff = 2600, resonance = .12f, filterEnvAmount = .35f;
    float gain = .22f;
    bool splitLfoTargets = false;
    PhaseModulation fm;
    opensampl_wavetable::Patch wavetable;
    opensampl_brasslab::Patch brass;
    opensampl_windpipe::Patch flute;
    BassDrum bassDrum;
    opensampl_cathedral::Patch bell;
    bool roomKeys = false;
    float hammer = .55f;
    Patch() {
        osc[0] = {Wave::Saw, .7f, 0, 0, .5f};
        osc[1] = {Wave::Pulse, .35f, -12, 4, .45f};
        osc[2] = {Wave::Triangle, .22f, 12, -3, .5f};
    }
};
inline float polyBlep(float t, float dt) {
    if (t < dt) { t /= dt; return t+t-t*t-1; }
    if (t > 1-dt) { t = (t-1)/dt; return t*t+t+t+1; }
    return 0;
}
inline float waveSample(Wave w, float p, float increment, float width) {
    const float dt = std::clamp(increment, 0.0000001f, .49f);
    switch (w) {
        case Wave::Sine: return std::sin(2*pi*p);
        case Wave::Saw: return 2*p-1-polyBlep(p,dt);
        case Wave::Pulse: {
            const float pw = std::clamp(width,.05f,.95f);
            float q = p-pw; if (q<0) q+=1;
            return (p<pw?1.f:-1.f)+polyBlep(p,dt)-polyBlep(q,dt);
        }
        case Wave::Triangle: return 1.f-4.f*std::abs(p-.5f);
    }
    return 0;
}
struct EnvState {
    enum Stage { Off, Attack, Decay, Sustain, Release } stage=Off;
    float value=0, releaseStep=0;
    void noteOn() { stage=Attack; }
    void noteOff(float sr, const Envelope& e) {
        releaseStep=value/std::max(1.f,e.release*sr); stage=Release;
    }
    float next(float sr, const Envelope& e) {
        switch(stage) {
            case Off: value=0; break;
            case Attack: value+=1.f/std::max(1.f,e.attack*sr); if(value>=1) {value=1;stage=Decay;} break;
            case Decay: value-=(1.f-clamp01(e.sustain))/std::max(1.f,e.decay*sr); if(value<=e.sustain){value=clamp01(e.sustain);stage=Sustain;} break;
            case Sustain: value=clamp01(e.sustain); break;
            case Release: value-=releaseStep; if(value<=0){value=0;stage=Off;} break;
        }
        return value;
    }
};
struct Voice {
    room_keys::Voice keys;
    int note=-1;
    float velocity=0;
    std::array<float,3> phase {}, increment {};
    EnvState amp, filter;
    std::array<std::array<float, opensampl_wavetable::maxUnison>, 2> tablePhase {}, tableIncrement {};
    std::array<std::array<size_t, opensampl_wavetable::maxUnison>, 2> tableMip {};
    uint32_t noiseState = 1;
    float drumTime = 0.f, drumSweep = 1.f, drumSettle = 1.f;
    opensampl_windpipe::Voice flute;
    opensampl_cathedral::Voice bell;
    float lastBellSample = 0.f;
    std::array<float,2> previousOperator {};
    float low=0, band=0;
    uint64_t age=0;
};
class Engine {
public:
    static constexpr int maxVoices=8;
    static constexpr int brassVoices=4;
    Patch patch;
    float sampleRate=48000.f;
    void setSampleRate(float sr) { sampleRate=std::max(8000.f,sr); }
    void setPatch(const Patch& value) {
        if (bool(patch.brass.bank) != bool(value.brass.bank) ||
            bool(patch.flute.bank) != bool(value.flute.bank) ||
            patch.bassDrum.enabled != value.bassDrum.enabled ||
            bool(patch.bell.bank) != bool(value.bell.bank) || patch.roomKeys != value.roomKeys) allNotesOff();
        patch = value;
        if (patch.brass.bank) return;
        for (auto& voice : voices)
            if (voice.amp.stage != EnvState::Off) updateIncrements(voice);
    }
    void noteOn(int note,float velocity, float strikeVelocity = -1.f) {
        if (patch.bassDrum.enabled) allNotesOff();
        Voice* target=nullptr;
        const auto end = patch.brass.bank ? voices.begin() + brassVoices : voices.end();
        for (auto it = voices.begin(); it != end; ++it)
            if (it->amp.stage == EnvState::Off) {target = &*it; break;}
        if (!target) target = &*std::min_element(voices.begin(), end,
            [](const Voice& a, const Voice& b) { return a.age < b.age; });
        if (patch.bell.bank && target->amp.stage != EnvState::Off) {
            // Carry the stolen voice's final value into a short ramp. Its
            // replacement still starts immediately with the original attack.
            bellStealTail += target->lastBellSample;
            bellStealFrames = std::max(1, int(sampleRate * .002f));
            bellStealStep = bellStealTail / float(bellStealFrames);
        }
        *target=Voice{}; target->note=std::clamp(note,0,127); target->velocity=clamp01(velocity);
        target->age=++counter; target->amp.noteOn(); target->filter.noteOn();
        if (patch.roomKeys) {
            target->keys.strike(target->note, sampleRate, target->velocity, patch.hammer);
            return;
        }
        if (patch.brass.bank) {
            auto& brass = brassState[size_t(target - voices.data())];
            brass = {};
            brass.start(440.f * std::exp2((target->note - 69.f) / 12.f), sampleRate, uint32_t(target->age * 2654435761u) ^ uint32_t(target->note * 65537u));
            return;
        }
        if (patch.flute.bank)
            target->flute.random = (uint32_t(target->age) * 0x9e3779b9u ^ uint32_t(target->note * 65537u)) | 1u;
        if (patch.wavetable.bank) {
            target->noiseState = uint32_t(target->age) * 0x9e3779b9u | 1u;
            for (auto& oscillator : target->tablePhase)
                for (size_t i = 1; i < oscillator.size(); ++i) oscillator[i] = float(i) * .21f;
        }
        updateIncrements(*target);
        if (patch.bell.bank)
            target->bell.start(patch.bell, target->increment[0], sampleRate, strikeVelocity < 0.f ? target->velocity : clamp01(strikeVelocity),
                uint32_t(target->age) * 0x9e3779b9u ^ uint32_t(target->note * 65537u));
    }
    void noteOff(int note) {
        for(auto& v:voices) if(v.note==note && v.amp.stage!=EnvState::Off && v.amp.stage!=EnvState::Release) {
            v.amp.noteOff(sampleRate,patch.amp); v.filter.noteOff(sampleRate,patch.filter);
        }
    }
    void allNotesOff() {
        for (auto& v : voices) { v.amp.stage = EnvState::Off; v.filter.stage = EnvState::Off; v.low = v.band = 0; }
        bellStealTail = 0.f;
        bellStealFrames = 0;
    }
    void reclaimQuietBellReleases() noexcept {
        if (!patch.bell.bank) return;
        constexpr float quietPeak = .0000316f; // -90 dBFS at the instrument output.
        for (auto& voice : voices) {
            if (voice.amp.stage != EnvState::Release) continue;
            // Bound the rest of the tail from all partials, even when the
            // current sample is at a zero crossing. The shaper cannot boost it.
            const float peak = voice.bell.remainingPeakBound(patch.bell) *
                voice.amp.value * voice.velocity * std::abs(patch.gain);
            if (peak <= quietPeak) voice.amp.stage = EnvState::Off;
        }
    }
    // Mono sample; caller can pan/mix to stereo. Keep ownership on audio thread.
    float next() {
        if (patch.roomKeys) {
            float sum = 0.f;
            for (auto& voice : voices) {
                if (voice.amp.stage == EnvState::Off) continue;
                const float envelope = voice.amp.next(sampleRate, patch.amp);
                sum += voice.keys.next() * envelope * voice.velocity;
            }
            lastLevel = .96f * lastLevel + .04f * std::abs(sum);
            return std::tanh(sum * patch.gain);
        }
        if (patch.brass.bank) {
            float sum = 0.f;
            for (size_t i = 0; i < brassState.size(); ++i) {
                auto& voice = voices[i];
                if (voice.amp.stage == EnvState::Off) continue;
                const float envelope = voice.amp.next(sampleRate, patch.amp);
                sum += brassState[i].next(patch.brass, sampleRate, envelope) * envelope * voice.velocity;
            }
            lastLevel = .96f * lastLevel + .04f * std::abs(sum);
            return std::tanh(sum * patch.gain);
        }
        if (patch.flute.bank) {
            float sum = 0.f;
            const float inverseRate = 1.f / sampleRate;
            for (auto& voice : voices) {
                if (voice.amp.stage == EnvState::Off) continue;
                const float env = voice.amp.next(sampleRate, patch.amp);
                sum += voice.flute.next(patch.flute, voice.increment[0], inverseRate) * env * voice.velocity;
            }
            lastLevel = .96f * lastLevel + .04f * std::abs(sum);
            return std::tanh(sum * patch.gain);
        }
        if (patch.bell.bank) {
            float sum = bellStealTail;
            if (bellStealFrames > 0 && --bellStealFrames > 0) bellStealTail -= bellStealStep;
            else bellStealTail = 0.f;
            const float inverseRate = 1.f / sampleRate;
            for (auto& voice : voices) {
                if (voice.amp.stage == EnvState::Off) continue;
                if (!voice.bell.ringing()) {
                    voice.amp.stage = EnvState::Off;
                    continue;
                }
                const float env = voice.amp.next(sampleRate, patch.amp);
                voice.lastBellSample = voice.bell.next(patch.bell, inverseRate) * env * voice.velocity;
                sum += voice.lastBellSample;
            }
            lastLevel = .96f * lastLevel + .04f * std::abs(sum);
            return opensampl_cathedral::shapeOutput(sum * patch.gain);
        }
        if (patch.bassDrum.enabled) {
            float sum = 0.f;
            const float inverseRate = 1.f / sampleRate;
            for (auto& voice : voices) {
                if (voice.amp.stage == EnvState::Off) continue;
                const float env = voice.amp.next(sampleRate, patch.amp);
                const float progress = std::min(1.f, voice.drumTime / patch.bassDrum.duration);
                if (progress >= 1.f) {
                    voice.amp.stage = EnvState::Off;
                    continue;
                }
                // A resonant kick settles into the played pitch before the sub tail decays.
                const float step = std::min(.48f, voice.increment[0] *
                    (1.f + patch.bassDrum.sweep * (.91f * voice.drumSweep + .09f * voice.drumSettle)));
                auto& phase = voice.phase[0];
                phase += step;
                if (phase >= 1.f) phase -= 1.f;
                const float sine = patch.wavetable.bank->sample(0, phase, 0.f);
                // Approximate an asymmetrically saturated resonator with band-limited
                // harmonics. Keep the fundamental as the drive falls through the tail.
                const float cosine = patch.wavetable.bank->sample(0, phase < .75f ? phase + .25f : phase - .75f, 0.f);
                const float cosine2 = 2.f * cosine * cosine - 1.f;
                const float sine2 = 2.f * sine * cosine;
                const float sine3 = 2.f * cosine2 * sine + sine;
                const float sine5 = 2.f * cosine2 * sine3 - sine;
                const float sine7 = 2.f * cosine2 * sine5 - sine3;
                const float tail = (1.f - progress) * std::min(1.f, (1.f - progress) * 8.f);
                const float drive = patch.bassDrum.drive * (.24f + .76f * std::min(1.f, tail * 1.6f));
                const auto bandLimit = [step](float harmonic) {
                    return std::clamp(2.f - step * 4.f * harmonic, 0.f, 1.f);
                };
                const float driven = sine + drive * (
                    (.22f * sine3) * bandLimit(3.f) +
                    (.071f * sine5) * bandLimit(5.f) +
                    (.020f * sine7) * bandLimit(7.f) -
                    (.037f * cosine2 + .021f * sine2) * bandLimit(2.f));
                sum += driven * patch.wavetable.osc[0].level * env * tail * voice.velocity;
                voice.drumTime += inverseRate;
                voice.drumSweep *= 1.f - 49.f * inverseRate;
                voice.drumSettle *= 1.f - 10.f * inverseRate;
            }
            lastLevel = .96f * lastLevel + .04f * std::abs(sum);
            return std::tanh(sum * patch.gain);
        }
        std::array<float,3> modulation {};
        float lfoMod=0;
        for(size_t i=0;i<lfoPhase.size();++i) {
            const auto& l=patch.lfo[i];
            lfoPhase[i]+=std::clamp(l.hz,0.f,30.f)/sampleRate;
            if(lfoPhase[i]>=1) lfoPhase[i]-=1;
            if (l.depth > 0.f)
                modulation[i] = waveSample(l.wave,lfoPhase[i],std::max(.00001f,l.hz/sampleRate),.5f)*l.depth;
            lfoMod += modulation[i];
        }
        const float pitchMod = patch.splitLfoTargets && modulation[0] != 0.f ?
            std::exp2(modulation[0] * (2.f / 12.f)) : 1.f;
        const float ampMod = patch.splitLfoTargets && !patch.wavetable.bank ? 1.f + .5f * modulation[2] : 1.f;
        if (patch.splitLfoTargets) lfoMod = modulation[1];
        float sum=0;
        for(auto& v:voices) {
            if(v.amp.stage==EnvState::Off) continue;
            float amp=v.amp.next(sampleRate,patch.amp);
            float env=v.filter.next(sampleRate,patch.filter);
            float x=0;
            if (patch.wavetable.bank) {
                x = wavetableSample(v, pitchMod, modulation[2] * .5f);
            } else if (patch.fm.enabled) {
                x = phaseModulatedSample(v, pitchMod, env);
            } else {
                for(size_t i=0;i<3;++i) {
                    const auto& o=patch.osc[i];
                    if (o.level <= 0.f) continue;
                    const float inc = std::clamp(v.increment[i] * pitchMod, 0.f, .49f);
                    x+=o.level*waveSample(o.wave,v.phase[i],inc,o.pulseWidth);
                    v.phase[i]+=inc; if(v.phase[i]>=1) v.phase[i]-=1;
                }
            }
            // Stable two-integrator state-variable low-pass, two substeps at high cutoff.
            const float fc=std::clamp(patch.cutoff*std::pow(2.f,patch.filterEnvAmount*(env-.5f)*5.f+lfoMod*2.f),30.f,sampleRate*.2f);
            const float f=2.f*std::sin(pi*fc/sampleRate*.5f);
            const float damping=std::clamp(1.8f-patch.resonance*1.65f,.15f,1.8f);
            for(int k=0;k<2;++k) { v.low+=f*v.band; v.band+=f*(x-v.low-damping*v.band); }
            sum+=v.low*amp*v.velocity;
        }
        lastLevel=.96f*lastLevel+.04f*std::abs(sum);
        return std::tanh(sum*patch.gain*ampMod);
    }
    float activity() const {return lastLevel;}
    int activeVoices() const {int n=0;for(const auto&v:voices) if(v.amp.stage!=EnvState::Off)++n;return n;}
private:
    float wavetableSample(Voice& voice, float pitchMod, float scan) {
        float output = 0.f;
        for (size_t i = 0; i < patch.wavetable.osc.size(); ++i) {
            const auto& osc = patch.wavetable.osc[i];
            if (osc.level <= 0.f) continue;
            float sum = 0.f;
            for (int j = 0; j < osc.unison; ++j) {
                const auto index = size_t(j);
                auto& phase = voice.tablePhase[i][index];
                sum += patch.wavetable.bank->sample(voice.tableMip[i][index], phase, osc.position + scan);
                phase += std::min(.49f, voice.tableIncrement[i][index] * pitchMod);
                if (phase >= 1.f) phase -= 1.f;
            }
            output += sum * (osc.level / osc.unison);
        }
        if (patch.wavetable.sub > 0.f) {
            output += patch.wavetable.sub * patch.wavetable.bank->sample(0, voice.phase[2], 0.f);
            voice.phase[2] += std::min(.49f, voice.increment[2] * pitchMod);
            if (voice.phase[2] >= 1.f) voice.phase[2] -= 1.f;
        }
        if (patch.wavetable.noise > 0.f) {
            auto& random = voice.noiseState;
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            output += float(random >> 8) * (2.f / 16777216.f) * patch.wavetable.noise - patch.wavetable.noise;
        }
        return output;
    }

    float phaseModulatedSample(Voice& voice, float pitchMod, float envelope) {
        constexpr float tau = 2.f * pi;
        std::array<float,3> step {};
        for (size_t i = 0; i < step.size(); ++i)
            step[i] = std::min(.49f, voice.increment[i] * pitchMod);

        // Reduce deep modulation in high registers where its sidebands alias.
        const float sidebandLimit = std::clamp((.45f - step[0]) /
            std::max(.001f, 9.f * std::max(step[1], step[2])), 0.f, 1.f);
        const float velocity = 1.f - patch.fm.velocityDepth * (1.f - voice.velocity);
        const auto modulation = [&](size_t index, float input) {
            const float op = std::sin(tau * voice.phase[index + 1] + input +
                patch.fm.feedback[index] * voice.previousOperator[index] * sidebandLimit);
            voice.previousOperator[index] = op;
            const float shape = 1.f - patch.fm.envelopeDepth[index] * (1.f - envelope);
            return op * patch.fm.index[index] * shape * velocity * sidebandLimit;
        };
        const float second = modulation(1, 0.f);
        const float first = modulation(0, patch.fm.stacked ? second : 0.f);
        const float output = patch.osc[0].level * std::sin(tau * voice.phase[0] + first +
            (patch.fm.stacked ? 0.f : second));
        for (size_t i = 0; i < step.size(); ++i) {
            voice.phase[i] += step[i];
            if (voice.phase[i] >= 1.f) voice.phase[i] -= 1.f;
        }
        return output;
    }

    float bellStealTail = 0.f, bellStealStep = 0.f;
    int bellStealFrames = 0;

    void updateIncrements(Voice& voice) {
        for (size_t i = 0; i < patch.osc.size(); ++i) {
            const auto& o = patch.osc[i];
            voice.increment[i] = 440.f * std::exp2((voice.note - 69.f + o.semitones +
                o.detuneCents * .01f) / 12.f) / sampleRate;
        }
        if (!patch.wavetable.bank) return;
        for (size_t i = 0; i < patch.wavetable.osc.size(); ++i) {
            const auto& osc = patch.wavetable.osc[i];
            for (int j = 0; j < osc.unison; ++j) {
                const float spread = osc.unison == 1 ? 0.f : 2.f * j / (osc.unison - 1) - 1.f;
                const float step = voice.increment[i] * std::exp2(spread * osc.unisonCents / 1200.f);
                voice.tableIncrement[i][size_t(j)] = step;
                size_t mip = 0;
                while (mip + 1 < opensampl_wavetable::harmonics.size() &&
                       step * opensampl_wavetable::harmonics[mip] > .40f) ++mip;
                voice.tableMip[i][size_t(j)] = mip;
            }
        }
    }
    std::array<Voice,maxVoices> voices {};
    std::array<opensampl_brasslab::Voice, brassVoices> brassState {};
    std::array<float,3> lfoPhase {};
    uint64_t counter=0;
    float lastLevel=0;
};
}
