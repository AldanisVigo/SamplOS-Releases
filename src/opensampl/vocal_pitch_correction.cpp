// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/vocal_pitch_correction.h"
#include "dsp/real_fft.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace opensampl_pitch {
namespace {
constexpr float tau = 6.28318530718f;

class PitchBackend final : public Corrector::Backend {
public:
    explicit PitchBackend(float sampleRate)
        : rate(std::clamp(sampleRate, 8000.f, 96000.f)),
          baseDelay(int(rate * .0025f)),
          analysisHop(std::max(32, int(rate * .004f))), formantFft(11) {
        for (int i = 0; i < transformSize; ++i)
            window[size_t(i)] = .5f - .5f * std::cos(tau * float(i) / float(transformSize - 1));
        for (size_t i = 0; i < cycleProbes; ++i) {
            const float angle = tau * float(i) / float(cycleProbes);
            cycleCos[i] = std::cos(angle);
            cycleSin[i] = std::sin(angle);
        }
        for (size_t i = 0; i <= filterHalf; ++i)
            filterWindow[i] = (.5f + .5f * std::cos(tau * .5f * float(filterHalf - i) / float(filterHalf))) /
                float(transformSize);
        reset();
    }

    void configure(float strength, float wet, const std::array<float, 4>& controls) noexcept override {
        amount = std::clamp(strength, 0.f, 1.f);
        mix = std::clamp(wet, 0.f, 1.f);
        const int selectedRoot = key(controls[0]);
        const auto& selection = scaleDefinition(controls[1]);
        unsigned selectedMask = 0;
        for (int i = 0; i < selection.count; ++i) selectedMask |= 1u << selection.semitones[i];
        if (root != selectedRoot || scaleMask != selectedMask) clearNoteLock();
        root = selectedRoot;
        scaleMask = selectedMask;
        formants = formantSemitones(controls[3]);
        const float speed = speedMs(controls[2]);
        const bool lock = amount >= .995f && speed <= 3.f;
        if (lock != hardTune) clearNoteLock();
        hardTune = lock;
        retune = 1.f - std::exp(-1.f / (rate * (.001f + .001f * speed)));
    }

    void reset() noexcept override {
        history = {};
        mono = {};
        filterHistory = {};
        coefficients = {};
        targetCoefficients = {};
        coefficients[filterHalf] = targetCoefficients[filterHalf] = 1.f;
        cursor = filterCursor = age = 0;
        analysisCountdown = analysisHop;
        formantCountdown = 0;
        period = phase = frequency = targetFrequency = 0.f;
        waves = {};
        nextWaves = {};
        waveBlend = 1.f;
        correctionMix = 0.f;
        voiced = false;
        confidence = formantMix = 0.f;
        clearNoteLock();
        clearMeter();
    }

    int latencySamples() const noexcept override {
        return baseDelay + (formants != 0.f ? int(filterHalf) : 0);
    }

    void clearMeter() noexcept override { meterState.store(0, std::memory_order_relaxed); }

    MeterReading meter() const noexcept override {
        const uint32_t value = meterState.load(std::memory_order_relaxed);
        if (!value) return {};
        return {int(value & 255u), int((value >> 8) & 255u), int(value >> 16) - 32768};
    }

