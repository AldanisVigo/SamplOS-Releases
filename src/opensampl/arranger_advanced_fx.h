// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/arranger_advanced_parameters.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/noise_suppressor.h"
#include "opensampl/tape_emulation.h"
#include <atomic>
#include <memory>

namespace opensampl_fx {
class AdvancedInsert {
public:
    // The long buffer is allocated only for assigned vocal delay slots, on
    // the service thread. Once published, the audio thread owns its state.
    void prepareDelay() {
        if (ownedDelay) return;
        ownedDelay = std::make_unique<LongDelay>();
        delay.store(ownedDelay.get(), std::memory_order_release);
    }

    void configure(int type, float sampleRate, float bpm, float amount,
                   const AdvancedControls& values, bool bypassed = false) noexcept {
        if (type != effect) {
            effect = type;
            rate = 0.f;
            phase = 0.f;
            tap = {};
            resonance = {};
            phaser = {};
            springDispersion = {};
            feedbackSample = {};
            low = {};
            high = {};
            crossoverLow = {};
            crossoverHigh = {};
            upperLow = {};
            upperSplit = {};
            envelopes = {};
            gains.fill(1.f);
            gainSteps = {};
            followerTick = 0;
            holdFrames = 0;
            delaySamples = {};
            historyAge = 0;
            drumPhase = 0.f;
            pitchPhase = {};
            repeatStart = repeatPlay = 0;
            repeatActive = false;
            rotarySpeed = 0.f;
            if (type == arrangerNoiseSuppressorEffect) noiseSuppressor.reset();
            rotaryPosition.store(0, std::memory_order_relaxed);
        }
        if (!isAdvancedArrangerEffect(type)) return;
        if (type == arrangerTapeEffect) {
            if (bypassed) {
                rate = 0.f;
                return;
            }
            if (rate == 0.f) tape.reset();
        }
        if (rate == sampleRate && tempo == bpm && primary == amount && controls == values) return;
        rate = sampleRate;
        tempo = bpm;
        primary = amount;
        controls = values;
        phaseStep = modulationRate(values[0]) / rate;

        if (type == arrangerNoiseSuppressorEffect) {
            noiseSuppressor.configure(rate, amount);
        } else if (type == arrangerTapeEffect) {
            tape.configure(rate, amount, values);
        } else if (type == arrangerSidechainEffect) {
            output = std::exp2(expanderThreshold(amount) / 6.0206f);
            attack = 1.f - std::exp(-1.f / ((.0007f + .050f * values[2] * values[2]) * rate));
            release = 1.f - std::exp(-1.f / ((.018f + .70f * values[3] * values[3]) * rate));
        } else if (type == arrangerSpringReverbEffect) {
            hp = pole(155.f);
            damping = pole(1800.f + 5400.f * values[0]);
            feedback = .36f + .55f * amount;
            delayTargets = {rate * .0317f, rate * (.0343f + .008f * values[1])};
        } else if (type == arrangerConvolutionEffect) {
            configureConvolution();
        } else if (type == arrangerBeatRepeatEffect) {
            repeatLength = std::clamp(unsigned(delayDivision(amount).quarterNotes * 60.f * rate / bpm),
                                      1u, LongDelay::length / 2u);
            repeatFade = std::min(repeatLength / 4u, std::max(1u, unsigned(rate * .002f)));
        } else if (type == arrangerPitchShiftEffect || type == arrangerHarmonizerEffect) {
            const bool harmony = type == arrangerHarmonizerEffect;
            pitchWindow = rate * (harmony ? .038f : .018f + .050f * values[0]);
            const float first = float(harmony ? harmonyInterval(amount) : pitchShiftInterval(amount));
            pitchStep = {(1.f - std::exp2(first / 12.f)) / pitchWindow,
                         harmony ? (1.f - std::exp2(float(harmonyInterval(values[0])) / 12.f)) / pitchWindow : 0.f};
        } else if (type == arrangerVibratoEffect || type == arrangerDoublerEffect) {
            phaseStep = (type == arrangerVibratoEffect ? modulationRate(values[0]) : .65f) / rate;
        } else if (type == arrangerVolumeShapeEffect) {
            phaseStep = bpm / (60.f * delayDivision(values[0]).quarterNotes * rate);
        } else if (type == arrangerUtilityEffect) {
            output = std::exp2((amount - .5f) * 48.f / 6.0206f);
        } else if (type == arrangerExpanderEffect) {
            output = std::exp2(expanderThreshold(amount) / 6.0206f);
            attack = pole(3.f + 140.f * values[1] * values[1]);
            release = pole(.6f + 35.f * values[2] * values[2]);
        } else if (type >= arrangerNotchEffect && type <= arrangerAutoFilterEffect) {
            damping = 1.f / (.35f + 7.65f * values[0]);
            phaseStep = modulationRate(values[1]) / rate;
            configureFilter(filterFrequency(amount));
        } else if (type == arrangerRingModEffect) {
            phaseStep = ringFrequency(amount) / rate;
        } else if (type == arrangerRotaryEffect) {
            hp = pole(800.f);
            attack = pole(1.2f);
            phaseStep = (.45f + 7.15f * amount * amount) / rate;
            if (rotarySpeed == 0.f) rotarySpeed = phaseStep;
        } else if (type == arrangerAmpEffect) {
            static constexpr float bassCut[] {95.f, 68.f, 118.f, 142.f};
            static constexpr float trebleCut[] {3600.f, 5150.f, 4050.f, 4650.f};
            static constexpr float body[] { .21f, .11f, .31f, .15f };
            const int cab = ampCabinet(values[0]);
            hp = pole(bassCut[cab]);
            damping = pole(trebleCut[cab] * (.68f + .64f * values[1]));
            attack = pole(290.f + 120.f * float(cab));
            feedback = body[cab];
            width = (values[2] - .5f) * 1.2f;
            output = std::exp2((values[3] - .5f) * 4.f);
        } else if (isAdvancedDelay(type)) {
            const auto& division = delayDivision(amount);
            const float seconds = values[1] >= .5f ? division.quarterNotes * 60.f / bpm : freeDelaySeconds(amount);
            const float ratio = .5f + values[2];
            delayTargets = {seconds * rate, seconds * rate * ratio};
            if (delaySamples[0] == 0.f) delaySamples = delayTargets;
            delaySlew = pole(25.f);
            hp = pole(delayHighPass(values[3]));
            damping = pole(delayDampFrequency(values[5]));
            resonantFrequency = 2.f * std::sin(pi * std::min(delayResonanceFrequency(values[7]), rate * .09f) / rate);
            feedback = values[0] * .93f;
            width = values[4] * 2.f;
        } else if (type == arrangerMultibandEffect) {
            hp = pole(lowCrossover(values[6]));
            const float highCut = highCrossover(values[7]);
            damping = pole(highCut);
            upperPole = pole(std::min(rate * .40f, highCut * 2.f));
            output = std::exp2((amount - .5f) * 24.f / 6.0206f);
            attack = 1.f - std::exp(-1.f / ((.001f + .069f * values[8] * values[8]) * rate));
            release = 1.f - std::exp(-1.f / ((.025f + .775f * values[9] * values[9]) * rate));
            for (size_t band = 0; band < multibandBandCount; ++band) {
                const size_t setting = std::min(band, size_t(2));
                thresholds[band] = -60.f + values[setting] * 60.f;
                ratios[band] = 1.f + values[setting + 3] * 11.f;
            }
        } else if (type == arrangerTransientEffect) {
            attack = pole(95.f);
            release = pole(9.f);
            output = std::exp2((values[1] - .5f) * 24.f / 6.0206f);
        } else if (type == arrangerBitcrusherEffect) {
            levels = float((1 << (bitcrusherBits(amount) - 1)) - 1);
            levelStep = 1.f / levels;
            sampleHold = bitcrusherHold(values[0]);
        }
    }

