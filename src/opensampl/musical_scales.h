// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <array>
#include <algorithm>

namespace opensampl_scales {
// Shared scale definitions for audio scheduling and the 16 Levels display.
struct LevelScale { const char* name; int count; int semitones[12]; };
inline constexpr LevelScale levelScales[] = {
    {"Major",7,{0,2,4,5,7,9,11}}, {"Natural Minor",7,{0,2,3,5,7,8,10}},
    {"Pentatonic Major",5,{0,2,4,7,9}}, {"Pentatonic Minor",5,{0,3,5,7,10}},
    {"MAJ BLUES",6,{0,2,3,4,7,9}}, {"Blues",6,{0,3,5,6,7,10}},
    {"Dorian",7,{0,2,3,5,7,9,10}}, {"Phrygian",7,{0,1,3,5,7,8,10}},
    {"Lydian",7,{0,2,4,6,7,9,11}}, {"Mixolydian",7,{0,2,4,5,7,9,10}},
    {"Locrian",7,{0,1,3,5,6,8,10}}, {"Harmonic Minor",7,{0,2,3,5,7,8,11}},
    {"MEL MIN",7,{0,2,3,5,7,9,11}}, {"Whole Tone",6,{0,2,4,6,8,10}},
    {"Chromatic",12,{0,1,2,3,4,5,6,7,8,9,10,11}},
    {"DIM W-H",8,{0,2,3,5,6,8,9,11}}, {"DIM H-W",8,{0,1,3,4,6,7,9,10}},
    {"AUGMENTED",6,{0,3,4,7,8,11}}, {"Flamenco",7,{0,1,4,5,7,8,10}},
    {"Hungarian Gypsy",7,{0,2,3,6,7,8,11}}, {"Gypsy",7,{0,1,4,5,7,8,11}},
    {"Persian",7,{0,1,4,5,6,8,11}}, {"HIRAJOSHI",5,{0,2,3,7,8}},
    {"IN SEN",5,{0,1,5,7,10}}, {"IWATO",5,{0,1,5,6,10}},
    {"JAPANESE",5,{0,2,5,7,9}}, {"BEBOP DOM",8,{0,2,4,5,7,9,10,11}},
    {"Major Bebop",8,{0,2,4,5,7,8,9,11}}, {"BEBOP MIN",8,{0,2,3,4,5,7,9,10}},
    {"Aeolian",7,{0,2,3,5,7,8,10}}
};
inline constexpr int levelScaleCount = int(sizeof(levelScales)/sizeof(levelScales[0]));
// Keep the original table IDs for older projects and expose the curated list
// independently. Aeolian intentionally shares Natural Minor's intervals.
inline constexpr std::array<int, 19> selectableLevelScales {
    14, 0, 1, 11, 2, 3, 6, 7, 8, 9, 29, 10, 5, 18, 20, 19, 21, 27, 13
};

inline int levelScaleSemitone(int scaleIndex, int padIndex) {
    const auto& scale = levelScales[std::clamp(scaleIndex, 0, levelScaleCount - 1)];
    const int degree = std::clamp(padIndex, 0, 15);
    return (degree / scale.count) * 12 + scale.semitones[degree % scale.count];
}
inline int levelPitchOffset(const LevelScale& scale, int pad) {
    // Pitch is centered on Pad 4. Negative degrees come from the octave below.
    const int degree = pad - 3;
    const int index = (degree % scale.count + scale.count) % scale.count;
    return (degree - index) / scale.count * 12 + scale.semitones[index];
}
}
