// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <cmath>

juce::String OpenSamplApp::pianoPadLabel(int pad) {
    return juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
}

juce::Colour OpenSamplApp::pianoPadColour(int pad) {
    constexpr float hueStep = 0.61803399f;
    return juce::Colour::fromHSV(std::fmod(float(pad) * hueStep + .55f, 1.f), .65f, .93f, 1.f);
}

bool OpenSamplApp::gridShowsPad(int lane) const {
    return !gridMode.load() || pianoVisiblePads.none() ||
        (lane >= 0 && size_t(lane) < pianoVisiblePads.size() && pianoVisiblePads[size_t(lane)]);
}

int OpenSamplApp::pianoDrawPad() const {
    return pianoVisiblePads.none() ? selectedPad.load() : pianoTargetPad;
}

void OpenSamplApp::prunePianoPadSelection() {
    if (!gridMode.load() || pianoVisiblePads.none()) return;
    const int pattern = activePattern.load();
    for (auto& note : midiEditor.notes)
        if (note.pattern != pattern || !gridShowsPad(note.lane)) note.selected = false;
}

void OpenSamplApp::pasteGridNotes(int tick, int pattern) {
    if (!gridMode.load() || pianoVisiblePads.none()) {
        midiEditor.paste(tick);
        return;
    }
    // A single visible pad is a paste destination. With several pads visible,
    // keep the clipboard's pad assignments and only paste the visible parts.
    const bool singlePad = pianoVisiblePads.count() == 1;
    std::vector<midi_grid::Note> visible;
    for (auto note : midiEditor.clipboard) {
        if (!singlePad && !gridShowsPad(note.lane)) continue;
        if (singlePad) note.lane = pianoTargetPad;
        note.pattern = pattern;
        visible.push_back(note);
    }
    midiEditor.paste(tick, visible);
}

void OpenSamplApp::applyPianoPadView() {
    bool filtered = false;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        pianoVisiblePads = pianoPadDraft;
        filtered = pianoVisiblePads.any();
        pianoTargetPad = pianoDraftTarget;
        prunePianoPadSelection();
        gridSelecting.store(false);
        gridSelectionBeforeDrag.clear();
        gridDrawNoteId = 0;
        gridK1Remainder = 0;
        pianoPadPickerOpen.store(false);
    }
    if (filtered) focusPianoRoll(true);
}

bool OpenSamplApp::pianoPadPickerSurface(const SurfaceEvent& event) {
    const bool isPad = event.pad >= 0 && event.pad < 16;
    const unsigned kind = event.midi.status & 0xf0;
    const bool press = kind == 0x90 && event.midi.value != 0;
    const bool release = kind == 0x80 || (kind == 0x90 && !event.midi.value);
    if (isPad && release && pianoPickerConsumedPads.test(size_t(event.pad))) {
        pianoPickerConsumedPads.reset(size_t(event.pad));
        return true;
    }

    const auto& input = event.input;
    if (page.load() != 2 || !gridMode.load() || sequenceSelector.load()) {
        pianoPadPickerOpen.store(false);
        return false;
    }
    if (!pianoPadPickerOpen.load()) {
        if (!shiftHeld.load() || !input.pressed || !is_button(input, SurfaceButton::PadFx) ||
            settingsOpen || projectOperationVisible.load() || projectLoading.load()) return false;
        std::lock_guard<std::mutex> lock(editMutex);
        pianoPadDraft = pianoVisiblePads;
        pianoDraftTarget = pianoDrawPad();
        pianoDraftBank = pianoDraftTarget / 16;
        gridSelecting.store(false);
        pianoPadPickerOpen.store(true);
        return true;
    }
    if (is_button(input, SurfaceButton::Shift) || is_button(input, SurfaceButton::Play) ||
        is_button(input, SurfaceButton::Stop) || is_control(input, SurfaceControl::MainVolume)) return false;

    if (isPad) {
        if (press && !event.syncing) {
            pianoPickerConsumedPads.set(size_t(event.pad));
            std::lock_guard<std::mutex> lock(editMutex);
            const auto pad = size_t(pianoDraftBank * 16 + event.pad);
            if (shiftHeld.load()) pianoPadDraft.reset();
            if (pianoPadDraft[pad] && pianoPadDraft.count() > 1) {
                pianoPadDraft.reset(pad);
                if (pianoDraftTarget == int(pad)) {
                    size_t next = 0;
                    while (!pianoPadDraft[next]) ++next;
                    pianoDraftTarget = int(next);
                }
            } else {
                pianoPadDraft.set(pad);
                pianoDraftTarget = int(pad);
            }
        }
        // A pad that was already held while the picker opened still gets its note-off.
        return !release;
    }
    if (input.pressed && !event.syncing) {
        if (is_button(input, SurfaceButton::PadBank)) {
            std::lock_guard<std::mutex> lock(editMutex);
            pianoDraftBank = (pianoDraftBank + 1) % 8;
        } else if (is_button(input, SurfaceButton::TopLeft) || is_button(input, SurfaceButton::Seq)) {
            pianoPadPickerOpen.store(false);
        } else if (is_button(input, SurfaceButton::TopMiddle)) {
            { std::lock_guard<std::mutex> lock(editMutex); pianoPadDraft.reset(); }
            applyPianoPadView();
        } else if (is_button(input, SurfaceButton::TopRight) || is_button(input, SurfaceButton::WheelPush)) {
            applyPianoPadView();
        }
    }
    return true;
}