    template<class State>
    void process(float& left, float& right, State& state, float mix = 1.f) noexcept {
        switch (effect) {
            case arrangerTapeEffect: tape.process(left, right, mix, state); break;
            case arrangerRotaryEffect: processRotary(left, right, state); break;
            case arrangerVibratoEffect:
            case arrangerDoublerEffect: processPitchMotion(left, right, state); break;
            case arrangerVolumeShapeEffect: {
                const float position = phase + controls[2] - float(int(phase + controls[2]));
                const float ramp = position * position * (3.f - 2.f * position);
                const float curve = (1.f - controls[1]) * position + controls[1] * ramp;
                const float gain = 1.f - primary * (1.f - curve * std::min(1.f, (1.f - position) * 48.f));
                left *= gain;
                right *= gain;
                advance();
                break;
            }
            case arrangerUtilityEffect: {
                const int polarity = std::clamp(int(controls[0] * 4.f), 0, 3);
                if (polarity & 1) left = -left;
                if (polarity & 2) right = -right;
                const float mid = .5f * (left + right) * std::min(1.f, 2.f - 2.f * controls[2]);
                const float side = .5f * (left - right) * std::min(1.f, 2.f * controls[2]) * (1.f - controls[1]);
                left = (mid + side) * output;
                right = (mid - side) * output;
                break;
            }
            case arrangerExpanderEffect: {
                const float peak = std::max(std::abs(left), std::abs(right));
                envelopes[0] += (peak - envelopes[0]) * (peak > envelopes[0] ? attack : release);
                if ((historyAge++ & 15u) == 0u) {
                    const float level = std::clamp(envelopes[0] / output, .001f, 1.f);
                    gainSteps[0] = (std::pow(level, controls[0] * 7.f) - gains[0]) / 16.f;
                }
                gains[0] += gainSteps[0];
                left *= gains[0];
                right *= gains[0];
                break;
            }
            case arrangerNotchEffect:
            case arrangerBandPassEffect:
            case arrangerAutoFilterEffect:
                if (effect == arrangerAutoFilterEffect) {
                    if ((historyAge++ & 31u) == 0u)
                        configureFilter(filterFrequency(primary) * std::exp2(3.f * controls[2] * triangle(phase)));
                    advance();
                }
                left = processFilter(left, 0);
                right = processFilter(right, 1);
                break;
            case arrangerRingModEffect:
                left *= std::sin(phase * 2.f * pi);
                right *= std::sin((phase + controls[0] * .5f) * 2.f * pi);
                advance();
                break;
            case arrangerAmpEffect:
                left = processAmp(left, 0);
                right = processAmp(right, 1);
                break;
            case arrangerFlangerEffect:
            case arrangerChorusEffect: processModulatedDelay(left, right, state); break;
            case arrangerPhaserEffect: processPhaser(left, right); break;
            case arrangerTremoloEffect:
                left *= 1.f - primary * (.5f - .5f * triangle(phase));
                right *= 1.f - primary * (.5f - .5f * triangle(phase + controls[1] * .5f));
                advance();
                break;
            case arrangerBitcrusherEffect:
                if (holdFrames <= 0) {
                    tap[0] = std::round(std::clamp(left, -1.f, 1.f) * levels) * levelStep;
                    tap[1] = std::round(std::clamp(right, -1.f, 1.f) * levels) * levelStep;
                    holdFrames = sampleHold;
                }
                --holdFrames;
                left = tap[0];
                right = tap[1];
                break;
            case arrangerTransientEffect: {
                const float peak = std::max(std::abs(left), std::abs(right));
                envelopes[0] += (peak - envelopes[0]) * attack;
                envelopes[1] += (peak - envelopes[1]) * release;
                const float onset = std::clamp((peak - envelopes[0]) / (.05f + envelopes[0]), -1.f, 1.f);
                const float body = std::clamp((envelopes[1] - envelopes[0]) / (.05f + envelopes[1]), -1.f, 1.f);
                const float gain = output * std::clamp(1.f + (primary - .5f) * 2.f * onset +
                    (controls[0] - .5f) * 2.f * body, .1f, 3.f);
                left *= gain; right *= gain;
                break;
            }
            case arrangerVocalDelayEffect:
            case arrangerPingPongEffect: processVocalDelay(left, right); break;
            case arrangerBeatRepeatEffect: processBeatRepeat(left, right); break;
            case arrangerSpringReverbEffect: processSpring(left, right, state); break;
            case arrangerConvolutionEffect: processConvolution(left, right); break;
            case arrangerNoiseSuppressorEffect: noiseSuppressor.process(left, right); break;
            case arrangerPitchShiftEffect:
            case arrangerHarmonizerEffect: processPitchShift(left, right, state); break;
            case arrangerMultibandEffect: processMultiband(left, right); break;
            default: break;
        }
    }