    void process(float& left, float& right) noexcept override {
        history[0][cursor] = left;
        history[1][cursor] = right;
        mono[cursor] = .5f * (left + right);
        if (age < historySize) ++age;
        if (--analysisCountdown == 0) {
            analysisCountdown = analysisHop;
            analyzePitch();
        }
        frequency += retune * (targetFrequency - frequency);
        const float correcting = voiced && amount > 0.f ? confidence : 0.f;
        correctionMix += (correcting > correctionMix ? .009f : .022f) * (correcting - correctionMix);
        formantMix += .009f * ((voiced ? confidence : 0.f) - formantMix);
        phase += frequency / rate;
        if (phase >= 1.f) phase -= 1.f;
        waveBlend = std::min(1.f, waveBlend + 1.f / float(analysisHop));
        const auto render = [&](size_t channel) {
            const float dry = read(history[channel], float(baseDelay));
            const float index = phase * float(waveSize);
            const auto pos = size_t(index) & (waveSize - 1);
            const auto next = (pos + 1) & (waveSize - 1);
            const float fraction = index - std::floor(index);
            const float a = waves[channel][pos] + fraction * (waves[channel][next] - waves[channel][pos]);
            const float b = nextWaves[channel][pos] + fraction * (nextWaves[channel][next] - nextWaves[channel][pos]);
            const float tuned = dry + correctionMix * (a + waveBlend * (b - a) - dry);
            if (formants == 0.f) return dry + mix * (tuned - dry);
            auto& ring = filterHistory[channel];
            ring[filterCursor] = ring[filterCursor + filterSize] = tuned;
            const auto* first = ring.data() + ((filterCursor - 2 * filterHalf) & (filterSize - 1));
            const float colored = filter(first);
            const float delayedDry = read(history[channel], float(baseDelay + filterHalf));
            const float delayedTuned = first[filterHalf];
            const float wet = delayedTuned + formantMix * (colored - delayedTuned);
            return delayedDry + mix * (wet - delayedDry);
        };
        if (formants != 0.f) {
            // Separate the two analysis passes in time, especially when a
            // voiced onset lands close to a scheduled formant refresh.
            if (formantCountdown > 0) --formantCountdown;
            if (formantCountdown == 0 && analysisCountdown == analysisHop / 2) {
                formantCountdown = int(rate * .07f);
                if (age >= transformSize && voiced) analyzeFormants();
                else {
                    targetCoefficients.fill(0.f);
                    targetCoefficients[filterHalf] = 1.f;
                }
            }
            for (size_t i = 0; i < coefficients.size(); ++i)
                coefficients[i] += .003f * (targetCoefficients[i] - coefficients[i]);
        }
        const float wetL = render(0), wetR = render(1);
        // Exact dry passthrough at zero mix.
        if (mix > 0.f) { left = wetL; right = wetR; }
        cursor = (cursor + 1) & (historySize - 1);
        filterCursor = (filterCursor + 1) & (filterSize - 1);
    }

private:
    static constexpr size_t historySize = 4096, filterSize = 512, filterHalf = 160, waveSize = 256;
    static constexpr int transformSize = 2048;
    static constexpr size_t cycleProbes = 32;
    using Ring = std::array<float, historySize>;

    float filter(const float* samples) const noexcept {
        float sum = coefficients[filterHalf] * samples[filterHalf];
#if defined(__aarch64__)
        float32x4_t accum = vdupq_n_f32(0.f);
        for (size_t tap = 0; tap < filterHalf; tap += 4) {
            const auto left = vld1q_f32(samples + tap);
            const auto right = vrev64q_f32(vld1q_f32(samples + 2 * filterHalf - tap - 3));
            const auto reversed = vextq_f32(right, right, 2);
            accum = vfmaq_f32(accum, vaddq_f32(left, reversed), vld1q_f32(coefficients.data() + tap));
        }
        return sum + vaddvq_f32(accum);
#else
        for (size_t tap = 0; tap < filterHalf; ++tap)
            sum += coefficients[tap] * (samples[tap] + samples[2 * filterHalf - tap]);
        return sum;
#endif
    }

    float read(const Ring& ring, float offset) const noexcept {
        const auto whole = size_t(offset);
        const auto at = (cursor - whole) & (historySize - 1);
        const float fraction = offset - float(whole);
        return ring[at] + fraction * (ring[(at - 1) & (historySize - 1)] - ring[at]);
    }

    void clearNoteLock() noexcept {
        lockedTarget = -1;
        consecutiveHits = missedHops = 0;
    }

