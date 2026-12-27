// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"

namespace {
constexpr std::array<int, 6> loopBars {2, 4, 8, 16, 32, 64};
constexpr std::array<const char*, 7> inputNames {"OFF", "REAR L/R", "MIC", "USB", "USB INTERFACE", "REAR L MONO", "REAR R MONO"};
constexpr int resampleInstrument = -1;
constexpr std::array<int, 6> inputOptions {3, 5, 6, 1, 2, resampleInstrument};
constexpr auto holdTime = std::chrono::seconds(1);
constexpr float pcmScale = 1.f / 32768.f;

float& parameterValue(opensampl_instruments::MixerInsert& fx, int parameter) {
    if (fx.type == 9) return fx.eq[size_t(parameter)];
    if (parameter == 0) return fx.amount;
    if (parameter == 1) return fx.mix;
    const auto index = size_t(parameter - 2);
    if (fx.type == 2) return fx.compressor[index];
    if (fx.type == opensampl_fx::arrangerPitchEffect) return fx.pitch[index];
    if (opensampl_fx::isAdvancedArrangerEffect(fx.type)) return fx.advanced[index];
    return fx.time[std::min(index, fx.time.size() - 1)];
}
}

int64_t OpenSamplApp::looperArrangementStartTick() const noexcept {
    return arrangerRecordStartTick(int64_t(playlistCursorBar.load()) * projectBarTicks() +
                                   playlistFineOffset.load());
}

void OpenSamplApp::startLooper() {
    const bool withArrangement = looperArrangementEnabled.load(std::memory_order_relaxed);
    if (studioMode.load() || captureState.load() != 0 || mixExportActive.load() ||
        typedArrangementEnabled.load() || (withArrangement && recording.load())) {
        looperMessage = "AUDIO ENGINE BUSY";
        return;
    }
    const auto source = arrangerInputSource.load(std::memory_order_acquire);
    if (looperResampleInstrument.load(std::memory_order_relaxed)) {
        if (!std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
            looperMessage = "SELECT AN INSTRUMENT FIRST";
            return;
        }
    } else if (source == ArrangerInputSource::Off || arrangerInputSourceRequest.load() >= 0 ||
               (source == ArrangerInputSource::Usb && arrangerUsbInput.state() != UsbStreamState::Running)) {
        looperMessage = "INPUT NOT READY";
        return;
    }
    const auto meter = meters[size_t(projectMeter.load())];
    const double seconds = loopBars[size_t(looperBarsIndex)] * meter.beats * 4.0 / meter.unit *
        60.0 / std::max(30.f, bpm.load());
    const size_t frames = size_t(std::llround(seconds * audio_rate));
    try {
        auto next = std::make_shared<LooperTake>(frames, loopBars[size_t(looperBarsIndex)] * meter.beats, meter.beats);
        if (looperOverdubEnabled.load() && !prepareLooperUndo(*next)) return;
        next->state.store(countInEnabled.load() ? LooperState::CountIn : LooperState::Recording);
        looperClockReset.store(true, std::memory_order_relaxed);
        if (auto old = std::atomic_load(&looperTake)) retiredLooperTakes.push_back(std::move(old));
        if (withArrangement) {
            next->arrangementTick = looperArrangementStartTick();
            next->arrangementStartPending.store(true, std::memory_order_relaxed);
            audioWantedTick.store(next->arrangementTick, std::memory_order_release);
            playlistMode.store(true, std::memory_order_relaxed);
        }
        std::atomic_store(&looperTake, std::move(next));
        if (withArrangement) playing.store(true, std::memory_order_release);
        looperMessage.clear();
    } catch (const std::bad_alloc&) {
        looperMessage = "NOT ENOUGH LOOP MEMORY";
    }
}

bool OpenSamplApp::prepareLooperUndo(LooperTake& take) {
    if (take.undoReady.load(std::memory_order_acquire)) return true;
    try {
        take.undoPcm.resize(take.pcm.size());
        take.undoReady.store(true, std::memory_order_release);
        return true;
    } catch (const std::bad_alloc&) {
        looperMessage = "NOT ENOUGH OVERDUB MEMORY";
        return false;
    }
}

void OpenSamplApp::serviceLooper() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (looperLoopHeld && !looperLongPress && std::chrono::steady_clock::now() - looperHoldStarted >= holdTime) {
        looperLongPress = true;
        looperOpen.store(true, std::memory_order_release);
        looperRackOpen = looperFxDetail = looperEraseConfirm = looperExportOpen = looperExportPadPicker = false;
        displayInputChanged.store(true, std::memory_order_release);
    }
    const auto collect = [](auto& retired) {
        retired.erase(std::remove_if(retired.begin(), retired.end(),
            [](const auto& snapshot) { return snapshot.use_count() == 1; }), retired.end());
    };
    collect(retiredLooperTakes);
    collect(retiredLooperRacks);
}