    float noiseGainRatio() const noexcept { return noiseSuppressor.gainRatio(); }

    void processSidechain(float& left, float& right, float key) noexcept {
        const float over = std::max(1.f, key / output);
        if ((historyAge++ & 15u) == 0u)
            gainSteps[0] = std::pow(over, 1.f / (1.f + controls[1] * 19.f) - 1.f);
        gains[0] += (gainSteps[0] - gains[0]) * (gainSteps[0] < gains[0] ? attack : release);
        left *= gains[0];
        right *= gains[0];
    }

    std::array<float, 2> rotaryPhases() const noexcept {
        const auto packed = rotaryPosition.load(std::memory_order_relaxed);
        return {float(packed & 65535u) / 65536.f, float(packed >> 16) / 65536.f};
    }
    uint32_t tapeReelFrames() const noexcept { return tape.reelFrames(); }

    bool delayReady() const noexcept { return delay.load(std::memory_order_acquire) != nullptr; }

    // Read on the audio thread after processing; the display uses the published snapshot.
    float filterFrequencyHz() const noexcept { return activeFilterFrequency; }
    float bandInput(size_t band) const noexcept { return envelopes[band]; }
    float bandReduction(size_t band) const noexcept { return 1.f - gains[band]; }

private:
    static constexpr float pi = 3.14159265f;
    struct LongDelay {
        static constexpr unsigned length = 1u << 21;
        std::array<float, length> left {}, right {};
        unsigned cursor = 0;
    };
    float pole(float hz) const noexcept { return 1.f - std::exp(-2.f * pi * hz / rate); }
    static float triangle(float cycle) noexcept {
        if (cycle >= 1.f) cycle -= 1.f;
        return 1.f - 4.f * std::abs(cycle - .5f);
    }
    void advance() noexcept {
        phase += phaseStep;
        if (phase >= 1.f) phase -= 1.f;
    }

