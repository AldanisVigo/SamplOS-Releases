// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

int OpenSamplApp::tempoForSequence(int pattern) const {
    const int tempo = sequenceTempo[size_t(pattern)].load(std::memory_order_relaxed);
    return tempo ? tempo : bpm.load(std::memory_order_relaxed);
}

int OpenSamplApp::sequenceBarTicks(int pattern) const {
    const auto meter = meters[size_t(sequenceMeter[size_t(pattern)].load(std::memory_order_relaxed))];
    return meter.beats * 4096 / meter.unit;
}

int OpenSamplApp::sequenceLengthTicks(int pattern) const {
    return sequenceBarTicks(pattern) *
        std::clamp(sequenceBars[size_t(pattern)].load(std::memory_order_relaxed), 1, 256);
}

int OpenSamplApp::audibleSequence() const {
    return songMode.load(std::memory_order_relaxed) ?
        int(song[size_t(songPosition.load(std::memory_order_relaxed))].load(std::memory_order_relaxed)) :
        activePattern.load(std::memory_order_relaxed);
}

int OpenSamplApp::projectBarTicks() const {
    const auto meter = meters[size_t(projectMeter.load(std::memory_order_relaxed))];
    return meter.beats * 4096 / meter.unit;
}

bool OpenSamplApp::projectTimingAvailable() const {
    const auto currentPage = page.load();
    return (currentPage == 0 || currentPage == 2 || currentPage == 7) &&
        !settingsOpen && !lyricsOpen && !instrumentPage.load() && !sequenceSelector.load() &&
        !flexerOpen.load() && !manualOpen && !arrangerRecordWarning.load() && !automationEditorOpen &&
        !playlistTrackTypeEditing.load() && deviceDialog == DeviceDialog::None &&
        generateStage == GenerateStage::Closed && !projectOperationVisible.load() && !storageActivityInProgress();
}

void OpenSamplApp::registerTempoTap(Clock::time_point now) {
    // A pause of over two seconds begins a fresh tap sequence.
    if (tempoTapCount > 0 &&
        (now <= tempoTaps[size_t(tempoTapCount - 1)] ||
         now - tempoTaps[size_t(tempoTapCount - 1)] > std::chrono::seconds(2))) {
        tempoTapCount = 0;
    }
    if (tempoTapCount == int(tempoTaps.size())) {
        std::move(tempoTaps.begin() + 1, tempoTaps.end(), tempoTaps.begin());
        --tempoTapCount;
    }
    tempoTaps[size_t(tempoTapCount++)] = now;
    if (tempoTapCount >= 3) {
        const double elapsedSeconds = std::chrono::duration<double>(
            now - tempoTaps[0]).count();
        if (elapsedSeconds > 0.0) {
            const int tappedBpm = int(std::lround(
                60.0 * double(tempoTapCount - 1) / elapsedSeconds));
            if (usesArrangerPlayback(page.load())) bpm.store(std::clamp(tappedBpm, 30, 300));
            else sequenceTempo[size_t(activePattern.load())].store(std::clamp(tappedBpm, 30, 300));
        }
    }
}

void OpenSamplApp::serviceTempoHold() {
    if (!tempoHeld || Clock::now() - tempoPress < std::chrono::milliseconds(1000)) return;
    tempoHeld = false;
    if (timingEditor != TimingEditor::Closed || !projectTimingAvailable()) return;
    tempoTapCount = 0;
    draftTempo = bpm.load();
    draftMeter = projectMeter.load();
    timingField = 0;
    timingEditor = TimingEditor::Project;
}

