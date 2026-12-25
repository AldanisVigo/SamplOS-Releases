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

bool OpenSamplApp::mainSampleRecorderSurface(const SurfaceEvent& event) {
    if (!mainSampleRecorder) return false;
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    const bool padPress = event.pad >= 0 && event.pad < 16 &&
        (event.midi.status & 0xf0) == 0x90 && event.midi.value > 0;
    if (event.pad >= 0 && event.pad < 16 && !padPress) return false;
    if (!padPress && (event.input.kind != SurfaceInput::Kind::Button || !event.input.pressed)) return true;
    if (padPress) rollingConsumedPads[size_t(event.pad)] = true;
    const int state = captureState.load(std::memory_order_acquire);
    const bool wheel = is_button(event.input, SurfaceButton::WheelPush);
    const bool microphone = arrangerInputSource.load() == ArrangerInputSource::Mic;
    if (state == 0 && (wheel || padPress)) {
        const int pad = padPress ? rollingBank * 16 + event.pad : -1;
        mainSampleRecordPad = pad;
        mainSampleRecordSlices.clear();
        if (padPress) {
            MainSampleRecordSlice slice;
            slice.pad = pad;
            slice.micStart = microphone;
            mainSampleRecordSlices.push_back(slice);
        }
        capturedFrames.store(0);
        captureState.store(1, std::memory_order_release);
    } else if (state == 0 && is_button(event.input, SurfaceButton::TopLeft)) {
        mainSampleRecorder = false;
        mainSampleRecordPad = -1;
        mainSampleRecordSlices.clear();
        page.store(0);
    } else if (state == 1) {
        const int eventPad = padPress ? rollingBank * 16 + event.pad : -1;
        const bool samePad = padPress && mainSampleRecordPad == eventPad;
        if (wheel || samePad || is_button(event.input, SurfaceButton::Stop) ||
            is_button(event.input, SurfaceButton::SampleRecord)) {
            // The mic can pick up the stopping pad strike before its note-on is
            // processed, so remember the event position for trailing cleanup.
            if (samePad && microphone && !mainSampleRecordSlices.empty()) {
                auto& active = mainSampleRecordSlices.back();
                active.micStop = true;
                active.stopFrame = capturedFrames.load(std::memory_order_relaxed);
            }
            requestCaptureStop();
        } else if (padPress && mainSampleRecordPad >= 0 && eventPad != mainSampleRecordPad) {
            const size_t boundary = capturedFrames.load(std::memory_order_relaxed);
            if (!mainSampleRecordSlices.empty()) {
                auto& active = mainSampleRecordSlices.back();
                active.closed = true;
                active.end = boundary;
                active.micStop = microphone;
                active.stopFrame = boundary;
            }
            mainSampleRecordSlices.erase(std::remove_if(mainSampleRecordSlices.begin(),
                mainSampleRecordSlices.end(), [eventPad](const MainSampleRecordSlice& slice) {
                    return slice.pad == eventPad;
                }), mainSampleRecordSlices.end());
            MainSampleRecordSlice next;
            next.pad = eventPad;
            next.start = boundary;
            next.micStart = microphone;
            mainSampleRecordSlices.push_back(next);
            mainSampleRecordPad = eventPad;
        }
    }
    return true;
}

const std::vector<uint32_t>* OpenSamplApp::rollingAudioForPad(size_t pad) const {
    for (const auto& slice : rollingSlices)
        if (slice.pad == int(pad)) return &slice.frames;
    if (rollingSlices.size() == 1) return &rollingSlices.front().frames;
    return nullptr;
}

