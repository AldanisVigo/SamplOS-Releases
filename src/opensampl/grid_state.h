// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/midi_grid.h"
#include <bitset>
#include <mutex>

namespace opensampl {

struct GridState {
    struct StepEdit { int pattern, pad, step; uint8_t before, after; };
    std::mutex editMutex;
    midi_grid::Editor midiEditor;
    std::atomic<int> pendingTakeUndo {0}; // -1 undo, +1 redo; service drains repeat queue first
    // Immutable, lock-free audio-thread view of edited notes.
    struct MidiPlayback {
        struct Onset {
            int pair;
            size_t noteIndex;
        };
        std::vector<midi_grid::Note> notes;
        std::array<std::vector<Onset>, 128> byPattern;
    };
    std::shared_ptr<const MidiPlayback> midiPlayback = std::make_shared<const MidiPlayback>();
    std::atomic<int> midiTick {0};
    std::atomic<int> midiAbsoluteTick {0};
    // Monotonic across sequence and Arranger wraps; only advances on scheduled ticks.
    std::atomic<uint64_t> midiRenderTick {0};
    std::array<uint64_t,128> recordedNoteClip {};
    std::array<int,128> recordedNoteId {}; // surface thread: active note per pad
    std::array<int,128> recordedDurationLimit {};
    std::array<uint64_t,128> recordedStartTick {}; // surface thread: monotonic MIDI render clock
    static constexpr int defaultRecordGridTicks = 16; // 1/16 notes
    std::atomic<bool> recordQuantizeEnabled {true}; // independent of grid division
    std::atomic<int> swingPercent {midi_grid::straight_swing};
    std::atomic<int> recordGridTicks {defaultRecordGridTicks}; // mirror of the editor division for the audio thread
    int lastRecordGridTicks = defaultRecordGridTicks; // protected by editMutex

    std::atomic<bool> fullLevelEnabled {false};
    std::array<std::atomic<int>, 128> sequenceSpeedPercent {}; // 50, 100, 200; 0 initializes as 100
    std::atomic<bool> midiHasNotes {false};

    std::atomic<int> gridMode {1}; // 0 drum grid, 1 piano roll
    std::atomic<int> gridLanePage {0}; // 8 lanes per view
    std::atomic<int> gridCursor {0}; // 1/64-note ticks
    static constexpr int gridCutTool = 13, gridDrawTool = 14, gridHumanizeTool = 15,
        gridSelectAllTool = 16, gridRangeTool = 17, gridVelocityTool = 18,
        gridLegatoTool = 19, gridPanTool = 20, gridLengthTool = 21, gridMoveTool = 22, gridToolCount = 23;
    int gridEditPattern = -1, gridEditTool = 0, gridPan = 0;
    int gridRangeStart = 1, gridRangeEnd = 1;
    bool gridRangeRowOnly = false;
    int gridVelocityMode = 0, gridVelocityA = 100, gridVelocityB = 100;

    int gridDrawNoteId = 0;
    int gridHumanizePattern = -1;
    int gridHumanizeTimingMs = 5, gridHumanizeVelocity = 7, gridHumanizeLength = 10;
    uint32_t gridHumanizeSeed = 0;

    std::atomic<int> gridTool {0}; // selected editing operation
    std::atomic<int> gridZoom {16}; // ticks per visible column: 4,8,16,32,64
    int gridK1Last = -1; // absolute K1 position, surface thread only; no jump on first touch
    int gridK1Remainder = 0; // fractional microtick accumulator (denominator 127)
    std::atomic<bool> gridSelecting {false};
    std::atomic<int> gridSelectAnchorTick {0};
    std::atomic<int> gridSelectAnchorRow {0};
    std::atomic<int> gridVisibleRows {8}; // fader vertical zoom: 4, 8 or 16 rows
    std::atomic<int> gridRow {0}; // focused row, 0..7
    bool drumIconPickerOpen = false;
    int drumIconPickerPad = 0, drumIconPickerSequence = 0, drumIconChoice = 0;
    std::array<bool, 16> drumIconConsumedPads {};

    // editMutex protects the Piano Roll view and draft masks. An empty mask shows all pads.
    std::bitset<128> pianoVisiblePads, pianoPadDraft;
    int pianoTargetPad = 0, pianoDraftTarget = 0, pianoDraftBank = 0;
    std::atomic<bool> pianoPadPickerOpen {false};
    std::bitset<16> pianoPickerConsumedPads; // surface thread only

    std::atomic<int> gridPitchTop {63}; // highest visible piano pitch
    std::vector<int> gridSelectionBeforeDrag; // Sorted IDs from before an additive gesture.
};

} // namespace opensampl