void OpenSamplApp::queueLooperExport(LooperDestination destination, int pad) {
    if (looperExportJob) return;
    auto take = std::atomic_load(&looperTake);
    if (!take || take->progress.load(std::memory_order_acquire) != take->pcm.size() / 2) {
        looperMessage = "RECORD A COMPLETE LOOP FIRST";
        return;
    }
    if (studioMode.load() || typedArrangementEnabled.load() || sdDiskPaused.load()) {
        looperMessage = "EXPORT UNAVAILABLE";
        return;
    }
    if (destination == LooperDestination::Pad && take->pcm.size() / 2 > size_t(audio_rate) * 30) {
        looperMessage = "PAD LIMIT 30 SEC · USE SD OR ARRANGER";
        return;
    }
    take->manualOverdubQueued.store(false, std::memory_order_relaxed);
    auto state = take->state.load(std::memory_order_relaxed);
    if (state == LooperState::Overdub || state == LooperState::ManualOverdub) {
        looperOverdubEnabled.store(false, std::memory_order_relaxed);
        take->state.compare_exchange_strong(state, LooperState::Playing, std::memory_order_release);
    }
    const auto tick = destination == LooperDestination::Arranger && take->arrangementTick >= 0
        ? take->arrangementTick
        : playing.load() ? midiAbsoluteTick.load()
        : int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const int track = playlistTrack.load();
    take->exportReady.store(false, std::memory_order_relaxed);
    take->exportFreeze.store(true, std::memory_order_release);
    looperExportJob = LooperExport {std::move(take), destination, activePattern.load(), pad, track, tick};
    looperExportOpen = looperExportPadPicker = false;
    looperMessage = "EXPORTING LOOP";
}

void OpenSamplApp::serviceLooperExport() {
    std::optional<LooperExport> job;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (!looperExportJob || !looperExportJob->take->exportReady.load(std::memory_order_acquire)) return;
        job = looperExportJob;
    }
    const auto& take = *job->take;
    const size_t frames = take.pcm.size() / 2;
    const auto directory = sdRoot().getChildFile("Samples/Looper");
    opensampl_export::MixWriter writer;
    constexpr size_t chunkFrames = 2048;
    std::array<int32_t, chunkFrames * 2> block;
    bool saved = !sdDiskPaused.load() && directory.createDirectory() &&
        writer.open(directory.getFullPathName().toStdString(), "Loop", audio_rate, frames, false);
    for (size_t first = 0; saved && first < frames; first += chunkFrames) {
        const size_t count = std::min(chunkFrames, frames - first);
        for (size_t i = 0; i < count; ++i) {
            const auto& data = first + i < take.exportedUndoPrefix ? take.undoPcm : take.pcm;
            for (unsigned channel = 0; channel < 2; ++channel)
                block[2 * i + channel] = int32_t(data[2 * (first + i) + channel]) * 65536;
        }
        saved = writer.write(block.data(), count);
    }
    if (saved) saved = writer.finish();
    if (saved) {
        const auto file = directory.getChildFile(juce::String(writer.name()) + ".wav");
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (job->destination == LooperDestination::Pad) {
            const bool loaded = activePattern.load() == job->pattern && assignFile(unsigned(job->pad), file, true);
            looperMessage = loaded ? "LOOP LOADED ON PAD" : "WAV SAVED · PAD NOT LOADED";
        } else if (job->destination == LooperDestination::Arranger) {
            const bool inserted = importArrangerAudio(file, job->track, job->tick, true);
            if (inserted) page.store(7);
            looperMessage = inserted ? "LOOP PLACED IN ARRANGER" : "WAV SAVED · NO ARRANGER TRACK";
        } else looperMessage = "SAVED " + file.getFileName();
    }
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (!saved) looperMessage = "COULD NOT SAVE LOOP";
        looperExportJob.reset();
        job->take->exportFreeze.store(false, std::memory_order_release);
        displayInputChanged.store(true, std::memory_order_release);
    }
}