void OpenSamplApp::prepareRecordedSampleAssignment(size_t frames) {
    mainSampleRecorder = false;
    assignRecordedSample = true;
    rollingDestinations.fill(false);
    rollingSlices.clear();
    auto recorded = std::move(mainSampleRecordSlices);
    mainSampleRecordSlices.clear();
    const int activePad = mainSampleRecordPad;
    mainSampleRecordPad = -1;
    page.store(0);
    if (frames == 0 || frames > captureBuffer.size() / 2) {
        if (activePad >= 0 && activePad < 128) rollingDestinations[size_t(activePad)] = true;
        rollingMessage = "No audio was captured.";
        rollingStage.store(RollingStage::Error);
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
            take[i] = pcm16(captureBuffer[at] * gain) | (pcm16(captureBuffer[at + 1] * gain) << 16);
        }
        if (slice.pad >= 0 && slice.pad < 128) rollingDestinations[size_t(slice.pad)] = true;
        RollingSlice prepared;
        prepared.pad = slice.pad;
        prepared.frames = std::move(take);
        rollingSlices.push_back(std::move(prepared));
    }
    if (rollingSlices.empty()) {
        rollingMessage = "Take too short after pad noise cleanup.";
        rollingStage.store(RollingStage::Error);
        return;
    }
    rollingStage.store(RollingStage::Select);
}

bool OpenSamplApp::rollingSurface(const SurfaceEvent& event) {
    constexpr int shortcut = 10; // SHIFT+Pad 11
    const auto status = event.midi.status & 0xf0;
    const bool pad = event.pad >= 0 && event.pad < 16;
    const bool down = status == 0x90 && event.midi.value != 0;
    const bool up = status == 0x80 || (status == 0x90 && event.midi.value == 0);
    if (pad && up && rollingConsumedPads[size_t(event.pad)]) {
        rollingConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    const auto stage = rollingStage.load();
    if (stage == RollingStage::Closed) {
        if (mainSampleRecorder || event.pad != shortcut || !down || !shiftHeld.load() ||
            timingEditor != TimingEditor::Closed || settingsOpen || projectNaming.load() ||
            projectLoading.load() || projectOperationVisible.load() || sequenceSelector.load() ||
            arrangerRecordWarning.load() || mixExportActive.load() || mixExportRequested.load()) return false;
        assignRecordedSample = false;
        rollingConsumedPads[shortcut] = true;
        rollingEnd = rollingAudio.latest();
        ++rollingRequest;
        rollingSequence = activePattern.load();
        rollingBank = activeBank.load();
        rollingDestinations.fill(false);
        rollingSlices.clear();
        rollingMessage.clear();
        rollingStage.store(RollingStage::Preparing);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop) || is_button(event.input, SurfaceButton::Play) ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (pad) {
        if (down) {
            rollingConsumedPads[size_t(event.pad)] = true;
            if (stage == RollingStage::Select && !shiftHeld.load()) {
                const size_t index = size_t(rollingBank * 16 + event.pad);
                if (rollingAudioForPad(index)) {
                    auto& selected = rollingDestinations[index];
                    selected = !selected;
                }
            }
        }
        return true;
    }
    if (!event.input.pressed || stage == RollingStage::Saving) return true;
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        rollingSlices.clear();
        rollingStage.store(RollingStage::Closed);
    } else if (stage == RollingStage::Confirm && is_button(event.input, SurfaceButton::TopRight)) {
        rollingStage.store(RollingStage::Select);
    } else if (stage == RollingStage::Select && is_button(event.input, SurfaceButton::PadBank)) {
        rollingBank = (rollingBank + 1) % 8;
    } else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
        if (stage == RollingStage::Confirm) {
            rollingStage.store(RollingStage::Saving);
        } else if (stage == RollingStage::Select) {
            bool any = false, overwrite = false;
            for (size_t i = 0; i < rollingDestinations.size(); ++i) if (rollingDestinations[i]) {
                any = true;
                overwrite |= bool(std::atomic_load(&slots[i].sample));
            }
            if (any) rollingStage.store(overwrite ? RollingStage::Confirm : RollingStage::Saving);
        }
    }
    return true;
}

