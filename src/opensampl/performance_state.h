// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/midi_grid.h"
#include <cstdint>

namespace opensampl {

struct PerformanceState {
    static constexpr int levelsArpMode = 7;
    static constexpr int levelsModeCount = levelsArpMode + 1;

    std::atomic<int> levelsMode {0}; // 0 pitch, 1 velocity, 2 ratchet, 3 scales, 4 chords, 5 progressions, 6 patterns

    int levelsReturnPage = 0, levelsReturnInstrumentPage = 0; // Surface thread only.
    std::atomic<bool> levelsFromArranger {false}; // Keep Arranger audio active while 16 Levels is open.

    // Single producer (surface) / single consumer (audio) fixed-size gesture queue.
    // The producer writes payload before publishing the write index (release).
    struct LevelGesture { int mode = 0, key = 0, velocity = 100, strum = 0; unsigned press = 0; };
    static constexpr unsigned levelGestureCapacity = 256;
    std::array<LevelGesture, levelGestureCapacity> levelGestures {};
    std::atomic<unsigned> levelGestureWrite {0}, levelGestureRead {0};
    std::atomic<unsigned> levelGestureOverflow {0};
    // Diagnostic counters: UI pad press -> audio callback -> audible voice allocation.
    std::atomic<unsigned> levelPadEvents {0}, levelAudioGestures {0}, levelVoiceStarts {0}, levelMissingSamples {0};
    std::atomic<int> levelAudioOwner {0};
    struct LevelHit { double frames = 0; int pitch = 60, velocity = 100, duration = 256; bool direct = false, pattern = false, progression = false; int patternKey = -1, physicalKey = -1; int quantizeOffset = 0, maxGrid = midi_grid::microticks_per_bar; bool followPad = false, firstRepeat = false, pitchedPad = false; int mode = -1; bool delayed = false, firstTone = false, repeating = false; unsigned press = 0; };
    uint64_t levelHitMask = 0;
    std::array<LevelHit, 64> levelHits {}; // audio thread, bounded and allocation-free
    struct LevelRecordedHit {
        int pad, pitch, velocity, microtick, pattern, duration;
        uint64_t clipId;
        bool resize = false;
        uint64_t renderTick = 0;
        unsigned stopGeneration = 0;
    };
    static constexpr unsigned levelRecordCapacity = 2048;
    std::array<LevelRecordedHit, levelRecordCapacity> levelRecorded {};
    std::atomic<unsigned> levelRecordWrite {0}, levelRecordRead {0};
    std::atomic<int> levelsRoot {0}; // 0-11 chromatic root, adjusted by K1
    std::atomic<bool> levelsMinor {false}; // legacy major/minor choice for other modes
    std::atomic<int> levelsScale {0}; // K2 in Scales mode: shared scale library index
    std::atomic<int> levelsPitchScale {14}; // Chromatic keeps the original Pitch layout.

    std::atomic<int> progressionGenre {0};
    std::atomic<int> progressionIndex {0}; // index within the active genre
    std::atomic<bool> progressionStrumDown {false};
    std::atomic<int> progressionStrum {0}; // Fader: 0 = simultaneous, 127 = maximum upward strum
    std::atomic<int> levelsOctave {0}; // K3 in Scales and Progressions modes: -3 to +3 octaves, default 0
    // Per-pad held state enables polyphonic note repeat in 16 Levels.
    std::array<std::atomic<bool>, 16> levelsPadHeld {};
    std::array<std::atomic<unsigned>, 16> levelsPadPress {};
    std::array<std::atomic<int>, 16> levelsPadVelocity {};
    std::array<double, 16> levelsRepeatFramesLeft {}; // audio thread only
    std::array<bool, 16> levelsRepeatArmed {}; // audio thread only
    std::atomic<int> levelsHeldRatchet {-1}; // momentary roll, -1 when released
    std::atomic<int> levelsRatchetVelocity {100};
    // Free-running Ratchet clocks for stopped audition and Ratchet alone.
    std::array<double, 16> ratchetPadFramesLeft {}; // audio thread only
    std::array<bool, 16> ratchetPadArmed {}; // audio thread only
    std::atomic<int> levelsHeldPattern {-1}; // -1 stops held pattern playback
    int levelLoopKey = -1; // audio thread
    double levelLoopFrames = 0.0; // audio thread
};

} // namespace opensampl
