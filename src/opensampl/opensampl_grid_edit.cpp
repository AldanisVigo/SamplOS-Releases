// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

namespace {
constexpr int microticksPerGridTick = 16;
constexpr const char* velocityModes[] = {"Fixed", "Scale", "Ramp"};

int onset(const midi_grid::Note& note) {
    return note.start * microticksPerGridTick + note.fine;
}
}

void OpenSamplApp::openGridEditTool(int tool, int pattern) {
    gridEditTool = tool;
    gridEditPattern = pattern;
    if (tool == gridPanTool) {
        // The grid button handler already holds editMutex.
        const auto& notes = midiEditor.notes;
        const auto selected = std::find_if(notes.begin(), notes.end(), [pattern](const auto& note) {
            return note.pattern == pattern && note.selected;
        });
        gridPan = selected != notes.end() ? selected->pan : 0;
    }
    if (tool == gridRangeTool) {
        gridRangeStart = gridRangeEnd = std::clamp(
            gridCursor.load() * microticksPerGridTick / sequenceBarTicks(pattern) + 1,
            1, sequenceBars[size_t(pattern)].load());
        gridRangeRowOnly = false;
    }
}

bool OpenSamplApp::gridEditToolSurface(const SurfaceEvent& event) {
    if (gridEditPattern < 0) return false;
    if (page.load() != 2 || activePattern.load() != gridEditPattern) {
        gridEditPattern = -1;
        return false;
    }
    const auto& input = event.input;
    if (is_button(input, SurfaceButton::Shift)) {
        shiftHeld.store(input.pressed);
        return true;
    }
    if (is_button(input, SurfaceButton::Play) || is_button(input, SurfaceButton::Stop) ||
        is_control(input, SurfaceControl::MainVolume)) return false;
    const int pattern = gridEditPattern;
    const int tool = gridEditTool;
    const int bars = sequenceBars[size_t(pattern)].load();
    const int barLength = sequenceBarTicks(pattern);
    if (!event.syncing && tool == gridRangeTool) {
        const bool wheel = is_control(input, SurfaceControl::Wheel);
        const int bar = 1 + (int(input.value) * (bars - 1) + 63) / 127;
        if (is_control(input, SurfaceControl::K1) || (wheel && !shiftHeld.load())) {
            gridRangeStart = wheel ? std::clamp(gridRangeStart + input.delta, 1, bars) : bar;
            gridRangeEnd = std::max(gridRangeEnd, gridRangeStart);
        } else if (is_control(input, SurfaceControl::K2) || wheel) {
            gridRangeEnd = wheel ? std::clamp(gridRangeEnd + input.delta, 1, bars) : bar;
            gridRangeStart = std::min(gridRangeStart, gridRangeEnd);
        }
        if (is_control(input, SurfaceControl::K3)) gridRangeRowOnly = input.value >= 64;
    }
    if (!event.syncing && tool == gridPanTool) {
        if (is_control(input, SurfaceControl::K1))
            gridPan = std::clamp((int(input.value) - 64) * 100 / (input.value < 64 ? 64 : 63), -100, 100);
        if (is_control(input, SurfaceControl::Wheel))
            gridPan = std::clamp(gridPan + input.delta, -100, 100);
    }
    if (!event.syncing && tool == gridVelocityTool) {
        if (is_control(input, SurfaceControl::K1)) {
            gridVelocityMode = std::min(2, int(input.value) * 3 / 128);
            if (gridVelocityMode != 1) gridVelocityA = std::min(gridVelocityA, 127);
        }
        const int maximum = gridVelocityMode == 1 ? 200 : 127;
        const int value = 1 + (int(input.value) * (maximum - 1) + 63) / 127;
        if (is_control(input, SurfaceControl::K2)) gridVelocityA = value;
        if (is_control(input, SurfaceControl::K3)) gridVelocityB = value;
    }
    if (!input.pressed) return true;
    if (is_button(input, SurfaceButton::TopLeft)) {
        gridEditPattern = -1;
        return true;
    }
    if (!is_button(input, SurfaceButton::TopRight)) return true;
    gridEditPattern = -1;
    if (editTakeActive()) return true;

    std::lock_guard<std::mutex> lock(editMutex);
    auto& editor = midiEditor;
    const auto inPattern = [pattern](const auto& note) { return note.pattern == pattern; };
    if (tool == gridRangeTool) {
        const bool piano = gridMode.load() != 0;
        const int row = gridRow.load();
        const int pitch = gridPitchTop.load() - row;
        const int lane = activeBank.load() * 16 + gridLanePage.load() * 8 + row;
        const int start = (gridRangeStart - 1) * barLength;
        const int end = gridRangeEnd * barLength;
        for (auto& note : editor.notes)
            note.selected = inPattern(note) && gridShowsPad(note.lane) && onset(note) >= start && onset(note) < end &&
                (!gridRangeRowOnly || (piano ? note.pitch == pitch : note.lane == lane));
        return true;
    }

    if (tool == gridPanTool) {
        prunePianoPadSelection();
        if (editor.panSelected(pattern, gridPan)) publishMidi();
        return true;
    }
    const int end = sequenceLengthTicks(pattern);
    const bool hasSelection = std::any_of(editor.notes.begin(), editor.notes.end(), [&](const auto& note) {
        return inPattern(note) && gridShowsPad(note.lane) && note.selected;
    });
    const auto target = [&](const auto& note) {
        return inPattern(note) && gridShowsPad(note.lane) && onset(note) < end && (!hasSelection || note.selected);
    };
    auto updated = editor.notes;
    int nextId = editor.nextId;
    if (std::none_of(updated.begin(), updated.end(), inPattern)) {
        auto legacy = notesForSequenceEdit(pattern);
        if (legacy.size() > 65536) return true;
        for (auto& note : legacy) {
            note.pattern = pattern;
            note.id = nextId++;
            updated.push_back(note);
        }
    }
    bool changed = false;
    if (tool == gridVelocityTool) {
        int first = end, last = 0;
        for (const auto& note : updated) {
            if (!target(note)) continue;
            first = std::min(first, onset(note));
            last = std::max(last, onset(note));
        }
        for (auto& note : updated) {
            if (!target(note)) continue;
            int velocity = gridVelocityA;
            if (gridVelocityMode == 1) velocity = (note.velocity * gridVelocityA + 50) / 100;
            if (gridVelocityMode == 2 && last > first) {
                const int64_t elapsed = onset(note) - first;
                const int64_t span = last - first;
                velocity = int((gridVelocityA * (span - elapsed) + gridVelocityB * elapsed + span / 2) / span);
            }
            velocity = std::clamp(velocity, 1, 127);
            changed |= velocity != note.velocity;
            note.velocity = velocity;
        }
    } else {
        // Group chord notes with the same onset so they share the next boundary.
        std::array<std::vector<int>, 128> onsets;
        for (const auto& note : updated)
            if (inPattern(note) && onset(note) < end)
                onsets[size_t(note.lane)].push_back(onset(note));
        for (auto& lane : onsets) std::sort(lane.begin(), lane.end());
        for (auto& note : updated) {
            if (!target(note)) continue;
            const auto& lane = onsets[size_t(note.lane)];
            const int start = onset(note);
            const auto next = std::upper_bound(lane.begin(), lane.end(), start);
            const int duration = (next == lane.end() ? end : *next) - start;
            const int previous = note.durationMicro > 0 ? note.durationMicro : note.length * microticksPerGridTick;
            if (duration < midi_grid::minimumNoteMicroticks || duration == previous) continue;
            note.durationMicro = duration;
            note.length = (duration + microticksPerGridTick - 1) / microticksPerGridTick;
            changed = true;
        }
    }
    if (changed) {
        editor.checkpoint();
        editor.nextId = nextId;
        editor.notes = std::move(updated);
        publishMidi();
    }
    return true;
}