bool OpenSamplApp::looperSurface(const SurfaceEvent& event) {
    const auto button = [&](SurfaceButton id) { return is_button(event.input, id); };
    const auto control = [&](SurfaceControl id) { return is_control(event.input, id); };
    if (event.syncing) return false;
    const bool pressed = event.input.pressed;
    if (button(SurfaceButton::Loop) && (looperLoopHeld || !shiftHeld.load())) {
        if (pressed) {
            if (!looperLoopHeld) {
                looperLoopHeld = true;
                looperLongPress = false;
                looperShortPress = event;
                looperHoldStarted = std::chrono::steady_clock::now();
            }
        } else if (looperLoopHeld) {
            serviceLooper();
            looperLoopHeld = false;
            if (!looperLongPress && !looperOpen.load()) {
                const juce::ScopedValueSetter<bool> replay(looperReplayPress, true);
                surface(looperShortPress);
                surface(event);
            }
        }
        return true;
    }
    const bool open = looperOpen.load();
    if ((!open && !(pressed && button(SurfaceButton::Stop))) ||
        control(SurfaceControl::MainVolume) || button(SurfaceButton::Shift)) return false;
    const auto midiKind = event.midi.status & 0xf0;
    if (open && event.pad == 3 && midiKind == 0x90 && event.midi.value && shiftHeld.load()) {
        shiftedPadConsumed[3].store(true);
        countInEnabled.store(!countInEnabled.load());
        return true;
    }
    if (event.input.kind == SurfaceInput::Kind::None &&
        (midiKind == 0x80 || (midiKind == 0x90 && !event.midi.value))) return false;

    if (pressed && button(SurfaceButton::TapTempo) && shiftHeld.load()) {
        metronomeEnabled.store(!metronomeEnabled.load());
        return true;
    }
    auto take = std::atomic_load(&looperTake);
    const auto state = take ? take->state.load(std::memory_order_acquire) : LooperState::Paused;
    const auto stopBacking = [&] {
        if (!take || take->arrangementTick < 0 || state == LooperState::Paused) return;
        playing.store(false, std::memory_order_release);
        arrangerSeekTick.store(-1, std::memory_order_relaxed);
        stopMonitorRequested.store(true, std::memory_order_relaxed);
        silenceMixFxRequested.store(true, std::memory_order_release);
        stopGeneration.fetch_add(1, std::memory_order_release);
    };
    if (pressed && button(SurfaceButton::Stop)) {
        if (open) stopBacking();
        if (take) {
            take->arrangementStartPending.store(false, std::memory_order_relaxed);
            take->manualOverdubQueued.store(false, std::memory_order_relaxed);
            take->state.store(LooperState::Paused, std::memory_order_release);
            take->rewind.store(true, std::memory_order_release);
            if (state == LooperState::Recording || state == LooperState::CountIn) {
                retiredLooperTakes.push_back(take);
                std::atomic_store(&looperTake, std::shared_ptr<LooperTake>{});
            }
        }
        looperBeat.store(-1, std::memory_order_relaxed);
        looperEraseConfirm = false;
        return open;
    }
    if (looperExportJob) {
        if (pressed && button(SurfaceButton::TopLeft)) looperOpen.store(false, std::memory_order_release);
        return true;
    }
    if (looperExportOpen) {
        if (pressed && button(SurfaceButton::TopLeft)) looperExportOpen = looperExportPadPicker = false;
        else if (looperExportPadPicker) {
            if (midiKind == 0x90 && event.midi.value && event.pad >= 0 && event.pad < 16)
                looperExportPad = activeBank.load() * 16 + event.pad;
            if (pressed && button(SurfaceButton::TopRight) && looperExportPad >= 0)
                queueLooperExport(LooperDestination::Pad, looperExportPad);
        } else if (pressed && button(SurfaceButton::TopMiddle)) queueLooperExport(LooperDestination::SD);
        else if (pressed && button(SurfaceButton::TopRight)) queueLooperExport(LooperDestination::Arranger);
        else if (pressed && button(SurfaceButton::WheelPush)) {
            looperExportPadPicker = true;
            looperExportPad = -1;
        }
        return true;
    }
    if (pressed && button(SurfaceButton::Minus) && shiftHeld.load()) {
        if (take) {
            take->manualOverdubQueued.store(false, std::memory_order_relaxed);
            if (state == LooperState::ManualOverdub)
                take->state.store(LooperState::Playing, std::memory_order_release);
            looperOverdubEnabled.store(false, std::memory_order_relaxed);
            if (take->hasUndo.load(std::memory_order_acquire)) {
                take->undoRequested.store(true, std::memory_order_release);
            } else if (!take->undoRequested.load(std::memory_order_acquire)) {
                stopBacking();
                take->state.store(LooperState::Paused, std::memory_order_release);
                retiredLooperTakes.push_back(take);
                std::atomic_store(&looperTake, std::shared_ptr<LooperTake>{});
            }
        }
        return true;
    }
    if (looperEraseConfirm) {
        if (pressed && button(SurfaceButton::TopRight)) {
            if (take) {
                stopBacking();
                take->state.store(LooperState::Paused);
                retiredLooperTakes.push_back(take);
                std::atomic_store(&looperTake, std::shared_ptr<LooperTake>{});
            }
            looperEraseConfirm = false;
        } else if (pressed && button(SurfaceButton::TopLeft)) looperEraseConfirm = false;
        return true;
    }
    if (looperRackOpen) {
        if (pressed && button(SurfaceButton::TopLeft)) {
            if (looperFxDetail) looperFxDetail = false;
            else looperRackOpen = false;
            return true;
        }
        if (!looperFxDetail && control(SurfaceControl::K1)) {
            looperEditingInput = event.input.value < 64;
            return true;
        }
        auto& rack = looperEditingInput ? looperInputRack : looperRack;
        auto& chain = looperEditingInput ? looperInputFx : looperFx;
        auto current = std::atomic_load(&rack);
        auto next = *current;
        auto& fx = next[size_t(looperSlot)];
        bool mappedKnob = false;
        if (looperFxDetail && !event.syncing && opensampl_knob_fx::externalInsertType(fx.type)) {
            using ExternalFx = opensampl_knob_fx::ExternalFx;
            const size_t row = looperEditingInput ? ExternalFx::looperInput : ExternalFx::looperPlayback;
            if (externalKnobFx.handleEditorControl(fx.type, row, size_t(looperSlot),
                                                   event.input, shiftHeld.load())) return true;
            mappedKnob = externalKnobFx.handleMappedKnob(fx.type, fx.eq, event.input, shiftHeld.load());
        }
        if (pressed && button(SurfaceButton::TopRight) && fx.type) fx.bypass = !fx.bypass;
        if (pressed && (button(SurfaceButton::WheelPush) || button(SurfaceButton::TopMiddle)) && fx.type)
            looperFxDetail = !looperFxDetail;
        if (looperFxDetail && opensampl_knob_fx::externalInsertType(fx.type)) {
            if (control(SurfaceControl::Fader) || (!mappedKnob && control(SurfaceControl::K2)))
                fx.mix = float(event.input.value) / 127.f;
        } else if (looperFxDetail) {
            const int count = opensampl_fx::arrangerParameterCount(fx.type);
            if (control(SurfaceControl::Wheel))
                looperParameter = std::clamp(looperParameter + event.input.delta, 0, count - 1);
            const int knob = control(SurfaceControl::K1) ? 0 : control(SurfaceControl::K2) ? 1 :
                control(SurfaceControl::K3) ? 2 : -1;
            const int parameter = knob >= 0 ? looperParameter / 3 * 3 + knob : looperParameter;
            if ((knob >= 0 || control(SurfaceControl::Fader)) && parameter < count) {
                looperParameter = parameter;
                parameterValue(fx, parameter) = float(event.input.value) / 127.f;
            }
        } else if (control(SurfaceControl::Wheel)) {
            looperSlot = std::clamp(looperSlot + event.input.delta, 0, int(next.size()) - 1);
            looperParameter = 0;
        } else if (control(SurfaceControl::K3)) {
            const int type = externalKnobFx.insertAtPosition(event.input.value);
            if (type != fx.type) {
                fx = {};
                fx.type = type;
                if (opensampl_fx::isAdvancedArrangerEffect(type)) {
                    fx.advanced = opensampl_fx::defaultAdvancedControls(type);
                    fx.amount = opensampl_fx::isAdvancedDelay(type) ? .475f : .5f;
                    fx.mix = opensampl_fx::isAdvancedDelay(type) ? .22f : 1.f;
                }
            }
        }
        if (next != *current) {
            const auto& setting = next[size_t(looperSlot)];
            if (setting.type == opensampl_fx::arrangerPitchEffect) chain.preparePitchInsert(size_t(looperSlot), float(audio_rate));
            if (opensampl_fx::needsAdvancedHistory(setting.type)) chain.states[size_t(looperSlot)].advanced.prepareDelay();
            retiredLooperRacks.push_back(std::move(current));
            std::atomic_store(&rack, std::make_shared<const LooperRack>(std::move(next)));
        }
        return true;
    }

    if (looperResampleInstrument.load(std::memory_order_relaxed) && !shiftHeld.load() &&
        event.pad >= 0 && event.pad < 16 && midiKind == 0x90 && event.midi.value &&
        std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) return false;

    if (pressed && button(SurfaceButton::TopLeft)) looperOpen.store(false, std::memory_order_release);
    else if (pressed && button(SurfaceButton::TopRight) && shiftHeld.load()) {
        looperExportOpen = true;
        looperMessage.clear();
    } else if (pressed && (button(SurfaceButton::TopRight) || button(SurfaceButton::PadFx))) looperRackOpen = true;
    else if (pressed && button(SurfaceButton::TopMiddle)) {
        if (shiftHeld.load()) {
            const bool enable = !looperArrangementEnabled.load(std::memory_order_relaxed);
            looperArrangementEnabled.store(enable, std::memory_order_relaxed);
            if (enable && !playing.load())
                audioWantedTick.store(looperArrangementStartTick(), std::memory_order_release);
        } else looperMonitor.store(!looperMonitor.load());
    } else if (pressed && button(SurfaceButton::Erase) && take) looperEraseConfirm = true;
    else if (pressed && button(SurfaceButton::SampleRecord)) {
        if (!take) startLooper();
        else if (state == LooperState::ManualOverdub) {
            take->state.store(LooperState::Playing, std::memory_order_release);
        } else if (state == LooperState::Playing || state == LooperState::Paused) {
            if (take->manualOverdubQueued.load(std::memory_order_relaxed)) {
                take->manualOverdubQueued.store(false, std::memory_order_release);
            } else if (prepareLooperUndo(*take)) {
                take->manualOverdubQueued.store(true, std::memory_order_release);
                looperMessage.clear();
                if (state == LooperState::Paused) {
                    take->rewind.store(true, std::memory_order_release);
                    looperClockReset.store(true, std::memory_order_relaxed);
                    take->state.store(LooperState::Playing, std::memory_order_release);
                }
            }
        }
    }
    else if (pressed && button(SurfaceButton::Play) && state == LooperState::Paused && take &&
             take->progress.load() == take->pcm.size() / 2) {
        looperClockReset.store(true, std::memory_order_relaxed);
        take->state.store(LooperState::Playing, std::memory_order_release);
    } else if (control(SurfaceControl::K1)) {
        const bool enable = event.input.value >= 64;
        if (!enable || !take || prepareLooperUndo(*take)) {
            looperOverdubEnabled.store(enable, std::memory_order_release);
            looperMessage.clear();
        }
    } else if (!take && control(SurfaceControl::K2)) {
        looperBarsIndex = int(event.input.value) * int(loopBars.size()) / 128;
    } else if (!take && control(SurfaceControl::K3)) {
        const auto next = inputOptions[size_t(event.input.value) * inputOptions.size() / 128];
        looperResampleInstrument.store(next == resampleInstrument, std::memory_order_release);
        if (next != resampleInstrument) arrangerInputSourceRequest.store(next, std::memory_order_release);
        looperMessage.clear();
    }
    return true;
}

