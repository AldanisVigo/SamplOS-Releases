// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_browser_files.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <cctype>

using opensampl_browser::browserAudio;

void OpenSamplApp::requestProjectPreview() {
    const auto selected = projectSelectedFile();
    const auto wav = selected.getSiblingFile(selected.getFileNameWithoutExtension()+".wav");
    requestFilePreview(selected.existsAsFile() && browserAudio(wav) && !wav.isSymbolicLink() ?
        wav : juce::File());
}

void OpenSamplApp::requestFilePreview(const juce::File& file, double rate, Clock::time_point notBefore,
                                      const juce::File& sourceRoot) {
    auto request = std::make_shared<PreviewRequest>();
    request->file = file;
    request->sourceRoot = sourceRoot;
    request->notBefore = notBefore;
    request->voice.page = page.load();
    request->voice.rate = rate;
    if (request->voice.page == 4)
        projectPreviewStatus.store(file == juce::File() ? ProjectPreviewStatus::Idle :
            ProjectPreviewStatus::Reading);
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>(std::move(request)));
}

void OpenSamplApp::requestPadPreview(int pad) {
    const auto& slot = slots[size_t(pad)];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample || !sample->frames()) return;

    auto request = std::make_shared<PreviewRequest>();
    const auto frames = sample->frames();
    const float start = std::clamp(slot.start.load(), 0.f, 1.f);
    const float end = std::clamp(slot.end.load(), start, 1.f);
    auto& voice = request->voice;
    voice.sample = sample;
    voice.begin = size_t(std::floor(start * (frames - 1)));
    voice.end = std::min(frames, std::max(voice.begin + 1, size_t(std::ceil(end * frames))));
    voice.rate = std::exp2((slot.pitch.load() + slot.fineTune.load() / 100.0) / 12.0) *
        slot.stretch.load();
    voice.reverse = slot.reverse.load();
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>(std::move(request)));
}

void OpenSamplApp::servicePreview() {
    const auto request = std::atomic_load(&previewRequested);
    if (!request || request == previewServiced || Clock::now() < request->notBefore) return;
    previewServiced = request;
    auto voice = request->voice;
    if (!voice.sample && request->file != juce::File()) {
        juce::File root;
        {
            std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
            if (page.load() != voice.page) return;
            root = voice.page == 4 ? sdRoot() : request->sourceRoot != juce::File() ? request->sourceRoot : browserRoot;
        }
        const auto& file = request->file;
        if (opensampl_browser::withinSource(file, root)) {
            if (browserAudio(file)) voice.sample = decodeWav(file, voice.page == 4 || file.hasFileExtension("mp3"));
            else if (voice.page == 5 && isKeygroupProgram(file)) {
                ExpansionRequest preview;
                preview.root = root;
                preview.pack = keygroupPack(file, root);
                preview.program = file;
                preview.preview = file.getSiblingFile(file.getFileName() + ".wav");
                preview.audition = true;
                voice.sample = readExpansion(preview).preview;
            }
        }
        if (voice.sample) voice.end = voice.sample->frames();
    }
    auto status = ProjectPreviewStatus::Idle;
    if (voice.page == 4 && request->file != juce::File()) {
        status = !voice.sample ? ProjectPreviewStatus::Unreadable :
            std::any_of(voice.sample->stereo.begin(), voice.sample->stereo.end(),
                [](float value) { return std::abs(value) > 1.f / 32768.f; }) ?
                ProjectPreviewStatus::Ready : ProjectPreviewStatus::Silent;
    }
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (request == std::atomic_load(&previewRequested) && voice.page == page.load()) {
        if (voice.page == 4) projectPreviewStatus.store(status);
        std::atomic_store(&previewPublished, std::make_shared<const PreviewVoice>(std::move(voice)));
    }
}

void OpenSamplApp::mixBrowserPreview(int32_t* output, unsigned frames) {
    mixExpansionPads(output, frames);
    const auto voice = std::atomic_load(&previewPublished);
    const bool replaced = voice != previewAudioVoice;
    const bool wrongPage = voice && page.load(std::memory_order_relaxed) != voice->page;
    if (replaced || (previewPlaying && wrongPage)) {
        // A pad can interrupt a slice at any waveform value. Ramp away the
        // last contribution while the next slice ramps in.
        previewTail = previewLast;
        previewTailFrames = previewRampFrames;
        previewAudioVoice = voice;
        previewPlaying = replaced && !wrongPage && voice && voice->sample && voice->end > voice->begin;
        previewAge = 0;
        if (previewPlaying)
            previewPosition = double(voice->reverse ? voice->end - 1 : voice->begin);
    }
    const double step = previewPlaying
        ? voice->sample->rate / double(audio_rate) * voice->rate * (voice->reverse ? -1.0 : 1.0) : 0.0;
    float level = 0.f;
    if (previewPlaying) {
        const float sourceLevel = voice->pad >= 0 ? slots[size_t(voice->pad)].gain.load(std::memory_order_relaxed) :
            previewVolume.load(std::memory_order_relaxed);
        level = sourceLevel * voice->gain * master.load(std::memory_order_relaxed);
    }
    for (unsigned i = 0; i < frames && (previewPlaying || previewTailFrames); ++i) {
        const float tail = float(previewTailFrames) / previewRampFrames;
        if (previewTailFrames) --previewTailFrames;
        previewLast = {previewTail[0] * tail, previewTail[1] * tail};
        if (previewPlaying) {
            const size_t index = size_t(previewPosition);
            const double remaining = voice->reverse ? previewPosition - double(voice->begin)
                                                    : double(voice->end - 1) - previewPosition;
            const float fadeOut = float(std::clamp(remaining / (std::abs(step) * previewRampFrames), 0., 1.));
            const float fadeIn = float(previewAge) / previewRampFrames;
            if (previewAge < previewRampFrames) ++previewAge;
            const float gain = level * std::min(fadeIn, fadeOut);
            for (unsigned ch = 0; ch < 2; ++ch)
                previewLast[ch] += voice->sample->stereo[index * 2 + ch] * gain;
            previewPosition += step;
            previewPlaying = previewPosition >= double(voice->begin) && previewPosition < double(voice->end);
        }
        for (unsigned ch = 0; ch < 2; ++ch) {
            const size_t at = size_t(i) * 2 + ch;
            const double sum = double(output[at]) + double(previewLast[ch]) * 2147483647.0;
            output[at] = int32_t(std::clamp(sum, -2147483647.0, 2147483647.0));
        }
    }
    if (!previewPlaying && !previewTailFrames) previewLast = {};
    // The preview may have its own pitch-rendered buffer. Map its playback
    // position back to the original sample's waveform coordinates.
    float playhead = -1.f;
    if (previewPlaying && voice->chopStart >= 0.f && previewPosition >= double(voice->begin) &&
        previewPosition < double(voice->end) && editTab.load(std::memory_order_relaxed) == 1) {
        const double progress = (previewPosition - double(voice->begin)) / double(voice->end - voice->begin);
        playhead = voice->chopStart + float(progress) * (voice->chopEnd - voice->chopStart);
    }
    chopPreviewPlayhead.store(playhead, std::memory_order_relaxed);
}