    void analyzePitch() noexcept {
        const int stride = std::max(3, int(rate / 11000.f));
        const int first = std::max(3, int(rate / (900.f * stride)));
        const int last = std::min(180, int(rate / (65.f * stride)));
        const int span = std::min(190, last + 18);
        if (age < size_t((last + span + 2) * stride)) return;
        std::array<float, 182> scores {};
        std::array<float, 384> analysis {};
        for (int i = 0; i < span + last + 2; ++i)
            analysis[size_t(i)] = mono[(cursor - size_t(i * stride)) & (historySize - 1)];
        float energy = 0.f;
        for (int i = 0; i < span; ++i)
            energy += analysis[size_t(i)] * analysis[size_t(i)];
        int best = 0;
        float bestScore = 0.f;
        if (energy > .00001f * float(span)) {
            const auto square = [&](int index) {
                const float sample = analysis[size_t(index)];
                return double(sample) * sample;
            };
            double delayedEnergy = 0.;
            for (int i = first - 1; i < first - 1 + span; ++i) delayedEnergy += square(i);
            for (int lag = first - 1; lag <= last + 1; ++lag) {
                float dot = 0.f;
                int i = 0;
#if defined(__aarch64__)
                auto dotVec = vdupq_n_f32(0.f);
                for (; i + 3 < span; i += 4) {
                    const auto recent = vld1q_f32(analysis.data() + i);
                    const auto delayed = vld1q_f32(analysis.data() + i + lag);
                    dotVec = vfmaq_f32(dotVec, recent, delayed);
                }
                dot = vaddvq_f32(dotVec);
#endif
                for (; i < span; ++i) {
                    const float a = analysis[size_t(i)];
                    const float b = analysis[size_t(i + lag)];
                    dot += a * b;
                }
                scores[size_t(lag)] = 2.f * dot / (energy + float(delayedEnergy) + 1.e-12f);
                if (lag <= last) delayedEnergy += square(lag + span) - square(lag);
            }
            for (int lag = first; lag <= last; ++lag) {
                const auto at = size_t(lag);
                if (scores[at] >= scores[at - 1] && scores[at] >= scores[at + 1])
                    bestScore = std::max(bestScore, scores[at]);
            }
            for (int lag = first; lag <= last; ++lag) {
                const auto at = size_t(lag);
                if (scores[at] >= std::max(.86f, bestScore - .045f) &&
                    scores[at] >= scores[at - 1] && scores[at] >= scores[at + 1]) {
                    best = lag;
                    break;
                }
            }
        }
        if (!best) {
            // Bridge one weak analysis hop on a locked note. Release to the
            // original signal once the unvoiced region persists.
            if (hardTune && consecutiveHits >= 3 && ++missedHops == 1) return;
            clearNoteLock();
            voiced = false;
            clearMeter();
            return;
        }
        const auto at = size_t(best);
        const float curvature = scores[at - 1] + scores[at + 1] - 2.f * scores[at];
        const float fraction = curvature < -1.e-6f ?
            std::clamp(.5f * (scores[at - 1] - scores[at + 1]) / curvature, -.5f, .5f) : 0.f;
        period = float(stride) * (float(best) + fraction);
        const float peak = scores[at] - .25f * (scores[at - 1] - scores[at + 1]) * fraction;
        confidence = std::clamp((peak - .86f) / .11f, 0.f, 1.f);
        const float note = 69.f + 12.f * std::log2(rate / (440.f * period));
        const int center = int(std::lround(note));
        int target = center;
        float distance = 12.f;
        for (int candidate = center - 3; candidate <= center + 3; ++candidate) {
            const int degree = (candidate - root + 120) % 12;
            if ((scaleMask & (1u << degree)) && std::abs(note - float(candidate)) < distance) {
                distance = std::abs(note - float(candidate));
                target = candidate;
            }
        }
        if (hardTune) {
            // A slight pitch drift around the midpoint between adjacent
            // notes should not switch a held vocal back and forth.
            if (lockedTarget >= 0 && std::abs(note - float(lockedTarget)) <= distance + .24f)
                target = lockedTarget;
            consecutiveHits = target == lockedTarget ? std::min(consecutiveHits + 1, 3) : 1;
            lockedTarget = target;
            missedHops = 0;
            // Keep two different pitches out of the same held note after
            // the detector has established a stable correction target.
            if (consecutiveHits >= 3) confidence = 1.f;
        }
        const float shifted = note + (float(target) - note) * amount;
        targetFrequency = 440.f * std::exp2((shifted - 69.f) / 12.f);
        if (amount > 0.f) prepareWave(!voiced && correctionMix < .001f);
        voiced = true;
        const auto cents = int(std::lround((float(target) - note) * amount * 100.f));
        const uint32_t packed = uint32_t(std::clamp(center, 0, 127)) |
            (uint32_t(std::clamp(target, 0, 127)) << 8) | (uint32_t(cents + 32768) << 16);
        meterState.store(packed, std::memory_order_relaxed);
    }

