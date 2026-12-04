// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "opensampl/sequencer_row_labels.h"

bool OpenSamplApp::drumIconSurface(const SurfaceEvent& event) {
    const bool pad = event.pad >= 0 && event.pad < 16;
    const auto kind = event.midi.status & 0xf0;
    const bool pressed = kind == 0x90 && event.midi.value > 0;
    const bool released = kind == 0x80 || (kind == 0x90 && event.midi.value == 0);
    if (pad && released && drumIconConsumedPads[size_t(event.pad)]) {
        drumIconConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    if (page.load() != 2 || gridMode.load() || sequenceSelector.load()) {
        drumIconPickerOpen = false;
        return false;
    }
    const auto selectPad = [&](int lane) {
        drumIconPickerPad = activeBank.load() * 16 + lane;
        const auto& kit = sequenceKits[size_t(drumIconPickerSequence)];
        drumIconChoice = kit ? (*kit)[size_t(drumIconPickerPad)].drumIcon :
            slots[size_t(drumIconPickerPad)].drumIcon.load();
    };
    if (!drumIconPickerOpen) {
        if (!shiftHeld.load() || !event.input.pressed || !is_button(event.input, SurfaceButton::PadFx) ||
            projectOperationVisible.load() || projectLoading.load() || settingsOpen) return false;
        drumIconPickerSequence = activePattern.load();
        selectPad(std::clamp(gridLanePage.load() * 8 + gridRow.load(), 0, 15));
        drumIconPickerOpen = true;
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift) || is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::Stop) || is_button(event.input, SurfaceButton::SeqRecord) ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (pad) {
        if (pressed) {
            drumIconConsumedPads[size_t(event.pad)] = true;
            selectPad(event.pad);
        }
        return !released;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        const int count = int(opensampl_grid_labels::drumIconNames.size());
        drumIconChoice = (drumIconChoice + event.input.delta % count + count) % count;
    } else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
        drumIconPickerOpen = false;
    } else if (event.input.pressed && (is_button(event.input, SurfaceButton::TopMiddle) ||
                                      is_button(event.input, SurfaceButton::WheelPush))) {
        if (drumIconPickerSequence == activePattern.load()) {
            const size_t sequence = size_t(drumIconPickerSequence);
            const size_t target = size_t(drumIconPickerPad);
            slots[target].drumIcon.store(drumIconChoice);
            if (sequenceKits[sequence]) {
                (*sequenceKits[sequence])[target].drumIcon = drumIconChoice;
                publishSequenceSoundKit(drumIconPickerSequence);
            } else {
                captureSoundKitPad(drumIconPickerSequence, unsigned(target));
            }
        }
        drumIconPickerOpen = false;
    }
    return true;
}

void OpenSamplApp::drawDrumIconPicker(juce::Graphics& g) {
    using namespace opensampl_grid_labels;
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float font, juce::Colour colour,
                          juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    opensampl_popup::screen(g);
    text("Drum Grid Icons", 12, 7, 196, 27, 20, ink);
    text("BANK " + juce::String::charToString(juce::juce_wchar('A' + drumIconPickerPad / 16)) +
         "  PAD " + juce::String(drumIconPickerPad % 16 + 1),
         206, 10, 102, 21, 11, accent, juce::Justification::centredRight);
    text("TAP PAD: CHOOSE ROW", 12, 39, 142, 14, 9, muted);
    text("WHEEL: CHOOSE ICON", 169, 39, 139, 14, 9, muted, juce::Justification::centredRight);

    for (size_t i = 0; i < drumIconNames.size(); ++i) {
        const int x = 12 + int(i % 4) * 75;
        const int y = 59 + int(i / 4) * 37;
        const bool selected = int(i) == drumIconChoice;
        g.setColour(selected ? opensampl_popup::selected : panel);
        g.fillRoundedRectangle(float(x), float(y), 71.f, 33.f, 4.f);
        if (selected) {
            g.setColour(accent);
            g.drawRoundedRectangle(float(x) + .5f, float(y) + .5f, 70.f, 32.f, 4.f, 1.f);
        }
        drawDrumIcon(g, DrumIcon(i), {float(x + 25), float(y + 2), 21.f, 18.f}, selected ? accent : ink);
        text(drumIconNames[i], x + 2, y + 19, 67, 13, 9, selected ? accent : ink, juce::Justification::centred);
    }
    text("B1 CANCEL", 12, 215, 100, 15, 10, muted);
    text("B2 / PUSH APPLY", 202, 215, 106, 15, 10, accent, juce::Justification::centredRight);
}
