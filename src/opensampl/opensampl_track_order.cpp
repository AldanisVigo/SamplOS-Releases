// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

namespace {
template<typename T>
void exchangeTrackValue(std::atomic<T>& a, std::atomic<T>& b) {
    a.store(b.exchange(a.load()));
}

template<typename T, size_t N>
void exchangeTrackValue(std::array<T, N>& a, std::array<T, N>& b) {
    for (size_t i = 0; i < N; ++i) exchangeTrackValue(a[i], b[i]);
}
}

int OpenSamplApp::arrangerFolderAnchor(int track) const {
    if (track < 0 || track >= arrangerTrackCount) return track;
    const int group = arrangerFolderGroups[size_t(track)].load();
    if (!group) return track;
    for (int row = 0; row < arrangerTrackCount; ++row)
        if (arrangerFolderGroups[size_t(row)].load() == group) return row;
    return track;
}

std::vector<int> OpenSamplApp::arrangerTimelineRows(bool studio) const {
    std::vector<int> rows;
    rows.reserve(timelineTrackCount);
    for (int track = 0; track < timelineTrackCount; ++track) {
        if (studio || track >= arrangerTrackCount) { rows.push_back(track); continue; }
        const int group = arrangerFolderGroups[size_t(track)].load();
        if (!group) { rows.push_back(track); continue; }
        if (arrangerFolderAnchor(track) != track) continue;
        rows.push_back(track);
        if (!arrangerFolderCollapsed[size_t(group - 1)].load())
            for (int child = track + 1; child < arrangerTrackCount; ++child)
                if (arrangerFolderGroups[size_t(child)].load() == group) rows.push_back(child);
    }
    return rows;
}

int OpenSamplApp::arrangerTimelineRowIndex(const std::vector<int>& rows, int track) const {
    auto it = std::find(rows.begin(), rows.end(), track);
    if (it == rows.end()) it = std::find(rows.begin(), rows.end(), arrangerFolderAnchor(track));
    return it == rows.end() ? 0 : int(it - rows.begin());
}

bool OpenSamplApp::toggleArrangerFolder() {
    const int track = playlistTrack.load();
    if (track < 0 || track >= arrangerTrackCount) return false;
    const int group = arrangerFolderGroups[size_t(track)].load();
    if (!group) return false;
    auto& collapsed = arrangerFolderCollapsed[size_t(group - 1)];
    const bool folding = !collapsed.load();
    collapsed.store(folding);
    if (folding) {
        playlistTrack.store(arrangerFolderAnchor(track));
        playlistSelected.store(0);
        selectedInsertAutomationClip = 0;
        playlistMoving.store(false);
        arrangerAudioSelection = false;
    }
    cutStatus = folding ? "FOLDER COLLAPSED" : "FOLDER EXPANDED";
    return true;
}

bool OpenSamplApp::canDeleteArrangerTrack() const {
    return !playing.load() && !editTakeActive() && !storageActivityInProgress();
}

void OpenSamplApp::resetArrangerTrackInserts(size_t target) {
    for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
        arrangerChannelFxType[target][fx].store(0);
        arrangerChannelFxAmount[target][fx].store(.5f);
        arrangerChannelFxMix[target][fx].store(1.f);
        arrangerChannelFxBypass[target][fx].store(false);
        for (auto& x : arrangerCompressorParams[target][fx]) x.store(.5f);
        for (auto& x : arrangerTimeFxParams[target][fx]) x.store(.5f);
        for (auto& x : arrangerAdvancedParams[target][fx]) x.store(0.f);
        for (size_t p = 0; p < opensampl_pitch::defaultControls.size(); ++p)
            arrangerPitchParams[target][fx][p].store(opensampl_pitch::defaultControls[p]);
        constexpr std::array<float, 6> frequencies {80.f, 220.f, 600.f, 1700.f, 4700.f, 12000.f};
        auto& eq = arrangerEq6Params[target][fx];
        for (size_t band = 0; band < frequencies.size(); ++band) {
            eq[band * 3].store(std::log(frequencies[band] / 30.f) / std::log(600.f));
            eq[band * 3 + 1].store(.5f);
            eq[band * 3 + 2].store(.4f);
        }
        eq[18].store(0.f);
        eq[19].store(0.f);
    }
}