    template<size_t N>
    static float read(const std::array<float, N>& ring, unsigned cursor, float frames,
                      unsigned age) noexcept {
        const unsigned whole = unsigned(frames);
        if (age < whole) return 0.f;
        const unsigned index = (cursor - whole) & (N - 1);
        const float start = ring[index];
        const float previous = age > whole ? ring[(index - 1) & (N - 1)] : 0.f;
        return start + (previous - start) * (frames - float(whole));
    }
    template<class State>
    void processModulatedDelay(float& left, float& right, State& state) noexcept {
        const bool chorus = effect == arrangerChorusEffect;
        const float baseline = chorus ? .014f : .0025f;
        const float span = chorus ? .010f : .0022f;
        const float framesL = (baseline + primary * span * triangle(phase)) * rate;
        const float framesR = (baseline + primary * span * triangle(phase + controls[2] * .5f)) * rate;
        const unsigned at = unsigned(state.cursor);
        const float wetL = read(state.left, at, std::max(1.f, framesL), historyAge);
        const float wetR = read(state.right, at, std::max(1.f, framesR), historyAge);
        const float regen = controls[1] * (chorus ? .35f : .8f);
        state.left[at] = left + wetL * regen;
        state.right[at] = right + wetR * regen;
        state.cursor = (at + 1) & (State::length - 1);
        if (historyAge < State::length) ++historyAge;
        left = wetL;
        right = wetR;
        advance();
    }
    void processPhaser(float& left, float& right) noexcept {
        const auto channel = [&](float sample, size_t ch, float offset) {
            const float sweep = .5f + .5f * triangle(phase + offset);
            const float coefficient = .93f - primary * (.08f + .62f * sweep);
            float y = sample + controls[1] * .65f * feedbackSample[ch];
            for (auto& z : phaser[ch]) {
                const float next = z - coefficient * y;
                z = y + coefficient * next;
                y = next;
            }
            feedbackSample[ch] = y;
            return y;
        };
        left = channel(left, 0, 0.f);
        right = channel(right, 1, controls[2] * .5f);
        advance();
    }
    template<class State>
    void processSpring(float& left, float& right, State& state) noexcept {
        // Unequal round trips and frequency-dependent phase delay give the
        // spring its metallic reflections and short descending transient.
        const auto disperse = [&](float sample, size_t channel) {
            static constexpr float coefficients[] {.77f, .67f, .55f, .39f, .21f, -.08f};
            for (size_t stage = 0; stage < std::size(coefficients); ++stage) {
                auto& memory = springDispersion[channel][stage];
                const float next = memory - coefficients[stage] * sample;
                memory = sample + coefficients[stage] * next;
                sample = next;
            }
            return sample;
        };
        const unsigned at = unsigned(state.cursor);
        const float wetL = read(state.left, at, delayTargets[0], historyAge)
            - .32f * read(state.left, at, delayTargets[0] * 1.43f, historyAge);
        const float wetR = read(state.right, at, delayTargets[1], historyAge)
            - .32f * read(state.right, at, delayTargets[1] * 1.57f, historyAge);
        high[0] += hp * (left - high[0]);
        high[1] += hp * (right - high[1]);
        low[0] += damping * (.86f * wetL + .14f * wetR - low[0]);
        low[1] += damping * (.86f * wetR + .14f * wetL - low[1]);
        state.left[at] = disperse(std::clamp(.65f * (left - high[0]) + feedback * low[0], -1.f, 1.f), 0);
        state.right[at] = disperse(std::clamp(.65f * (right - high[1]) + feedback * low[1], -1.f, 1.f), 1);
        state.cursor = (at + 1) & (State::length - 1);
        if (historyAge < State::length) ++historyAge;
        left = .64f * wetL + .10f * wetR;
        right = .64f * wetR + .10f * wetL;
    }

