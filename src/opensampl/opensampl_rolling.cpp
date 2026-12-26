// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <cmath>

namespace {
bool writeRollingWav(const juce::File& file, const std::vector<uint32_t>& frames) {
    juce::FileOutputStream out(file);
    if (!out.openedOk()) return false;
    const int bytes = int(frames.size() * 4);
    if (!out.write("RIFF", 4) || !out.writeInt(36 + bytes) || !out.write("WAVEfmt ", 8) ||
        !out.writeInt(16) || !out.writeShort(1) || !out.writeShort(2) ||
        !out.writeInt(audio_rate) || !out.writeInt(audio_rate * 4) ||
        !out.writeShort(4) || !out.writeShort(16) || !out.write("data", 4) ||
        !out.writeInt(bytes)) return false;
    std::array<unsigned char, 4096> block {};
    for (size_t offset = 0; offset < frames.size(); offset += block.size() / 4) {
        const size_t count = std::min(frames.size() - offset, block.size() / 4);
        for (size_t i = 0; i < count; ++i) {
            const uint32_t stereo = frames[offset + i];
            for (size_t byte = 0; byte < 4; ++byte) block[i * 4 + byte] = static_cast<unsigned char>(stereo >> (8 * byte));
        }
        if (!out.write(block.data(), count * 4)) return false;
    }
    out.flush();
    return out.getStatus().wasOk();
}
} // namespace

RollingCaptureController::RollingCaptureController(OpenSamplApp& app) : app(app) {}

void RollingCaptureController::armRecorder(bool enabled, int bank, int sequence) {
    recorderActive = enabled;
    if (enabled) {
        recordingPad = -1;
        recordedSlices.clear();
        reviewBank = bank;
        reviewSequence = sequence;
    }
}

bool RollingCaptureController::recorderSurface(const SurfaceEvent& event) {
    if (!recorderActive) return false;
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        app.shiftHeld.store(event.input.pressed);
        return true;
    }
    const bool padPress = event.pad >= 0 && event.pad < 16 &&
        (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0;
    if (event.pad >= 0 && event.pad < 16 && !padPress) return false;
    if (!padPress && (event.input.kind != SurfaceInput::Kind::Button || !event.input.pressed)) return true;
    if (padPress) consumedPads[size_t(event.pad)] = true;
    const int state = app.captureState.load(std::memory_order_acquire);
    const bool wheel = is_button(event.input, SurfaceButton::WheelPush);
    const bool microphone = app.arrangerInputSource.load() == OpenSamplApp::ArrangerInputSource::Mic;
    if (state == 0 && (wheel || padPress)) {
        const int pad = padPress ? reviewBank * 16 + event.pad : -1;
        recordingPad = pad;
        recordedSlices.clear();
        if (padPress) {
            MainSampleRecordSlice slice;
            slice.pad = pad;
            slice.micStart = microphone;
            recordedSlices.push_back(slice);
        }
        app.capturedFrames.store(0);
        app.captureState.store(1, std::memory_order_release);
    } else if (state == 0 && is_button(event.input, SurfaceButton::TopLeft)) {
        recorderActive = false;
        recordingPad = -1;
        recordedSlices.clear();
        app.page.store(0);
    } else if (state == 1) {
        const int eventPad = padPress ? reviewBank * 16 + event.pad : -1;
        const bool samePad = padPress && recordingPad == eventPad;
        if (wheel || samePad || is_button(event.input, SurfaceButton::Stop) ||
            is_button(event.input, SurfaceButton::SampleRecord)) {
            // The mic can pick up the stopping pad strike before its note-on is
            // processed, so remember the event position for trailing cleanup.
            if (samePad && microphone && !recordedSlices.empty()) {
                auto& active = recordedSlices.back();
                active.micStop = true;
                active.stopFrame = app.capturedFrames.load(std::memory_order_relaxed);
            }
            app.requestCaptureStop();
        } else if (padPress && recordingPad >= 0 && eventPad != recordingPad) {
            const size_t boundary = app.capturedFrames.load(std::memory_order_relaxed);
            if (!recordedSlices.empty()) {
                auto& active = recordedSlices.back();
                active.closed = true;
                active.end = boundary;
                active.micStop = microphone;
                active.stopFrame = boundary;
            }
            recordedSlices.erase(std::remove_if(recordedSlices.begin(),
                recordedSlices.end(), [eventPad](const MainSampleRecordSlice& slice) {
                    return slice.pad == eventPad;
                }), recordedSlices.end());
            MainSampleRecordSlice next;
            next.pad = eventPad;
            next.start = boundary;
            next.micStart = microphone;
            recordedSlices.push_back(next);
            recordingPad = eventPad;
        }
    }
    return true;
}