bool OpenSamplApp::moveArrangerTrack(int from, int to, bool deleteSource) {
    if (from < 0 || from >= arrangerTrackCount || to < 0 || to >= arrangerTrackCount ||
        (!deleteSource && from == to) || playing.load() || editTakeActive() ||
        (deleteSource && (!canDeleteArrangerTrack() || to != arrangerTrackCount - 1))) return false;
    const auto remap = [from, to](int row) {
        if (row == from) return to;
        if (from < to && row > from && row <= to) return row - 1;
        if (to < from && row >= to && row < from) return row + 1;
        return row;
    };

    auto updated = playlist;
    if (deleteSource) updated.eraseMatching([from](const auto& clip) { return clip.track == from; });
    for (const auto& clip : playlist.clips()) {
        if (deleteSource && clip.track == from) continue;
        const int row = remap(clip.track);
        if (row != clip.track && !updated.move(clip.id, clip.position, row)) return false;
    }

    if (deleteSource) {
        const size_t track = size_t(from);
        playlistTrackTypes[track].store(flexibleTrack);
        playlistTrackColors[track].store(0);
        arrangerFolderGroups[track].store(0);
        arrangerGain[track].store(1.f);
        arrangerPan[track].store(0.f);
        arrangerMuted[track].store(false);
        arrangerSolo[track].store(false);
        arrangerTrackOutput[track].store(0);
        arrangerTrackMidi[track].store(0);
        arrangerTrackMidiInput[track].store(0);
        arrangerTrackMidiSource[track].store(0);
        arrangerTrackMidiArmed[track].store(false);
        for (auto& send : arrangerSends[track]) send.store(0.f);
        resetArrangerTrackInserts(track);
        const auto belongsToTrack = [from](const auto& item) { return item.channel == from; };
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                                                     belongsToTrack), insertAutomationPoints.end());
        insertAutomationClips.erase(std::remove_if(insertAutomationClips.begin(), insertAutomationClips.end(),
                                                    belongsToTrack), insertAutomationClips.end());
        motherDuckyTrackTargets.fetch_and(~(uint32_t(1) << from));
        if (motherDuckySource.load() == duckTrackSourceBase + from) motherDuckySource.store(-1);
        playlistSelected.store(0);
        playlistFineOffset.store(0);
        playlistLoopEditing.store(false);
        arrangerAudioSelection = false;
        selectedInsertAutomationClip = 0;
        selectedAutomationPointTick = -1;
    }

    const int direction = from < to ? 1 : -1;
    for (int row = from; row != to; row += direction) {
        const auto exchange = [&](auto&... states) {
            (exchangeTrackValue(states[size_t(row)], states[size_t(row + direction)]), ...);
        };
        exchange(playlistTrackTypes, playlistTrackColors, arrangerFolderGroups, arrangerGain, arrangerPan,
                 arrangerMuted, arrangerSolo, arrangerTrackOutput, arrangerTrackMidi, arrangerTrackMidiInput, arrangerTrackMidiSource,
                 arrangerTrackMidiArmed, arrangerSends,
                 arrangerChannelFxType, arrangerChannelFxAmount, arrangerChannelFxMix, arrangerChannelFxBypass,
                 arrangerEq6Params, arrangerCompressorParams, arrangerTimeFxParams,
                 arrangerPitchParams, arrangerAdvancedParams);
        arrangerPeakL[size_t(row)].store(0.f);
        arrangerPeakR[size_t(row)].store(0.f);
    }
    arrangerPeakL[size_t(to)].store(0.f);
    arrangerPeakR[size_t(to)].store(0.f);

    const auto duckSource = motherDuckySource.load();
    if (duckSource >= duckTrackSourceBase)
        motherDuckySource.store(duckTrackSourceBase + remap(duckSource - duckTrackSourceBase));
    const auto oldTargets = motherDuckyTrackTargets.load();
    uint32_t newTargets = 0;
    for (int row = 0; row < arrangerTrackCount; ++row)
        if (oldTargets & (uint32_t(1) << row)) newTargets |= uint32_t(1) << remap(row);
    motherDuckyTrackTargets.store(newTargets);

    const auto remapKey = [&](float value) {
        const int key = opensampl_fx::sidechainTrack(value);
        const int moved = remap(key);
        return moved == key ? value : (float(moved) + .5f) / float(arrangerTrackCount);
    };
    for (size_t channel = 0; channel < arrangerAdvancedParams.size(); ++channel)
        for (size_t slot = 0; slot < opensampl_input_fx::inputSlots; ++slot) {
            const int type = channel == 33 ? arrangerInputFxType[slot].load() : arrangerChannelFxType[channel][slot].load();
            if (type == opensampl_fx::arrangerSidechainEffect) {
                auto& key = arrangerAdvancedParams[channel][slot][0];
                key.store(remapKey(key.load()));
            }
        }
    for (auto& point : insertAutomationPoints) {
        point.channel = uint8_t(remap(point.channel));
        if (point.slot < opensampl_input_fx::inputSlots && point.parameter == 2) {
            const auto channel = point.channel == 32 ? 33 : point.channel == 33 ? 32 : point.channel;
            const int type = channel == 33 ? arrangerInputFxType[point.slot].load() : arrangerChannelFxType[channel][point.slot].load();
            if (type == opensampl_fx::arrangerSidechainEffect) point.value = remapKey(point.value);
        }
    }
    for (auto& clip : insertAutomationClips) clip.channel = uint8_t(remap(clip.channel));

    playlist = std::move(updated);
    playlistTrack.store(deleteSource ? from : to);
    arrangerMixerChannel.store(remap(arrangerMixerChannel.load()));
    playlistTypeChoice.store(arrangerTrackType(playlistTrack.load()));
    stopGeneration.fetch_add(1, std::memory_order_release);
    publishPlaylist();
    return true;
}

