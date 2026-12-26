// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/playlist.h"
#include "opensampl/arranger_routing.h"
#include <juce_core/juce_core.h>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace opensampl {

struct ArrangementState {
    static constexpr int arrangerTrackCount = 32;

    bool arrangerAudioSelection = false;
    bool arrangerMultiCopyOpen = false;
    uint64_t arrangerMultiCopyFocus = 0;
    std::vector<uint64_t> arrangerMultiCopyClips;
    juce::String arrangerMultiCopyStatus;

    // Playlist edits occur on the UI/service thread. The audio callback only
    // reads immutable snapshots; never lock or allocate in render().
    opensampl_playlist::Playlist playlist;
    // Immutable downsampled audio peaks. Built only by service(), never draw()/render().
    struct WaveformPreview { std::vector<float> peaks; int sampleRate=48000; int64_t frames=0; };
    using WaveformPreviews = std::map<std::string, WaveformPreview>;
    std::shared_ptr<const WaveformPreviews> waveformPreviews = std::make_shared<const WaveformPreviews>();
    std::shared_ptr<const std::vector<opensampl_playlist::Clip>> waveformPlaylistSeen;
    std::shared_ptr<const opensampl_playlist::PlaybackIndex> playlistPlayback =
        std::make_shared<const opensampl_playlist::PlaybackIndex>();

    std::atomic<bool> playlistMode {false};
    // Grid audition is a listening preference, independent of Arranger recording.
    std::atomic<bool> sequenceArrangerMonitor {false};

    bool sequenceArrangerWasActive = false; // audio thread only
    std::atomic<int> playlistCursorBar {0};
    std::atomic<bool> arrangerLoopEnabled {false};

    std::atomic<int> arrangerLoopStartBar {0}; // zero-based start; end is exclusive
    std::atomic<int> arrangerLoopBars {8};
    bool arrangerLoopSelectEnd = false;
    std::atomic<bool> arrangerLoopEditing {false};
    std::atomic<bool> arrangerFollowPlayhead {true};
    int arrangerFollowK2Last = -1;
    std::atomic<int> playlistTrack {0};
    std::atomic<int> playlistPixelsPerBar {33}; // SHIFT+fader: horizontal arranger zoom
    std::atomic<int> playlistVisibleTracks {4}; // fader: 2, 4, 6 or 8 arranger lanes
    // Song editor track designations (not yet persisted or rendered by arrangement engine).
    static constexpr int timelineTrackCount = arrangerTrackCount + 2;
    static constexpr int flexibleTrack = 3;
    static constexpr int mixerAutomationSlot = 20;
    enum MixerAutomation { Volume, Pan, Mute, Solo };

    bool mixerAutomationTake = false;
    std::array<std::atomic<int>, arrangerTrackCount> playlistTrackTypes {};
    std::array<std::atomic<int>, arrangerTrackCount> playlistTrackColors {}; // palette index, persisted in project
    // Folder membership affects timeline visibility; mixer routing stays independent.
    std::array<std::atomic<int>, arrangerTrackCount> arrangerFolderGroups {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerFolderCollapsed {};

    std::array<std::atomic<float>, arrangerTrackCount> arrangerGain {}, arrangerPan {}, arrangerPeakL {}, arrangerPeakR {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerMuted {}, arrangerSolo {};

    UsbStems usbTracks {}; // audio thread only
    bool usbTracksActive = false;
    unsigned typedUsbFrame = 0;

    std::array<std::atomic<int>, arrangerTrackCount> arrangerTrackOutput {};
    std::array<std::array<std::atomic<float>, opensampl_routing::returns>,
               arrangerTrackCount + opensampl_routing::subs> arrangerSends {};
    std::array<std::atomic<float>, opensampl_routing::buses> arrangerBusGain {}, arrangerBusPan {}, arrangerBusPeakL {}, arrangerBusPeakR {};
    std::array<std::atomic<bool>, opensampl_routing::buses> arrangerBusMute {}, arrangerBusSolo {};
    bool arrangerRoutingOpen = false, arrangerMidiRoutingOpen = false, arrangerMidiInputOpen = false;
    std::array<std::atomic<int>, arrangerTrackCount> arrangerTrackMidi {}, arrangerTrackMidiInput {}, arrangerTrackMidiSource {};
    std::array<std::atomic<bool>, arrangerTrackCount> arrangerTrackMidiArmed {};

    std::atomic<bool> playlistTrackTypeEditing {false};
    std::atomic<int> playlistTypeChoice {0};
    std::atomic<uint64_t> playlistSelected {0};
    std::optional<opensampl_playlist::Clip> pendingArrangerPlacement;

    std::atomic<bool> playlistMoving {false};
    std::atomic<bool> playlistLoopEditing {false};
    bool arrangerCutTool = false;
    bool arrangerStretchTool = false;
    juce::String cutStatus;

    std::atomic<int> playlistFineOffset {0};
};

} // namespace opensampl