int RollingCaptureController::sliceForPad(const std::vector<RollingSlice>& takes, size_t pad) {
    for (size_t i = 0; i < takes.size(); ++i)
        if (takes[i].pad == int(pad)) return int(i);
    return takes.size() == 1 ? 0 : -1;
}

const std::vector<uint32_t>* RollingCaptureController::audioForPad(size_t pad) const {
    const int slice = sliceForPad(slices, pad);
    return slice < 0 ? nullptr : &slices[size_t(slice)].frames;
}

void RollingCaptureController::prepareAssignment(size_t frames) {
    recorderActive = false;
    assigningRecording = true;
    destinations.fill(false);
    slices.clear();
    auto recorded = std::move(recordedSlices);
    recordedSlices.clear();
    const int activePad = recordingPad;
    recordingPad = -1;
    app.page.store(0);
    if (frames == 0 || frames > app.captureBuffer.size() / 2) {
        if (activePad >= 0 && activePad < 128) destinations[size_t(activePad)] = true;
        message = "No audio was captured.";
        reviewStage.store(Stage::Error);
        return;
    }
    if (recorded.empty()) {
        MainSampleRecordSlice whole;
        whole.pad = -1;
        recorded.push_back(whole);
    }
    // The mic can hear the start pad after the note-on and each stopping or
    // switching pad before its note-on. Use the event frame position, since
    // the audio callback can finish writing its current block after that event.
    constexpr size_t startGuard = audio_rate * 40 / 1000;
    constexpr size_t stopGuard = audio_rate * 30 / 1000;
    constexpr size_t edgeFade = audio_rate * 2 / 1000;
    const auto pcm16 = [](float sample) {
        return uint32_t(uint16_t(int16_t(std::lrint(std::clamp(sample, -1.f, 1.f) * 32767.f))));
    };
    for (const auto& slice : recorded) {
        const size_t start = std::min(slice.start, frames);
        size_t end = slice.closed ? std::min(slice.end, frames) : frames;
        if (slice.micStop) {
            const size_t stop = std::min(end, slice.stopFrame);
            end = stop - std::min(stop, stopGuard);
        }
        const size_t first = slice.micStart ? std::min(frames, start + startGuard) : start;
        if (end <= first) continue;
        const size_t length = end - first;
        const size_t fade = std::min(edgeFade, length / 2);
        std::vector<uint32_t> take(length);
        for (size_t i = 0; i < length; ++i) {
            float gain = 1.f;
            if (slice.micStart && i < fade) gain = float(i) / float(fade);
            if (slice.micStop && length - 1 - i < fade)
                gain = float(length - 1 - i) / float(fade);
            const auto at = (first + i) * 2;
            take[i] = pcm16(app.captureBuffer[at] * gain) | (pcm16(app.captureBuffer[at + 1] * gain) << 16);
        }
        if (slice.pad >= 0 && slice.pad < 128) destinations[size_t(slice.pad)] = true;
        RollingSlice prepared;
        prepared.pad = slice.pad;
        prepared.frames = std::move(take);
        slices.push_back(std::move(prepared));
    }
    if (slices.empty()) {
        message = "Take too short after pad noise cleanup.";
        reviewStage.store(Stage::Error);
        return;
    }
    reviewStage.store(Stage::Select);
}