void OpenSamplApp::prepareLooperFx(float tempo, const opensampl_knob_fx::ExternalFx::RackState* plugins) {
    using ExternalFx = opensampl_knob_fx::ExternalFx;
    const auto prepare = [&](auto& chain, const auto& settings, size_t row) {
        const auto rack = std::atomic_load(&settings);
        chain.tempo = tempo;
        chain.transportPlaying = looperOpen.load(std::memory_order_relaxed) || playing.load(std::memory_order_relaxed);
        for (size_t i = 0; i < rack->size(); ++i) {
            const auto& insert = (*rack)[i];
            loadInstrumentFxSlot(chain.slots[i], insert);
            opensampl_input_fx::ExternalFrameInsert external;
            if (opensampl_knob_fx::externalInsertType(insert.type)) {
                const auto parameters = ExternalFx::readInsertParameters(insert.eq);
                external = externalKnobFx.rackInsert(plugins, row, i, insert.type, &parameters);
                chain.slots[i].type = opensampl_input_fx::Type::Off;
            }
            chain.setExternalInsert(i, external);
        }
        chain.setSidechainFrame(&arrangerSidechainFrame);
        chain.updateEqCoefficients(float(audio_rate));
    };
    prepare(looperInputFx, looperInputRack, ExternalFx::looperInput);
    prepare(looperFx, looperRack, ExternalFx::looperPlayback);
}

