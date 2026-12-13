// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_pad_playback.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    using opensampl_sample_pad::envelopeLevel;
    using opensampl_sample_pad::liveOnsetGain;
    check(liveOnsetGain(0., 0.f) == 0.f, "a live zero-attack pad must start at silence");
    check(liveOnsetGain(.001, 0.f) == 1.f, "declick must finish within 1 ms");
    check(liveOnsetGain(0., .010f) == 1.f, "an explicit attack needs no extra ramp");
    check(envelopeLevel(0., 0.f, .12f, 1.f) == 1.f, "offline zero attack must retain its shape");

    auto app = std::make_unique<OpenSamplApp>();
    app->page.store(1);
    app->master.store(1.f);
    app->previewVolume.store(1.f);
    auto sample = std::make_shared<OpenSamplApp::Sample>();
    sample->rate = 44100;
    sample->stereo.assign(1024, .5f);

    const auto audition = [&](bool reverse, float gain) {
        std::atomic_store(&app->previewPublished, std::make_shared<const OpenSamplApp::PreviewVoice>(
            OpenSamplApp::PreviewVoice{sample, 4, 400, 1., reverse, 1, -1.f, -1.f, gain}));
    };
    AudioBlock output{};
    audition(false, 1.f);
    app->mixBrowserPreview(output.data(), audio_frames);
    check(output[0] == 0 && output[32] > 1000000000, "preview must ramp from silence to full level");
    const int before = output.back();
    output.fill(0);
    audition(true, .5f);
    app->mixBrowserPreview(output.data(), audio_frames);
    check(output[0] == before && output[32] < before && output[32] > 500000000,
          "retrigger must crossfade from the previous contribution");
    output.fill(0);
    std::atomic_store(&app->previewPublished, std::shared_ptr<const OpenSamplApp::PreviewVoice>{});
    app->mixBrowserPreview(output.data(), audio_frames);
    check(output[0] > 500000000 && output[32] == 0, "canceling a preview must ramp to silence");
}