void OpenSamplApp::drawPianoPadPicker(juce::Graphics& g) {
    using namespace opensampl_popup;
    const auto text = [&](const juce::String& label, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(label, x, y, w, h, align, 1);
    };
    std::lock_guard<std::mutex> lock(editMutex);
    screen(g);
    text("Piano Roll Pads", 12, 7, 190, 26, 18, ink);
    text("BANK " + juce::String::charToString(juce::juce_wchar('A' + pianoDraftBank)),
         212, 10, 96, 21, 11, accent, juce::Justification::centredRight);
    text("TAP TO TOGGLE   SHIFT + PAD TO ISOLATE", 12, 35, 296, 14, 10, muted);

    for (int lane = 0; lane < 16; ++lane) {
        const int pad = pianoDraftBank * 16 + lane;
        const bool shown = pianoPadDraft.none() || pianoPadDraft[size_t(pad)];
        const bool target = pianoPadDraft.any() && pad == pianoDraftTarget;
        const int x = 12 + (lane % 4) * 75, y = 54 + (3 - lane / 4) * 32;
        const auto colour = pianoPadColour(pad);
        const auto panel = opensampl_popup::surface;
        g.setColour(shown ? panel.interpolatedWith(colour, .24f) : panel);
        g.fillRoundedRectangle(float(x), float(y), 71.f, 28.f, 3.f);
        if (shown) {
            g.setColour(colour);
            g.fillRect(x + 5, y + 6, 3, 16);
        }
        if (target) {
            g.setColour(ink);
            g.drawRoundedRectangle(float(x) + .5f, float(y) + .5f, 70.f, 27.f, 3.f, 1.f);
        }
        text(pianoPadLabel(pad), x + 12, y, 54, 28, 12, shown ? ink : muted,
             juce::Justification::centred);
    }
    const auto summary = pianoPadDraft.none() ? juce::String("ALL PADS SHOWN")
        : juce::String(int(pianoPadDraft.count())) + " SHOWN   EDIT " + pianoPadLabel(pianoDraftTarget);
    text(summary, 12, 183, 171, 16, 10, accent);
    text("PAD BANK TO BROWSE", 181, 183, 127, 16, 9, muted, juce::Justification::centredRight);
    text("B1 CANCEL", 12, 213, 89, 16, 10, muted);
    text("B2 SHOW ALL", 107, 213, 106, 16, 10, ink, juce::Justification::centred);
    text("B3 APPLY", 223, 213, 85, 16, 10, accent, juce::Justification::centredRight);
}