float OpenSamplApp::looperClick(LooperTake* take, double beatFrames, int barBeats, bool enabled) {
    const auto state = take ? take->state.load(std::memory_order_relaxed) : LooperState::Paused;
    const bool counting = state == LooperState::CountIn;
    if (take && state != LooperState::Paused) {
        beatFrames = take->beatFrames;
        barBeats = take->barBeats;
    }
    const bool reset = looperClockReset.load(std::memory_order_relaxed) &&
        looperClockReset.exchange(false, std::memory_order_relaxed);
    if (reset) {
        looperClickFramesLeft = 0;
        looperClockBeat = 0;
        looperClickAge = 0;
        looperLeadBeats = 0;
    }
    if (counting && looperLeadBeats == 0) looperLeadBeats = 4;
    else if (!counting) looperLeadBeats = 0;
    if (looperClickFramesLeft <= 0.0) {
        if (counting && looperLeadBeats < 0) {
            auto expected = LooperState::CountIn;
            take->state.compare_exchange_strong(expected, LooperState::Recording, std::memory_order_release);
            looperLeadBeats = 0;
            looperClockBeat = 0;
        }
        looperClickAccent = looperClockBeat == 0;
        looperBeat.store(looperLeadBeats > 0 ? 4 - looperLeadBeats : enabled ? looperClockBeat : -1,
                         std::memory_order_relaxed);
        looperClickAge = (enabled || looperLeadBeats > 0) ? std::max(1u, audio_rate / 45) : 0;
        looperClickPhase = 0.f;
        if (looperLeadBeats > 0 && --looperLeadBeats == 0) looperLeadBeats = -1;
        looperClockBeat = (looperClockBeat + 1) % (looperLeadBeats != 0 ? 4 : barBeats);
        looperClickFramesLeft += beatFrames;
    }
    --looperClickFramesLeft;
    if ((!enabled && !counting) || looperClickAge <= 0) return 0.f;
    const float envelope = float(looperClickAge--) / float(std::max(1u, audio_rate / 45));
    const float sample = std::sin(looperClickPhase) * envelope * (looperClickAccent ? .22f : .15f);
    looperClickPhase += 6.2831853f * (looperClickAccent ? 1450.f : 1000.f) / float(audio_rate);
    return sample;
}