    void configureConvolution() noexcept {
        const int room = convolutionRoom(primary);
        const float duration = convolutionDurations[size_t(room)];
        uint32_t random = 5297u + uint32_t(room) * 773u;
        const auto uniform = [&] {
            random = random * 1664525u + 1013904223u;
            return float(random >> 8) / 16777216.f;
        };
        constexpr float last = float(convolutionTapCount - 1);
        const float predelay = .001f + controls[0] * .10f;
        damping = pole(1700.f + 10500.f * (1.f - controls[1]));
        for (size_t i = 0; i < convolutionTapCount; ++i) {
            const float position = float(i) / last;
            // Static stereo IR: closely spaced early reflections followed by
            // lower-energy late reflections. Only nonzero taps are evaluated.
            const float time = predelay + duration * position * position;
            // Scale the stored IR rather than adding gain work to each sample.
            const float level = .40f * std::exp(-4.5f * position) / (1.f + position);
            convolutionTaps[i] = {unsigned((time + uniform() * .003f) * rate),
                unsigned((time + uniform() * (.003f + controls[2] * .014f)) * rate),
                (uniform() < .5f ? -level : level), (uniform() < .5f ? -level : level)};
        }
    }

    void processConvolution(float& left, float& right) noexcept {
        auto* buffer = delay.load(std::memory_order_relaxed);
        if (!buffer) return;
        constexpr unsigned mask = LongDelay::length - 1;
        const unsigned at = buffer->cursor;
        low[0] += damping * (left - low[0]);
        low[1] += damping * (right - low[1]);
        buffer->left[at] = low[0];
        buffer->right[at] = low[1];
        float l = 0.f, r = 0.f;
        for (const auto& tap : convolutionTaps) {
            if (tap.left <= historyAge) l += buffer->left[(at - tap.left) & mask] * tap.gainL;
            if (tap.right <= historyAge) r += buffer->right[(at - tap.right) & mask] * tap.gainR;
        }
        const float mid = .5f * (l + r);
        const float side = .5f * (l - r) * controls[2];
        left = mid + side;
        right = mid - side;
        buffer->cursor = (at + 1) & mask;
        if (historyAge < LongDelay::length) ++historyAge;
    }