void OpenSamplApp::serviceRollingCapture() {
    if (rollingStage != RollingStage::Preparing && rollingStage != RollingStage::Saving) return;
    std::unique_lock<std::recursive_mutex> lock(insertAutomationMutex);
    if (rollingStage == RollingStage::Preparing) {
        const auto request = rollingRequest;
        const auto through = rollingEnd;
        lock.unlock();
        std::vector<uint32_t> take;
        const bool ready = rollingAudio.copy(through, take);
        lock.lock();
        if (rollingStage != RollingStage::Preparing || request != rollingRequest) return;
        if (ready) {
            rollingSlices.clear();
            RollingSlice slice;
            slice.frames = std::move(take);
            rollingSlices.push_back(std::move(slice));
            rollingStage.store(RollingStage::Select);
        } else {
            rollingMessage = through ? "The capture expired. Try again." : "The buffer is still starting.";
            rollingStage.store(RollingStage::Error);
        }
        return;
    }
    if (rollingStage != RollingStage::Saving) return;
    auto slices = std::move(rollingSlices);
    const auto destinations = rollingDestinations;
    const int sequence = rollingSequence;
    const bool recording = assignRecordedSample;
    std::array<std::shared_ptr<const Sample>, 128> originalPads;
    for (size_t i = 0; i < destinations.size(); ++i)
        if (destinations[i]) originalPads[i] = std::atomic_load(&slots[i].sample);
    std::array<int, 128> padSlice;
    padSlice.fill(-1);
    bool any = false;
    for (size_t i = 0; i < destinations.size(); ++i) if (destinations[i]) {
        for (size_t slice = 0; slice < slices.size(); ++slice)
            if (slices[slice].pad == int(i)) { padSlice[i] = int(slice); break; }
        if (padSlice[i] < 0 && slices.size() == 1) padSlice[i] = 0;
        if (padSlice[i] >= 0) any = true;
    }
    lock.unlock();

    const auto directory = sampleStorageRoot().getChildFile("SamplOS/Recordings");
    bool saved = any && directory.createDirectory().wasOk();
    std::vector<std::shared_ptr<const Sample>> samples(slices.size());
    if (saved) {
        std::vector<bool> needed(slices.size(), false);
        for (const int slice : padSlice)
            if (slice >= 0) needed[size_t(slice)] = true;
        for (size_t slice = 0; slice < slices.size(); ++slice) {
            if (!needed[slice]) continue;
            const auto& frames = slices[slice].frames;
            const auto target = directory.getNonexistentChildFile(
                recording ? "Recording" : "Rolling Capture", ".wav", true);
            const juce::TemporaryFile temporary(target);
            if (!writeRollingWav(temporary.getFile(), frames) ||
                !temporary.overwriteTargetFileWithTemporary()) {
                saved = false;
                break;
            }
            auto captured = std::make_shared<Sample>();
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
    if (!saved || sequence != activePattern.load()) {
        rollingMessage = saved ? "Sequence changed. The WAV is in Recordings." : "Could not save the WAV to the SD card.";
        rollingStage.store(RollingStage::Error);
        return;
    }
    for (size_t i = 0; i < destinations.size(); ++i)
        if (destinations[i] && originalPads[i] != std::atomic_load(&slots[i].sample)) {
            rollingMessage = "A pad changed. The WAV is in Recordings.";
            rollingStage.store(RollingStage::Error);
            return;
        }
    EditHistoryScope history(*this);
    for (size_t i = 0; i < destinations.size(); ++i) if (destinations[i]) {
        const int slice = padSlice[i];
        if (slice < 0 || !samples[size_t(slice)]) continue;
        slots[i].mono.store(true);
        std::atomic_store(&slots[i].sample, samples[size_t(slice)]);
        std::atomic_store(&slots[i].keygroup, std::shared_ptr<const KeygroupProgram>{});
        slots[i].start.store(0.f);
        slots[i].end.store(1.f);
        captureSoundKitPad(sequence, unsigned(i), false);
    }
    publishSequenceSoundKit(sequence);
    publishTypedDrumKit();
    rollingStage.store(RollingStage::Closed);
    notice.store(3);
}

bool OpenSamplApp::rollingLights(SurfaceLights& lights) {
    if (rollingStage == RollingStage::Closed && !mainSampleRecorder) return false;
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    const auto stage = rollingStage.load();
    if (stage == RollingStage::Closed) {
        if (!mainSampleRecorder) return false;
        const int state = captureState.load(std::memory_order_acquire);
        const int activePad = mainSampleRecordPad;
        if (state == 0 || activePad < 0) return false;
        for (unsigned bank = 0; bank < 8; ++bank) lights.bank(bank, int(bank) == rollingBank);
        const unsigned activePhysical = unsigned(activePad % 16);
        const unsigned hintPhysical = (activePhysical + 1) % 16;
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int index = rollingBank * 16 + int(pad);
            bool chopped = false;
            for (const auto& slice : mainSampleRecordSlices)
                if (slice.pad == index && slice.closed && slice.end > slice.start) {
                    chopped = true;
                    break;
                }
            Rgb colour {};
            if (pad == activePhysical) colour = {127, 0, 0};
            else if (chopped) colour = {0, 127, 0};
            else if (pad == hintPhysical) colour = {0, 110, 127};
            else if (std::atomic_load(&slots[size_t(index)].sample)) colour = {0, 12, 22};
            lights.pad(pad, colour);
        }
        return true;
    }
    for (unsigned bank = 0; bank < 8; ++bank) lights.bank(bank, int(bank) == rollingBank);
    for (unsigned pad = 0; pad < 16; ++pad) {
        const size_t index = size_t(rollingBank * 16) + pad;
        const bool occupied = bool(std::atomic_load(&slots[index].sample));
        const bool selected = rollingDestinations[index];
        lights.pad(pad, selected ? occupied ? Rgb {115, 32, 0} : Rgb {0, 100, 65} :
                                 occupied && !assignRecordedSample ? Rgb {27, 33, 43} : Rgb {});
    }
    return true;
}

void OpenSamplApp::drawRollingCapture(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, amber = juce::Colour(0xffffcb78);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    opensampl_popup::screen(g);
    text(assignRecordedSample ? "Assign Recording" : "Rolling Capture", 12, 6, 296, 28, 22, ink);
    const auto stage = rollingStage.load();
    if (stage == RollingStage::Preparing || stage == RollingStage::Saving || stage == RollingStage::Error) {
        text(stage == RollingStage::Error ? rollingMessage : stage == RollingStage::Preparing ?
             "Freezing the last 20 seconds..." : "Saving take to the SD card...",
             14, 90, 292, 44, 15, stage == RollingStage::Error ? amber : ink);
        if (stage != RollingStage::Saving)
            text(stage == RollingStage::Error ? "B1 BACK" : "B1 CANCEL", 14, 206, 100, 23, 11, muted);
        return;
    }
    const auto centre = juce::Justification::centred;
    const auto right = juce::Justification::centredRight;
    const int count = int(std::count(rollingDestinations.begin(), rollingDestinations.end(), true));
    int overwrites = 0;
    for (size_t pad = 0; pad < rollingDestinations.size(); ++pad)
        if (rollingDestinations[pad] && std::atomic_load(&slots[pad].sample)) ++overwrites;
    double totalFrames = 0;
    for (const auto& slice : rollingSlices) totalFrames += double(slice.frames.size());
    text(juce::String(totalFrames / audio_rate, 1) + " SEC  /  BANK " +
         juce::String::charToString(juce::juce_wchar('A' + rollingBank)), 13, 38, 177, 18, 11, muted);
    text(juce::String(count) + " SELECTED", 201, 38, 105, 18, 11, accent, right);
    const bool multiChop = rollingSlices.size() > 1 && assignRecordedSample;
    text(stage == RollingStage::Confirm ? "Replace samples on " + juce::String(overwrites) +
         (overwrites == 1 ? " pad?" : " pads?") : multiChop ? "Tap recorded pads" : "Tap destination pads",
         13, 61, 292, 22, 15, stage == RollingStage::Confirm ? amber : ink);
    for (size_t pad = 0; pad < 16; ++pad) {
        const size_t index = size_t(rollingBank * 16) + pad;
        const int x = 13 + int(pad % 4) * 75, y = 90 + int(3 - pad / 4) * 26;
        const bool occupied = bool(std::atomic_load(&slots[index].sample));
        const bool selected = rollingDestinations[index];
        const std::vector<uint32_t>* sliceFrames = rollingAudioForPad(index);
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
    if (stage == RollingStage::Confirm) {
        text("B2 OVERWRITE", 109, 204, 100, 22, 10, amber, centre);
        text("B3 EDIT PADS", 223, 204, 83, 22, 10, muted, right);
    } else {
        text("B2 ASSIGN", 109, 204, 100, 22, 10, count > 0 ? accent : muted, centre);
        text("PAD BANK", 223, 204, 83, 22, 10, muted, right);
    }
}