void OpenSamplApp::mixLooper(LooperTake& take, float inputL, float inputR, bool monitorInput,
                            float& left, float& right) {
    auto state = take.state.load(std::memory_order_relaxed);
    const size_t frames = take.pcm.size() / 2;
    if (take.rewind.load(std::memory_order_relaxed) && take.rewind.exchange(false, std::memory_order_relaxed)) {
        take.cursor = 0;
        take.atLoopEnd = take.manualOverdubQueued.load(std::memory_order_acquire);
        take.playhead.store(0, std::memory_order_relaxed);
    }
    if (take.undoRequested.load(std::memory_order_acquire) &&
        take.undoRequested.exchange(false, std::memory_order_acq_rel)) {
        take.restoreEnd = take.undoFrames;
        take.restoreFramesLeft = frames;
        take.undoFrames = 0;
        take.hasUndo.store(false, std::memory_order_release);
        take.waveformBin = LooperTake::waveformBins;
        for (size_t i = 0; i < take.peaks.size(); ++i)
            take.peaks[i].store(take.undoPeaks[i], std::memory_order_relaxed);
    }

    const bool frozen = take.exportFreeze.load(std::memory_order_acquire);
    if (frozen && !take.exportReady.load(std::memory_order_relaxed)) {
        take.exportedUndoPrefix = take.restoreFramesLeft ? take.restoreEnd : 0;
        take.exportReady.store(true, std::memory_order_release);
    }
    const bool autoOverdub = looperOverdubEnabled.load(std::memory_order_relaxed);
    const bool canOverdub = !frozen && take.undoReady.load(std::memory_order_acquire) && !take.restoreFramesLeft;
    const bool enabled = autoOverdub && canOverdub;
    if (state == LooperState::Overdub && !enabled) {
        auto expected = LooperState::Overdub;
        if (take.state.compare_exchange_strong(expected, LooperState::Playing)) state = LooperState::Playing;
        else state = expected;
    }
    if (state == LooperState::Playing && take.atLoopEnd && canOverdub) {
        const bool manual = take.manualOverdubQueued.load(std::memory_order_relaxed) &&
            take.manualOverdubQueued.exchange(false, std::memory_order_acq_rel);
        if (manual || autoOverdub) {
            auto expected = LooperState::Playing;
            const auto next = manual ? LooperState::ManualOverdub : LooperState::Overdub;
            if (take.state.compare_exchange_strong(expected, next)) state = next;
            else state = expected;
        }
    }
    take.atLoopEnd = false;
    const bool recordingLoop = state == LooperState::Recording;
    const bool overdubbing = state == LooperState::Overdub || state == LooperState::ManualOverdub;
    const bool playingLoop = state == LooperState::Playing || overdubbing;
    float sourceL = inputL, sourceR = inputR;
    if (recordingLoop || overdubbing || monitorInput) processLooperInput(sourceL, sourceR);
    float l = 0.f, r = 0.f;
    if (recordingLoop || playingLoop) {
        const size_t at = 2 * take.cursor;
        if (playingLoop && take.restoreFramesLeft) {
            if (!frozen) {
                if (take.cursor < take.restoreEnd) {
                    take.pcm[at] = take.undoPcm[at];
                    take.pcm[at + 1] = take.undoPcm[at + 1];
                }
                --take.restoreFramesLeft;
            }
        }
        if (playingLoop) {
            constexpr size_t edgeFrames = 64;
            const float edge = float(std::min({take.cursor, frames - 1 - take.cursor, edgeFrames})) / float(edgeFrames);
            const auto& data = frozen && take.restoreFramesLeft && take.cursor < take.restoreEnd ? take.undoPcm : take.pcm;
            l = float(data[at]) * pcmScale * edge;
            r = float(data[at + 1]) * pcmScale * edge;
        }
        if (overdubbing) {
            if (take.cursor == 0) {
                take.undoFrames = 0;
                for (size_t i = 0; i < take.peaks.size(); ++i)
                    take.undoPeaks[i] = take.peaks[i].load(std::memory_order_relaxed);
            }
            take.undoPcm[at] = take.pcm[at];
            take.undoPcm[at + 1] = take.pcm[at + 1];
            if (!take.undoFrames) take.hasUndo.store(true, std::memory_order_release);
            take.undoFrames = take.cursor + 1;
        }
        if (recordingLoop || overdubbing) {
            const auto write = [&](size_t channel, float input) {
                const int prior = overdubbing ? int(take.pcm[at + channel]) : 0;
                const int sample = int(std::clamp(input, -1.f, 1.f) * 32768.f);
                take.pcm[at + channel] = int16_t(std::clamp(prior + sample, -32768, 32767));
            };
            write(0, sourceL);
            write(1, sourceR);
            const size_t bin = take.cursor * LooperTake::waveformBins / frames;
            if (bin != take.waveformBin || take.cursor == 0) {
                take.waveformBin = bin;
                take.waveformPeak = 0;
                take.peaks[bin].store(0, std::memory_order_relaxed);
            }
            const int peak = std::max(std::abs(int(take.pcm[at])), std::abs(int(take.pcm[at + 1])));
            if (peak > take.waveformPeak) {
                take.waveformPeak = peak;
                take.peaks[bin].store(peak, std::memory_order_relaxed);
            }
        }
        if (++take.cursor == frames) {
            take.cursor = 0;
            take.atLoopEnd = true;
            if (state == LooperState::ManualOverdub) {
                auto expected = LooperState::ManualOverdub;
                take.state.compare_exchange_strong(expected, LooperState::Playing, std::memory_order_release);
            }
            if (recordingLoop) {
                take.progress.store(frames, std::memory_order_release);
                auto expected = LooperState::Recording;
                take.state.compare_exchange_strong(expected, LooperState::Playing, std::memory_order_release);
            }
        }
        if (take.cursor % audio_frames == 0) {
            take.playhead.store(take.cursor, std::memory_order_relaxed);
            if (recordingLoop && take.cursor) take.progress.store(take.cursor, std::memory_order_relaxed);
        }
    }
    if (state != LooperState::Paused || monitorInput)
        mixLooperSignal(l, r, sourceL, sourceR, monitorInput, left, right);
}

