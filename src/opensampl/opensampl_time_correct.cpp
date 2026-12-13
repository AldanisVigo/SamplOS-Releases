// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

bool OpenSamplApp::timeCorrectSurface(const SurfaceEvent& event) {
    if (timeCorrectPattern < 0 || is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Stop)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
    const auto kind = event.midi.status & 0xf0;
    if ((!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat)) ||
        (event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value)))) return false;
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::TopRight)) timeCorrectPattern = -1;
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        const auto pattern = std::exchange(timeCorrectPattern, -1);
        if (editTakeActive() || pattern != activePattern.load() || timeCorrectGrid == 0) return true;
        std::lock_guard<std::mutex> lock(editMutex);
        const int grid = midi_grid::recordGrid(timeCorrectGrid);
        const int last = midi_grid::gridLine(midi_grid::gridFloorIndex(sequenceLengthTicks(pattern) - 1, grid), grid);
        for (auto& note : midiEditor.notes) {
            if (!note.selected || note.pattern != pattern) continue;
            const int start = std::min(last, midi_grid::record_onset(note.start * 16 + note.fine, grid).tick);
            note.start = start / 16;
            note.fine = start % 16;
            note.monitorUntil = 0;
        }
        publishMidi();
    }
    return true;
}

void OpenSamplApp::drawTimeCorrect(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    card(g, {10.f, 43.f, 300.f, 154.f});
    const auto text = [&](const juce::String& value, int y, float size, juce::Colour color) {
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.setColour(color);
        g.drawFittedText(value, 20, y, 280, 26, juce::Justification::centred, 1);
    };
    text("Time Correct selected notes?", 62, 16.f, ink);
    text("Snap note starts to 1/" + juce::String(midi_grid::divisionLabel(timeCorrectGrid)) + (timeCorrectGrid < 0 ? "T" : ""), 103, 12.f, muted);
    text("B1 APPLY                             B3 CANCEL", 153, 12.f, accent);
}