    void prepareWave(bool fresh) noexcept {
        const float start = float(baseDelay) + period;
        const auto cycleSample = [&](const Ring& ring, float position) {
            const float offset = start - period * position;
            const float blend = position * position * (3.f - 2.f * position);
            const float recent = read(ring, offset);
            const float older = read(ring, offset + period);
            // Both ends touch the same historical point. The fade has a flat
            // slope there, so the loop also joins with a continuous derivative.
            return recent + blend * (older - recent);
        };
        // Align each observed cycle to the fundamental before crossfading.
        // The output oscillator then holds its phase across detector updates.
        float re = 0.f, im = 0.f, energy = 0.f;
        std::array<float, cycleProbes> cycle {};
        for (size_t i = 0; i < cycleProbes; ++i) {
            const float position = float(i) / float(cycleProbes);
            const float sample = cycleSample(mono, position);
            cycle[i] = sample;
            energy += sample * sample;
            re += sample * cycleCos[i];
            im += sample * cycleSin[i];
        }
        float origin = std::atan2(im, re) / tau;
        if (origin < 0.f) origin += 1.f;
        // A weak fundamental has an unreliable phase. Match the full cycle
        // to the previous one, using the same rotation for both channels.
        if (!fresh && energy > 1.e-8f &&
            re * re + im * im < .025f * float(cycleProbes) * energy) {
            std::array<float, cycleProbes> reference {}, scores {};
            for (size_t i = 0; i < cycleProbes; ++i) {
                const size_t index = i * waveSize / cycleProbes;
                reference[i] = .5f * (nextWaves[0][index] + nextWaves[1][index]);
            }
            for (size_t lag = 0; lag < cycleProbes; ++lag)
                for (size_t i = 0; i < cycleProbes; ++i)
                    scores[lag] += reference[i] * cycle[(i + lag) % cycleProbes];
            const auto best = std::max_element(scores.begin(), scores.end());
            if (*best > 1.e-8f) {
                const size_t lag = size_t(best - scores.begin());
                const float left = scores[(lag + cycleProbes - 1) % cycleProbes];
                const float right = scores[(lag + 1) % cycleProbes];
                const float curvature = left + right - 2.f * *best;
                const float fraction = curvature < -1.e-8f ?
                    std::clamp(.5f * (left - right) / curvature, -.5f, .5f) : 0.f;
                origin = (float(lag) + fraction) / float(cycleProbes);
                if (origin < 0.f) origin += 1.f;
            }
        }
        for (size_t ch = 0; ch < waves.size(); ++ch) {
            for (size_t i = 0; i < waveSize; ++i) {
                float position = origin + float(i) / float(waveSize);
                if (position >= 1.f) position -= 1.f;
                waves[ch][i] += waveBlend * (nextWaves[ch][i] - waves[ch][i]);
                nextWaves[ch][i] = cycleSample(history[ch], position);
                if (fresh) waves[ch][i] = nextWaves[ch][i];
            }
        }
        waveBlend = fresh ? 1.f : 0.f;
        if (fresh) {
            frequency = targetFrequency;
            phase = 1.f - origin;
        }
    }