bool RollingCaptureController::surface(const SurfaceEvent& event) {
    constexpr int shortcut = 10; // SHIFT+Pad 11
    const auto status = event.midi.status & 0xf0;
    const bool pad = event.pad >= 0 && event.pad < 16;
    const bool down = status == 0x90 && event.midi.value != 0;
    const bool up = status == 0x80 || (status == 0x90 && event.midi.value == 0);
    if (pad && up && consumedPads[size_t(event.pad)]) {
        consumedPads[size_t(event.pad)] = false;
        return true;
    }
    const auto stage = reviewStage.load();
    if (stage == Stage::Closed) {
        if (recorderActive || event.pad != shortcut || !down || !app.shiftHeld.load() ||
            app.timingEditor != OpenSamplApp::TimingEditor::Closed || app.settingsOpen || app.projectNaming.load() ||
            app.projectLoading.load() || app.projectOperationVisible.load() || app.sequenceSelector.load() ||
            app.arrangerRecordWarning.load() || app.mixExportActive.load() || app.mixExportRequested.load()) return false;
        assigningRecording = false;
        consumedPads[shortcut] = true;
        historyEnd = app.rollingAudio.latest();
        ++requestId;
        reviewSequence = app.activePattern.load();
        reviewBank = app.activeBank.load();
        destinations.fill(false);
        slices.clear();
        message.clear();
        reviewStage.store(Stage::Preparing);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        app.shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop) || is_button(event.input, SurfaceButton::Play) ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (pad) {
        if (down) {
            consumedPads[size_t(event.pad)] = true;
            if (stage == Stage::Select && !app.shiftHeld.load()) {
                const size_t index = size_t(reviewBank * 16 + event.pad);
                if (audioForPad(index)) {
                    auto& selected = destinations[index];
                    selected = !selected;
                }
            }
        }
        return true;
    }
    if (!event.input.pressed || stage == Stage::Saving) return true;
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        slices.clear();
        reviewStage.store(Stage::Closed);
    } else if (stage == Stage::Confirm && is_button(event.input, SurfaceButton::TopRight)) {
        reviewStage.store(Stage::Select);
    } else if (stage == Stage::Select && is_button(event.input, SurfaceButton::PadBank)) {
        reviewBank = (reviewBank + 1) % 8;
    } else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
        if (stage == Stage::Confirm) {
            reviewStage.store(Stage::Saving);
        } else if (stage == Stage::Select) {
            bool any = false, overwrite = false;
            for (size_t i = 0; i < destinations.size(); ++i) if (destinations[i]) {
                any = true;
                overwrite |= bool(std::atomic_load(&app.slots[i].sample));
            }
            if (any) reviewStage.store(overwrite ? Stage::Confirm : Stage::Saving);
        }
    }
    return true;
}