void OpenSamplApp::drawGridEditTool(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    card(g, {12.f, 47.f, 296.f, 158.f});
    const auto label = [&](const juce::String& value, int x, int y, int width, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, width, 23, juce::Justification::centred, 1);
    };
    const auto field = [&](int column, const juce::String& name, const juce::String& value) {
        const int x = 21 + column * 93;
        label(name, x, 98, 92, 10.f, muted);
        label(value, x, 124, 92, 15.f, ink);
    };
    const bool range = gridEditTool == gridRangeTool;
    const bool velocity = gridEditTool == gridVelocityTool;
    const bool pan = gridEditTool == gridPanTool;
    label(range ? "Select Range" : velocity ? "Velocity Shaping" : pan ? "Pan Selected Notes" : "Legato", 12, 5, 296, 19.f, ink);
    if (range) {
        label("Select notes that start within these bars", 20, 61, 280, 12.f, ink);
        field(0, "K1 FIRST BAR", juce::String(gridRangeStart));
        field(1, "K2 LAST BAR", juce::String(gridRangeEnd));
        field(2, "K3 ROWS", gridRangeRowOnly ? "Current row" : "All rows");
    } else {
        int selected = 0;
        bool filtered = false;
        {
            std::lock_guard<std::mutex> lock(editMutex);
            filtered = gridMode.load() && pianoVisiblePads.any();
            for (const auto& note : midiEditor.notes)
                if (note.pattern == gridEditPattern && gridShowsPad(note.lane) && note.selected) ++selected;
        }
        label(selected ? juce::String(selected) + " selected notes" : pan ? "Select some notes first" :
              filtered ? "Notes on shown pads" : "All notes in sequence",
              20, 61, 280, 13.f, ink);
        if (pan) {
            field(0, "K1 / WHEEL", gridPan == 0 ? juce::String("Center") :
                juce::String(gridPan < 0 ? "L " : "R ") + juce::String(std::abs(gridPan)));
        } else if (velocity) {
            field(0, "K1 MODE", velocityModes[gridVelocityMode]);
            field(1, gridVelocityMode == 2 ? "K2 START" : "K2 AMOUNT",
                  juce::String(gridVelocityA) + (gridVelocityMode == 1 ? "%" : ""));
            if (gridVelocityMode == 2) field(2, "K3 END", juce::String(gridVelocityB));
        } else {
            label("Fit each note to the next hit on its lane", 20, 100, 280, 12.f, ink);
            label("Final notes reach the end of the sequence", 20, 124, 280, 12.f, muted);
        }
    }
    if (range) label("WHEEL FIRST  /  SHIFT+WHEEL LAST", 20, 147, 280, 9.f, muted);
    label("B1 CANCEL", 17, 170, 110, 11.f, muted);
    label(range ? "B3 SELECT" : "B3 APPLY", 193, 170, 110, 11.f, accent);
}


