// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/project_format.h"
#include "opensampl/arrangement_wav_loader.h"
#include "opensampl/arrangement_midi_extract.h"
#include "opensampl/arrangement_playlist_sync.h"
#include <fstream>

namespace routing = opensampl_routing;
using opensampl_project::inputSlotCount;

bool OpenSamplApp::renderProjectPreview(const juce::File& projectFile) {
    // Offline bounce uses a separate mixer: the live audio callback never shares
    // transport, DSP delay buffers, or WAV output storage with this operation.
    // The project file has already been committed when this is called.
    const auto fail = [&](const char* reason) {
        const auto log=projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension()+".preview-error.txt");
        log.replaceWithText(juce::String("OpenSampl preview render failed: ")+reason+"\n");
        return false;
    };
    playing.store(false, std::memory_order_release);
    recording.store(false, std::memory_order_release);
    stopGeneration.fetch_add(1, std::memory_order_release);
    arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop});

    std::array<int, arrangerTrackCount> types{};
    for (size_t i=0; i<types.size(); ++i) types[i] = arrangerTrackType(int(i)) == flexibleTrack ?
        int(opensampl_arrangement::TrackType::Mixed) : arrangerTrackType(int(i));
    auto canonical = playlist;
    auto notes = midiEditor.notes;
    std::array<int,128> bars {}, barTicks {};
    for (size_t seq = 0; seq < bars.size(); ++seq) {
        bars[seq] = sequenceBars[seq].load();
        barTicks[seq] = sequenceBarTicks(int(seq));
    }
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern || clip.source.rfind("pattern-", 0) == 0) continue;
        auto normalized = clip;
        normalized.source = "pattern-" + clip.source;
        if (!canonical.update(clip.id, normalized)) return fail("invalid sequence clip");
    }
    if (canonical.clips().empty()) {
        const int sequence = activePattern.load();
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
        types[0] = instrument ? 1 : 0;
        opensampl_playlist::Clip clip;
        clip.kind = opensampl_playlist::Kind::Pattern;
        clip.source = "pattern-" + std::to_string(sequence + 1);
        clip.length = clip.sourceLength = clip.loopLength = sequenceLengthTicks(sequence);
        if (!canonical.add(clip)) return fail("could not create sequence preview");
    }
    // Old step-grid sequences may have no MIDI note list.
    for (const auto& clip : canonical.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern || clip.source.rfind("pattern-", 0) != 0) continue;
        const int sequence = std::atoi(clip.source.c_str() + 8) - 1;
        if (sequence < 0 || sequence >= 128 ||
            std::any_of(notes.begin(), notes.end(), [sequence](const auto& note) { return note.pattern == sequence; }))
            continue;
        for (int bar = 0; bar < bars[size_t(sequence)]; ++bar) {
            const int barSize = barTicks[size_t(sequence)] / 16;
            for (int pad = 0; pad < 128; ++pad) for (int tick = 0; tick < barSize; tick += 16) {
                const int velocity = patterns[size_t(sequence)][size_t(pad)][size_t(tick / 16 % 16)].load();
                if (velocity)
                    notes.push_back({0, pad, midi_grid::drum_key_for_pad(pad),
                                     bar * barSize + tick, std::min(16, barSize - tick), velocity, sequence});
            }
        }
    }
    const auto linkedNotes = notesWithPadLinks(notes);
    const auto extracted=opensampl_arrangement::extractLegacyMidiPatterns(
        canonical, types, linkedNotes.empty() ? notes : linkedNotes, &bars, &barTicks);
    if (!extracted.ok) return fail(extracted.error.c_str());
    auto synced=opensampl_arrangement::syncLegacyPlaylist(canonical, types, extracted.patterns);
    if (!synced.ok) return fail(synced.error.c_str());
    auto& arrangement=synced.arrangement;
    arrangement.swingPercent = swingPercent.load();
    if (!playlist.clips().empty()) {
        for (auto& track : arrangement.tracks) {
            const size_t channel = size_t(track.id);
            track.mute = arrangerMuted[channel].load();
            track.solo = arrangerSolo[channel].load();
            track.gain = arrangerGain[channel].load();
            track.pan = arrangerPan[channel].load();
        }
    }
    int64_t endTick=0;
    for (const auto& clip : arrangement.clips.clips()) {
        if (clip.position > INT64_MAX-clip.length) return fail("clip duration overflow");
        endTick=std::max(endTick,clip.position+clip.length);
    }
    // The browser's preloaded WAV player has a 30-second audition budget.
    const float tempo = playlist.clips().empty() ? tempoForSequence(activePattern.load()) : bpm.load();
    const double seconds = std::clamp(double(endTick) * 60.0 /
        (double(opensampl_arrangement::ticksPerBeat) * tempo) + 2.0, .5, 30.0);
    const int64_t frames = int64_t(std::ceil(seconds * audio_rate));
    if (frames>int64_t(UINT32_MAX-44)/4) return fail("preview WAV exceeds RIFF size limit");

    opensampl_arrangement::AudioMixer mixer;
    mixer.setSampleRate(audio_rate);
    for (const auto& clip : arrangement.clips.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern ||
            (types[size_t(clip.track)] != 1 && types[size_t(clip.track)] != int(opensampl_arrangement::TrackType::Mixed))) continue;
        const int sequence = std::atoi(clip.source.c_str() + 8) - 1;
        if (sequence < 0 || sequence >= 128) continue;
        const auto patch = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
        if (!patch) continue;
        if (!patch->externalUid) {
            mixer.instruments().addSourceInstrument(clip.track, clip.source, patch->patch);
            continue;
        }
        using ExternalFx = opensampl_knob_fx::ExternalFx;
        const auto voice = externalKnobFx.makeInstrumentPreview(patch->externalUid, patch->controls.data());
        // Keep missing instrument clips silent and preserve their ID in the project.
        const float level = patch->controls[opensampl_instruments::outputControl];
        mixer.instruments().addExternalSource(clip.track, clip.source,
            [voice](int note, int velocity) {
                if (voice) ExternalFx::previewInstrumentNote(*voice, note, velocity);
            },
            [voice, tempo, level](float& l, float& r) {
                if (voice) ExternalFx::renderInstrument(voice.get(), l, r, float(tempo), true);
                l *= level;
                r *= level;
            });
    }
    // Each audio clip is decoded once on the service thread, before rendering.
    std::set<std::string> loaded;
    for (const auto& clip : arrangement.clips.clips()) {
        if (clip.kind!=opensampl_playlist::Kind::Audio || !loaded.insert(clip.source).second) continue;
        opensampl_arrangement::AudioAsset asset;
        if (!opensampl_arrangement::loadWavAsset(clip.source,asset,size_t(audio_rate)*60*10)) {
            const auto log=projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension()+".preview-error.txt");
            log.replaceWithText("OpenSampl preview cannot decode clip: "+juce::String(clip.source)+"\n");
            return false;
        }
        mixer.setAudioAsset(clip.source,std::move(asset));
    }
    const bool anyPadSolo = std::any_of(solo.begin(), solo.end(), [](const auto& value) { return value.load(); });
    auto sourceKits = std::make_shared<opensampl_arrangement::DrumRenderer::SourceKitMap>();
    std::map<std::pair<int,int>, std::shared_ptr<const opensampl_arrangement::DrumSample>> renderedPads;
    for (const auto& clip : arrangement.clips.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern ||
            (types[size_t(clip.track)] != 0 && types[size_t(clip.track)] != int(opensampl_arrangement::TrackType::Mixed))) continue;
        const auto* pattern = arrangement.pattern(clip.source);
        const int sequence = std::atoi(clip.source.c_str() + 8) - 1;
        if (!pattern || sequence < 0 || sequence >= 128 || !sequenceKits[size_t(sequence)] ||
            (types[size_t(clip.track)] == int(opensampl_arrangement::TrackType::Mixed) &&
                std::atomic_load(&sequenceInstruments[size_t(sequence)]))) continue;
        std::array<bool, 128> chopsByPad {};
        for (const auto& note : pattern->notes)
            if (note.chop.active() && note.sourcePad >= 0 && note.sourcePad < 128)
                chopsByPad[size_t(note.sourcePad)] = true;
        for (const auto& note : pattern->notes) {
            const int lane = note.sourcePad;
            if (lane < 0 || lane >= 128) continue;
            const auto& pad = (*sequenceKits[size_t(sequence)])[size_t(lane)];
            if (!pad.sample || pad.sample->frames() == 0 || pad.muted ||
                (anyPadSolo && !solo[size_t(lane)].load())) continue;
            const auto key = std::make_pair(sequence, lane);
            auto& sample = renderedPads[key];
            if (!sample) {
                auto drum = std::make_shared<opensampl_arrangement::DrumSample>();
                if (chopsByPad[size_t(lane)]) {
                    drum->stereo = pad.sample->stereo;
                    drum->start = pad.start;
                    drum->end = pad.end;
                } else {
                    const size_t total = pad.sample->frames();
                    const size_t first = std::min(total - 1, size_t(pad.start * (total - 1)));
                    const size_t last = std::clamp(size_t(std::ceil(pad.end * total)), first + 1, total);
                    drum->stereo.assign(pad.sample->stereo.begin() + first * 2, pad.sample->stereo.begin() + last * 2);
                }
                drum->sourcePad = lane; drum->sourcePattern = sequence;
                drum->sampleRate = int(pad.sample->rate);
                drum->gain = pad.gain; drum->pan = pad.pan;
                drum->semitones = float(pad.pitch) + pad.fineTune / 100.f; drum->speed = pad.stretch;
                drum->attack = pad.attack; drum->decay = pad.decay;
                drum->sustain = pad.sustain; drum->release = pad.release;
                drum->eqLow = pad.eqLow; drum->eqMid = pad.eqMid; drum->eqHigh = pad.eqHigh;
                drum->eq6 = pad.eq6;
                drum->modRate = pad.modRate; drum->modDepth = pad.modDepth;
                drum->modShape = pad.modShape; drum->modTarget = pad.modTarget;
                drum->modDivision = pad.modDivision; drum->modFree = pad.modFree;
                drum->fadeIn=pad.fadeIn; drum->fadeOut=pad.fadeOut; drum->muteTargets=pad.muteTargets;
                drum->articulation=pad.articulation; drum->articulationRate=pad.articulationRate;
                drum->articulationHits=pad.articulationHits;
                drum->mono = pad.mono;
                drum->muteGroup = pad.muteGroup; drum->reverse = pad.reverse; drum->loop = pad.loop;
                sample = std::move(drum);
            }
            (*sourceKits)[{sequence, clip.track, lane}] = sample;
        }
    }
    mixer.drumKits().setSourceKitSnapshot(std::move(sourceKits));

    // Independent FX chains ensure the bounce cannot corrupt live delay/reverb tails.
    using PreviewFx = std::array<opensampl_input_fx::Chain, routing::fxChannels>;
    auto fx=std::make_unique<PreviewFx>();
    for (size_t ch=0;ch<fx->size();++ch) for (size_t slot=0;slot<inputSlotCount;++slot) {
        if (ch == 33) continue;
        auto& dest=(*fx)[ch].slots[slot];
        dest.type=static_cast<opensampl_input_fx::Type>(opensampl_fx::normalizeArrangerEffect(arrangerChannelFxType[ch][slot].load()));
        dest.amount=std::clamp(arrangerChannelFxAmount[ch][slot].load(),0.f,1.f);
        dest.mix=std::clamp(arrangerChannelFxMix[ch][slot].load(),0.f,1.f);
        dest.bypass=arrangerChannelFxBypass[ch][slot].load();
        // Offline bounce must use the same EQ6 bands and advanced FX settings
        // as the real-time Arranger insert path.
        if (opensampl_fx::isAdvancedArrangerEffect(int(dest.type))) {
            for (size_t p = 0; p < dest.advanced.size(); ++p)
                dest.advanced[p] = arrangerAdvancedParams[ch][slot][p].load();
            if (opensampl_fx::needsAdvancedHistory(int(dest.type)))
                (*fx)[ch].states[slot].advanced.prepareDelay();
        } else if (dest.type == opensampl_input_fx::Type::Eq6)
            for (size_t k=0;k<20;++k)
                dest.eq6[k]=arrangerEq6Params[ch][slot][k].load();
        if (dest.type == opensampl_input_fx::Type::Compressor) {
            const auto& cp=arrangerCompressorParams[ch][slot];
            dest.ratio=1.f+cp[0].load()*19.f;
            dest.kneeDb=cp[1].load()*18.f;
            dest.makeup=std::pow(10.f,cp[2].load()*24.f/20.f);
            dest.attackMs=1.f+cp[3].load()*99.f;
            dest.releaseMs=20.f+cp[4].load()*780.f;
        } else if (dest.type == opensampl_input_fx::Type::Delay ||
                   dest.type == opensampl_input_fx::Type::Reverb ||
                   dest.type == opensampl_input_fx::Type::DeEsser) {
            for (size_t k=0;k<3;++k)
                dest.timeExtra[k]=arrangerTimeFxParams[ch][slot][k].load();
        } else if (dest.type == opensampl_input_fx::Type::PitchCorrection) {
            for (size_t param = 0; param < dest.pitchControls.size(); ++param)
                dest.pitchControls[param] = arrangerPitchParams[ch][slot][param].load();
            (*fx)[ch].preparePitchInsert(slot, float(audio_rate));
        }
    }
    struct PreviewSidechain {
        opensampl_input_fx::Chain::SidechainFrame frame {};
        uint32_t sources = 0;
    } previewSidechain;
    for (auto& chain:*fx) {
        chain.setSidechainFrame(&previewSidechain.frame);
        chain.tempo = float(tempo);
        chain.updateEqCoefficients(float(audio_rate));
        previewSidechain.sources |= chain.sidechainSources;
    }
    mixer.setFrameTapWhileStopped([](void* context, const opensampl_arrangement::AudioMixer::TrackFrame& tracks) {
        auto& tap = *static_cast<PreviewSidechain*>(context);
        for (uint32_t remaining = tap.sources; remaining; remaining &= remaining - 1) {
            const size_t key = size_t(__builtin_ctz(remaining));
            tap.frame[key] = std::max(std::abs(tracks[key][0]), std::abs(tracks[key][1]));
        }
    }, &previewSidechain);
    struct PreviewTrackFx {
        PreviewFx& arranger;
        std::unique_ptr<opensampl_input_fx::Chain> instrument;
    } trackFx {*fx, {}};
    if (const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        playlist.clips().empty() && instrument) {
        trackFx.instrument = std::make_unique<opensampl_input_fx::Chain>();
        trackFx.instrument->tempo = float(tempo);
        for (size_t i = 0; i < instrument->mixerInserts.size(); ++i) {
            const auto& setting = instrument->mixerInserts[i];
            loadInstrumentFxSlot(trackFx.instrument->slots[i], setting);
            if (setting.bypass || setting.mix <= 0.f) continue;
            if (setting.type == opensampl_fx::arrangerPitchEffect) trackFx.instrument->preparePitchInsert(i, float(audio_rate));
            if (opensampl_fx::needsAdvancedHistory(setting.type)) trackFx.instrument->states[i].advanced.prepareDelay();
        }
        trackFx.instrument->updateEqCoefficients(float(audio_rate));
    }
    mixer.setTrackProcessorWhileStopped([](void* context, int track, float& l, float& r) {
        auto& effects = *static_cast<PreviewTrackFx*>(context);
        if (track == 0 && effects.instrument) effects.instrument->processPrepared(l, r, float(audio_rate));
        if (track >= 0 && track < 32)
            effects.arranger[size_t(track)].processPrepared(l, r, float(audio_rate));
    }, &trackFx);
    struct PreviewRouting { routing::Routing state; PreviewFx& effects; };
    PreviewRouting previewRouting {captureArrangerRouting(), *fx};
    if (previewRouting.state.active && !playlist.clips().empty())
        mixer.setOutputRouterWhileStopped([](void* context, const auto& tracks, float& l, float& r) {
            auto& preview = *static_cast<PreviewRouting*>(context);
            routing::Frame frame;
            for (size_t i = 0; i < preview.state.output.size(); ++i)
                frame.addTrack(preview.state, i, tracks[i][0], tracks[i][1]);
            frame.finish(preview.state, [&](size_t bus, float& left, float& right) {
                preview.effects[routing::legacyFxChannels + bus].processPrepared(left, right, float(audio_rate));
            });
            l = frame.master.l;
            r = frame.master.r;
        }, &previewRouting);
    namespace kfx = opensampl_knob_fx;
    const auto knobTakes = std::atomic_load(&knobFxPlayback);
    struct PreviewKnobFx {
        std::array<kfx::Setting, kfx::knobCount> settings {};
        std::array<kfx::StereoBank, arrangerTrackCount> pads {};
        kfx::StereoBank master {};
        float tempo = 120.f;
    };
    auto knobPreview = knobTakes->empty() ? nullptr : std::make_unique<PreviewKnobFx>();
    if (knobPreview) knobPreview->tempo = float(tempo);
    struct PreviewPadEffects {
        std::array<std::shared_ptr<const InsertKit>,128> kits {};
        std::map<std::tuple<int,int,int>, opensampl_fx::ExtendedPadBus> buses;
        opensampl_fx::ExtendedPadFxPool pool;
        PreviewKnobFx* knobs;
        PreviewSidechain& sidechain;
        int fallback;
        float tempo;
        uint64_t block = 1;
    } padPreview {{}, {}, {}, knobPreview.get(), previewSidechain, activePattern.load(), float(tempo)};
    bool hasPadPreviewFx = false;
    for (size_t seq = 0; seq < padPreview.kits.size(); ++seq) {
        const auto kit = std::atomic_load(&playbackInsertKits[seq]);
        if (!kit) continue;
        const bool extended = std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return std::any_of(pad.begin(), pad.end(), [](const auto& fx) {
                return fx.enabled && opensampl_fx::extendedPadEffect(fx.type) && fx.mix > 0.f;
            });
        });
        if (extended) { padPreview.kits[seq] = kit; hasPadPreviewFx = true; }
    }
    if (knobPreview || hasPadPreviewFx) {
        mixer.setSourceDrumPadBusProcessorWhileStopped([](void* context, int source, int track, int pad, float& l, float& r) {
            if (pad < 0 || pad >= kfx::master || track < 0 || track >= arrangerTrackCount) return;
            auto& state = *static_cast<PreviewPadEffects*>(context);
            const int sequence = source >= 0 && source < 128 ? source : state.fallback;
            const auto& kit = state.kits[size_t(sequence)];
            if (kit) {
                auto& bus = state.buses[{sequence, track, pad}];
                if (bus.pad < 0) {
                    bus.pad = pad;
                    for (size_t i = 0; i < bus.slots.size(); ++i) {
                        const auto& saved = (*kit)[size_t(pad)][i];
                        if (!saved.enabled || !opensampl_fx::extendedPadEffect(saved.type) || saved.mix <= 0.f) continue;
                        auto& slot = bus.slots[i];
                        slot.type = saved.type; slot.amount = saved.amount; slot.mix = saved.mix;
                        std::copy_n(saved.eq.begin(), slot.controls.size(), slot.controls.begin());
                        state.pool.prepare(slot.type, float(audio_rate), true);
                    }
                    if (state.pool.hasSidechain()) state.sidechain.sources |= ~uint32_t(0);
                }
                bus.block = state.block;
                bus.process(state.pool, float(audio_rate), state.tempo, state.block, true, &state.sidechain.frame, l, r);
                state.pool.prepareRequested(float(audio_rate));
            }
            if (auto* knobs = state.knobs) for (size_t i = 0; i < knobs->settings.size(); ++i)
                if (knobs->settings[i].target == pad && knobs->settings[i].effect != kfx::Off)
                    kfx::process(knobs->settings[i], knobs->pads[size_t(track)][i], l, r, audio_rate, knobs->tempo);
        }, &padPreview);
    }
    // Main Volume is a listening control and is applied when the WAV is auditioned.
    const float gain = arrangerMasterGain.load();
    const auto wav=projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension()+".wav");
    const auto temp=wav.getSiblingFile(wav.getFileName()+".tmp");
    std::ofstream out(temp.getFullPathName().toStdString(),std::ios::binary|std::ios::trunc);
    if (!out) return fail("cannot create temporary WAV");
    auto u16=[&](uint16_t n){for(int i=0;i<2;++i)out.put(char((n>>(8*i))&255));};
    auto u32=[&](uint32_t n){for(int i=0;i<4;++i)out.put(char((n>>(8*i))&255));};
    const uint32_t bytes=uint32_t(frames*4);
    out.write("RIFF",4);u32(bytes+36);out.write("WAVEfmt ",8);
    u32(16);u16(1);u16(2);u32(audio_rate);u32(audio_rate*4);u16(4);u16(16);
    out.write("data",4);u32(bytes);
    reportProjectSaveProgress(65);
    int previewProgress = 65;
    constexpr int block=256;
    std::array<float,block*2> samples{};
    for(int64_t offset=0;offset<frames;offset+=block) {
        const int count=int(std::min<int64_t>(block,frames-offset));
        if (knobPreview) knobPreview->settings = kfx::at(*knobTakes,
            int64_t(double(offset) * tempo * opensampl_arrangement::ticksPerBeat / (60.0 * audio_rate)));
        ++padPreview.block;
        for (auto it = padPreview.buses.begin(); it != padPreview.buses.end();) {
            if (it->second.block + 1 < padPreview.block) {
                it->second.release(padPreview.pool);
                it = padPreview.buses.erase(it);
            } else ++it;
        }
        mixer.render(arrangement,offset,count,tempo,samples.data());
        for(int i=0;i<count;++i) {
            float l=samples[size_t(i)*2],r=samples[size_t(i)*2+1];
            (*fx)[32].processPrepared(l,r,float(audio_rate));
            if (knobPreview) for (size_t k = 0; k < knobPreview->settings.size(); ++k) {
                const auto setting = knobPreview->settings[k];
                if (setting.target == kfx::master && setting.effect != kfx::Off)
                    kfx::process(setting, knobPreview->master[k], l, r, audio_rate, knobPreview->tempo);
                else knobPreview->master[k].reset();
            }
            for(float value : {l*gain,r*gain}) {
                const int32_t pcm=int32_t(std::lrint(std::clamp(value,-1.f,0.999969f)*32767.f));
                u16(uint16_t(int16_t(pcm)));
            }
        }
        if (!out) break;
        const int completed = 65 + int(33 * (offset + count) / frames);
        if (completed != previewProgress) {
            previewProgress = completed;
            reportProjectSaveProgress(completed);
        }
    }
    reportProjectSaveProgress(99);
    out.close();
    if (!out.good()) {temp.deleteFile();return fail("WAV write failed or storage is full");}
    if (!temp.replaceFileIn(wav)) {temp.deleteFile();return fail("cannot replace destination WAV");}
    projectFile.getSiblingFile(projectFile.getFileNameWithoutExtension()+".preview-error.txt").deleteFile();
    return true;
}
