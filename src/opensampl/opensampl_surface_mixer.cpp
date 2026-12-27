// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_surface_controls.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/arranger_interaction.h"
#include "opensampl/mute_group.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/pad_colours.h"
#include "opensampl/project_name_presets.h"
#include "opensampl/sample_browser_files.h"
#include "opensampl/sample_trim.h"
#include "opensampl/sequencer_row_labels.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/remote_protocol.h"

using opensampl::padColours;
using opensampl::trimMarkerFrame;
using opensampl::trimMarkerPosition;
using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;
using opensampl_fx::applyEq6Preset;
using opensampl_fx::factoryPreset;
using opensampl_project::projectPresetCategories;
using opensampl_project::projectPresetCategoryCount;
using opensampl_scales::selectableLevelScales;

namespace routing = opensampl_routing;
using routing::flexerMixerChannel;
using opensampl_flexer::flexerPatterns;

using opensampl_surface::inputSlotCount;
using opensampl_surface::stepArrangerMixerChannel;
using opensampl_surface::nextArrangerMixerChannel;
using opensampl_surface::selectArrangerInsert;
using opensampl_surface::initializeAdvancedInsert;

bool OpenSamplApp::surfaceMixerNavigation(const SurfaceEvent& event) {
    if (page.load() == 3 && !sequenceSelector.load() && clearPadConfirm.load() < 0 &&
        !mixerPresetsController.naming() && !mixerPresetsController.confirming()) {
        const bool main = !shiftHeld.load() && event.input.pressed &&
            is_button(event.input, SurfaceButton::Sample);
        const bool arranger = shiftHeld.load() && event.pad == 11 &&
            (event.midi.status & 0xf0) == 0x90 && event.midi.value != 0;
        if (main || arranger) {
            if (arranger) shiftedPadConsumed[11].store(true);
            arrangerInsertMoving = false;
            arrangerInsertMessage.clear();
            arrangerRoutingOpen = false;
            mixerPresetsController.close();
            arrangerInputInsertsOpen.store(false);
            arrangerFxDetailOpen.store(false);
            arrangerMixerOpen.store(false);
            mixerInserts.store(false);
            insertDetail.store(false);
            page.store(main ? 0 : 7);
            return true;
        }
    }
    if (instrumentMixerSurface(event) || mixerPresetsController.surface(event)) return true;
    if (arrangerRoutingSurface(event)) return true;
    if (arrangerInsertClipboardSurface(event)) return true;
    if (isInsertReorderGesture(event)) {
        moveMixerInsert(is_button(event.input, SurfaceButton::Minus) ? -1 : 1);
        return true;
    }
    if (page.load() == 3 && !event.syncing && !arrangerRecordWarning.load() &&
        !sequenceSelector.load() && clearPadConfirm.load() < 0) {
        using ExternalFx = opensampl_knob_fx::ExternalFx;
        if (arrangerMixerOpen.load() && mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
            const int selected = mixerInsertEditorChannel();
            if ((selected >= 0 && selected < arrangerTrackCount) || selected == 33) {
                const auto channel = mixerInsertEditorIndex(selected);
                const auto slot = size_t(std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1));
                const int type = arrangerChannelFxType[channel][slot].load();
                if (opensampl_knob_fx::externalInsertType(type)) {
                    const auto rack = selected == 33 ? ExternalFx::rackCount : channel;
                    const bool shift = shiftHeld.load();
                    if (externalKnobFx.handlePerformance(type, rack, slot, event, shift) ||
                        externalKnobFx.handleEditorControl(type, rack, slot, event.input, shift) ||
                        externalKnobFx.handleMappedKnob(type, arrangerEq6Params[channel][slot],
                                                        event.input, shift)) return true;
                }
            }
        } else if (!arrangerMixerOpen.load() && !instrumentInsertsVisible() &&
                   mixerInserts.load() && insertDetail.load()) {
            const auto pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const auto slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            if (opensampl_knob_fx::externalInsertType(type)) {
                const auto rack = ExternalFx::firstPad + pad;
                const bool shift = shiftHeld.load();
                if (externalKnobFx.handlePerformance(type, rack, slot, event, shift) ||
                    externalKnobFx.handleEditorControl(type, rack, slot, event.input, shift)) return true;
                if (externalKnobFx.handleMappedKnob(type, eq6Params[pad][slot], event.input, shift)) {
                    capturePadInserts(unsigned(pad));
                    return true;
                }
            }
        }
    }
    // Arranger mixer navigation must run before global page/mixer dispatch.
    // Otherwise absolute-control handling and other modal shortcuts swallow it.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) &&
        !arrangerRecordWarning.load() && !sequenceSelector.load() &&
        clearPadConfirm.load() < 0) {
        const bool insertList = mixerInsertEditorOpen() && !arrangerFxDetailOpen.load();
        if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load() && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::TapTempo)) {
            const int channel = mixerInsertEditorChannel();
            const bool input = channel == 32;
            const int slot = std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(),
                0, inputSlotCount - 1);
            const int type = (input ? arrangerInputFxType[slot] :
                arrangerChannelFxType[mixerInsertEditorIndex(channel)][slot]).load();
            if (type == opensampl_fx::arrangerPitchEffect) {
                if (event.input.pressed) startPitchKeyAnalysis(channel, slot);
                return true;
            }
        }
        if (!insertList) arrangerInsertMoving = false;
        if (insertList && is_button(event.input, SurfaceButton::TopMiddle) && !shiftHeld.load()) {
            if (event.input.pressed) {
                arrangerInsertMoving = !arrangerInsertMoving && !playing.load() && !editTakeActive();
                arrangerInsertMessage = arrangerInsertMoving ? "TURN ENCODER TO MOVE" : "";
            }
            return true;
        }
        if (insertList && arrangerInsertMoving) {
            if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
                                        is_button(event.input, SurfaceButton::WheelPush))) {
                arrangerInsertMoving = false;
                arrangerInsertMessage.clear();
                return true;
            }
            if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
                moveMixerInsert(event.input.delta < 0 ? -1 : 1);
                return true;
            }
        }
        // Transport must work from the arranger mixer and its insert pages.
        // This modal handler otherwise consumes navigation before the global
        // transport dispatcher can see it.
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Play)) {
            if (event.input.pressed) {
                playing.store(false);
                currentStep.store(0);
                songPosition.store(0);
                // SHIFT+PLAY on the Arranger starts at the current cursor column.
                // When already playing, preserve the exact transport playhead.
                const int64_t startTick = shiftHeld.load()
                    ? (playing.load() ? midiAbsoluteTick.load() : int64_t(playlistCursorBar.load()) * projectBarTicks())
                    : 0;
                midiAbsoluteTick.store(startTick);
                midiTick.store(int(startTick % projectBarTicks()));
                currentStep.store(int((startTick / 256) % 16));
                playing.store(true);
            }
            return true;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Stop)) {
            if (event.input.pressed) {
                if (arrangerCapture.load()) requestCaptureStop();
                extendMixerAutomationTake(midiAbsoluteTick.load());
                playing.store(false);
                recording.store(false);
                insertAutomationArmed = false;
                mixerAutomationTake = false;
                { std::lock_guard<std::mutex> lock(editMutex); midiEditor.endRecordingTake(); }
                currentStep.store(0);
                songPosition.store(0);
                midiAbsoluteTick.store(0);
                midiTick.store(0);
                stopGeneration.fetch_add(1, std::memory_order_release);
            }
            return true;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::SeqRecord)) {
            if (event.input.pressed) {
                const bool starting = !recording.load();
                // The Arranger Mixer records mixer and insert gestures only.
                if (!starting) extendMixerAutomationTake(midiAbsoluteTick.load());
                mixerAutomationTake = starting;
                recording.store(starting);
                // Arm insert automation for the whole arranger recording take.
                // The performer may navigate into an FX editor after pressing REC.
                insertAutomationArmed = starting;
                if (starting) { selectedInsertAutomationClip = 0; automationTakeFirstClipId = nextInsertAutomationClipId; }
                // Recording from the mixer must drive the same transport as REC
                // on the main Arranger; otherwise no automation ticks advance.
                if (starting && !playing.load()) {
                    const int64_t startTick = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
                    midiAbsoluteTick.store(startTick);
                    midiTick.store(int(startTick % projectBarTicks()));
                    playing.store(true);
                }
            }
            return true;
        }
        if (is_control(event.input, SurfaceControl::Wheel)) {
            if (!event.syncing && event.input.delta != 0) {
                const int ch = mixerInsertEditorChannel();
                if (mixerInsertEditorOpen()) {
                    const size_t channel = mixerInsertEditorIndex(ch);
                    auto& slotState = ch == 32 ? arrangerInputFxSlot : arrangerChannelFxSlot;
                    const int countSlots = inputSlotCount;
                    const size_t slot = size_t(std::clamp(slotState.load(), 0, countSlots - 1));
                    if (arrangerFxDetailOpen.load()) {
                        const int type = ch == 32 ? arrangerInputFxType[slot].load() : arrangerChannelFxType[channel][slot].load();
                        const int count = opensampl_fx::arrangerParameterCount(type);
                        const int selected = std::clamp(arrangerFxParameter.load(), 0, count-1);
                        if (type == int(opensampl_input_fx::Type::Eq6) && shiftHeld.load()) {
                            auto& parameter = arrangerEq6Params[ch == 32 ? 33 : channel][slot][size_t(selected)];
                            float value;
                            if (selected >= 18) {
                                const int curve = std::clamp(int(parameter.load() * 3.f), 0, 2);
                                value = (float(std::clamp(curve + event.input.delta, 0, 2)) + 0.5f) / 3.f;
                            } else {
                                value = std::clamp(parameter.load() + float(event.input.delta) / 127.f, 0.f, 1.f);
                            }
                            parameter.store(value);
                            captureInsertAutomation(ch, int(slot), selected, value);
                        } else {
                            arrangerFxParameter.store(type == int(opensampl_input_fx::Type::Eq6) ?
                                opensampl_fx::stepEq6Parameter(selected, event.input.delta) :
                                (selected + event.input.delta % count + count) % count);
                        }
                    } else if (shiftHeld.load()) {
                        auto& type = ch == 32 ? arrangerInputFxType[slot] : arrangerChannelFxType[channel][slot];
                        auto& bypass = ch == 32 ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[channel][slot];
                        auto& mix = ch == 32 ? arrangerInputFxMix[slot] : arrangerChannelFxMix[channel][slot];
                        const int previous = type.load();
                        const int next = (ch < arrangerTrackCount || ch == 33) ? externalKnobFx.stepInsert(previous, event.input.delta) :
                            opensampl_fx::cycleArrangerEffect(previous, event.input.delta);
                        auto& controls = arrangerEq6Params[channel][slot];
                        if (previous != next) {
                            if (opensampl_knob_fx::ExternalFx::readInsertParameters(controls).edited)
                                applyEq6Preset(controls, 0);
                            if (opensampl_knob_fx::externalInsertType(next)) {
                                mix.store(1.f);
                                opensampl_knob_fx::ExternalFx::resetInsertParameters(controls);
                            }
                        }
                        auto& amount = ch == 32 ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[channel][slot];
                        initializeAdvancedInsert(previous, next, amount, mix,
                            arrangerAdvancedParams[ch == 32 ? 33 : channel][slot].data());
                        if (routing::isBus(ch) && ch >= routing::firstMixerBus + routing::subs && previous != next) mix.store(1.f);
                        selectArrangerInsert(type, bypass, mix, next);
                    } else slotState.store((slotState.load() + event.input.delta % countSlots + countSlots) % countSlots);
                } else {
                    arrangerMixerChannel.store(stepArrangerMixerChannel(ch, event.input.delta));
                }
            }
            return true;
        }
        // Handle encoder confirmation in the arranger mixer modal itself.
        // Do not rely on the later generic mixer dispatch, which may be
        // bypassed by modal routing on the hardware event path.
        if (is_button(event.input, SurfaceButton::WheelPush)) {
            if (event.input.pressed) {
                if (mixerInsertEditorOpen()) {
                    const int channel = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
                    const int slot = channel == 32 ? arrangerInputFxSlot.load()
                                                   : arrangerChannelFxSlot.load();
                    const size_t index = size_t(std::clamp(slot, 0, inputSlotCount - 1));
                    const int type = channel == 32 ? arrangerInputFxType[index].load()
                        : arrangerChannelFxType[mixerInsertEditorIndex(channel)][index].load();
                    if (type != 0 && channel == 32 && arrangerFxDetailOpen.load() && shiftHeld.load()) {
                        auto& bypass = arrangerInputFxBypass[index];
                        bypass.store(!bypass.load());
                    } else if (type != 0) {
                        arrangerFxDetailOpen.store(!arrangerFxDetailOpen.load());
                        arrangerFxParameter.store(0);
                    }
                } else if (shiftHeld.load() && mixerInsertEditorChannel() == 32) {
                    const size_t slot = size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                    arrangerInputFxBypass[slot].store(!arrangerInputFxBypass[slot].load());
                } else {
                    arrangerMixerChannel.store(nextArrangerMixerChannel(mixerInsertEditorChannel()));
                }
            }
            return true;
        }
        if (!mixerInsertEditorOpen() && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::TopMiddle)) {
            const int track = mixerInsertEditorChannel();
            if (event.input.pressed && track >= 0 && track < arrangerTrackCount) {
                bounceSelection.store(uint32_t(1) << track);
                bounceConfirmTrack.store(track);
            } else if (event.input.pressed && track == 32) {
                openInputSourcePicker();
            }
            return true;
        }
        // IN monitoring is available from the mixer and both insert views.
        // Use the same buttons for channel mute/solo on the regular mixer.
        const int mixerChannel = mixerInsertEditorChannel();
        const bool inputChannel = mixerChannel == 32;
        if (mixerChannel != flexerMixerChannel && mixerInsertEditorOpen() &&
            arrangerFxDetailOpen.load() && is_button(event.input, SurfaceButton::TopMiddle)) {
            const size_t channel = (inputChannel ? size_t(33) : mixerInsertEditorIndex(mixerChannel));
            const auto& selection = inputChannel ? arrangerInputFxSlot : arrangerChannelFxSlot;
            const size_t slot = size_t(std::clamp(selection.load(), 0, inputSlotCount - 1));
            const int type = inputChannel ? arrangerInputFxType[slot].load() :
                arrangerChannelFxType[channel][slot].load();
            if (opensampl_knob_fx::externalInsertType(type) && shiftHeld.load()) return true;
            if (shiftHeld.load() && type != 0 && type != opensampl_fx::arrangerTapeEffect) {
                if (event.input.pressed) applyArrangerPreset(mixerChannel, int(slot), type);
                return true;
            }
            if (type == opensampl_fx::arrangerPitchEffect && !shiftHeld.load()) {
                if (event.input.pressed) startPitchKeyAnalysis(mixerChannel, int(slot));
                return true;
            }
            if (inputChannel && type == opensampl_fx::arrangerTapeEffect && !shiftHeld.load()) {
                if (event.input.pressed)
                    arrangerInputFxBypass[slot].store(!arrangerInputFxBypass[slot].load());
                return true;
            }
            if (opensampl_fx::isAdvancedDelay(type) && !shiftHeld.load()) {
                if (event.input.pressed) {
                    auto& sync = arrangerAdvancedParams[channel][slot][1];
                    const float value = sync.load() >= .5f ? 0.f : 1.f;
                    sync.store(value);
                    captureInsertAutomation(mixerChannel, int(slot), 3, value);
                }
                return true;
            }
        }
        if (!inputChannel && mixerChannel != flexerMixerChannel && mixerInsertEditorOpen() &&
            arrangerFxDetailOpen.load() && is_button(event.input, SurfaceButton::TopRight)) {
            const auto channel = mixerInsertEditorIndex(mixerChannel);
            const auto slot = size_t(std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1));
            if (arrangerChannelFxType[channel][slot].load() != 0) {
                if (event.input.pressed)
                    arrangerChannelFxBypass[channel][slot].store(!arrangerChannelFxBypass[channel][slot].load());
                return true;
            }
        }
        if ((inputChannel || !mixerInsertEditorOpen()) &&
            (is_button(event.input, SurfaceButton::TopMiddle) ||
             is_button(event.input, SurfaceButton::TopRight))) {
            if (event.input.pressed) {
                const bool middle = is_button(event.input, SurfaceButton::TopMiddle);
                if (inputChannel) {
                    if (middle) setMixerAutomation(32, Mute, !arrangerInputMute.load(), true);
                    else if (shiftHeld.load()) arrangerRecordWet.store(!arrangerRecordWet.load());
                    else arrangerInputMonitor.store(!arrangerInputMonitor.load());
                } else if (routing::isBus(mixerChannel)) {
                    const size_t bus = size_t(mixerChannel - routing::firstMixerBus);
                    auto& state = middle ? arrangerBusMute[bus] : arrangerBusSolo[bus];
                    state.store(!state.load());
                } else if (mixerChannel < arrangerTrackCount) {
                    auto& state = middle ? arrangerMuted[size_t(mixerChannel)] : arrangerSolo[size_t(mixerChannel)];
                    setMixerAutomation(mixerChannel, middle ? Mute : Solo, !state.load(), true);
                }
            }
            return true;
        }
        if (is_button(event.input, SurfaceButton::TopLeft)) {
            if (event.input.pressed) {
                // Back is always contextual: FX detail -> Arranger Inserts ->
                // Arranger Mixer -> Arranger. Never enter the Pad Mixer.
                // Check inserts before SHIFT so held SHIFT cannot accidentally
                // toggle into a different mixer while navigating backwards.
                if (mixerInsertEditorOpen()) {
                    if (arrangerFxDetailOpen.load()) arrangerFxDetailOpen.store(false);
                    else { arrangerInputInsertsOpen.store(false); arrangerFxDetailOpen.store(false); }
                    page.store(3);
                } else if (shiftHeld.load()) {
                    if (mixerChannel != flexerMixerChannel) {
                        arrangerFxDetailOpen.store(false);
                        arrangerInputInsertsOpen.store(true);
                    }
                } else {
                    if (mixerChannel >= arrangerTrackCount && mixerChannel < timelineTrackCount)
                        playlistTrack.store(mixerChannel);
                    arrangerMixerOpen.store(false);
                    page.store(7);
                }
            }
            return true;
        }
        if (is_button(event.input, SurfaceButton::PadFx)) {
            if (event.input.pressed && mixerChannel != flexerMixerChannel) { arrangerFxDetailOpen.store(false); arrangerInputInsertsOpen.store(!mixerInsertEditorOpen()); }
            return true;
        }
        if (arrangerMixerOpen.load() && is_button(event.input, SurfaceButton::Mute) && !shiftHeld.load()) {
            if (event.input.pressed && mixerChannel < arrangerTrackCount) {
                setMixerAutomation(mixerChannel, Mute, !arrangerMuted[size_t(mixerChannel)].load(), true);
            }
            return true;
        }
        if (arrangerMixerOpen.load() && (is_button(event.input, SurfaceButton::Mute) ||
            is_button(event.input, SurfaceButton::Seq))) {
            if (event.input.pressed) {
                arrangerInputInsertsOpen.store(false);
                arrangerMixerOpen.store(false);
                page.store(7);
            }
            return true;
        }
    }
    return false;
}

