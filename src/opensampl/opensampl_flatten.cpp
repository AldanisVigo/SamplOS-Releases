// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/arrangement_wav_loader.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_pad_playback.h"

OpenSamplApp::FlattenSettings OpenSamplApp::flattenParameters(unsigned pad) const {
    const auto& slot = slots[pad];
    return {slot.start.load(), slot.end.load(), slot.fadeIn.load(), slot.fadeOut.load(),
        slot.fineTune.load(), slot.stretch.load(), slot.pitch.load(), slot.reverse.load()};
}

void OpenSamplApp::startFlatten() {
    if (storageActivityInProgress() || playing.load() || editTakeActive()) {
        flattenMessage = "Stop playback and try again";
        return;
    }
    if (activePattern.load() != flattenSequence) { flattenMessage = "Sequence changed"; return; }
    const auto pad = unsigned(flattenPad);
    const auto source = std::atomic_load(&slots[pad].sample);
    if (!source || !source->frames()) { flattenMessage = "Load a sample first"; return; }
    const auto root = sampleStorageRoot();
    if (!root.isDirectory()) { flattenMessage = "SD card unavailable"; return; }

    const auto params = flattenParameters(pad);
    if (params == FlattenSettings{}) { flattenMessage = "Pad is already flat"; return; }
    const auto target = root.getChildFile("OpenSampl/Flattened").getChildFile(
        juce::File::createLegalFileName(juce::File(source->path).getFileNameWithoutExtension()).substring(0, 48) +
        "-" + juce::Uuid().toString() + ".wav");
    constexpr size_t maxFrames = 8 * 1024 * 1024;
    const size_t begin = size_t(std::floor(std::clamp(params.start, 0.f, 1.f) * (source->frames() - 1)));
    const size_t end = std::min(source->frames(), std::max(begin + 1,
        size_t(std::ceil(std::clamp(params.end, 0.f, 1.f) * source->frames()))));
    const double step = source->rate / double(audio_rate) *
        std::exp2((params.pitch + double(params.fine) / 100.0) / 12.0) * params.rate;
    if (!std::isfinite(step) || step <= 0.0) { flattenMessage = "Invalid playback rate"; return; }
    const double frameCount = params.reverse ? std::floor(double(end - begin - 1) / step) + 1 :
        std::ceil(double(end - begin) / step);
    if (frameCount > maxFrames) { flattenMessage = "Result is too long"; return; }
    const unsigned channels = source->source.channels == 1 ? 1 : 2;
    flattenSource = source;
    flattenSettings = params;
    flattenMessage = "Rendering to SD";
    try {
        flattenTask = std::async(std::launch::async, [=]() -> std::shared_ptr<const Sample> {
            if (!target.getParentDirectory().createDirectory() ||
                target.getParentDirectory().getBytesFreeOnVolume() < juce::int64(44 + frameCount * sizeof(float) * channels)) return {};
            auto sample = std::make_shared<Sample>();
            sample->rate = audio_rate;
            sample->stereo.resize(size_t(frameCount) * 2);
            const double range = double(end - begin - 1);
            for (size_t i = 0; i < sample->frames(); ++i) {
                const double position = std::clamp(params.reverse ? double(end - 1) - i * step :
                    double(begin) + i * step, double(begin), double(end - 1));
                const size_t index = size_t(position), next = std::min(index + 1, end - 1);
                const float fraction = float(position - index);
                const double elapsed = params.reverse ? double(end - 1) - position : position - begin;
                const float fade = opensampl_sample_pad::fadeGain(elapsed, range, params.fadeIn, params.fadeOut);
                for (size_t ch = 0; ch < 2; ++ch) {
                    const float x = source->stereo[index * 2 + ch], y = source->stereo[next * 2 + ch];
                    sample->stereo[i * 2 + ch] = (x + (y - x) * fraction) * fade;
                }
            }
            juce::TemporaryFile temp(target);
            opensampl_stream::WavDescriptor written;
            if (!writeFloatWav(temp.getFile(), sample->stereo.data(), sample->frames(), audio_rate, channels) ||
                !opensampl_arrangement::describeWav(temp.getFile().getFullPathName().toStdString(), written) ||
                written.frames() != sample->frames() || written.channels != channels ||
                !temp.overwriteTargetFileWithTemporary()) return {};
            sample->source = {written.dataOffset, written.dataBytes, written.encoding, written.channels,
                written.bits, written.blockAlign, written.sampleRate};
            sample->path = target.getFullPathName();
            sample->name = target.getFileName();
            return sample;
        });
    } catch (const std::exception&) {
        flattenSource.reset();
        flattenMessage = "Could not start render";
    }
}

