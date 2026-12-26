// SPDX-License-Identifier: AGPL-3.0-only
#include <sys/stat.h>
#include "opensampl/opensampl_app.h"
#include "opensampl/shared_fx_time.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

namespace routing = opensampl_routing;

bool OpenSamplApp::unusedArrangerTrack(int track) const {
    const auto index = size_t(track);
    const int type = playlistTrackTypes[index].load();
    if ((type != flexibleTrack && type != 0) || playlistTrackColors[index].load() != 0 ||
        arrangerGain[index].load() != 1.f || arrangerPan[index].load() != 0.f ||
        arrangerMuted[index].load() || arrangerSolo[index].load() || arrangerTrackOutput[index].load() != 0 ||
        arrangerTrackMidi[index].load() != 0 || arrangerTrackMidiInput[index].load() != 0 ||
        arrangerTrackMidiSource[index].load() != 0 ||
        std::any_of(arrangerSends[index].begin(), arrangerSends[index].end(),
                    [](const auto& value) { return value.load() != 0.f; })) return false;
    if (std::any_of(arrangerChannelFxType[index].begin(), arrangerChannelFxType[index].end(),
                    [](const auto& effect) { return effect.load() != 0; })) return false;
    if (std::any_of(playlist.clips().begin(), playlist.clips().end(),
                    [track](const auto& clip) { return clip.track == track; })) return false;
    if (std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                    [track](const auto& clip) { return clip.channel == track; })) return false;
    if (std::any_of(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                    [track](const auto& point) { return point.channel == track; })) return false;
    return true;
}

int OpenSamplApp::findBounceTrackSpace(int source) const {
    for (int track = source + 1; track < arrangerTrackCount; ++track)
        if (unusedArrangerTrack(track)) return track;
    return -1;
}

