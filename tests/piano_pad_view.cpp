// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <stdexcept>

int main() {
    const auto check = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    auto app = std::make_unique<OpenSamplApp>();
    Session session;
    app->attach(session);
    app->midiEditor.add(0, 60, 16, 16, 80, 0);  // A1
    app->midiEditor.add(1, 60, 16, 16, 90, 0);  // A2 at the same pitch and time
    app->midiEditor.add(16, 60, 16, 16, 100, 0); // B1 at the same pitch and time
    app->midiEditor.add(0, 60, 16, 16, 110, 1); // Another sequence
    app->publishMidi();

    const auto button = [&](SurfaceButton which, bool down = true) {
        const MidiEvent message{uint8_t(down ? 0x90 : 0x80), surface_buttons[size_t(which)].number,
                                uint8_t(down ? 127 : 0)};
        app->surface({message, surface_input(message)});
    };
    const auto tap = [&](int index) {
        app->surface({{0x99, surface_pad_notes[size_t(index)], 127}, {}, index});
        app->surface({{0x89, surface_pad_notes[size_t(index)], 0}, {}, index});
    };
    const auto shifted = [&](SurfaceButton which) {
        button(SurfaceButton::Shift);
        button(which);
        button(SurfaceButton::Shift, false);
    };
    const auto seq = [&] {
        button(SurfaceButton::Seq);
        button(SurfaceButton::Seq, false);
        check(app->page.load() == 2 && app->gridMode.load() == 1, "SEQ should open Piano Roll");
    };
    const auto drumGrid = [&] {
        shifted(SurfaceButton::TopLeft);
        check(app->gridMode.load() == 0, "SHIFT+B1 should switch to Drum Grid");
    };
    seq();
    drumGrid();
    button(SurfaceButton::Sample);
    seq();
    drumGrid();
    shifted(SurfaceButton::Seq);
    check(app->sequenceSelector.load(), "SHIFT+SEQ should still open the sequence selector");
    seq();
    drumGrid();
    button(SurfaceButton::Shift);
    tap(11);
    button(SurfaceButton::Shift, false);
    check(app->page.load() == 7, "open the Arranger before returning to the sequencer");
    seq();
    check(app->gridCursor.load() == 16, "Piano Roll should focus the first note when opened");

    const auto open = [&] {
        shifted(SurfaceButton::PadFx);
        check(app->pianoPadPickerOpen.load(), "SHIFT+PAD FX should open the Piano Roll pad picker");
    };
    const auto selected = [&] {
        std::vector<int> ids;
        for (const auto& note : app->midiEditor.notes)
            if (note.selected) ids.push_back(note.id);
        return ids;
    };
    const auto noteById = [&](int id) -> const midi_grid::Note& {
        const auto found = std::find_if(app->midiEditor.notes.begin(), app->midiEditor.notes.end(),
                                        [id](const auto& note) { return note.id == id; });
        check(found != app->midiEditor.notes.end(), "the original note must still exist");
        return *found;
    };

    const auto coloursAtOverlap = [&] {
        juce::Image image(juce::Image::ARGB, 320, 240, true);
        juce::Graphics graphics(image);
        app->draw(graphics);
        std::array<bool, 3> seen {};
        const std::array<int, 3> pads {0, 1, 16};
        for (int scan = 85; scan < 214; ++scan) {
            for (int x = 70; x < 84; ++x) {
                const auto pixel = image.getPixelAt(x, scan);
                for (size_t i = 0; i < pads.size(); ++i)
                    seen[i] |= pixel == OpenSamplApp::pianoPadColour(pads[i]);
            }
        }
        return seen;
    };

    const auto checkPadLights = [&](int bank, unsigned pad, int level) {
        SurfaceLights lights;
        app->lights(lights, OpenSamplApp::Clock::now());
        const auto colour = OpenSamplApp::pianoPadColour(bank * 16 + int(pad));
        const auto scaled = [level](uint8_t channel) { return (channel * level + 127) / 255; };
        bool correctPad = false, correctBank = false;
        lights.update([&](const MidiPacket& packet) {
            if (packet.size == 12 && packet.bytes[7] == pad)
                correctPad = packet.bytes[8] == scaled(colour.getRed()) &&
                    packet.bytes[9] == scaled(colour.getGreen()) && packet.bytes[10] == scaled(colour.getBlue());
            if (packet.size == 3 && packet.bytes[1] == surface_bank_light_cc + bank)
                correctBank = packet.bytes[2] == 127;
            return true;
        }, 128);
        check(correctPad && correctBank, "pad and bank LEDs should match the active Piano Roll view");
    };
    checkPadLights(0, 0, 72);
    session.held.store(1);
    checkPadLights(0, 0, 127);
    session.held.store(0);

    open();
    {
        juce::Image image(juce::Image::ARGB, 320, 240, true);
        juce::Graphics graphics(image);
        app->draw(graphics);
        check(image.getPixelAt(18, 177) == OpenSamplApp::pianoPadColour(0),
              "A1 should be drawn at the bottom left, matching its physical pad");
        check(image.getPixelAt(243, 101) == OpenSamplApp::pianoPadColour(15),
              "A16 should be drawn at the top right, matching its physical pad");
        check(image.getPixelAt(27, 177) == opensampl_popup::surface.interpolatedWith(OpenSamplApp::pianoPadColour(0), .72f),
              "the pad tile should use the same hue as its note");
    }
    tap(0);
    check(!app->held[0].load() && app->trigger[0].load() == 0, "picker taps must not audition or record");
    button(SurfaceButton::TopRight);
    check(app->gridShowsPad(0) && !app->gridShowsPad(1) && !app->gridShowsPad(16), "show only A1");
    check(app->gridCursor.load() == 16, "switching the view should retain the editing position");
    checkPadLights(0, 0, 72);
    checkPadLights(0, 1, 22);
    check(coloursAtOverlap() == std::array<bool, 3>{true, false, false},
          "the renderer must hide the other pads at the same pitch and time");
    button(SurfaceButton::WheelPush);
    button(SurfaceButton::WheelPush, false);
    check(selected() == std::vector<int>{1}, "an overlapping hidden note cannot win the hit test");

    open();
    button(SurfaceButton::PadBank);
    checkPadLights(1, 0, 22);
    tap(0);
    checkPadLights(1, 0, 72);
    button(SurfaceButton::TopRight);
    checkPadLights(0, 0, 72);
    check(app->gridShowsPad(0) && app->gridShowsPad(16) && !app->gridShowsPad(1), "show A1 and B1 across banks");
    check(app->pianoDrawPad() == 16, "the last newly shown pad is the editing target");
    check(coloursAtOverlap() == std::array<bool, 3>{true, false, true},
          "both shown pads must have visible strips even when the notes coincide");
    button(SurfaceButton::WheelPush);
    button(SurfaceButton::WheelPush, false);
    check(selected() == std::vector<int>{3}, "overlapping visible notes prefer the editing target");

    app->gridTool.store(OpenSamplApp::gridSelectAllTool);
    button(SurfaceButton::TopLeft);
    check(selected() == std::vector<int>({1, 3}), "select all should only select visible notes of the current sequence");
    shifted(SurfaceButton::TopLeft);
    check(app->gridShowsPad(1), "the pad filter must be limited to Piano Roll");
    button(SurfaceButton::TopLeft);
    check(selected() == std::vector<int>({1, 2, 3}), "Drum Grid select all should still include every pad");
    shifted(SurfaceButton::TopLeft);
    check(selected() == std::vector<int>({1, 3}), "returning to Piano Roll should clear hidden selections");

    open();
    button(SurfaceButton::PadBank); // B to C
    button(SurfaceButton::TopLeft);
    check(app->gridShowsPad(0) && app->gridShowsPad(16), "cancel must leave the applied view intact");

    tap(0);
    check(app->pianoDrawPad() == 0, "tapping a shown pad selects its notes and makes it the editing target");
    open();
    button(SurfaceButton::Shift);
    tap(1);
    button(SurfaceButton::Shift, false);
    button(SurfaceButton::TopRight);
    check(!app->gridShowsPad(0) && app->gridShowsPad(1) && !app->gridShowsPad(16), "SHIFT+pad solos one pad");
    check(selected().empty(), "isolating another pad should discard stale hidden selections");

    app->gridTool.store(OpenSamplApp::gridCutTool);
    app->gridCursor.store(24);
    button(SurfaceButton::TopLeft);
    check(noteById(2).length == 8 && noteById(1).length == 16 && noteById(3).length == 16,
          "cut must split the shown note and leave the coincident hidden notes intact");

    const int hidden = app->midiEditor.add(0, 60, 40, 16, 75, 0);
    app->gridTool.store(OpenSamplApp::gridDrawTool);
    app->gridCursor.store(40);
    button(SurfaceButton::WheelPush);
    button(SurfaceButton::WheelPush, false);
    check(app->midiEditor.notes.back().lane == 1 && app->midiEditor.notes.back().start == 40,
          "drawing a note on A2 should work over a note on another pad");

    app->midiEditor.clipboard = {noteById(1), noteById(3)};
    app->gridTool.store(1); // Paste
    app->gridCursor.store(64);
    button(SurfaceButton::TopLeft);
    check(app->midiEditor.notes.back().lane == 1 && selected().size() == 2,
          "paste in single-pad view should place copied notes on the visible pad");

    app->gridTool.store(OpenSamplApp::gridSelectAllTool);
    button(SurfaceButton::TopLeft);
    button(SurfaceButton::Erase);
    check(noteById(1).length == 16 && noteById(3).length == 16 && noteById(hidden).velocity == 75 &&
              noteById(4).pattern == 1,
          "erasing the filtered selection must leave hidden pads and other sequences intact");

    open();
    button(SurfaceButton::TopMiddle);
    check(app->gridShowsPad(0) && app->gridShowsPad(1) && app->gridShowsPad(16), "B2 returns to all pads");
}
