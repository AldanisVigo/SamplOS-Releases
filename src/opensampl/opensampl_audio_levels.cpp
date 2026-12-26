// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"
#include "opensampl/harmony_progressions.h"

namespace harmony = opensampl_harmony;
using harmony::selectedProgression;
using opensampl_scales::levelScales;
using opensampl_scales::levelPitchOffset;
using opensampl_scales::levelScaleSemitone;

void OpenSamplApp::scheduleLevelGesture(const LevelGesture& gesture, int maxGrid,
                                       bool firstRepeat) {
    levelAudioGestures.fetch_add(1, std::memory_order_relaxed);
    const int mode = gesture.mode;
    const int key = std::clamp(gesture.key, 0, 15);
    const int velocity = std::clamp(gesture.velocity, 1, 127);
    const float tempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence());
    const double quarterFrames = double(audio_rate) * 60.0 / double(tempo);
    const int root = levelsRoot.load(std::memory_order_relaxed);
    // Keep the next free slot and only visit pending hits in the callback.
    bool firstStrike = true;
    bool firstMidiTone = true;
    auto schedule = [&](double frames, int pitch, int vel, int duration) {
        const uint64_t free = ~levelHitMask;
        if (!free) return;
        const size_t index = size_t(__builtin_ctzll(free));
        auto& hit = levelHits[index];
        hit = {frames, pitch, std::clamp(vel,1,127), duration, firstStrike && mode != 3 && mode != 4 && mode != 5, mode == 6, mode == 5, mode == 6 ? key : -1};
        hit.physicalKey = key;
        hit.followPad = mode == 0 || mode == 1;
        hit.pitchedPad = mode == 0 || mode == 3;
        hit.quantizeOffset = int(std::lround(frames * 1024.0 / quarterFrames));
        hit.maxGrid = maxGrid;
        hit.firstRepeat = firstRepeat;
        hit.mode = mode;
        hit.press = gesture.press ? gesture.press : levelsPadPress[size_t(key)].load(std::memory_order_relaxed);
        hit.delayed = frames > 0.0;
        hit.firstTone = firstMidiTone && !hit.delayed;
        if (hit.firstTone) firstMidiTone = false;
        hit.repeating = firstRepeat || maxGrid < midi_grid::microticks_per_bar;
        levelHitMask |= uint64_t(1) << index;
        firstStrike = false;
    };
    static constexpr int chords[][4] = {
        {0,4,7,-1},{0,3,7,-1},{0,4,7,11},{0,3,7,10},
        {0,5,7,-1},{0,4,7,9},{0,3,6,-1},{0,4,8,-1},
        {0,7,12,-1},{0,3,7,12},{0,4,7,12},{0,5,9,-1},
        {0,3,6,9},{0,4,7,10},{0,3,7,11},{0,5,7,10}
    };
    if (mode == 0) {
        const auto& scale = levelScales[levelsPitchScale.load(std::memory_order_relaxed)];
        schedule(0, 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelPitchOffset(scale, key),
                 fullLevelEnabled.load(std::memory_order_relaxed) ? 127 : velocity, -1);
    }
    else if (mode == 1) schedule(0, 60, 8 + key * 119 / 15, -1);
    else if (mode == 2) {
        // Ratchet is a momentary roll. The per-frame audio scheduler below
        // generates hits only while the physical pad remains held.
    } else if (mode == 3) {
        schedule(0, 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelScaleSemitone(levelsScale.load(std::memory_order_relaxed), key),velocity,-1);
    } else if (mode == 4) {
        for (int n=0;n<4;++n) if (chords[key][n]>=0)
            schedule(0,60+root+12 * levelsOctave.load(std::memory_order_relaxed)+chords[key][n],velocity,-1);
    } else if (mode == 5) {
        // Pads 1–8 are the supplied chords. Pads 9–16 raise each chord's root.
        const auto& progression = selectedProgression(
            progressionGenre.load(std::memory_order_relaxed),
            progressionIndex.load(std::memory_order_relaxed));
        const int slot = key % 8;
        if (slot >= progression.count) return;
        const auto& chord = harmony::chords[progression.chords[slot]];
        std::array<int, 6> intervals {};
        std::copy_n(chord.intervals, chord.count, intervals.begin());
        if (key >= 8) {
            intervals[0] += 12;
            for (int i = 1; i < chord.count && intervals[i - 1] > intervals[i]; ++i)
                std::swap(intervals[i - 1], intervals[i]);
        }
        int chordRoot = 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + chord.root;
        while (chordRoot + intervals[chord.count - 1] > 127) chordRoot -= 12;

        const double strumFrames = double(audio_rate) * 0.180 *
            double(std::clamp(gesture.strum, 0, 127)) / 127.0;
        const bool down = progressionStrumDown.load(std::memory_order_relaxed);
        for (int tone = 0; tone < chord.count; ++tone) {
            const int order = down ? chord.count - 1 - tone : tone;
            schedule(strumFrames * double(order) / double(chord.count - 1),
                     chordRoot + intervals[tone], velocity, -1);
        }
    } else if (mode == 6) {
        // Sixteen distinct one-bar rhythmic masks, including straight,
        // offbeat, syncopated, and fills. Pad selection changes the mask.
        static constexpr unsigned masks[16] = {
            0x1111,0x5555,0xffff,0xaaaa,0x9249,0x2492,0x3333,0xcccc,
            0x8888,0x2222,0x4924,0x8421,0x0f0f,0xf0f0,0x5a5a,0xf777
        };
        for (int step=0;step<16;++step) if (masks[key] & (1u<<step))
            schedule(quarterFrames*double(step)/4.0,60,velocity,128);
        levelLoopKey = key;
        levelLoopFrames = quarterFrames * 4.0;
    }
}

void OpenSamplApp::drainLevelGestures() {
    unsigned gestureRead = levelGestureRead.load(std::memory_order_relaxed);
    const unsigned gestureEnd = levelGestureWrite.load(std::memory_order_acquire);
    while (gestureRead != gestureEnd) {
        const LevelGesture gesture = levelGestures[gestureRead % levelGestureCapacity];
        ++gestureRead;
        levelGestureRead.store(gestureRead, std::memory_order_release);
        // A released pattern pad must not queue a bar of future strikes.
        if (gesture.mode == 6 && levelsHeldPattern.load(std::memory_order_acquire) != gesture.key) continue;
        scheduleLevelGesture(gesture);
    }
}