    void analyzeFormants() noexcept {
        for (int i = 0; i < transformSize; ++i)
            spectrum[size_t(i)] = mono[(cursor - size_t(transformSize - 1 - i)) & (historySize - 1)] * window[size_t(i)];
        formantFft.forward(spectrum.data());
        powerPrefix[0] = 0.f;
        for (int i = 0; i <= transformSize / 2; ++i) {
            const float re = spectrum[size_t(2 * i)], im = spectrum[size_t(2 * i + 1)];
            powerPrefix[size_t(i + 1)] = powerPrefix[size_t(i)] + re * re + im * im;
        }
        const float factor = std::exp2(formants / 12.f);
        const int width = std::clamp(int(std::round(float(transformSize) / period * .75f)), 4, 42);
        const auto envelope = [&](int bin) {
            const int lo = std::max(0, bin - width);
            const int hi = std::min(transformSize / 2 + 1, bin + width + 1);
            return (powerPrefix[size_t(hi)] - powerPrefix[size_t(lo)]) / float(hi - lo);
        };
        const float floor = std::max(.000001f, powerPrefix.back() * .00001f);
        const float lowBand = std::max(65.f, rate / period * .86f);
        const float highBand = std::min(7500.f, rate * .33f);
        for (int i = 0; i <= transformSize / 2; ++i)
            logEnvelope[size_t(i)] = .5f * std::log(envelope(i) + floor);
        for (int i = 0; i <= transformSize / 2; ++i) {
            const float originalBin = float(i);
            const float movedBin = std::clamp(originalBin / factor, 0.f, float(transformSize / 2 - 1));
            const int index = int(movedBin);
            const float fraction = movedBin - float(index);
            const float desired = logEnvelope[size_t(index)] +
                fraction * (logEnvelope[size_t(index + 1)] - logEnvelope[size_t(index)]);
            const float hz = originalBin * rate / float(transformSize);
            const float weight = std::clamp((hz - lowBand) / std::max(lowBand, 140.f), 0.f, 1.f) *
                std::clamp((highBand * 1.25f - hz) / (highBand * .25f), 0.f, 1.f);
            const float gain = std::clamp(desired - logEnvelope[size_t(i)], -1.65f, 1.40f);
            spectrum[size_t(2 * i)] = std::exp(weight * gain);
            spectrum[size_t(2 * i + 1)] = 0.f;
        }
        formantFft.inverse(spectrum.data());
        for (size_t i = 0; i <= filterHalf; ++i)
            targetCoefficients[i] = spectrum[(transformSize - filterHalf + i) % transformSize] * filterWindow[i];
    }

    float rate;
    int baseDelay, analysisHop;
    dsp::RealFft formantFft;
    std::array<Ring, 2> history {};
    Ring mono {};
    std::array<std::array<float, waveSize>, 2> waves {}, nextWaves {};
    std::array<std::array<float, 2 * filterSize>, 2> filterHistory {};
    std::array<float, filterHalf + 1> coefficients {}, targetCoefficients {};
    std::array<float, transformSize> window {};
    std::array<float, cycleProbes> cycleCos {}, cycleSin {};
    std::array<float, filterHalf + 1> filterWindow {};
    std::array<float, transformSize + 2> spectrum {};
    std::array<float, transformSize / 2 + 2> powerPrefix {};
    std::array<float, transformSize / 2 + 1> logEnvelope {};
    size_t cursor = 0, filterCursor = 0, age = 0;
    int analysisCountdown = 0, formantCountdown = 0, root = 0;
    unsigned scaleMask = 4095u;
    float amount = 0.f, mix = 1.f, formants = 0.f, retune = .01f;
    float period = 0.f, phase = 0.f, frequency = 0.f, targetFrequency = 0.f;
    float waveBlend = 1.f, correctionMix = 0.f, formantMix = 0.f, confidence = 0.f;
    int lockedTarget = -1, consecutiveHits = 0, missedHops = 0;
    bool voiced = false, hardTune = false;
    std::atomic<uint32_t> meterState {0};
};
}

void Corrector::prepare(float rate) {
    if (owner) return;
    owner = std::make_unique<PitchBackend>(rate);
    backend.store(owner.get(), std::memory_order_release);
}
} // namespace opensampl_pitch
