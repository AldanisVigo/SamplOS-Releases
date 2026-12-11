// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/arranger_input_fx.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include <cassert>
#include <cmath>
#include <vector>

namespace {
constexpr double pi = 3.14159265358979323846;

double amplitude(const std::vector<float>& samples, double hz, int rate,
                 size_t start = 0, size_t length = 0) {
    if (!length) {
        start = size_t(rate);
        length = samples.size() - start;
    }
    double real = 0, imaginary = 0;
    for (size_t i = start; i < start + length; ++i) {
        const double cycle = 2. * pi * hz * i / rate;
        real += samples[size_t(i)] * std::cos(cycle);
        imaginary += samples[size_t(i)] * std::sin(cycle);
    }
    return 2. * std::hypot(real, imaginary) / double(length);
}

std::vector<float> render(int rate, bool vowel, float formant, bool cutCorrectedNote = false) {
    opensampl_input_fx::Chain chain;
    auto& slot = chain.slots[0];
    slot.type = opensampl_input_fx::Type::PitchCorrection;
    slot.amount = vowel ? 0.f : 1.f; // Formant control can work independently of pitch.
    slot.pitchControls = {0.f, vowel ? 0.f : 0.5f, 0.95f, formant};
    if (cutCorrectedNote) {
        auto& eq = chain.slots[1];
        eq.type = opensampl_input_fx::Type::Eq6;
        for (size_t band = 0; band < 6; ++band) eq.eq6[band * 3 + 1] = 0.5f;
        eq.eq6[3] = float(std::log(440. / 30.) / std::log(600.));
        eq.eq6[4] = 0.f;
        eq.eq6[5] = 0.75f;
    }
    chain.preparePitchInsert(0, float(rate));
    chain.updateEqCoefficients(float(rate));
    const double hz = vowel ? 110. : 462.;
    std::array<double, 26> harmonics {};
    for (int h = 1; h < int(harmonics.size()); ++h) {
        const double first = (h * hz - 540.) / 150.;
        const double second = (h * hz - 1580.) / 220.;
        harmonics[size_t(h)] = (0.08 + 0.85 * std::exp(-first*first) +
            0.58 * std::exp(-second*second)) / std::sqrt(double(h));
    }
    std::vector<float> output(size_t(rate) * 2);
    for (size_t i = 0; i < output.size(); ++i) {
        const double phase = 2. * pi * hz * i / rate;
        double sample = 0.15 * std::sin(phase);
        if (vowel) {
            sample = 0.;
            for (int h = 1; h < int(harmonics.size()); ++h)
                sample += 0.19 * harmonics[size_t(h)] * std::sin(h * phase + 0.14 * h * h);
        }
        float left = float(sample), right = float(sample);
        chain.process(left, right, float(rate));
        assert(std::isfinite(left) && left == right && std::abs(left) < 2.f);
        output[i] = left;
    }
    return output;
}

double harmonicCenter(const std::vector<float>& samples, int rate) {
    double weighted = 0, total = 0;
    for (int h = 1; h <= 25; ++h) {
        const double energy = std::pow(amplitude(samples, h * 110., rate), 2);
        weighted += energy * h * 110.;
        total += energy;
    }
    return weighted / total;
}
void checkFastCorrection() {
    constexpr int rate = 44100;
    opensampl_pitch::Corrector dsp;
    const std::array<float, 4> controls {0.f, 0.5f, 1.f, 0.5f};
    dsp.prepare(rate);
    dsp.configure(1.f, 1.f, controls);
    assert(dsp.latencySamples() > 0 && dsp.latencySamples() < rate / 200);
    std::vector<float> input(3 * rate), output(input.size());
    uint32_t random = 9275;
    double phase = 0.;
    for (size_t i = 0; i < output.size(); ++i) {
        const double time = double(i) / rate;
        const double pitch = (time < 1.2 ? 226. : 250.5) *
            std::exp2(0.24 * std::sin(2. * pi * 6. * time) / 12.);
        phase += 2. * pi * pitch / rate;
        float sample = float(0.14 * std::sin(phase) + 0.048 * std::sin(2. * phase + 0.1) +
                             0.031 * std::sin(3. * phase + 0.2) + 0.025 * std::sin(4. * phase));
        if (time >= 2.4 && time < 2.75) {
            // A noisy consonant separates two voiced sections.
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            sample = float((double(random) / 4294967295. - 0.5) * 0.1);
        }
        input[i] = sample;
        float left = sample, right = sample;
        dsp.process(left, right);
        assert(std::isfinite(left) && left == right && std::abs(left) < 0.3f);
        output[i] = left;
    }
    for (const auto& [time, target] : std::array<std::pair<double, double>, 2>{{{0.20, 220.}, {1.40, 246.94165}}}) {
        const size_t start = size_t(time * rate);
        assert(amplitude(output, target, rate, start, rate) > 0.13);
        assert(amplitude(output, target - 6., rate, start, rate) < 0.0035);
        assert(amplitude(output, target + 6., rate, start, rate) < 0.0035);
        assert(amplitude(output, 2. * target, rate, start, rate) > 0.044);
    }
    for (size_t i = size_t(2.55 * rate); i < size_t(2.65 * rate); ++i)
        assert(std::abs(output[i] - input[i - size_t(dsp.latencySamples())]) < 0.0002f);
}

void checkHeldNoteBoundary() {
    constexpr int rate = 44100;
    opensampl_pitch::Corrector dsp;
    dsp.prepare(rate);
    dsp.configure(1.f, 1.f, {0.f, 0.f, 1.f, .5f});
    double phase = 0.;
    for (int i = 0; i < 2 * rate; ++i) {
        const double time = double(i) / rate;
        const double semitones = time < .35 ? .43 : time < 1.4 ?
            .5 + .05 * std::sin(2. * pi * 5. * time) : 1.1;
        phase += 2. * pi * 220. * std::exp2(semitones / 12.) / rate;
        float left = float(.14 * std::sin(phase) + .05 * std::sin(2. * phase + .1));
        float right = left;
        dsp.process(left, right);
        if (time > .5 && time < 1.4) assert(dsp.meter().targetNote == 57);
        if (time > 1.47) assert(dsp.meter().targetNote == 58);
    }
}

void checkWeakFundamentalPhase() {
    constexpr int rate = 44100;
    opensampl_pitch::Corrector dsp;
    dsp.prepare(rate);
    dsp.configure(1.f, 1.f, {0.f, 0.f, 1.f, .5f});
    std::vector<float> output(2 * rate);
    for (size_t i = 0; i < output.size(); ++i) {
        const double time = double(i) / rate;
        const double phase = 2. * pi * 226. * time;
        float left = float(.10 * std::sin(2. * phase) + .075 * std::sin(3. * phase + .4) +
                           .025 * std::sin(2. * pi * 3. * time) * std::sin(phase));
        float right = left;
        dsp.process(left, right);
        assert(std::isfinite(left) && left == right);
        output[i] = left;
    }
    assert(amplitude(output, 660., rate, rate, rate) > .065);
    assert(amplitude(output, 657., rate, rate, rate) < .002);
    assert(amplitude(output, 663., rate, rate, rate) < .002);
}

void checkLiveMeter() {
    constexpr int rate = 44100;
    opensampl_input_fx::Chain chain;
    auto& slot = chain.slots[0];
    slot.type = opensampl_input_fx::Type::PitchCorrection;
    slot.amount = 1.f;
    slot.pitchControls = {0.f, 0.5f, 1.f, 0.5f};
    chain.preparePitchInsert(0, rate);
    chain.updateEqCoefficients(rate);
    for (int i = 0; i < rate / 2; ++i) {
        float l = float(0.20 * std::sin(2. * pi * 462. * i / rate)), r = l;
        chain.process(l, r, rate);
    }
    const auto reading = chain.states[0].pitch.meter();
    assert(reading.inputNote == 70);
    assert(reading.targetNote == 69);
    assert(reading.cents < -75 && reading.cents > -100);

    for (int i = 0; i < rate / 4; ++i) {
        float l = 0.f, r = 0.f;
        chain.process(l, r, rate);
    }
    assert(chain.states[0].pitch.meter().inputNote == -1);
    for (int i = 0; i < rate / 2; ++i) {
        float l = float(0.20 * std::sin(2. * pi * 462. * i / rate)), r = l;
        chain.process(l, r, rate);
    }
    assert(chain.states[0].pitch.meter().targetNote == 69);
    slot.bypass = true;
    chain.updateEqCoefficients(rate);
    assert(chain.states[0].pitch.meter().inputNote == -1);
}

}