    void processBeatRepeat(float& left, float& right) noexcept {
        auto* buffer = delay.load(std::memory_order_relaxed);
        if (!buffer) return;
        if (controls[1] < .5f) {
            repeatActive = false;
            buffer->left[buffer->cursor] = left;
            buffer->right[buffer->cursor] = right;
            buffer->cursor = (buffer->cursor + 1) & (LongDelay::length - 1);
            if (historyAge < LongDelay::length) ++historyAge;
            return;
        }
        if (!repeatActive) {
            if (!historyAge) {
                buffer->left[buffer->cursor] = left;
                buffer->right[buffer->cursor] = right;
                buffer->cursor = (buffer->cursor + 1) & (LongDelay::length - 1);
                ++historyAge;
                return;
            }
            repeatActive = true;
            repeatPlay = 0;
        }
        const unsigned length = std::min(repeatLength, historyAge);
        repeatStart = (buffer->cursor - length) & (LongDelay::length - 1);
        if (repeatPlay >= length) repeatPlay = 0;
        const unsigned at = (repeatStart + repeatPlay) & (LongDelay::length - 1);
        const unsigned audible = std::max(1u, unsigned(float(length) * (.1f + .9f * controls[0])));
        const float fade = repeatPlay < audible ?
            std::min(1.f, float(std::min(repeatPlay + 1, audible - repeatPlay)) / float(std::max(1u, repeatFade))) : 0.f;
        left = buffer->left[at] * fade;
        right = buffer->right[at] * fade;
        ++repeatPlay;
    }

    void processVocalDelay(float& left, float& right) noexcept {
        auto* buffer = delay.load(std::memory_order_relaxed);
        if (!buffer) return;
        for (size_t ch = 0; ch < 2; ++ch) {
            const float target = std::clamp(delayTargets[ch], 1.f, float(LongDelay::length - 2));
            delaySamples[ch] += (target - delaySamples[ch]) * delaySlew;
            const auto& ring = ch == 0 ? buffer->left : buffer->right;
            const float delayed = read(ring, buffer->cursor, delaySamples[ch], historyAge);
            low[ch] += hp * (delayed - low[ch]);
            const float filtered = delayed - low[ch];
            high[ch] += damping * (filtered - high[ch]);
            // A bounded resonant band augments the repeat, outside the feedback loop.
            resonance[ch][0] += resonantFrequency * resonance[ch][1];
            resonance[ch][1] += resonantFrequency *
                (high[ch] - resonance[ch][0] - 1.05f * resonance[ch][1]);
            tap[ch] = high[ch] + controls[6] * resonance[ch][1];
        }
        if (effect == arrangerPingPongEffect) {
            buffer->left[buffer->cursor] = std::clamp(.5f * (left + right) + feedback * high[1], -2.f, 2.f);
            buffer->right[buffer->cursor] = std::clamp(feedback * high[0], -2.f, 2.f);
        } else {
        buffer->left[buffer->cursor] = std::clamp(left + feedback * high[0], -2.f, 2.f);
        buffer->right[buffer->cursor] = std::clamp(right + feedback * high[1], -2.f, 2.f);
        }
        buffer->cursor = (buffer->cursor + 1) & (LongDelay::length - 1);
        if (historyAge < LongDelay::length) ++historyAge;
        const float mid = (tap[0] + tap[1]) * .5f;
        const float side = (tap[0] - tap[1]) * .5f * width;
        left = mid + side;
        right = mid - side;
    }
    void processMultiband(float& left, float& right) noexcept {
        // Cascaded complementary crossovers sum to the original waveform.
        std::array<std::array<float, multibandBandCount>, 2> split {};
        for (size_t ch = 0; ch < 2; ++ch) {
            const float sample = ch == 0 ? left : right;
            low[ch] += hp * (sample - low[ch]);
            crossoverLow[ch] += hp * (low[ch] - crossoverLow[ch]);
            high[ch] += damping * (sample - high[ch]);
            crossoverHigh[ch] += damping * (high[ch] - crossoverHigh[ch]);
            upperLow[ch] += upperPole * (sample - upperLow[ch]);
            upperSplit[ch] += upperPole * (upperLow[ch] - upperSplit[ch]);
            split[ch] = {crossoverLow[ch], crossoverHigh[ch] - crossoverLow[ch],
                         upperSplit[ch] - crossoverHigh[ch], sample - upperSplit[ch]};
        }
        for (size_t band = 0; band < multibandBandCount; ++band) {
            const float peak = std::max(std::abs(split[0][band]), std::abs(split[1][band]));
            envelopes[band] += (peak - envelopes[band]) * (peak > envelopes[band] ? attack : release);
            if (followerTick == 0) {
                const float next = envelopes[band] < .00001f ? 1.f :
                    compressorGain(envelopes[band], thresholds[band], ratios[band], 3.f, 1.f).gain;
                gainSteps[band] = (next - gains[band]) * (1.f / 16.f);
            }
            gains[band] += gainSteps[band];
        }
        followerTick = (followerTick + 1) & 15;
        left = right = 0.f;
        for (size_t band = 0; band < multibandBandCount; ++band) {
            left += split[0][band] * gains[band];
            right += split[1][band] * gains[band];
        }
        left *= output;
        right *= output;
    }

