// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/harmony_progressions.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>
#include "opensampl/opensampl_page_frame.h"

using opensampl_scales::levelScales;
using opensampl_scales::levelPitchOffset;
using opensampl_scales::levelScaleSemitone;
namespace harmony = opensampl_harmony;
using harmony::selectedProgression;

void OpenSamplApp::drawLevelsPage(const PageFrame& frame) {
    const auto& paint = frame.paint;
    const int repeatSelection = frame.repeatSelection;
    const auto panel = paint.panel;
    const auto fg = paint.fg;
    const auto dim = paint.dim;
    const auto accent = paint.accent;
    const auto blue = paint.blue;
    static const char* modes[] = {"PITCH", "VELOCITY", "RATCHET", "SCALES", "CHORDS", "PROGRESSIONS", "PATTERNS", "ARPEGGIATOR"};
    static const char* roots[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    static constexpr int ratchets[] = {1,2,3,4,6,8,12,16,24,32,4,8,12,16,24,32};
    static const char* chordNames[] = {"MAJ","MIN","MAJ7","MIN7","SUS4","6","DIM","AUG", "5TH","MIN8","MAJ8","SUS2","DIM7","DOM7","M/M7","M7S4"};
    static const char* patternNames[] = {"1/4","1/8","1/16","OFF","TRAP","SYNC","DBL","ALT", "SPARSE","BACK","BOUNCE","FILL","ROLL","REV","SWING","BUSY"};
    const int mode = std::clamp(levelsMode.load(), 0, levelsModeCount - 1);
    const bool arpScreen = mode == levelsArpMode;
    const int source = std::clamp(levelsSourcePad.load(), 0, 127);
    const int root = std::clamp(levelsRoot.load(),0,11);
    const bool isMinor = levelsMinor.load();
    const auto& selectedScale = levelScales[mode == 0 ? levelsPitchScale.load() : levelsScale.load()];
    const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
    paint.text("16 LEVELS / " + juce::String(modes[mode]), 9, 68, 302, 15, 12, accent);
    const int genre = progressionGenre.load(), progressionEntry = progressionIndex.load();
    const auto& progression = selectedProgression(genre, progressionEntry);
    const auto& category = harmony::genres[genre];
    paint.text(mode == 5
             ? juce::String(progression.name) + "  |  " + category.name + "  " +
               juce::String(progressionEntry + 1) + "/" + juce::String(category.count) +
               "  KEY " + roots[root]
             : (mode == 0 || mode == 3 || arpScreen)
                ? juce::String(roots[root]) + "  /  " + selectedScale.name
             : instrument
                ? instrumentDisplayName(*instrument) + "   /   SEQ " + juce::String(activePattern.load() + 1)
                : "SOURCE " + juce::String(source % 16 + 1) + "  BANK " + juce::String::charToString(juce::juce_wchar('A' + source / 16)) +
               "    K1 KEY " + juce::String(roots[root]) + "   K2 " + juce::String(mode == 3 ? selectedScale.name : (isMinor ? "MIN" : "MAJ")),
         9, 83, 302, 11, mode == 3 ? 11 : 8, fg);
    if (mode == 0 || mode == 3 || mode == 4 || mode == 5 || arpScreen) paint.text("OCTAVE " + juce::String(levelsOctave.load() >= 0 ? "+" : "") + juce::String(levelsOctave.load()), 245, 68, 66, 15, 9, accent, juce::Justification::centredRight);
    // Standard MPC 4x4 arrangement: pad 1 at bottom-left, pad 16 at top-right.
    // Each square describes its audible action, not just the pad number.
    constexpr int gridX = 10, gridY = 96, cellW = 73, cellH = 25, gapX = 5, gapY = 4;
    for (int i = 0; i < 16; ++i) {
        const int col = i % 4, row = 3 - i / 4;
        const int x = gridX + col * (cellW + gapX), y = gridY + row * (cellH + gapY);
        const bool hasChord = mode != 5 || i % 8 < progression.count;
        const bool selected = hasChord && i == levelsLastPad.load();
        paint.box(x, y, cellW, cellH, selected ? juce::Colour(0xff61242d) :
            hasChord ? panel : juce::Colour(0xff1b2027));
        juce::String value;
        if (mode == 0) {
            const int offset = levelPitchOffset(selectedScale, i);
            value = offset == 0 ? "ROOT" : (offset > 0 ? "+" : "") + juce::String(offset) + " ST";
        } else if (mode == 1) value = juce::String(8 + i * 119 / 15);
        else if (mode == 2) value = juce::String(ratchets[i]) + " HITS";
        else if (mode == 3 || arpScreen) {
            const int absolute = std::clamp(60 + root + 12 * levelsOctave.load() +
                                            levelScaleSemitone(levelsScale.load(), i), 0, 127);
            value = juce::String(roots[absolute % 12]) + juce::String(absolute / 12 - 1) + (i == 0 ? " ROOT" : "");
        } else if (mode == 4) value = chordNames[i];
        else if (mode == 5) {
            const int chordIndex = i % 8;
            if (chordIndex < progression.count) {
                const auto& chord = harmony::chords[progression.chords[chordIndex]];
                value = root == 0 ? juce::String(chord.reference) :
                    juce::String(roots[(root + chord.root) % 12]) + chord.suffix;
                if (i >= 8) value += " INV";
            } else value = "-";
        }
        else value = patternNames[i];
        paint.text(juce::String(i + 1), x+3, y+1, 19, 10, 8, selected ? accent : dim);
        paint.text(value, x+3, y+10, cellW-6, 13, 9, selected ? juce::Colours::white :
             hasChord ? fg : dim, juce::Justification::centred);
    }
    // Pad grid ends at y=208; reserve the clear row beneath it for status.
    // No diagnostic counters on this performance screen.
    paint.text(mode == 5 ? "B1 STRUM " + juce::String(progressionStrumDown.load() ? "DOWN" : "UP") +
                      "  |  FADER " + juce::String(progressionStrum.load() * 100 / 127) + "%  |  WHEEL / +/- BROWSE"
                   : arpScreen ? "HOLD PADS   |   WHEEL: RATE 1/" +
                       juce::String(repeatIsTriplet(repeatSelection) ? repeatSelection * 2 / 3 : repeatSelection) +
                       (repeatIsTriplet(repeatSelection) ? "T" : "")
                   : mode == 3 ? "WHEEL: SCALE   |   SHIFT + WHEEL: KEY"
                   : (mode == 6 ? "HOLD PAD: LOOP PATTERN" : "PLAY PADS: PERFORM / RECORD TO PIANO ROLL"),
         9, 214, 302, 11, 8, blue, juce::Justification::centred);
}