void RollingCaptureController::service() {
    if (reviewStage != Stage::Preparing && reviewStage != Stage::Saving) return;
    std::unique_lock<std::recursive_mutex> lock(app.insertAutomationMutex);
    if (reviewStage == Stage::Preparing) {
        const auto request = requestId;
        const auto through = historyEnd;
        lock.unlock();
        std::vector<uint32_t> take;
        const bool ready = app.rollingAudio.copy(through, take);
        lock.lock();
        if (reviewStage != Stage::Preparing || request != requestId) return;
        if (ready) {
            slices.clear();
            RollingSlice slice;
            slice.frames = std::move(take);
            slices.push_back(std::move(slice));
            reviewStage.store(Stage::Select);
        } else {
            message = through ? "The capture expired. Try again." : "The buffer is still starting.";
            reviewStage.store(Stage::Error);
        }
        return;
    }
    if (reviewStage != Stage::Saving) return;
    auto takes = std::move(slices);
    const auto selectedPads = destinations;
    const int sequence = reviewSequence;
    const bool recording = assigningRecording;
    std::array<std::shared_ptr<const OpenSamplApp::Sample>, 128> originalPads;
    for (size_t i = 0; i < selectedPads.size(); ++i)
        if (selectedPads[i]) originalPads[i] = std::atomic_load(&app.slots[i].sample);
    std::array<int, 128> padSlice;
    padSlice.fill(-1);
    bool any = false;
    for (size_t i = 0; i < selectedPads.size(); ++i) if (selectedPads[i]) {
        padSlice[i] = sliceForPad(takes, i);
        if (padSlice[i] >= 0) any = true;
    }
    lock.unlock();

    const auto directory = app.sampleStorageRoot().getChildFile("SamplOS/Recordings");
    bool saved = any && directory.createDirectory().wasOk();
    std::vector<std::shared_ptr<const OpenSamplApp::Sample>> samples(takes.size());
    if (saved) {
        std::vector<bool> needed(takes.size(), false);
        for (const int slice : padSlice)
            if (slice >= 0) needed[size_t(slice)] = true;
        for (size_t slice = 0; slice < takes.size(); ++slice) {
            if (!needed[slice]) continue;
            const auto& frames = takes[slice].frames;
            const auto target = directory.getNonexistentChildFile(
                recording ? "Recording" : "Rolling Capture", ".wav", true);
            const juce::TemporaryFile temporary(target);
            if (!writeRollingWav(temporary.getFile(), frames) ||
                !temporary.overwriteTargetFileWithTemporary()) {
                saved = false;
                break;
            }
            auto captured = std::make_shared<OpenSamplApp::Sample>();
            captured->source = {44, frames.size() * 4, 1, 2, 16, 4, audio_rate};
            captured->name = target.getFileNameWithoutExtension();
            captured->path = target.getFullPathName();
            captured->rate = audio_rate;
            captured->stereo.reserve(frames.size() * 2);
            for (const uint32_t frame : frames) {
                captured->stereo.push_back(float(int16_t(frame & 0xffffu)) / 32768.f);
                captured->stereo.push_back(float(int16_t(frame >> 16)) / 32768.f);
            }
            samples[slice] = std::move(captured);
        }
    }

    lock.lock();
    if (!saved || sequence != app.activePattern.load()) {
        message = saved ? "Sequence changed. The WAV is in Recordings." : "Could not save the WAV to the SD card.";
        reviewStage.store(Stage::Error);
        return;
    }
    for (size_t i = 0; i < selectedPads.size(); ++i)
        if (selectedPads[i] && originalPads[i] != std::atomic_load(&app.slots[i].sample)) {
            message = "A pad changed. The WAV is in Recordings.";
            reviewStage.store(Stage::Error);
            return;
        }
    OpenSamplApp::EditHistoryScope history(app);
    for (size_t i = 0; i < selectedPads.size(); ++i) if (selectedPads[i]) {
        const int slice = padSlice[i];
        if (slice < 0 || !samples[size_t(slice)]) continue;
        app.slots[i].mono.store(true);
        std::atomic_store(&app.slots[i].sample, samples[size_t(slice)]);
        std::atomic_store(&app.slots[i].keygroup, std::shared_ptr<const OpenSamplApp::KeygroupProgram>{});
        app.slots[i].start.store(0.f);
        app.slots[i].end.store(1.f);
        app.captureSoundKitPad(sequence, unsigned(i), false);
    }
    app.publishSequenceSoundKit(sequence);
    app.publishTypedDrumKit();
    reviewStage.store(Stage::Closed);
    app.notice.store(3);
}

bool RollingCaptureController::lights(SurfaceLights& lights) {
    if (reviewStage == Stage::Closed && !recorderActive) return false;
    std::lock_guard<std::recursive_mutex> lock(app.insertAutomationMutex);
    const auto stage = reviewStage.load();
    if (stage == Stage::Closed) {
        if (!recorderActive) return false;
        const int state = app.captureState.load(std::memory_order_acquire);
        const int activePad = recordingPad;
        if (state == 0 || activePad < 0) return false;
        for (unsigned bank = 0; bank < 8; ++bank) lights.bank(bank, int(bank) == reviewBank);
        const unsigned activePhysical = unsigned(activePad % 16);
        const unsigned hintPhysical = (activePhysical + 1) % 16;
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int index = reviewBank * 16 + int(pad);
            bool chopped = false;
            for (const auto& slice : recordedSlices)
                if (slice.pad == index && slice.closed && slice.end > slice.start) {
                    chopped = true;
                    break;
                }
            Rgb colour {};
            if (pad == activePhysical) colour = {127, 0, 0};
            else if (chopped) colour = {0, 127, 0};
            else if (pad == hintPhysical) colour = {0, 110, 127};
            else if (std::atomic_load(&app.slots[size_t(index)].sample)) colour = {0, 12, 22};
            lights.pad(pad, colour);
        }
        return true;
    }
    for (unsigned bank = 0; bank < 8; ++bank) lights.bank(bank, int(bank) == reviewBank);
    for (unsigned pad = 0; pad < 16; ++pad) {
        const size_t index = size_t(reviewBank * 16) + pad;
        const bool occupied = bool(std::atomic_load(&app.slots[index].sample));
        const bool selected = destinations[index];
        lights.pad(pad, selected ? occupied ? Rgb {115, 32, 0} : Rgb {0, 100, 65} :
                                 occupied && !assigningRecording ? Rgb {27, 33, 43} : Rgb {});
    }
    return true;
}