    TapeEmulation tape;
    std::unique_ptr<LongDelay> ownedDelay;
    std::atomic<LongDelay*> delay {nullptr};
    template<class State>
    void processPitchShift(float& left, float& right, State& state) noexcept {
        const bool harmony = effect == arrangerHarmonizerEffect;
        const unsigned at = unsigned(state.cursor);
        state.left[at] = left;
        state.right[at] = right;
        // Two crossfaded read heads cover each pitch window. Input is
        // written once and the voices share the preallocated slot history.
        const auto voice = [&](const auto& ring, int index, float dry) {
            if (pitchStep[size_t(index)] == 0.f) return dry;
            const float a = pitchPhase[size_t(index)];
            const float b = a < .5f ? a + .5f : a - .5f;
            const float blend = 1.f - std::abs(2.f * a - 1.f);
            const float first = read(ring, at, 1.f + pitchWindow * a, historyAge);
            const float second = read(ring, at, 1.f + pitchWindow * b, historyAge);
            return first * blend + second * (1.f - blend);
        };
        const float firstL = voice(state.left, 0, left), firstR = voice(state.right, 0, right);
        if (harmony) {
            const float blend = controls[1], width = controls[2] * .5f;
            left = firstL * (1.f - blend) * (1.f + width) + voice(state.left, 1, left) * blend * (1.f - width);
            right = firstR * (1.f - blend) * (1.f - width) + voice(state.right, 1, right) * blend * (1.f + width);
        } else {
            left = firstL;
            right = firstR;
        }
        for (size_t i = 0; i < pitchPhase.size(); ++i) {
            pitchPhase[i] += pitchStep[i];
            if (pitchPhase[i] >= 1.f) pitchPhase[i] -= 1.f;
            if (pitchPhase[i] < 0.f) pitchPhase[i] += 1.f;
        }
        state.cursor = (at + 1) & (State::length - 1);
        if (historyAge < State::length) ++historyAge;
    }

    template<class State>
    void processPitchMotion(float& left, float& right, State& state) noexcept {
        const bool vibrato = effect == arrangerVibratoEffect;
        const float base = vibrato ? .005f : .013f + .018f * primary;
        const float span = vibrato ? .0045f * primary : .006f * controls[0];
        const float spread = controls[1] * .5f;
        const float framesL = rate * (base + span * std::sin(phase * 2.f * pi));
        const float framesR = rate * (base + span * std::sin((phase + spread) * 2.f * pi));
        const unsigned at = unsigned(state.cursor);
        state.left[at] = left;
        state.right[at] = right;
        const float delayedL = read(state.left, at, framesL, historyAge);
        const float delayedR = read(state.right, at, framesR, historyAge);
        state.cursor = (at + 1) & (State::length - 1);
        if (historyAge < State::length) ++historyAge;
        left = delayedL;
        right = delayedR;
        advance();
    }

    void configureFilter(float hz) noexcept {
        activeFilterFrequency = std::min(hz, rate * .44f);
        const float g = std::tan(pi * activeFilterFrequency / rate);
        filterA[0] = 1.f / (1.f + g * (g + damping));
        filterA[1] = g * filterA[0];
        filterA[2] = g * filterA[1];
    }

    float processFilter(float sample, size_t channel) noexcept {
        const float difference = sample - low[channel];
        const float band = filterA[0] * high[channel] + filterA[1] * difference;
        const float filtered = low[channel] + filterA[1] * high[channel] + filterA[2] * difference;
        high[channel] = 2.f * band - high[channel];
        low[channel] = 2.f * filtered - low[channel];
        if (effect == arrangerNotchEffect) return sample - damping * band;
        if (effect == arrangerBandPassEffect) return damping * band;
        return filtered;
    }