void OpenSamplApp::serviceFlatten() {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (!flattenTask.valid() ||
        flattenTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    std::shared_ptr<const Sample> output;
    try { output = flattenTask.get(); }
    catch (const std::exception&) {}
    const auto pad = unsigned(flattenPad);
    auto& slot = slots[pad];
    const auto source = std::exchange(flattenSource, {});
    if (!output) { flattenMessage = "Could not write flattened WAV"; return; }
    if (playing.load() || editTakeActive() || activePattern.load() != flattenSequence ||
        std::atomic_load(&slot.sample) != source || !(flattenParameters(pad) == flattenSettings)) {
        juce::File(output->path).deleteFile();
        flattenMessage = "Pad changed during render";
        return;
    }
    EditHistoryScope history(*this);
    slot.start.store(0.f);
    slot.end.store(1.f);
    slot.pitch.store(0);
    slot.fineTune.store(0.f);
    slot.stretch.store(1.f);
    slot.reverse.store(false);
    slot.fadeIn.store(0.f);
    slot.fadeOut.store(0.f);
    if (flattenSettings.reverse) {
        const int count = std::clamp(slot.chopCount.load(), 2, 16);
        std::array<float, 17> markers {};
        for (int i = 0; i <= count; ++i) markers[size_t(i)] = slot.chopPositions[size_t(i)].load();
        for (int i = 0; i <= count; ++i) slot.chopPositions[size_t(i)].store(1.f - markers[size_t(count - i)]);
        slot.chopMarker.store(count - std::clamp(slot.chopMarker.load(), 1, count - 1));
    }
    std::atomic_store(&slot.sample, std::move(output));
    std::atomic_store(&slot.keygroup, std::shared_ptr<const KeygroupProgram>{});
    captureSoundKitPad(flattenSequence, pad);
    typedDrumParametersDirty.store(true, std::memory_order_release);
    flattenPad = -1;
    sampleEditToolsOpen.store(false);
    openSampleEditTool(0);
}

bool OpenSamplApp::flattenSurface(const SurfaceEvent& event) {
    if (flattenPad < 0 || is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Stop)) return false;
    const auto kind = event.midi.status & 0xf0;
    if ((event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value))) ||
        (!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat))) return false;
    if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
    if (!event.input.pressed || flattenTask.valid()) return true;
    if (is_button(event.input, SurfaceButton::TopRight)) flattenPad = -1;
    if (is_button(event.input, SurfaceButton::TopLeft)) startFlatten();
    return true;
}

void OpenSamplApp::drawFlatten(juce::Graphics& g) {
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {10.f, 33.f, 300.f, 180.f});
    const auto text = [&](const juce::String& value, int y, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, 23, y, 274, 34, juce::Justification::centred, 2);
    };
    text("Flatten Pad", 42, 20.f, opensampl_popup::ink);
    text("Bake trim, tuning, varispeed, reverse and fades into a new WAV.",
         80, 13.f, opensampl_popup::ink);
    text(flattenMessage.isEmpty() ? juce::String("The original WAV stays on the card.") : flattenMessage,
         131, 12.f, opensampl_popup::muted);
    if (!flattenTask.valid())
        text("B1 FLATTEN                      B3 CANCEL", 177, 12.f, opensampl_popup::accent);
}