bool OpenSamplApp::timingMarkerSurface(const SurfaceEvent& event) {
    const auto status = event.midi.status & 0xf0;
    const bool pressed = status == 0x90 && event.midi.value;
    const bool released = status == 0x80 || (status == 0x90 && !event.midi.value);
    const bool isPad = event.pad >= 0 && event.pad < 16;
    if (isPad && released && timingConsumedPads[size_t(event.pad)]) {
        timingConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    const int currentPage = page.load();
    if (timingEditor == TimingEditor::Closed && is_button(event.input, SurfaceButton::TapTempo)) {
        if (!event.input.pressed && tempoHeld) {
            serviceTempoHold();
            if (tempoHeld) {
                tempoHeld = false;
                registerTempoTap(tempoPress);
            }
            return true;
        }
        if (event.input.pressed && !shiftHeld.load() && projectTimingAvailable()) {
            if (!tempoHeld) tempoPress = Clock::now();
            tempoHeld = true;
            return true;
        }
    }
    if (timingEditor == TimingEditor::Closed) {
        if (event.pad != 4 || !pressed || !shiftHeld.load() || (currentPage != 0 && currentPage != 2 && currentPage != 7) ||
            settingsOpen || lyricsOpen || instrumentPage.load() || sequenceSelector.load() || flexerOpen.load() ||
            projectLoading.load() || projectOperationVisible.load() || recording.load() ||
            automationEditorOpen || arrangerRecordWarning.load() || playlistTrackTypeEditing.load())
            return false;
        timingConsumedPads[4] = true;
        if (currentPage != 7) {
            if (playing.load()) return true;
            timingEditor = TimingEditor::Sequence;
            const size_t sequence = size_t(activePattern.load());
            draftTempo = sequenceTempo[sequence].load();
            draftMeter = sequenceMeter[sequence].load();
            timingField = currentPage == 0 ? 1 : 0;
        } else {
            timingEditor = TimingEditor::Marker;
            editingMarkerBar = std::clamp(playlistCursorBar.load(), 0, 255);
            const auto found = arrangerMarkers.find(editingMarkerBar);
            markerEditor.reset(found == arrangerMarkers.end() ? std::string{} : found->second);
            markerDeleteConfirm = false;
        }
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop) || is_control(event.input, SurfaceControl::MainVolume))
        return false;
    const bool project = timingEditor == TimingEditor::Project;
    const bool timing = project || timingEditor == TimingEditor::Sequence;
    if (isPad) {
        if (pressed) {
            timingConsumedPads[size_t(event.pad)] = true;
            if (!timing && !markerDeleteConfirm)
                markerEditor.tapPad(event.pad, Clock::now(), false);
        }
        return true;
    }
    const bool back = is_button(event.input, SurfaceButton::TopLeft);
    const bool apply = is_button(event.input, SurfaceButton::TopMiddle);
    const bool alternate = is_button(event.input, SurfaceButton::TopRight);
    const bool push = is_button(event.input, SurfaceButton::WheelPush);
    if (event.input.pressed && back) {
        if (markerDeleteConfirm && !timing) markerDeleteConfirm = false;
        else timingEditor = TimingEditor::Closed;
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        const int delta = event.input.delta;
        if (!timing) {
            if (!markerDeleteConfirm) markerEditor.move(delta);
        } else if (timingField == 0) {
            draftTempo = std::clamp((draftTempo ? draftTempo : bpm.load()) + delta, 30, 300);
        } else {
            draftMeter = std::clamp(draftMeter + delta, 0, int(meters.size()) - 1);
        }
        return true;
    }
    if (!event.input.pressed) return true;
    if (!timing && !markerDeleteConfirm && alternate && shiftHeld.load()) {
        if (playing.load() || editTakeActive() || storageActivityInProgress()) return true;
        sectionStart = editingMarkerBar;
        const auto next = arrangerMarkers.upper_bound(editingMarkerBar);
        sectionEnd = next == arrangerMarkers.end() ? sectionStart + 1 : next->first;
        sectionDestination = std::clamp(int(midiAbsoluteTick.load() / projectBarTicks()), 0, 255);
        sectionField = sectionAction = 0;
        sectionEditStatus.clear();
        sectionEditConfirm = false;
        sectionEditorOpen = true;
        timingEditor = TimingEditor::Closed;
        return true;
    }
    if (timing) {
        if (push) timingField = 1 - timingField;
        if (alternate && !project) draftTempo = 0;
        if (apply && project) {
            bpm.store(draftTempo);
            projectMeter.store(draftMeter);
            playlistFineOffset.store(std::min(playlistFineOffset.load(), projectBarTicks() - 1));
            timingEditor = TimingEditor::Closed;
        } else if (apply) {
            const int pattern = activePattern.load();
            sequenceTempo[size_t(pattern)].store(draftTempo);
            sequenceMeter[size_t(pattern)].store(draftMeter);
            gridCursor.store(std::min(gridCursor.load(), sequenceLengthTicks(pattern) / 16 - 1));
            midiTick.store(0);
            midiAbsoluteTick.store(0);
            timingEditor = TimingEditor::Closed;
        }
    } else if (apply) {
        if (markerDeleteConfirm) {
            arrangerMarkers.erase(editingMarkerBar);
            timingEditor = TimingEditor::Closed;
        } else {
            markerEditor.commit();
            const auto name = juce::String::fromUTF8(markerEditor.text.c_str()).trim().substring(0, 24);
            if (name.isNotEmpty()) {
                arrangerMarkers[editingMarkerBar] = name.toStdString();
                timingEditor = TimingEditor::Closed;
            }
        }
    } else if (alternate && arrangerMarkers.count(editingMarkerBar)) {
        markerDeleteConfirm = true;
    } else if (push) {
        markerEditor.commit();
    }
    return true;
}