    template<class State>
    void processRotary(float& left, float& right, State& state) noexcept {
        const float depth = controls[0];
        const float offset = controls[1] * .5f;
        const float balance = controls[2] - .5f;
        const unsigned at = unsigned(state.cursor);
        const auto apply = [&](float sample, size_t channel, float shift, auto& ring) {
            low[channel] += hp * (sample - low[channel]);
            const float horn = sample - low[channel];
            const float hornAngle = triangle(phase + shift);
            const float drumAngle = triangle(drumPhase + shift);
            ring[at] = horn;
            const float frames = (1.4f + .75f * depth * hornAngle) * .001f * rate;
            const float movingHorn = read(ring, at, std::max(1.f, frames), historyAge);
            return movingHorn * (1.f + balance) * (1.f - depth * (.33f + .32f * hornAngle)) +
                low[channel] * (1.f - balance) * (1.f - depth * (.24f + .22f * drumAngle));
        };
        left = apply(left, 0, 0.f, state.left);
        right = apply(right, 1, offset, state.right);
        state.cursor = (at + 1) & (State::length - 1);
        rotarySpeed += attack * (phaseStep - rotarySpeed);
        phase += rotarySpeed;
        drumPhase += rotarySpeed * .71f;
        if (phase >= 1.f) phase -= 1.f;
        if (drumPhase >= 1.f) drumPhase -= 1.f;
        if ((++historyAge & 255u) == 0u)
            rotaryPosition.store(uint32_t(phase * 65536.f) | (uint32_t(drumPhase * 65536.f) << 16),
                                 std::memory_order_relaxed);
    }

    float processAmp(float input, size_t channel) noexcept {
        high[channel] += hp * (input - high[channel]);
        const float driven = (input - high[channel]) * (1.f + 15.f * primary * primary);
        const float clipped = driven / (1.f + std::abs(driven));
        low[channel] += damping * (clipped - low[channel]);
        tap[channel] += attack * (low[channel] - tap[channel]);
        feedbackSample[channel] += damping * (low[channel] - feedbackSample[channel]);
        const float cone = feedbackSample[channel] + feedback * tap[channel];
        return std::clamp((cone + width * (low[channel] - tap[channel])) * output, -1.f, 1.f);
    }

    NoiseSuppressor noiseSuppressor;
    int effect = 0, followerTick = 0, sampleHold = 1, holdFrames = 0;
    unsigned historyAge = 0;
    std::atomic<uint32_t> rotaryPosition {0};
    float drumPhase = 0.f, rotarySpeed = 0.f;
    float rate = 0.f, tempo = 0.f, primary = 0.f;
    float phase = 0.f, phaseStep = 0.f, levels = 1.f, levelStep = 1.f;
    float hp = 0.f, damping = 0.f, resonantFrequency = 0.f, delaySlew = 0.f;
    float feedback = 0.f, width = 1.f, attack = 0.f, release = 0.f, output = 1.f;
    AdvancedControls controls {};
    static constexpr size_t convolutionTapCount = 40;
    struct ConvolutionTap { unsigned left, right; float gainL, gainR; };
    std::array<ConvolutionTap, convolutionTapCount> convolutionTaps {};
    unsigned repeatStart = 0, repeatPlay = 0, repeatLength = 1, repeatFade = 1;
    bool repeatActive = false;
    float pitchWindow = 0.f;
    std::array<float, 2> pitchPhase {}, pitchStep {};
    std::array<float, 3> filterA {};
    float activeFilterFrequency = 0.f;
    std::array<float, 2> delayTargets {}, delaySamples {}, tap {}, low {}, high {}, feedbackSample {};
    std::array<float, 2> crossoverLow {}, crossoverHigh {}, upperLow {}, upperSplit {};
    float upperPole = 0.f;
    std::array<std::array<float, 2>, 2> resonance {};
    std::array<std::array<float, 4>, 2> phaser {};
    std::array<std::array<float, 6>, 2> springDispersion {};
    std::array<float, multibandBandCount> gains {{1.f, 1.f, 1.f, 1.f}}, gainSteps {}, envelopes {}, thresholds {}, ratios {};
};
} // namespace opensampl_fx
