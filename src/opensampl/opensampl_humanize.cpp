// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

bool OpenSamplApp::gridHumanizeSurface(const SurfaceEvent& event) {
    if (gridHumanizePattern < 0) return false;
    if (page.load() != 2 || activePattern.load() != gridHumanizePattern) {
        gridHumanizePattern = -1;
        return false;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Play) || is_button(event.input, SurfaceButton::Stop) ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (!event.syncing && is_control(event.input, SurfaceControl::K1))
        gridHumanizeTimingMs = (int(event.input.value) * 20 + 63) / 127;
    if (!event.syncing && is_control(event.input, SurfaceControl::K2))
        gridHumanizeVelocity = (int(event.input.value) * 24 + 63) / 127;
    if (!event.syncing && is_control(event.input, SurfaceControl::K3))
        gridHumanizeLength = (int(event.input.value) * 35 + 63) / 127;
    if (!event.input.pressed) return true;
    if (is_button(event.input, SurfaceButton::TopLeft)) {
        gridHumanizePattern = -1;
        return true;
    }
    if (!is_button(event.input, SurfaceButton::TopRight)) return true;

    const int pattern = gridHumanizePattern;
    gridHumanizePattern = -1;
    if (editTakeActive() || !(gridHumanizeTimingMs || gridHumanizeVelocity || gridHumanizeLength)) return true;
    std::lock_guard<std::mutex> lock(editMutex);
    const int end = sequenceLengthTicks(pattern);
    const midi_grid::HumanizeAmount amount {
        int(std::lround(gridHumanizeTimingMs * tempoForSequence(pattern) * 1024.0 / 60000.0)),
        gridHumanizeVelocity,
        gridHumanizeLength
    };
    const uint32_t seed = ++gridHumanizeSeed * 0x9e3779b9u;
    auto updated = midiEditor.notes;
    const bool hasNotes = std::any_of(updated.begin(), updated.end(), [pattern](const auto& note) {
        return note.pattern == pattern;
    });
    const bool selected = std::any_of(updated.begin(), updated.end(), [&](const auto& note) {
        return note.pattern == pattern && gridShowsPad(note.lane) && note.selected;
    });
    int nextId = midiEditor.nextId;
    if (!hasNotes) {
        auto legacy = notesForSequenceEdit(pattern);
        if (legacy.size() > 65536) return true;
        for (auto& note : legacy) {
            note.pattern = pattern;
            note.id = nextId++;
            updated.push_back(note);
        }
    }
    bool changed = false;
    for (auto& note : updated)
        if (note.pattern == pattern && gridShowsPad(note.lane) && (!selected || note.selected))
            changed |= midi_grid::humanizeNote(note, end, amount, seed);
    if (changed) {
        midiEditor.checkpoint();
        midiEditor.nextId = nextId;
        midiEditor.notes = std::move(updated);
        publishMidi();
    }
    return true;
}

void OpenSamplApp::drawGridHumanize(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    card(g, {12.f, 47.f, 296.f, 158.f});
    const auto label = [&](const juce::String& value, int x, int y, int width, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, width, 23, juce::Justification::centred, 1);
    };
    label("Humanize", 12, 5, 296, 19.f, ink);
    int selected = 0;
    bool filtered = false;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        filtered = gridMode.load() && pianoVisiblePads.any();
        for (const auto& note : midiEditor.notes)
            if (note.pattern == gridHumanizePattern && gridShowsPad(note.lane) && note.selected) ++selected;
    }
    label(selected ? juce::String(selected) + " selected notes" : filtered ? "Notes on shown pads" : "All notes in sequence",
          20, 63, 280, 13.f, ink);
    label("K1 TIMING", 22, 100, 90, 10.f, muted);
    label("K2 VELOCITY", 115, 100, 90, 10.f, muted);
    label("K3 LENGTH", 208, 100, 90, 10.f, muted);
    label("+/- " + juce::String(gridHumanizeTimingMs) + " ms", 22, 125, 90, 15.f, ink);
    label("+/- " + juce::String(gridHumanizeVelocity), 115, 125, 90, 15.f, ink);
    label("+/- " + juce::String(gridHumanizeLength) + "%", 208, 125, 90, 15.f, ink);
    label("B1 CANCEL", 17, 170, 110, 11.f, muted);
    label("B3 APPLY", 193, 170, 110, 11.f, accent);
}