bool OpenSamplApp::insertCondensedTrack(uint32_t sources, int destination, const juce::File& wav) {
    if (!sources || destination < 0 || destination >= arrangerTrackCount) return false;
    const bool replace = bounceReplaceOriginal.load(std::memory_order_relaxed);
    const auto selected = [sources](int track) {
        return track >= 0 && track < arrangerTrackCount && (sources & (uint32_t(1) << track));
    };
    if (replace ? !selected(destination) : selected(destination) || !unusedArrangerTrack(destination))
        return false;

    auto updated = playlist;
    if (replace) updated.eraseMatching([&](const auto& clip) { return selected(clip.track); });
    opensampl_playlist::Clip rendered;
    rendered.kind = opensampl_playlist::Kind::Audio;
    rendered.track = destination;
    rendered.source = wav.getFullPathName().toStdString();
    rendered.position = bounceStartTick;
    rendered.length = rendered.sourceLength = rendered.loopLength = bounceLengthTicks;
    const auto id = updated.add(std::move(rendered));
    if (!id) return false;

    EditHistoryScope history(*this);
    const size_t source = size_t(__builtin_ctz(sources)), target = size_t(destination);
    const int color = playlistTrackColors[source].load();
    const int output = arrangerTrackOutput[source].load();
    std::array<float, opensampl_routing::returns> sends {};
    for (size_t i = 0; i < sends.size(); ++i) sends[i] = arrangerSends[source][i].load();
    bool solo = false;
    for (uint32_t pending = sources; pending; pending &= pending - 1) {
        const size_t row = size_t(__builtin_ctz(pending));
        solo |= arrangerSolo[row].exchange(false);
        arrangerMuted[row].store(!replace);
        if (!replace) continue;
        playlistTrackTypes[row].store(flexibleTrack);
        playlistTrackColors[row].store(0);
        arrangerFolderGroups[row].store(0);
        arrangerGain[row].store(1.f);
        arrangerPan[row].store(0.f);
        arrangerTrackOutput[row].store(0);
        arrangerTrackMidi[row].store(0);
        arrangerTrackMidiInput[row].store(0);
        arrangerTrackMidiSource[row].store(0);
        arrangerTrackMidiArmed[row].store(false);
        for (auto& send : arrangerSends[row]) send.store(0.f);
        resetArrangerTrackInserts(row);
    }
    if (replace) {
        const auto onSource = [&](const auto& item) { return selected(item.channel); };
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(), onSource),
                                     insertAutomationPoints.end());
        insertAutomationClips.erase(std::remove_if(insertAutomationClips.begin(), insertAutomationClips.end(), onSource),
                                    insertAutomationClips.end());
        motherDuckyTrackTargets.fetch_and(~sources);
        const int key = motherDuckySource.load() - duckTrackSourceBase;
        if (selected(key)) motherDuckySource.store(-1);
    }
    playlistTrackTypes[target].store(2);
    playlistTrackColors[target].store(color);
    arrangerFolderGroups[target].store(0);
    arrangerGain[target].store(1.f);
    arrangerPan[target].store(0.f);
    arrangerMuted[target].store(false);
    arrangerSolo[target].store(solo);
    arrangerTrackOutput[target].store(output);
    arrangerTrackMidi[target].store(0);
    arrangerTrackMidiInput[target].store(0);
    arrangerTrackMidiSource[target].store(0);
    arrangerTrackMidiArmed[target].store(false);
    for (size_t i = 0; i < sends.size(); ++i) arrangerSends[target][i].store(sends[i]);
    resetArrangerTrackInserts(target);

    playlist = std::move(updated);
    playlistSelected.store(id);
    playlistTrack.store(destination);
    playlistCursorBar.store(int(std::min<int64_t>(255, bounceStartTick / projectBarTicks())));
    arrangerMixerOpen.store(false);
    page.store(7);
    publishPlaylist();
    return true;
}