void OpenSamplApp::processLooperInput(float& l, float& r) {
    if (looperInputFx.hasActiveSlots) looperInputFx.processPrepared(l, r, float(audio_rate));
}

void OpenSamplApp::mixLooperSignal(float l, float r, float inputL, float inputR,
                                   bool monitor, float& left, float& right) {
    if (looperFx.hasActiveSlots) looperFx.processPrepared(l, r, float(audio_rate));
    left += l + (monitor ? inputL : 0.f);
    right += r + (monitor ? inputR : 0.f);
}

void OpenSamplApp::drawLooper(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto label = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    label(looperRackOpen ? (looperEditingInput ? "INPUT INSERTS" : "LOOP INSERTS") : "LOOPER", 12, 3, 296, 26, 19.f, ink);
    if (looperExportOpen) {
        label(looperExportPadPicker ? "EXPORT TO PAD" : "EXPORT LOOP", 12, 3, 260, 26, 19.f, ink);
        if (looperExportPadPicker) {
            label(looperExportPad < 0 ? "TAP A PAD" : "PAD " + juce::String(looperExportPad % 16 + 1),
                  20, 73, 280, 35, 17.f, accent);
            label("B1 BACK     B3 ASSIGN", 20, 155, 280, 26, 13.f, muted);
        } else {
            label("B2  SAVE WAV TO SD", 20, 60, 280, 32, 14.f, ink);
            label("PUSH  SELECT PAD", 20, 96, 280, 32, 14.f, ink);
            label("B3  PLACE AT ARRANGER PLAYHEAD", 20, 132, 280, 32, 14.f, ink);
            label("B1 BACK", 20, 193, 280, 23, 12.f, muted);
        }
        if (looperMessage.isNotEmpty()) label(looperMessage, 20, 215, 280, 19, 10.f, accent);
        return;
    }
    if (looperRackOpen) {
        const auto rack = std::atomic_load(looperEditingInput ? &looperInputRack : &looperRack);
        const auto& fx = (*rack)[size_t(looperSlot)];
        if (looperFxDetail && opensampl_knob_fx::externalInsertType(fx.type)) {
            label("B1 BACK", 12, 37, 296, 20, 10.f, accent);
            const auto name = externalKnobFx.insertName(fx.type);
            using ExternalFx = opensampl_knob_fx::ExternalFx;
            const size_t row = looperEditingInput ? ExternalFx::looperInput : ExternalFx::looperPlayback;
            if (!externalKnobFx.drawInsertPanel(g, fx.type, fx.mix, bpm.load(), fx.bypass, row, size_t(looperSlot)) &&
                !externalKnobFx.drawMappedKnobs(g, fx.type, fx.mix, fx.bypass, shiftHeld.load(),
                                                ExternalFx::readInsertParameters(fx.eq))) {
                label(name, 22, 82, 270, 27, 16.f, ink);
                label("K2 MIX  " + juce::String(juce::roundToInt(fx.mix * 100.f)) + "%", 22, 122, 270, 20, 13.f, accent);
                label(fx.bypass ? "B3 ENABLE" : "B3 BYPASS", 22, 160, 270, 20, 10.f, muted);
            }
            return;
        }
        label(looperFxDetail ? "B1 BACK     WHEEL PARAM     B3 BYPASS" : "B1 BACK     K3 EFFECT     B2 / PUSH EDIT",
              12, 37, 296, 20, 10.f, accent);
        const int first = looperFxDetail ? looperParameter / 4 * 4 : looperSlot / 4 * 4;
        const int count = looperFxDetail ? opensampl_fx::arrangerParameterCount(fx.type) : int(rack->size());
        for (int i = first; i < std::min(first + 4, count); ++i) {
            const int y = 66 + 34 * (i - first);
            const bool selectedRow = i == (looperFxDetail ? looperParameter : looperSlot);
            g.setColour(selectedRow ? selected : opensampl_popup::surface);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 29.f, 4.f);
            const auto& item = (*rack)[size_t(looperSlot)];
            const auto name = looperFxDetail ? juce::String(opensampl_fx::arrangerAutomationParameterName(fx.type, i)) :
                juce::String(i + 1) + "   " + (opensampl_knob_fx::externalInsertType((*rack)[size_t(i)].type) ?
                    externalKnobFx.insertName((*rack)[size_t(i)].type) :
                    juce::String(opensampl_fx::arrangerEffectName((*rack)[size_t(i)].type)));
            auto values = item;
            const juce::String value = looperFxDetail ? juce::String(juce::roundToInt(parameterValue(values, i) * 100.f)) + "%" :
                ((*rack)[size_t(i)].type && !(*rack)[size_t(i)].bypass ? "ON" : "OFF");
            label(name, 22, y, 210, 29, 13.f, selectedRow ? accent : ink);
            label(value, 250, y, 55, 29, 12.f, muted);
        }
        label(looperFxDetail ? "K1-K3 / FADER VALUE" : "K1 INPUT / LOOP     WHEEL SLOT", 12, 209, 296, 20, 11.f, muted);
        return;
    }
    const auto take = std::atomic_load(&looperTake);
    const auto state = take ? take->state.load() : LooperState::Paused;
    const char* status = !take ? "READY" : state == LooperState::CountIn ? "COUNT-IN" :
        state == LooperState::Recording ? "RECORDING" : state == LooperState::Overdub || state == LooperState::ManualOverdub ? "OVERDUB" :
        take->manualOverdubQueued.load() ? "OVERDUB QUEUED" :
        state == LooperState::Playing ? "PLAYING" : "STOPPED";
    const bool resampling = looperResampleInstrument.load(std::memory_order_relaxed);
    label(resampling ? "B1 BACK     INSTR LIVE     B3 INSERTS" :
          looperMonitor.load() ? "B1 BACK     B2 MON ON     B3 INSERTS" : "B1 BACK     B2 MON OFF     B3 INSERTS",
          12, 37, 296, 20, 10.f, accent);
    card(g, {12.f, 62.f, 296.f, 135.f});
    label(status, 25, 72, 150, 28, 17.f, accent);
    const bool counting = state == LooperState::CountIn;
    const int count = !counting ? 0 : take->arrangementTick >= 0
        ? std::max(1, countInRemaining.load(std::memory_order_relaxed))
        : std::clamp(4 - looperBeat.load(std::memory_order_relaxed), 1, 4);
    opensampl_display::transportRhythm(g, metronomeEnabled.load(), state != LooperState::Paused,
        countInEnabled.load(), count, bpm.load(), accent, 77.f);
    const auto source = arrangerInputSource.load();
    label(looperOverdubEnabled.load() ? "K1 OD ON" : "K1 OD OFF", 25, 103, 80, 18, 10.f, ink);
    label("K2  " + juce::String(loopBars[size_t(looperBarsIndex)]) + " BARS", 111, 103, 81, 18, 10.f, ink);
    if (resampling) {
        label("K3  RESAMPLE", 195, 103, 101, 18, 10.f, ink);
        label("ACTIVE INSTRUMENT", 187, 117, 111, 12, 9.f, ink);
    } else {
        label("K3  " + juce::String(inputNames[size_t(source)]), 195, 103, 101, 18, 10.f, ink);
    }
    label(looperArrangementEnabled ? "SHIFT+B2  ARRANGER ON" : "SHIFT+B2  ARRANGER OFF",
          25, 117, 158, 12, 9.f, accent);
    constexpr int waveLeft = 25, waveWidth = 270, waveMid = 160;
    g.setColour(background);
    g.fillRoundedRectangle(float(waveLeft), 131.f, float(waveWidth), 55.f, 4.f);
    g.setColour(border);
    g.drawHorizontalLine(waveMid, float(waveLeft), float(waveLeft + waveWidth));
    if (take) {
        g.setColour(accent);
        for (size_t i = 0; i < take->peaks.size(); ++i) {
            const int x = waveLeft + int(i * waveWidth / take->peaks.size());
            const int height = take->peaks[i].load(std::memory_order_relaxed) * 27 / 32768;
            if (height > 0) g.drawVerticalLine(x, float(waveMid - height), float(waveMid + height + 1));
        }
        const int x = waveLeft + int(take->playhead.load() * waveWidth / (take->pcm.size() / 2));
        g.setColour(ink);
        g.drawVerticalLine(x, 129.f, 184.f);
    }
    if (looperEraseConfirm) label("CLEAR LOOP?   B1 CANCEL   B3 CLEAR", 12, 202, 296, 22, 12.f, accent);
    else if (looperMessage.isNotEmpty()) label(looperMessage, 12, 202, 296, 22, 12.f, accent);
    else label(!take ? "SAMPLE RECORD TO START" : state == LooperState::Recording || counting ?
               "STOP TO CANCEL   |   SHIFT+- UNDO" : state == LooperState::ManualOverdub ?
               "SAMPLE RECORD ENDS OVERDUB" : "SAMPLE REC OVERDUB  |  S+B3 EXPORT",
               12, 202, 296, 22, 11.f, ink);
}