int main() {
    using namespace opensampl_pitch;
    assert(key(0.f) == 0 && key(1.f) == 11);
    assert(formantSemitones(64.f / 127.f) == 0.f);
    for (int midi = 0; midi <= 127; ++midi)
        assert(scale(float(midi) / 127.f) == std::min(2, midi * 3 / 127));
    const auto scaleCount = opensampl_scales::selectableLevelScales.size();
    for (size_t i = 0; i < scaleCount; ++i) {
        const float position = (float(i) + .5f) / float(scaleCount);
        const float stored = scaleControl(position);
        assert(scale(stored) == int(i));
        const auto& expected = opensampl_scales::levelScales[opensampl_scales::selectableLevelScales[i]];
        assert(&scaleDefinition(stored) == &expected);
    }
    const float c = panelControl(2, 0.f, 1.f);
    assert(key(c) == 0 && panelControl(2, 11.f / 127.f, c) == c);
    const float cSharp = panelControl(2, 12.f / 127.f, c);
    assert(key(cSharp) == 1 && panelControl(2, 10.f / 127.f, cSharp) == cSharp);
    assert(key(panelControl(2, 9.f / 127.f, cSharp)) == 0);
    assert(panelControl(3, 7.f / 127.f, 0.f) == 0.f);
    const float major = panelControl(3, 8.f / 127.f, 0.f);
    assert(scale(major) == 1 && panelControl(3, 6.f / 127.f, major) == major);
    assert(scale(panelControl(3, 1.f, major)) == int(scaleCount) - 1);
    assert(panelControl(4, 65.f / 127.f, 64.f / 127.f) == 64.f / 127.f);
    assert(panelControl(4, 66.f / 127.f, 64.f / 127.f) == 66.f / 127.f);
    assert(opensampl_fx::arrangerParameterCount(opensampl_fx::arrangerPitchEffect) == 6);
    for (int rate : {44100, 48000}) {
        const auto tuned = render(rate, false, 0.5f);
        assert(amplitude(tuned, 440., rate) > 0.09);
        assert(amplitude(tuned, 462., rate) < 0.015);
        const auto cut = render(rate, false, 0.5f, true);
        const double relativeLevel = amplitude(cut, 440., rate) / amplitude(tuned, 440., rate);
        assert(relativeLevel > 0.11 && relativeLevel < 0.14); // -18 dB at the corrected pitch.
        const auto dry = render(rate, true, 0.5f);
        const auto lower = render(rate, true, 0.f);
        const auto higher = render(rate, true, 1.f);
        assert(harmonicCenter(higher, rate) > harmonicCenter(lower, rate) + 120.);
        assert(amplitude(higher, 110., rate) > 0.5 * amplitude(dry, 110., rate));
    }
    checkFastCorrection();
    checkHeldNoteBoundary();
    checkWeakFundamentalPhase();
    checkLiveMeter();
    opensampl_input_fx::Chain bypass;
    bypass.slots[0].type = opensampl_input_fx::Type::PitchCorrection;
    bypass.slots[0].bypass = true;
    float left = 0.25f, right = -0.125f;
    bypass.process(left, right, 44100.f);
    assert(left == 0.25f && right == -0.125f);
}