void OpenSamplApp::openPianoRoll() {
    gridSelecting.store(false);
    gridMode.store(1);
    page.store(2);
}

void OpenSamplApp::focusPianoRoll(bool keepTime) {
    std::lock_guard<std::mutex> lock(editMutex);
    prunePianoPadSelection();
    const int pattern = activePattern.load(), barTicks = sequenceBarTicks(pattern) / 16;
    const int windowLength = 16 * gridZoom.load();
    const int windowStart = gridCursor.load() / windowLength * windowLength;
    const int windowEnd = windowStart + windowLength;
    const auto shown = [&](const auto& note) { return note.pattern == pattern && gridShowsPad(note.lane); };
    const auto onPage = [&](const auto& note) {
        const int start = onset(note);
        const int length = note.durationMicro > 0 ? note.durationMicro : note.length * microticksPerGridTick;
        return shown(note) && start < windowEnd * microticksPerGridTick &&
            start + length > windowStart * microticksPerGridTick;
    };
    const bool focusCurrentPage = keepTime && std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(), onPage);
    int first = std::numeric_limits<int>::max();
    for (const auto& note : midiEditor.notes)
        if (focusCurrentPage ? onPage(note) : shown(note)) first = std::min(first, note.start);
    if (first == std::numeric_limits<int>::max()) return;
    const int end = (first / barTicks + 1) * barTicks;
    std::array<int, 128> counts {};
    int firstPitch = -1;
    int bestStart = first;
    for (const auto& note : midiEditor.notes) {
        if (focusCurrentPage ? !onPage(note) : !shown(note) || note.start >= end) continue;
        ++counts[size_t(note.pitch)];
        if (firstPitch < 0 || note.start < bestStart) {
            firstPitch = note.pitch;
            bestStart = note.start;
        }
    }
    const int rows = std::clamp(gridVisibleRows.load(), 1, 128);
    int score = -1, bestTop = rows - 1;
    for (int top = rows - 1; top < 128; ++top) {
        const int bottom = top - rows + 1;
        int candidate = 0;
        for (int pitch = bottom; pitch <= top; ++pitch) candidate += counts[size_t(pitch)];
        if (candidate > score || (candidate == score &&
            std::abs(top - rows / 2 - firstPitch) < std::abs(bestTop - rows / 2 - firstPitch))) {
            bestTop = top;
            score = candidate;
        }
    }
    int focus = std::clamp(firstPitch, bestTop - rows + 1, bestTop);
    for (int pitch = bestTop - rows + 1; pitch <= bestTop; ++pitch)
        if (counts[size_t(pitch)] > counts[size_t(focus)]) focus = pitch;
    if (!keepTime) gridCursor.store(first);
    gridPitchTop.store(bestTop);
    gridRow.store(bestTop - focus);
    gridSelecting.store(false);
}
