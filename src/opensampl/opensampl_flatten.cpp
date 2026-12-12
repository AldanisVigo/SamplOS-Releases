// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/arrangement_wav_loader.h"
#include "opensampl/popup_style.h"
#include "opensampl/sample_pad_playback.h"

OpenSamplApp::FlattenSettings OpenSamplApp::flattenParameters(unsigned pad) const {
    const auto& slot = slots[pad];
    FlattenSettings settings;
    settings.start = slot.start.load();
    settings.end = slot.end.load();
    settings.fadeIn = slot.fadeIn.load();
    settings.fadeOut = slot.fadeOut.load();
    settings.fine = slot.fineTune.load();
    settings.rate = slot.stretch.load();
    settings.pitch = slot.pitch.load();
    settings.reverse = slot.reverse.load();
    settings.loop = slot.loop.load();
    settings.gain = slot.gain.load();
    settings.pan = slot.pan.load();
    settings.attack = slot.attack.load();
    settings.decay = slot.decay.load();
    settings.sustain = slot.sustain.load();
    settings.release = slot.release.load();
    settings.modDepth = slot.modDepth.load();
    if (settings.modDepth > 0.f) {
        settings.modRate = slot.modRate.load();
        settings.modShape = slot.modShape.load();
        settings.modTarget = slot.modTarget.load();
        settings.modDivision = slot.modDivision.load();
        if (settings.modDivision) settings.tempo = tempoForSequence(flattenSequence);
    }
    settings.eq = {slot.eqLow.load(), slot.eqMid.load(), slot.eqHigh.load()};
    settings.eq6 = std::atomic_load(&sampleEq6Profiles[pad]);
    return settings;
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
    const auto layers = std::atomic_load(&slots[pad].layers);
    if (std::atomic_load(&slots[pad].keygroup) || (layers && std::any_of(layers->layers.begin() + 1,
            layers->layers.end(), [](const auto& layer) { return bool(layer.sample); }))) {
        flattenMessage = "Flatten requires a single-sample pad";
        return;
    }
    const auto root = sampleStorageRoot();
    if (!root.isDirectory()) { flattenMessage = "SD card unavailable"; return; }

    const auto params = flattenParameters(pad);
    if (params == FlattenSettings{}) { flattenMessage = "Pad is already flat"; return; }
    const auto target = root.getChildFile("OpenSampl/Flattened").getChildFile(
        juce::File::createLegalFileName(juce::File(source->path).getFileNameWithoutExtension()).substring(0, 48) +
        "-" + juce::Uuid().toString() + ".wav");
    constexpr size_t maxFrames = 8 * 1024 * 1024;
    const bool panned = params.pan != 0.f ||
        (params.modDepth > 0.f && params.modTarget == opensampl_sample_lfo::Pan);
    const unsigned channels = source->source.channels == 1 && !panned ? 1 : 2;
    flattenSource = source;
    flattenSettings = params;
    flattenMessage = "Rendering to SD";
    try {
        flattenTask = std::async(std::launch::async, [=]() -> std::shared_ptr<const Sample> {
            auto sample = std::make_shared<Sample>();
            sample->rate = audio_rate;
            sample->stereo = opensampl_sample_flatten::render(source->stereo, source->rate, audio_rate, params, maxFrames);
            if (!sample->frames() || !target.getParentDirectory().createDirectory() ||
                target.getParentDirectory().getBytesFreeOnVolume() < juce::int64(44 + sample->frames() * sizeof(float) * channels))
                return {};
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
    slot.gain.store(1.f);
    slot.pan.store(0.f);
    slot.attack.store(0.f);
    slot.decay.store(.12f);
    slot.sustain.store(1.f);
    slot.release.store(0.f);
    slot.eqLow.store(0.f);
    slot.eqMid.store(0.f);
    slot.eqHigh.store(0.f);
    std::atomic_store(&sampleEq6Profiles[pad], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
    slot.modRate.store(2.f);
    slot.modDepth.store(0.f);
    slot.modShape.store(0);
    slot.modTarget.store(0);
    slot.modDivision.store(0);
    slot.modFree.store(false);
    slot.stretchValues = defaultStretchValues;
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
    text("Bake sample edits, envelope, EQ and LFO into a new WAV.",
         80, 13.f, opensampl_popup::ink);
    text(flattenMessage.isEmpty() ? juce::String("Baked controls reset after rendering.") : flattenMessage,
         131, 12.f, opensampl_popup::muted);
    if (!flattenTask.valid())
        text("B1 FLATTEN                      B3 CANCEL", 177, 12.f, opensampl_popup::accent);
}