bool OpenSamplApp::insertBouncedTrack(int source, const juce::File& wav) {
    const bool replace = bounceReplaceOriginal.load(std::memory_order_relaxed);
    const int dest = replace ? source : source + 1;
    auto updated = playlist;
    for (const auto& clip : playlist.clips()) {
        if (replace && clip.track == source) updated.erase(clip.id);
        else if (!replace && clip.track >= dest && clip.track < bounceEmptyTrack &&
                 !updated.move(clip.id, clip.position, clip.track + 1)) return false;
    }
    opensampl_playlist::Clip rendered;
    rendered.kind = opensampl_playlist::Kind::Audio;
    rendered.track = dest;
    rendered.source = wav.getFullPathName().toStdString();
    rendered.position = bounceStartTick;
    rendered.length = rendered.sourceLength = rendered.loopLength = bounceLengthTicks;
    const uint64_t id = updated.add(std::move(rendered));
    if (!id) return false;

    EditHistoryScope history(*this);
    const auto copyValues = [](auto& values, size_t to, size_t from) {
        for (size_t i = 0; i < values[to].size(); ++i) values[to][i].store(values[from][i].load());
    };
    for (int track = bounceEmptyTrack; track > dest; --track) {
        const size_t to = size_t(track), from = to - 1;
        playlistTrackTypes[to].store(playlistTrackTypes[from].load());
        playlistTrackColors[to].store(playlistTrackColors[from].load());
        arrangerFolderGroups[to].store(arrangerFolderGroups[from].load());
        arrangerGain[to].store(arrangerGain[from].load());
        arrangerPan[to].store(arrangerPan[from].load());
        arrangerMuted[to].store(arrangerMuted[from].load());
        arrangerSolo[to].store(arrangerSolo[from].load());
        arrangerTrackOutput[to].store(arrangerTrackOutput[from].load());
        arrangerTrackMidi[to].store(arrangerTrackMidi[from].load());
        arrangerTrackMidiInput[to].store(arrangerTrackMidiInput[from].load());
        arrangerTrackMidiSource[to].store(arrangerTrackMidiSource[from].load());
        arrangerTrackMidiArmed[to].store(arrangerTrackMidiArmed[from].load());
        copyValues(arrangerSends, to, from);
        copyValues(arrangerChannelFxType, to, from);
        copyValues(arrangerChannelFxAmount, to, from);
        copyValues(arrangerChannelFxMix, to, from);
        copyValues(arrangerChannelFxBypass, to, from);
        for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
            const auto copyParameters = [to, from, fx](auto& values) {
                for (size_t p = 0; p < values[to][fx].size(); ++p)
                    values[to][fx][p].store(values[from][fx][p].load());
            };
            copyParameters(arrangerEq6Params);
            copyParameters(arrangerCompressorParams);
            copyParameters(arrangerTimeFxParams);
            copyParameters(arrangerPitchParams);
            copyParameters(arrangerAdvancedParams);
        }
    }
    if (replace) {
        const auto onSource = [source](const auto& automation) { return automation.channel == source; };
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(), onSource),
                                     insertAutomationPoints.end());
        insertAutomationClips.erase(std::remove_if(insertAutomationClips.begin(), insertAutomationClips.end(), onSource),
                                    insertAutomationClips.end());
    } else {
        for (auto& point : insertAutomationPoints)
            if (point.channel >= dest && point.channel < bounceEmptyTrack) ++point.channel;
        for (auto& clip : insertAutomationClips)
            if (clip.channel >= dest && clip.channel < bounceEmptyTrack) ++clip.channel;
    }

    const auto target = size_t(dest), original = size_t(source);
    playlistTrackTypes[target].store(2);
    arrangerFolderGroups[target].store(0);
    playlistTrackColors[target].store(playlistTrackColors[original].load());
    arrangerGain[target].store(1.f);
    arrangerPan[target].store(0.f);
    arrangerMuted[target].store(false);
    if (!replace) {
        arrangerSolo[target].store(arrangerSolo[original].exchange(false));
        arrangerMuted[original].store(true);
    }
    arrangerTrackOutput[target].store(arrangerTrackOutput[original].load());
    arrangerTrackMidi[target].store(0);
    arrangerTrackMidiInput[target].store(0);
    arrangerTrackMidiSource[target].store(0);
    arrangerTrackMidiArmed[target].store(false);
    copyValues(arrangerSends, target, original);
    if (!replace)
        for (auto& bypass : arrangerChannelFxBypass[original]) bypass.store(true);
    resetArrangerTrackInserts(target);
    playlist = std::move(updated);
    playlistSelected.store(id);
    playlistTrack.store(dest);
    playlistCursorBar.store(int(std::min<int64_t>(255, bounceStartTick / projectBarTicks())));
    arrangerMixerOpen.store(false);
    page.store(7);
    publishPlaylist();
    return true;
}