void RollingCaptureController::draw(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, amber = juce::Colour(0xffffcb78);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    opensampl_popup::screen(g);
    text(assigningRecording ? "Assign Recording" : "Rolling Capture", 12, 6, 296, 28, 22, ink);
    const auto stage = reviewStage.load();
    if (stage == Stage::Preparing || stage == Stage::Saving || stage == Stage::Error) {
        text(stage == Stage::Error ? message : stage == Stage::Preparing ?
             "Freezing the last 20 seconds..." : "Saving take to the SD card...",
             14, 90, 292, 44, 15, stage == Stage::Error ? amber : ink);
        if (stage != Stage::Saving)
            text(stage == Stage::Error ? "B1 BACK" : "B1 CANCEL", 14, 206, 100, 23, 11, muted);
        return;
    }
    const auto centre = juce::Justification::centred;
    const auto right = juce::Justification::centredRight;
    const int count = int(std::count(destinations.begin(), destinations.end(), true));
    int overwrites = 0;
    for (size_t pad = 0; pad < destinations.size(); ++pad)
        if (destinations[pad] && std::atomic_load(&app.slots[pad].sample)) ++overwrites;
    double totalFrames = 0;
    for (const auto& slice : slices) totalFrames += double(slice.frames.size());
    text(juce::String(totalFrames / audio_rate, 1) + " SEC  /  BANK " +
         juce::String::charToString(juce::juce_wchar('A' + reviewBank)), 13, 38, 177, 18, 11, muted);
    text(juce::String(count) + " SELECTED", 201, 38, 105, 18, 11, accent, right);
    const bool multiChop = slices.size() > 1 && assigningRecording;
    text(stage == Stage::Confirm ? "Replace samples on " + juce::String(overwrites) +
         (overwrites == 1 ? " pad?" : " pads?") : multiChop ? "Tap recorded pads" : "Tap destination pads",
         13, 61, 292, 22, 15, stage == Stage::Confirm ? amber : ink);
    for (size_t pad = 0; pad < 16; ++pad) {
        const size_t index = size_t(reviewBank * 16) + pad;
        const int x = 13 + int(pad % 4) * 75, y = 90 + int(3 - pad / 4) * 26;
        const bool occupied = bool(std::atomic_load(&app.slots[index].sample));
        const bool selected = destinations[index];
        const std::vector<uint32_t>* sliceFrames = audioForPad(index);
        juce::String label = juce::String(int(pad + 1));
        if (sliceFrames)
            label += "  " + juce::String(double(sliceFrames->size()) / audio_rate, 1) + "s";
        else if (occupied) label += "  USED";
        g.setColour(selected ? (occupied ? juce::Colour(0xff584026) : opensampl_popup::selected) : opensampl_popup::surface);
        g.fillRoundedRectangle(float(x), float(y), 69.f, 22.f, 4.f);
        text(label, x, y, 69, 22, 10,
             selected ? (occupied ? amber : accent) : muted, centre);
    }
    text("B1 CANCEL", 13, 204, 86, 22, 10, muted);
    if (stage == Stage::Confirm) {
        text("B2 OVERWRITE", 109, 204, 100, 22, 10, amber, centre);
        text("B3 EDIT PADS", 223, 204, 83, 22, 10, muted, right);
    } else {
        text("B2 ASSIGN", 109, 204, 100, 22, 10, count > 0 ? accent : muted, centre);
        text("PAD BANK", 223, 204, 83, 22, 10, muted, right);
    }
}
