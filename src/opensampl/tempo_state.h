// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/lyrics_editor.h"
#include <map>
#include <string>

namespace opensampl {

struct TempoState {
    enum class TimingEditor { Closed, Sequence, Marker, Project };
    std::atomic<TimingEditor> timingEditor {TimingEditor::Closed};
    int timingField = 0, draftTempoHundredths = 0, draftMeter = 0, editingMarkerBar = 0;
    bool markerDeleteConfirm = false;
    std::map<int, std::string> arrangerMarkers;
    opensampl_lyrics::Editor markerEditor {24};
    std::array<bool, 16> timingConsumedPads {};
    static constexpr int defaultProjectBpm = 90;
    std::atomic<float> bpm {defaultProjectBpm};
    // Surface-thread tap history. Three taps (two intervals) establish tempo;
    // subsequent taps average up to four recent intervals.
    std::array<std::chrono::steady_clock::time_point, 5> tempoTaps {};
    int tempoTapCount = 0;
    std::array<std::atomic<int>, 128> sequenceBars {}; // per-pattern length, initialized to 1 bar
    int seqK2Last = -1, seqK3Last = -1; // absolute controllers; surface thread only
    int seqK3Remainder = 0;
    std::atomic<bool> metronomeEnabled {true};
    std::atomic<bool> countInEnabled {true};
    std::atomic<bool> sequenceRecordReady {false}; // opens at first sequencer beat
    std::atomic<bool> countInGraceWindow {false}; // final 50 ms of count-in; audio-thread published
    std::atomic<int> countInRemaining {0}; // UI: beats remaining
    int countInBeats = 0; // audio thread only
    double beatFramesLeft = 0.0; // audio thread only
    double clickPhase = 0.0; // audio thread only
    int clickSamplesLeft = 0; // audio thread only
    bool clickAccent = false;
};

} // namespace opensampl