void OpenSamplApp::serviceMixExport() {
    const bool aligned = alignedExport.load(std::memory_order_relaxed);
    const int track = mixExportTrack.load(std::memory_order_relaxed);
    const bool bouncing = track >= 0;
    const uint32_t sources = bouncing ? mixBounceTracks.load(std::memory_order_relaxed) : 0;
    const bool condensing = (sources & (sources - 1)) != 0;
    const auto includesTrack = [track, sources](int row) {
        return row >= 0 && row < arrangerTrackCount &&
            (sources ? (sources & (uint32_t(1) << row)) != 0 : row == track);
    };
    const bool preview = mixExportPreview.load(std::memory_order_relaxed);
    const auto failure = [&](const char* reason) {
        return juce::String(preview ? "PREVIEW FAILED: " : bouncing ? "BOUNCE FAILED: " : "EXPORT FAILED: ") + reason;
    };
    const auto complete = [&](const juce::String& message) {
        if (preview) {
            mixExportActive.store(false, std::memory_order_release);
            mixExportPreview.store(false, std::memory_order_relaxed);
            projectPreviewRenderFailed.store(!message.isEmpty());
            const auto error = projectCurrentFile.getSiblingFile(
                projectCurrentFile.getFileNameWithoutExtension() + ".preview-error.txt");
            if (message.isEmpty()) error.deleteFile();
            else error.replaceWithText(message + "\n");
            finishProjectSave(true);
            return;
        }
        std::atomic_store(&mixExportResult, std::make_shared<const juce::String>(message));
        std::atomic_store(&projectOperationMessage, std::make_shared<const juce::String>(message));
        projectOperationVisible.store(true, std::memory_order_release);
        mixExportTrack.store(-1, std::memory_order_relaxed);
        mixBounceTracks.store(0, std::memory_order_relaxed);
        alignedExport.store(false, std::memory_order_relaxed);
        mixExportActive.store(false, std::memory_order_release);
    };
    if (mixExportRequested.exchange(false, std::memory_order_acquire)) {
        if (playing.load() || recording.load() || captureState.load() == 1 ||
            projectNewRequested.load() || loadRequested.load() || typedArrangementEnabled.load()) {
            complete(failure("STOP PLAYBACK OR RECORDING"));
            return;
        }
        alignedWriteFailed = false;
        opensampl_export::AlignedWriter::Channels alignedChannels {};
        bounceEmptyTrack = -1;
        if (condensing) {
            // One destination can reproduce a common output and sends. Distinct
            // downstream routes cannot be represented by one printed track.
            for (int row = 0; row < arrangerTrackCount; ++row) {
                if (!includesTrack(row)) continue;
                if (arrangerTrackOutput[size_t(row)].load() != arrangerTrackOutput[size_t(track)].load()) {
                    complete(failure("TRACK OUTPUTS MUST MATCH"));
                    return;
                }
                for (size_t send = 0; send < arrangerSends[size_t(row)].size(); ++send)
                    if (arrangerSends[size_t(row)][send].load() != arrangerSends[size_t(track)][send].load()) {
                        complete(failure("TRACK SENDS MUST MATCH"));
                        return;
                    }
            }
        }
        if (bouncing && !bounceReplaceOriginal.load(std::memory_order_relaxed)) {
            bounceEmptyTrack = findBounceTrackSpace(track);
            if (condensing && bounceEmptyTrack < 0)
                for (int row = 0; row < track; ++row)
                    if (unusedArrangerTrack(row)) { bounceEmptyTrack = row; break; }
            if (bounceEmptyTrack < 0) {
                complete(failure(condensing ? "NEED AN EMPTY TRACK" : "NEED AN EMPTY TRACK BELOW"));
                return;
            }
        }
        const bool boundedBounce = bouncing && !condensing && arrangerLoopEnabled.load();
        const int64_t bounceEnd = boundedBounce ? arrangerLoopEndTick() : INT64_MAX;
        int64_t end = 0, start = INT64_MAX;
        for (const auto& clip : playlist.clips()) {
            if (clip.track < 0 || clip.track >= arrangerTrackCount) continue;
            if (bouncing && (!includesTrack(clip.track) || clip.position >= bounceEnd)) continue;
            const auto type = playlistTrackTypes[size_t(std::clamp(clip.track, 0, arrangerTrackCount - 1))].load();
            if ((clip.kind == opensampl_playlist::Kind::Pattern && !allowsPattern(type)) ||
                (clip.kind == opensampl_playlist::Kind::Audio && !allowsAudio(type))) continue;
            if (!clip.muted && clip.kind == opensampl_playlist::Kind::Audio &&
                !juce::File(clip.source).existsAsFile()) {
                complete(failure("ARRANGER AUDIO IS MISSING"));
                return;
            }
            if (clip.position > INT64_MAX - clip.length) {
                complete(failure("ARRANGEMENT IS TOO LONG"));
                return;
            }
            end = std::max(end, clip.position + clip.length);
            start = std::min(start, clip.position);
            alignedChannels[size_t(clip.track)] = true;
        }
        if (aligned && start == INT64_MAX) {
            complete(failure("NO ARRANGER TRACKS"));
            return;
        }
        if (!bouncing) {
            for (const auto& take : flexerTakes) end = std::max(end, take.end);
            const auto takes = std::atomic_load(&knobFxPlayback);
            for (const auto& take : *takes) end = std::max(end, take.end);
        }
        if (!end) {
            complete(failure(boundedBounce ? "NO CLIPS BEFORE LOOP END" :
                bouncing ? "TRACK IS EMPTY" : "ARRANGER IS EMPTY"));
            return;
        }
        const float tempo = std::clamp(bpm.load(), 30.f, 300.f);
        const double framesPerTick = double(audio_rate) * 60.0 / (1024.0 * tempo);
        const auto effectTail = [&](size_t index) {
            double tail = 0.0;
            for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
                if (arrangerChannelFxBypass[index][fx].load() ||
                    arrangerChannelFxMix[index][fx].load() <= 0.f) continue;
                const int type = arrangerChannelFxType[index][fx].load();
                const float amount = arrangerChannelFxAmount[index][fx].load();
                double repeat = 0.0, feedback = 0.0;
                const auto& settings = arrangerTimeFxParams[index][fx];
                if (type == int(opensampl_input_fx::Type::Delay)) {
                    repeat = .020 + amount * .320 + settings[1].load() * .018;
                    feedback = .05 + .88 * settings[0].load();
                } else if (type == int(opensampl_input_fx::Type::Reverb)) {
                    repeat = .113 + settings[0].load() * .100;
                    feedback = .35 + .60 * amount;
                } else if (opensampl_fx::isAdvancedDelay(type)) {
                    const auto& delay = arrangerAdvancedParams[index][fx];
                    repeat = delay[1].load() >= .5f ?
                        opensampl_fx::delayDivision(amount).quarterNotes * 60.0 / tempo :
                        opensampl_fx::freeDelaySeconds(amount);
                    repeat *= std::max(1.f, .5f + delay[2].load());
                    feedback = .93 * delay[0].load();
                }
                if (type == opensampl_fx::arrangerSpringReverbEffect) tail += 2.0;
                if (type == opensampl_fx::arrangerConvolutionEffect) {
                    const auto& reverb = arrangerAdvancedParams[index][fx];
                    tail += opensampl_fx::convolutionDurations[size_t(opensampl_fx::convolutionRoom(amount))] +
                        .021 + .100 * reverb[0].load();
                }
                if (repeat > 0.0)
                    tail += std::min(30.0, repeat * (feedback > 0.0 ?
                        std::ceil(std::log(.001) / std::log(feedback)) : 1.0));
            }
            return tail;
        };
        double tailSeconds = 2.0;
        if (bouncing) {
            double longest = 0.;
            for (int row = 0; row < arrangerTrackCount; ++row)
                if (includesTrack(row)) longest = std::max(longest, effectTail(size_t(row)));
            tailSeconds += longest;
        }
        else {
            const auto state = captureArrangerRouting();
            std::array<bool, routing::subs> usedSubs {};
            std::array<bool, routing::returns> usedReturns {};
            double trackTail = 0.;
            for (size_t trackIndex = 0; trackIndex < state.output.size(); ++trackIndex) {
                if (!state.sourceEnabled[trackIndex] || (aligned && !alignedChannels[trackIndex])) continue;
                if (aligned) trackTail = std::max(trackTail, effectTail(trackIndex));
                const int sub = state.output[trackIndex];
                if (routing::isSubOutput(sub)) usedSubs[size_t(sub - 1)] = true;
                for (size_t r = 0; r < usedReturns.size(); ++r)
                    usedReturns[r] |= state.sends[trackIndex][r] > 0.f;
            }
            double subTail = 0.0, returnTail = 0.0;
            for (size_t sub = 0; sub < usedSubs.size(); ++sub) if (usedSubs[sub] && !state.bus[sub].muted) {
                subTail = std::max(subTail, effectTail(routing::legacyFxChannels + sub));
                for (size_t r = 0; r < usedReturns.size(); ++r)
                    usedReturns[r] |= state.sends[routing::tracks + sub][r] > 0.f;
            }
            for (size_t r = 0; r < usedReturns.size(); ++r) {
                const auto& bus = state.bus[routing::subs + r];
                if (aligned && bus.hasEffects)
                    alignedChannels[opensampl_export::AlignedWriter::returnBase + r] = true;
                if (usedReturns[r] && !bus.muted)
                    returnTail = std::max(returnTail, effectTail(routing::legacyFxChannels + routing::subs + r));
            }
            tailSeconds += std::min(30.0, trackTail + subTail + returnTail);
        }
        const double unboundedFrames = double(end) * framesPerTick + tailSeconds * audio_rate;
        const double arrangementFrames = boundedBounce
            ? std::min(unboundedFrames, double(bounceEnd) * framesPerTick) : unboundedFrames;
        const double arrangementSeconds = arrangementFrames / audio_rate;
        const double seconds = preview ? std::min(30.0, arrangementSeconds) : arrangementSeconds;
        if (seconds * audio_rate > (UINT32_MAX - 36) / (aligned ? 8 : 4)) {
            complete(failure("ARRANGEMENT IS TOO LONG"));
            return;
        }
        struct stat card {}, parent {};
        const auto root = sdRoot();
        const auto folder = preview ? projectCurrentFile.getParentDirectory() :
            bouncing ? root.getChildFile("SamplOS").getChildFile("Recordings") : root.getChildFile("Exported");
        if (stat(root.getFullPathName().toRawUTF8(), &card) || stat("/media", &parent) ||
            card.st_dev == parent.st_dev || folder.isSymbolicLink() || !folder.createDirectory()) {
            complete(failure("CHECK THE SD CARD"));
            return;
        }
        const auto stem = preview ? ".opensampl-preview-" + juce::Uuid().toString() :
            condensing ? juce::String("Condensed Tracks") : bouncing ? "Track " + juce::String(track + 1) + " Bounce" :
            projectCurrentFile.existsAsFile() ? projectCurrentFile.getFileNameWithoutExtension() :
            juce::String("SamplOS Mix");
        mixExportTotalFrames = uint64_t(std::ceil(seconds * audio_rate));
        const uint64_t lead = bouncing ? uint64_t(std::ceil(double(start) * framesPerTick)) : 0;
        const auto path = folder.getFullPathName().toStdString();
        const bool opened = aligned
            ? alignedWriter.open(path, stem.toStdString() + " Tracks", audio_rate, mixExportTotalFrames,
                                 audio_frames, alignedChannels)
            : mixWriter.open(path, stem.toStdString(), audio_rate, mixExportTotalFrames - lead,
                             !bouncing && !preview, condensing);
        if (!opened) {
            complete(failure("CHECK SD CARD SPACE"));
            return;
        }
        if (bouncing) {
            mixBouncePeak.store(0.f, std::memory_order_relaxed);
            bounceDirectory = folder;
            bounceStartTick = start;
            bounceLengthTicks = std::clamp<int64_t>(
                std::llround(double(mixExportTotalFrames - lead) / framesPerTick), 1, bounceEnd - start);
            bounceLeadFrames.store(lead, std::memory_order_relaxed);
        }
        projectOperationVisible.store(false, std::memory_order_release);
        if (preview) reportProjectSaveProgress(65);
        mixExportActive.store(true, std::memory_order_release);
        midiAbsoluteTick.store(0);
        midiTick.store(0);
        flexerPad.store(-1);
        flexerActiveLivePad = -1;
        flexerLastPlaybackTick = -1;
        audioWantedTick.store(0);
        stopGeneration.fetch_add(1, std::memory_order_release);
        waitingForExportAudio = true;
        mixExportStartDeadline = Clock::now() + std::chrono::seconds(3);
    }
    if (!mixExportActive.load(std::memory_order_acquire)) return;

    if (waitingForExportAudio) {
        const auto windows = std::atomic_load(&audioWindows);
        const bool ready = std::all_of(playlist.clips().begin(), playlist.clips().end(),
            [this, &windows, bouncing, &includesTrack](const auto& clip) {
                if (clip.muted || (bouncing && !includesTrack(clip.track)) || clip.kind != opensampl_playlist::Kind::Audio || clip.position > 512 ||
                    !allowsAudio(arrangerTrackType(clip.track)))
                    return true;
                return windows && std::any_of(windows->begin(), windows->end(),
                    [&clip](const auto& window) { return window.clipId == clip.id; });
            });
        if (mixExportCancel.load() || (!ready && Clock::now() >= mixExportStartDeadline)) {
            waitingForExportAudio = false;
            mixWriter.discard();
            alignedWriter.discard();
            complete(mixExportCancel.load() ? juce::String(preview ? "PREVIEW CANCELED" : bouncing ? "BOUNCE CANCELED" : "EXPORT CANCELED") :
                failure("CANNOT READ ARRANGER AUDIO"));
            return;
        }
        if (!ready) return;
        waitingForExportAudio = false;
        if (aligned) alignedWriter.start();
        else mixExportCapture.start();
        mixExportFramesLeft.store(mixExportTotalFrames);
        mixExportStart.store(true, std::memory_order_release);
        return;
    }

    std::array<int32_t, 4096> stereo {};
    // Read completion before draining. The final device block is published
    // to the capture queue before the callback clears the frame count.
    const bool finished = mixExportFramesLeft.load(std::memory_order_acquire) == 0;
    if (aligned) {
        if (!alignedWriteFailed && !alignedWriter.drain()) {
            alignedWriteFailed = true;
            mixExportCancel.store(true, std::memory_order_release);
        }
        if (!finished) return;
        juce::String result;
        if (alignedWriteFailed) result = failure("AUDIO OR SD WRITE ERROR");
        else if (mixExportCancel.load()) result = "EXPORT CANCELED";
        else if (alignedWriter.finish()) result = "EXPORTED TRACKS: " + juce::String(alignedWriter.name());
        else result = failure("COULD NOT SAVE TRACKS");
        alignedWriter.discard();
        stopGeneration.fetch_add(1, std::memory_order_release);
        complete(result);
        return;
    }
    for (size_t count = mixExportCapture.pop(stereo.data(), stereo.size() / 2); count;
         count = mixExportCapture.pop(stereo.data(), stereo.size() / 2)) {
        if (!mixWriter.write(stereo.data(), count)) {
            mixWriter.discard();
            mixExportCancel.store(true, std::memory_order_release);
            break;
        }
    }
    if (!finished) {
        if (preview) reportProjectSaveProgress(65 + int(33 * (mixExportTotalFrames -
            mixExportFramesLeft.load(std::memory_order_acquire)) / mixExportTotalFrames));
        return;
    }
    mixExportCapture.stop();
    const float peak = condensing ? mixBouncePeak.load(std::memory_order_relaxed) : 0.f;
    const double trim = peak > 1.f ? .99 / peak : 1.;
    juce::String result;
    if (mixWriter.name().empty() || mixExportCapture.didOverflow())
        result = failure("AUDIO OR SD WRITE ERROR");
    else if (mixExportCancel.load())
        result = preview ? "PREVIEW CANCELED" : bouncing ? "BOUNCE CANCELED" : "EXPORT CANCELED";
    else if (mixWriter.finish(condensing ? mixBounceHeadroom * trim : 1.0)) {
        if (preview) {
            const auto wav = projectCurrentFile.getSiblingFile(juce::String(mixWriter.name()) + ".wav");
            const auto target = projectCurrentFile.getSiblingFile(
                projectCurrentFile.getFileNameWithoutExtension() + ".wav");
            if (!wav.replaceFileIn(target)) {
                wav.deleteFile();
                result = failure("COULD NOT SAVE PREVIEW WAV");
            }
        } else if (bouncing) {
            const auto wav = bounceDirectory.getChildFile(juce::String(mixWriter.name()) + ".wav");
            const bool inserted = condensing ?
                insertCondensedTrack(sources, bounceReplaceOriginal.load() ? track : bounceEmptyTrack, wav) :
                insertBouncedTrack(track, wav);
            if (inserted) {
                result = "BOUNCED TO TRACK " + juce::String(playlistTrack.load() + 1);
                if (trim < 1.)
                    result += "  (TRIM " + juce::String(20.0 * std::log10(trim), 1) + " dB)";
            } else {
                wav.deleteFile();
                result = failure("COULD NOT INSERT AUDIO TRACK");
            }
        } else result = "EXPORTED: " + juce::String(mixWriter.name()) + " (.WAV + .MP3)";
    } else result = failure(bouncing || preview ? "COULD NOT SAVE WAV" : "COULD NOT SAVE BOTH FILES");
    mixWriter.discard();
    stopGeneration.fetch_add(1, std::memory_order_release);
    complete(result);
}