void OpenSamplApp::drawTimingMarkerEditor(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    opensampl_popup::screen(g);
    const bool project = timingEditor == TimingEditor::Project;
    if (project || timingEditor == TimingEditor::Sequence) {
        text(project ? juce::String("Project Timing") : "Sequence " + juce::String(activePattern.load() + 1) + " Timing", 12, 7, 296, 30, 22, ink);
        const auto field = [&](int index, const char* label, const juce::String& value) {
            const int y = 58 + index * 49;
            g.setColour(panel);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 42.f, 5.f);
            text(label, 23, y, 115, 42, 15, timingField == index ? accent : muted);
            text(value, 145, y, 152, 42, 17, timingField == index ? accent : ink);
        };
        field(0, "Tempo", draftTempo ? juce::String(draftTempo) + " BPM" :
            "Project " + juce::String(bpm.load()) + " BPM");
        const auto meter = meters[size_t(draftMeter)];
        field(1, "Time Signature", juce::String(meter.beats) + "/" + juce::String(meter.unit));
        text("PUSH: SELECT FIELD    WHEEL: CHANGE", 14, 165, 292, 20, 11, muted);
        text(project ? "B1 CANCEL       B2 APPLY" : "B1 CANCEL       B2 APPLY       B3 FOLLOW PROJECT", 14, 207, 292, 20, 11, accent);
        return;
    }
    text("Marker at Bar " + juce::String(editingMarkerBar + 1), 12, 7, 296, 30, 22, ink);
    if (markerDeleteConfirm) {
        text("Delete this marker?", 14, 80, 292, 40, 18, ink);
        text("B1 CANCEL       B2 DELETE", 14, 165, 292, 22, 12, accent);
        return;
    }
    text("B1 CANCEL        B2 SAVE", 14, 43, 182, 20, 11, accent);
    if (arrangerMarkers.count(editingMarkerBar)) text("B3 DELETE", 214, 43, 94, 20, 11, muted);
    text("SHIFT+B3 ARRANGE SECTION", 14, 119, 292, 20, 11, muted);
    g.setColour(panel);
    g.fillRoundedRectangle(12.f, 72.f, 296.f, 46.f, 5.f);
    const auto name = juce::String::fromUTF8(markerEditor.text.c_str());
    const juce::Font font(opensampl_display::type(juce::Font::getDefaultMonospacedFontName(), 15.f, juce::Font::plain));
    g.setFont(font);
    g.setColour(name.isEmpty() ? muted : ink);
    g.drawText(name.isEmpty() ? "Section name" : name, 21, 72, 280, 46,
               juce::Justification::centredLeft, false);
    if (juce::Time::getMillisecondCounter() % 1000u < 700u) {
        const auto prefix = juce::String::fromUTF8(markerEditor.text.data(), int(markerEditor.cursor));
        g.setColour(accent);
        g.fillRect(21.f + juce::GlyphArrangement::getStringWidth(font, prefix), 105.f, 7.f, 1.5f);
    }
    text("WHEEL: MOVE CURSOR", 14, 120, 292, 18, 10, muted);
    drawPhoneKeypad(g, 143, false);
}