bool OpenSamplApp::surfaceMixerControls(const SurfaceEvent& event) {
    // Mixer fader: absolute 0..127. In an FX detail editor it adjusts the
    // encoder-selected parameter; on the mixer it controls channel volume.
    // Scope this before the existing K1/K2/K3 handlers so the fader cannot
    // accidentally change insert type, pan, or another screen's zoom.
    if (page.load() == 3 && !event.syncing &&
        is_control(event.input, SurfaceControl::Fader)) {
        const float position = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
        if (arrangerMixerOpen.load() || instrumentInsertsVisible()) {
            const int channel = mixerInsertEditorChannel();
            if (channel == flexerMixerChannel) {
                arrangerFlexerMix.store(position);
                return true;
            }
            if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
                const bool input = channel == 32;
                const size_t ch = mixerInsertEditorIndex(channel);
                const size_t fx = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
                const int type = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[ch][fx].load();
                const int index = opensampl_fx::externalInsertType(type) ? 1 :
                    std::clamp(arrangerFxParameter.load(), 0, opensampl_fx::arrangerParameterCount(type) - 1);
                std::atomic<float>* target = nullptr;
                if (type == 9 && index < 20)
                    target = &arrangerEq6Params[input ? 33 : ch][fx][size_t(index)];
                else if (index == 0) target = input ? &arrangerInputFxAmount[fx] : &arrangerChannelFxAmount[ch][fx];
                else if (index == 1) target = input ? &arrangerInputFxMix[fx] : &arrangerChannelFxMix[ch][fx];
                else if (opensampl_fx::isAdvancedArrangerEffect(type))
                    target = &arrangerAdvancedParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if (type == 2 && index - 2 < 5)
                    target = &arrangerCompressorParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if (type == opensampl_fx::arrangerPitchEffect && index < 6)
                    target = &arrangerPitchParams[input ? 33 : ch][fx][size_t(index - 2)];
                else if ((type == 5 || type == 6 || type == 7) && index - 2 < 3)
                    target = &arrangerTimeFxParams[input ? 33 : ch][fx][size_t(index - 2)];
                if (target) {
                    if (type == opensampl_fx::arrangerPitchEffect) {
                        const float previous = target->load();
                        const float value = opensampl_pitch::panelControl(index, position, previous);
                        if (value != previous) {
                            target->store(value);
                            captureInsertAutomation(channel, int(fx), index, value);
                        }
                    } else {
                        target->store(position);
                        captureInsertAutomation(channel, int(fx), index, position);
                    }
                }
            } else if (!mixerInsertEditorOpen()) {
                const float gain = opensampl_fader::gain(position);
                if (routing::isBus(channel)) arrangerBusGain[size_t(channel - routing::firstMixerBus)].store(gain);
                else setMixerAutomation(channel, Volume, gain * .5f, true);
            }
        } else if (mixerInserts.load() && insertDetail.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const size_t slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            const int index = opensampl_knob_fx::externalInsertType(type) ? 1 :
                std::clamp(insertParameter.load(), 0, opensampl_fx::padParameterCount(type) - 1);
            setPadInsertParameter(unsigned(pad), unsigned(slot), index, position, false);
        } else if (!mixerInserts.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            slots[pad].gain.store(opensampl_fader::gain(position));
            captureSoundKitPad(activePattern.load(), unsigned(pad));
            typedDrumParametersDirty.store(true, std::memory_order_release);
        }
        return true;
    }
    if (page.load() == 3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible() && mixerInserts.load() && insertDetail.load() &&
        !event.syncing && (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2))) {
        const auto pad = unsigned(std::clamp(selectedPad.load(), 0, 127));
        const auto slot = unsigned(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
        const float value = float(event.input.value) / 127.f;
        const bool first = is_control(event.input, SurfaceControl::K1);
        if (opensampl_knob_fx::externalInsertType(insertType[pad][slot].load())) {
            if (!first) setPadInsertParameter(pad, slot, 1, value, false);
            return true;
        }
        if (insertType[pad][slot].load() == 15) {
            if (!first && shiftHeld.load()) {
                if (insertMix[pad][slot].exchange(value) != value) capturePadInserts(pad);
                return true;
            }
            const int selected = insertParameter.load();
            const int band = selected >= 18 ? (selected == 18 ? 0 : 5) : selected / 3;
            setPadInsertParameter(pad, slot, band * 3 + (first ? 0 : 1), value, false);
        } else setPadInsertParameter(pad, slot, first ? 0 : 1, value, false);
        return true;
    }
    // Insert detail K3 selects one of four factory presets for the current
    // effect. A preset changes only the selected pad/slot, not other inserts.
    if (page.load()==3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible() && mixerInserts.load() && insertDetail.load() &&
        !event.syncing && is_control(event.input, SurfaceControl::K3)) {
        const size_t pad=size_t(std::clamp(selectedPad.load(),0,127));
        const size_t slot=size_t(std::clamp(insertSlot.load(),0,padInsertSlots-1));
        const int raw = insertType[pad][slot].load();
        if (opensampl_knob_fx::externalInsertType(raw)) return true;
        if (opensampl_fx::extendedPadEffect(raw)) {
            const int selected = std::clamp(insertParameter.load(), 0, opensampl_fx::padParameterCount(raw) - 1);
            setPadInsertParameter(unsigned(pad), unsigned(slot), selected, float(event.input.value) / 127.f, false);
            return true;
        }
        const int type=std::clamp(raw,0,17);
        const int preset=std::clamp(int(event.input.value)*(type==15 ? 8 : 4)/128,0,type==15 ? 7 : 3);
        if (insertPresetIndex[pad][slot].load()!=preset) {
            const auto& p=factoryPreset(type,std::min(preset,3));
            insertAmount[pad][slot].store(p.amount);
            insertMix[pad][slot].store(p.mix);
            for (int i=0;i<6;++i) insertExtra[pad][slot][size_t(i)].store(p.extra[i]);
            if (type==15) applyEq6Preset(eq6Params[pad][slot], preset);
            insertPresetIndex[pad][slot].store(preset);
            capturePadInserts(unsigned(pad));
        }
        return true;
    }
    // Dedicated insert editors own their knobs before the slot type selector.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) && mixerInsertEditorOpen() &&
        arrangerFxDetailOpen.load() && !event.syncing) {
        const int selected = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
        const bool input = selected == 32;
        const size_t channel = mixerInsertEditorIndex(selected);
        const size_t fx = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
        const int type = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
        if ((selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(type)) {
            if (is_control(event.input, SurfaceControl::K2))
                arrangerChannelFxMix[channel][fx].store(event.input.value / 127.f);
            if (is_control(event.input, SurfaceControl::K1) || is_control(event.input, SurfaceControl::K2) ||
                is_control(event.input, SurfaceControl::K3)) return true;
        }
        if (type == opensampl_fx::arrangerTapeEffect && shiftHeld.load() && is_control(event.input, SurfaceControl::K3)) {
            const int index = int(event.input.value) * 4 / 128;
            const int target = (selected * inputSlotCount + int(fx)) * opensampl_fx::arrangerEffectCount + type;
            if (target != arrangerPresetTarget || index != arrangerPresetIndex) {
                arrangerPresetTarget = target;
                arrangerPresetIndex = (index + 3) % 4;
                applyArrangerPreset(selected, int(fx), type);
            }
            return true;
        }
        const bool basicPanel = type == 1 || (type >= 3 && type <= 8);
        if (basicPanel && !shiftHeld.load()) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            if (knob >= 0) {
                const int parameter = arrangerFxParameter.load() / 3 * 3 + knob;
                if (parameter >= opensampl_fx::arrangerParameterCount(type)) return true;
                const float position = float(event.input.value) / 127.f;
                auto& target = parameter == 0 ? (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]) :
                    parameter == 1 ? (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]) :
                    arrangerTimeFxParams[input ? 33 : channel][fx][size_t(parameter - 2)];
                target.store(position);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, position);
                return true;
            }
        }
        if (type == int(opensampl_input_fx::Type::Eq6)) {
            const bool shifted = shiftHeld.load();
            const float value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
            const int active = std::clamp(arrangerFxParameter.load(), 0, 19);
            const int band = active == 18 ? 0 : active == 19 ? 5 : active / 3;
            int parameter = -1;
            if (is_control(event.input, SurfaceControl::K1)) parameter = band * 3;
            else if (is_control(event.input, SurfaceControl::K2)) {
                if (shifted) {
                    (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]).store(value);
                    return true;
                }
                parameter = band * 3 + 1;
            } else if (is_control(event.input, SurfaceControl::K3)) {
                if (shifted && band != 0 && band != 5) return true;
                parameter = shifted ? (band == 0 ? 18 : 19) : band * 3 + 2;
            }
            if (parameter >= 0) {
                arrangerEq6Params[input ? 33 : channel][fx][size_t(parameter)].store(value);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, value);
                return true;
            }
        } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
            int knob = -1;
            if (is_control(event.input, SurfaceControl::K1)) knob = 0;
            else if (is_control(event.input, SurfaceControl::K2)) knob = 1;
            else if (is_control(event.input, SurfaceControl::K3)) knob = 2;
            const int count = opensampl_fx::arrangerParameterCount(type);
            const int first = std::clamp(arrangerFxParameter.load(), 0, count - 1) / 3 * 3;
            if (knob >= 0) {
                const int parameter = first + knob;
                if (parameter >= count) return true;
                const float value = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
                if (parameter == 0) (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]).store(value);
                else if (parameter == 1) (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]).store(value);
                else arrangerAdvancedParams[input ? 33 : channel][fx][size_t(parameter - 2)].store(value);
                arrangerFxParameter.store(parameter);
                captureInsertAutomation(selected, int(fx), parameter, value);
                return true;
            }
        } else if (type == opensampl_fx::arrangerPitchEffect) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            if (knob >= 0) {
                const int parameter = opensampl_pitch::panelParameters[size_t(knob + (shiftHeld.load() ? 3 : 0))];
                auto& target = parameter == 0 ? (input ? arrangerInputFxAmount[fx] : arrangerChannelFxAmount[channel][fx]) :
                    parameter == 1 ? (input ? arrangerInputFxMix[fx] : arrangerChannelFxMix[channel][fx]) :
                    arrangerPitchParams[input ? 33 : channel][fx][size_t(parameter - 2)];
                const float previous = target.load();
                const float position = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
                const float value = opensampl_pitch::panelControl(parameter, position, previous);
                if (value != previous) {
                    target.store(value);
                    arrangerFxParameter.store(parameter);
                    captureInsertAutomation(selected, int(fx), parameter, value);
                }
                return true;
            }
        }
    }
    // Hardware K1/K2 are absolute MIDI CC 0..127, not relative wheel deltas.
    // Apply them to the currently selected pad only while the mixer is open.
    if (page.load() == 3 && (arrangerMixerOpen.load() || instrumentInsertsVisible()) && !event.syncing) {
        const int channel=mixerInsertEditorChannel();
        if (channel == flexerMixerChannel) {
            if (is_control(event.input, SurfaceControl::K1))
                arrangerFlexerMix.store(float(std::clamp(int(event.input.value), 0, 127)) / 127.f);
        } else if (mixerInsertEditorOpen() && channel!=32) {
            const size_t ch=mixerInsertEditorIndex(channel), fx=size_t(std::clamp(arrangerChannelFxSlot.load(),0,inputSlotCount-1));
            if (is_control(event.input,SurfaceControl::K3)) {
                if (shiftHeld.load()) arrangerChannelFxAmount[ch][fx].store(float(event.input.value)/127.f);
                else {
                    const int type = opensampl_fx::normalizeArrangerEffect(int(event.input.value) * opensampl_fx::arrangerEffectCount / 128);
                    const int previous = arrangerChannelFxType[ch][fx].load();
                    if (previous != type && opensampl_knob_fx::ExternalFx::readInsertParameters(arrangerEq6Params[ch][fx]).edited)
                        applyEq6Preset(arrangerEq6Params[ch][fx], 0);
                    initializeAdvancedInsert(previous, type, arrangerChannelFxAmount[ch][fx],
                        arrangerChannelFxMix[ch][fx], arrangerAdvancedParams[ch][fx].data());
                    if (routing::isBus(channel) && channel >= routing::firstMixerBus + routing::subs &&
                        previous != type) arrangerChannelFxMix[ch][fx].store(1.f);
                    selectArrangerInsert(arrangerChannelFxType[ch][fx], arrangerChannelFxBypass[ch][fx], arrangerChannelFxMix[ch][fx], type);
                }
            }
            if (is_control(event.input,SurfaceControl::K2) && shiftHeld.load())
                arrangerChannelFxMix[ch][fx].store(float(event.input.value)/127.f);
        } else if (routing::isBus(channel)) {
            const size_t bus = size_t(channel - routing::firstMixerBus);
            if (is_control(event.input, SurfaceControl::K1)) arrangerBusGain[bus].store(opensampl_fader::gain(float(event.input.value) / 127.f));
            if (is_control(event.input, SurfaceControl::K2)) arrangerBusPan[bus].store((float(event.input.value) - 63.5f) / 63.5f);
        } else if (channel>=0 && channel<arrangerTrackCount) {
            if (is_control(event.input,SurfaceControl::K1)) setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
            if (is_control(event.input,SurfaceControl::K2)) setMixerAutomation(channel, Pan, float(event.input.value)/127.f, true);
        } else if (channel==32) {
            if (!mixerInsertEditorOpen() && is_control(event.input, SurfaceControl::K3)) {
                if (captureState.load(std::memory_order_acquire) == 0) {
                    const int position = std::clamp(int(event.input.value), 0, 127);
                    const size_t choice = 1 + size_t(position) * (arrangerInputChoices.size() - 1) / 128;
                    arrangerInputSourceRequest.store(int(arrangerInputChoices[choice]), std::memory_order_release);
                }
                return true;
            }
            if (is_control(event.input,SurfaceControl::K1)) setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
            if (is_control(event.input,SurfaceControl::K2)) {
                if (shiftHeld.load()) {
                    const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                    arrangerInputFxMix[fx].store(float(event.input.value)/127.f);
                } else {
                    setMixerAutomation(channel, Pan, float(event.input.value)/127.f, true);
                }
            }
            if (is_control(event.input,SurfaceControl::K3)) {
                const size_t fx=size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                if (shiftHeld.load()) arrangerInputFxAmount[fx].store(float(event.input.value)/127.f);
                else {
                    const int type = opensampl_fx::normalizeArrangerEffect(int(event.input.value) * opensampl_fx::arrangerEffectCount / 128);
                    initializeAdvancedInsert(arrangerInputFxType[fx].load(), type, arrangerInputFxAmount[fx],
                        arrangerInputFxMix[fx], arrangerAdvancedParams[33][fx].data());
                    selectArrangerInsert(arrangerInputFxType[fx], arrangerInputFxBypass[fx], arrangerInputFxMix[fx], type);
                }
            }
        } else if (channel==33 && is_control(event.input,SurfaceControl::K1)) {
            setMixerAutomation(channel, Volume, opensampl_fader::gain(float(event.input.value) / 127.f) * .5f, true);
        }
        return true;
    }
    if (page.load() == 3 && !event.syncing && !arrangerMixerOpen.load() && !instrumentInsertsVisible()) {
        const size_t selected = size_t(std::clamp(selectedPad.load(), 0, 127));
        if (!mixerInserts.load() && is_control(event.input, SurfaceControl::K1))
            { slots[selected].gain.store(opensampl_fader::gain(float(event.input.value) / 127.f));
            captureSoundKitPad(activePattern.load(), unsigned(selected));
            typedDrumParametersDirty.store(true, std::memory_order_release); }
        else if (!mixerInserts.load() && is_control(event.input, SurfaceControl::K2))
            { slots[selected].pan.store(std::clamp((float(event.input.value) - 63.5f) / 63.5f, -1.0f, 1.0f));
            // The sequencer plays immutable per-sequence pad snapshots.
            // Update the active sequence too, otherwise its old pan overrides
            // the live Pad Mixer control on the next note trigger.
            captureSoundKitPad(activePattern.load(std::memory_order_relaxed), unsigned(selected));
            typedDrumParametersDirty.store(true, std::memory_order_release); }
    }
    return false;
}
