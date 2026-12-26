// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/samplos_plugin_api.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/mixer_fader.h"
#include "opensampl/popup_style.h"
#include "opensampl/shared_fx_parameters.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl_scales::levelScaleSemitone;

int OpenSamplApp::instrumentChangeSequence(int sequence) {
    const int currentPage = page.load();
    if (currentPage != 7 || !usesArrangerPlayback(currentPage)) return sequence;
    const auto number = std::to_string(sequence + 1);
    if (std::none_of(playlist.clips().begin(), playlist.clips().end(),
                     [&](const auto& clip) { return clipUsesSequence(clip, number); })) {
        manualArrangerRecordSequence = sequence;
        return sequence;
    }
    if (recording.load()) return -1;
    const int destination = freeArrangerSequence();
    if (destination < 0) {
        notice.store(2);
        return -1;
    }

    // The clip keeps its original sequence and instrument. The new sound
    // becomes the live instrument, with an empty grid for the next take.
    captureSoundKit(destination);
    activePattern.store(destination);
    sequenceCreated[size_t(destination)].store(true);
    manualArrangerRecordSequence = destination;
    return destination;
}

int OpenSamplApp::instrumentBrowserCount() const {
    return int(opensampl_instruments::names.size() + externalKnobFx.instrumentCount());
}

juce::String OpenSamplApp::instrumentDisplayName(const InstrumentAssignment& assignment) const {
    if (assignment.externalUid) return externalKnobFx.instrumentName(assignment.externalUid);
    return opensampl_instruments::names[size_t(assignment.type)];
}

bool OpenSamplApp::loadExternalInstrument(int sequence, uint32_t uid) {
    if (externalKnobFx.instrumentIndex(uid) < 0) return false;
    const auto current = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (current && current->externalUid == uid) return true;
    sequence = instrumentChangeSequence(sequence);
    if (sequence < 0) return false;
    auto next = std::make_shared<InstrumentAssignment>();
    next->type = opensampl_instruments::Instrument::External;
    next->externalUid = uid;
    next->controls.fill(0.f);
    next->controls[opensampl_instruments::outputControl] = 1.f;
    externalKnobFx.instrumentDefaults(uid, 0, next->controls.data());
    std::atomic_store(&sequenceInstruments[size_t(sequence)],
        std::shared_ptr<const InstrumentAssignment>(std::move(next)));
    sequenceCreated[size_t(sequence)].store(true);
    return true;
}

void OpenSamplApp::loadInstrumentPreset(int sequence, opensampl_instruments::Instrument type, int preset) {
    if (type == opensampl_instruments::Instrument::XLand) {
        requestXLandLoad(sequence, preset);
        return;
    }
    const auto current = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (!current || current->type != type || current->presetIndex != preset)
        sequence = instrumentChangeSequence(sequence);
    if (sequence < 0) return;
    auto next = std::make_shared<InstrumentAssignment>();
    next->type = type;
    if (current && current->type == type) next->mixerInserts = current->mixerInserts;
    next->presetIndex = std::clamp(preset, 0, int(opensampl_instruments::presetCount(type)) - 1);
    next->controls = opensampl_instruments::instrumentPreset(type, next->presetIndex);
    next->updatePatch();
    std::atomic_store(&sequenceInstruments[size_t(sequence)],
        std::shared_ptr<const InstrumentAssignment>(std::move(next)));
    sequenceCreated[size_t(sequence)].store(true);
}

int OpenSamplApp::instrumentPadPitch(unsigned pad) const noexcept {
    return std::clamp(60 + levelsRoot.load(std::memory_order_relaxed) +
        12 * levelsOctave.load(std::memory_order_relaxed) +
        levelScaleSemitone(levelsScale.load(std::memory_order_relaxed), int(pad % 16)), 0, 127);
}

void OpenSamplApp::setInstrumentOutput(size_t sequence, float level) {
    const auto current = std::atomic_load(&sequenceInstruments[sequence]);
    if (!current || current->controls[opensampl_instruments::outputControl] == level) return;
    auto edited = std::make_shared<InstrumentAssignment>(*current);
    edited->controls[opensampl_instruments::outputControl] = level;
    if (!edited->externalUid) edited->updatePatch();
    std::atomic_store(&sequenceInstruments[sequence], std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
}

bool OpenSamplApp::instrumentSurface(const SurfaceEvent& event) {
    using namespace opensampl_instruments;
    const int mode = instrumentPage.load();
    if (!mode) {
        const int pg = page.load();
        const bool audioTrack = pg == 7 && arrangerTrackType(playlistTrack.load()) == 2;
        if (!audioTrack && (pg == 0 || pg == 2 || (pg == 7 && playlistTrack.load() < arrangerTrackCount)) && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::SampleSelect) && event.input.pressed) {
            const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
            const int external = instrument && instrument->externalUid
                ? externalKnobFx.instrumentIndex(instrument->externalUid) : -1;
            instrumentChoice.store(external >= 0 ? int(names.size()) + external
                : instrument && !instrument->externalUid ? int(instrument->type) : 0);
            instrumentParameter.store(0);
            instrumentPage.store(1);
            return true;
        }
        return false;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    // Let 16 Levels capture the instrument screen before closing the overlay.
    if (is_button(event.input, SurfaceButton::SixteenLevels)) return false;
    if (is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::Stop) ||
        is_button(event.input, SurfaceButton::SeqRecord)) {
        if (event.input.pressed) instrumentPage.store(0);
        return false;
    }
    const auto seq = size_t(std::clamp(activePattern.load(), 0, 127));
    const auto current = std::atomic_load(&sequenceInstruments[seq]);
    if (current && (mode == 5 || mode == 6))
        return userInstrumentPresetSurface(event, mode, int(seq), *current);
    if ((mode == 2 || mode == 3) && current && !event.syncing && is_control(event.input, SurfaceControl::Fader)) {
        setInstrumentOutput(seq, opensampl_fader::gain(float(event.input.value) / 127.f, 1.f));
        return true;
    }
    if (event.pad >= 0 && event.pad < 16 && (mode == 2 || mode == 3)) {
        const auto kind = event.midi.status & 0xf0;
        if (kind != 0x90 && kind != 0x80) return true;
        const auto physical = size_t(event.pad);
        if (kind == 0x90 && event.midi.value) {
            const int bank = activeBank.load();
            physicalPadBank[physical].store(bank);
            const auto pad = size_t(bank * 16 + event.pad);
            selectedPad.store(int(pad));
            padVelocity[pad].store(unsigned(event.midi.value), std::memory_order_relaxed);
            const int note = instrumentPadPitch(unsigned(event.pad));
            triggerPitch[pad].store(-note - 1, std::memory_order_relaxed);
            held[pad].store(true, std::memory_order_release);
            const unsigned old = trigger[pad].load(std::memory_order_relaxed);
            trigger[pad].store((((old >> 8) + 1u) << 8) | unsigned(event.midi.value), std::memory_order_release);
        } else {
            const auto pad = size_t(physicalPadBank[physical].load() * 16 + event.pad);
            held[pad].store(false, std::memory_order_release);
        }
        return true;
    }
    if ((mode == 2 || mode == 3) && current && current->externalUid) {
        const int presets = externalKnobFx.instrumentPresetCount(current->externalUid);
        if (mode == 3) {
            if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
                instrumentPresetChoice.store(std::clamp(instrumentPresetChoice.load() + event.input.delta,
                                                        0, std::max(0, presets - 1)));
            else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
                instrumentPage.store(2);
            else if (presets > 0 && event.input.pressed &&
                     (is_button(event.input, SurfaceButton::WheelPush) || is_button(event.input, SurfaceButton::TopRight))) {
                auto edited = std::make_shared<InstrumentAssignment>(*current);
                edited->presetIndex = instrumentPresetChoice.load();
                externalKnobFx.instrumentDefaults(current->externalUid, edited->presetIndex, edited->controls.data());
                std::atomic_store(&sequenceInstruments[seq],
                    std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
                instrumentPage.store(2);
            }
            return true;
        }
        if (presets > 0 && event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
            instrumentPresetChoice.store(std::clamp(current->presetIndex, 0, presets - 1));
            instrumentPage.store(3);
            return true;
        }
        const int count = int(externalKnobFx.instrumentParameterCount(current->externalUid));
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
            instrumentParameter.store(std::clamp(instrumentParameter.load() + event.input.delta * 3, 0,
                                                 std::max(0, (count - 1) / 3 * 3)));
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            instrumentPage.store(0);
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            instrumentPage.store(1);
        else if (!event.syncing) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            const int index = instrumentParameter.load() + knob;
            if (knob >= 0 && index < count) {
                auto edited = std::make_shared<InstrumentAssignment>(*current);
                edited->controls[size_t(index)] = float(event.input.value) / 127.f;
                std::atomic_store(&sequenceInstruments[seq],
                    std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
            }
        }
        return true;
    }
    if (mode == 4 || (mode == 3 && current)) {
        const auto type = mode == 4 ? Instrument::XLand : current->type;
        const int count = int(presetCount(type));
        const auto move = [&](int offset) {
            instrumentPresetChoice.store(std::clamp(instrumentPresetChoice.load() + offset, 0, count - 1));
        };
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
            move(event.input.delta);
        } else if (event.input.pressed) {
            if (is_button(event.input, SurfaceButton::TopLeft)) instrumentPage.store(mode == 4 ? 1 : 2);
            else if (is_button(event.input, SurfaceButton::Plus)) move(shiftHeld.load() ? 7 : 1);
            else if (is_button(event.input, SurfaceButton::Minus)) move(shiftHeld.load() ? -7 : -1);
            else if (is_button(event.input, SurfaceButton::WheelPush) || is_button(event.input, SurfaceButton::TopRight)) {
                loadInstrumentPreset(int(seq), type, instrumentPresetChoice.load());
                if (type != Instrument::XLand) instrumentPage.store(2);
            }
        }
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        if (mode == 1)
            instrumentChoice.store(std::clamp(instrumentChoice.load() + event.input.delta, 0, instrumentBrowserCount() - 1));
        else if (current && current->type == Instrument::XLand)
            instrumentParameter.store(std::clamp(instrumentParameter.load() / 3 + event.input.delta, 0, 3) * 3);
        else
            instrumentParameter.store(std::clamp(instrumentParameter.load() + event.input.delta, 0, current ? instrumentParameterCount(current->type, current->presetIndex) - 1 : int(parameters.size()) - 1));
        return true;
    }
    if (mode == 2 && current && !event.syncing) {
        int knob = -1;
        if (is_control(event.input, SurfaceControl::K1)) knob = 0;
        else if (is_control(event.input, SurfaceControl::K2)) knob = 1;
        else if (is_control(event.input, SurfaceControl::K3)) knob = 2;
        if (knob >= 0) {
            const auto position = size_t(std::clamp(instrumentParameter.load(),
                0, instrumentParameterCount(current->type, current->presetIndex) - 1) / 3 * 3 + knob);
            const auto index = isMorph808(current->type, current->presetIndex) ? bassDrumControls[position] : position;
            auto edited = std::make_shared<InstrumentAssignment>(*current);
            edited->controls[index] = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
            edited->updatePatch();
            std::atomic_store(&sequenceInstruments[seq], std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
            instrumentParameter.store(int(position));
            return true;
        }
    }
    if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) instrumentPage.store(0);
        else if (mode == 1 && page.load() == 0 && is_button(event.input, SurfaceButton::TopMiddle)) {
            instrumentPage.store(0);
            smartKitController.open();
        } else if (mode == 1 && (is_button(event.input, SurfaceButton::WheelPush) ||
                              is_button(event.input, SurfaceButton::TopRight))) {
            if (instrumentChoice.load() == int(Instrument::SampleKit)) {
                std::atomic_store(&sequenceInstruments[seq], std::shared_ptr<const InstrumentAssignment>{});
                instrumentPage.store(0);
            } else if (instrumentChoice.load() >= int(names.size())) {
                const auto index = size_t(instrumentChoice.load() - int(names.size()));
                if (loadExternalInstrument(int(seq), externalKnobFx.instrumentId(index))) {
                    instrumentParameter.store(0);
                    instrumentPage.store(2);
                }
            } else {
                const auto type = Instrument(instrumentChoice.load());
                instrumentParameter.store(0);
                if (type == Instrument::XLand && (!current || current->type != type)) {
                    instrumentPresetChoice.store(0);
                    instrumentPage.store(4);
                } else {
                    if (!current || current->type != type) loadInstrumentPreset(int(seq), type, 0);
                    instrumentPage.store(2);
                }
            }
        } else if (mode == 2 && is_button(event.input, SurfaceButton::TopRight)) {
            if (current && shiftHeld.load()) {
                userInstrumentPresetRow = 0;
                userInstrumentPresetMessage.clear();
                scanUserInstrumentPresets();
                instrumentPage.store(5);
            } else instrumentPage.store(1);
        } else if (mode == 2 && current && is_button(event.input, SurfaceButton::TopMiddle)) {
            if (shiftHeld.load()) {
                const int count = int(presetCount(current->type));
                loadInstrumentPreset(int(seq), current->type, (current->presetIndex + count - 1) % count);
            } else {
                instrumentPresetChoice.store(current->presetIndex);
                instrumentPage.store(3);
            }
        }
    }
    return true;
}

void OpenSamplApp::drawInstrument(juce::Graphics& g) {
    using namespace opensampl_instruments;
    const auto bg = juce::Colour(0xff10171b), panel = juce::Colour(0xff202c31);
    const auto ink = juce::Colour(0xfff0ede0), sub = juce::Colour(0xff9fafaa);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h,
                          float font, juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    const int seq = std::clamp(activePattern.load(), 0, 127);
    const auto instrument = std::atomic_load(&sequenceInstruments[size_t(seq)]);
    const int mode = instrumentPage.load();
    if (instrument && (mode == 5 || mode == 6)) {
        drawUserInstrumentPresets(g, mode, *instrument);
        return;
    }
    if (mode == 4 || (mode != 1 && instrument && instrument->type == Instrument::XLand)) {
        drawXLand(g, instrument.get(), mode);
        return;
    }
    const bool browsing = mode == 1 || !instrument;
    if (!browsing && instrument->externalUid) {
        g.fillAll(bg);
        text(instrumentDisplayName(*instrument), 12, 7, 211, 25, 18, ink);
        text("SEQ " + juce::String(seq + 1), 221, 8, 87, 23, 12, sub, juce::Justification::centredRight);
        if (mode == 3) {
            const int count = externalKnobFx.instrumentPresetCount(instrument->externalUid);
            const int selected = instrumentPresetChoice.load();
            const int first = std::clamp(selected - 3, 0, std::max(0, count - 7));
            for (int i = first; i < std::min(first + 7, count); ++i) {
                const int y = 43 + (i - first) * 23;
                text(externalKnobFx.instrumentPresetName(instrument->externalUid, i), 15, y, 290, 20, 13,
                     i == selected ? juce::Colour(0xfff6c36a) : ink);
            }
            text("B1 BACK", 12, 215, 78, 15, 10, sub);
            text("PUSH / B3 LOAD", 177, 215, 131, 15, 10, sub, juce::Justification::centredRight);
            return;
        }
        SamplOSEditorFrameV1 frame {sizeof(SamplOSEditorFrameV1), 0,
            instrument->controls[outputControl], float(bpm.load()), {},
            uint32_t(instrumentPadPitch(0)), uint32_t(instrumentPadPitch(15))};
        for (size_t physical = 0; physical < 16; ++physical) {
            const auto pad = size_t(physicalPadBank[physical].load()) * 16 + physical;
            if (!held[pad].load(std::memory_order_acquire)) continue;
            const int encoded = triggerPitch[pad].load(std::memory_order_relaxed);
            if (encoded < -128 || encoded >= 0) continue;
            const auto note = uint32_t(-encoded - 1);
            frame.held_notes[note / 32] |= uint32_t(1) << (note % 32);
        }
        if (!externalKnobFx.drawInstrumentPanel(g, instrument->externalUid, seq, instrument->controls.data(), frame)) {
            const int count = int(externalKnobFx.instrumentParameterCount(instrument->externalUid));
            const int start = instrumentParameter.load();
            for (int knob = 0; knob < 3 && start + knob < count; ++knob) {
                const int index = start + knob;
                const int y = 53 + knob * 45;
                const auto label = externalKnobFx.instrumentParameterName(instrument->externalUid, size_t(index));
                text("K" + juce::String(knob + 1) + "  " + label, 15, y, 210, 26, 15, ink);
                text(juce::String(juce::roundToInt(instrument->controls[size_t(index)] * 100.f)) + "%",
                     224, y, 82, 26, 15, sub, juce::Justification::centredRight);
            }
        }
        text("B1 BACK", 12, 215, 78, 15, 10, sub);
        if (externalKnobFx.instrumentPresetCount(instrument->externalUid) > 0)
            text("B2 PRESETS", 91, 215, 132, 15, 10, sub);
        text("B3 LIST", 227, 215, 81, 15, 10, sub, juce::Justification::centredRight);
        return;
    }
    const bool choosingPreset = mode == 3 && instrument;
    const bool fm = instrument && usesPhaseModulation(instrument->type);
    const bool trap = instrument && (instrument->type == Instrument::Trappezoid ||
                                     instrument->type == Instrument::TrappezoidFM);
    const bool brass = instrument && instrument->type == Instrument::BrassLabMini;
    const bool flute = instrument && instrument->type == Instrument::Windpipe;
    const bool bell = instrument && instrument->type == Instrument::Cathedral;
    const bool keys = instrument && instrument->type == Instrument::RoomKeys;
    const auto accent = browsing || choosingPreset || trap || brass || flute || bell ? opensampl_popup::accent :
        juce::Colour(fm ? 0xff77e1ce : 0xfff6c36a);
    const bool morph = !browsing && instrument->type == Instrument::Morph;
    const bool drum = morph && instrument->patch.bassDrum.enabled;
    static constexpr std::array<const char*, names.size()> descriptions {{
        "Play the sequence's assigned samples", "Three-oscillator polyphonic synthesizer",
        "Three-operator phase modulation synthesizer",
        "Trap plucks, leads, bass and evolving pads",
        "Metallic bells, mallets and animated textures",
        "Four-layer workstation with its sounds on SD",
        "Dual wavetable synth with unison, sub and noise",
        "Pressure-shaped brass with breath and pitch gestures",
        "Breathy flutes, piccolos and trap leads",
        "Struck-metal bells, handbells and chimes",
        "Velocity-sensitive piano with three voicings"
    }};
    if (browsing || choosingPreset) opensampl_popup::screen(g);
    else g.fillAll(bg);
    text(browsing ? "INSTRUMENTS" : choosingPreset ? "PRESETS" : names[size_t(instrument->type)], 12, 7, 200, 25, 19, ink);
    text("SEQ " + juce::String(seq + 1), 222, 8, 85, 23, 12, accent, juce::Justification::centredRight);
    g.setColour(juce::Colour(0xff405152));
    g.drawHorizontalLine(37, 12.f, 308.f);
    if (browsing) {
        constexpr int visibleRows = 3;
        const int chosen = instrumentChoice.load();
        const int first = std::clamp(chosen - 1, 0, instrumentBrowserCount() - visibleRows);
        text(juce::String(chosen + 1) + " / " + juce::String(instrumentBrowserCount()),
             230, 39, 77, 15, 9, sub, juce::Justification::centredRight);
        for (int row = 0; row < visibleRows; ++row) {
            const auto i = size_t(first + row);
            const int y = 56 + row * 52;
            const bool focused = chosen == int(i);
            g.setColour(focused ? opensampl_popup::selected : opensampl_popup::surface);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 45.f, 6.f);
            const bool external = i >= names.size();
            const auto name = external ? externalKnobFx.instrumentName(externalKnobFx.instrumentId(i - names.size()))
                                       : juce::String(names[i]);
            text(name, 22, y + 3, 225, 20, 15, focused ? accent : ink);
            text(external ? "Third-party instrument" : descriptions[i],
                 22, y + 23, 270, 16, 10, sub);
        }
        text("B1 BACK", 12, 215, 75, 16, 10, sub);
        if (page.load() == 0) text("B2 SMARTKIT", 94, 215, 95, 16, 10, accent);
        text("PUSH / B3 LOAD", 170, 215, 138, 16, 10, accent, juce::Justification::centredRight);
        return;
    }
    if (choosingPreset) {
        constexpr int visibleRows = 7;
        const int count = int(presetCount(instrument->type));
        const int selected = instrumentPresetChoice.load();
        const int first = std::clamp(selected - visibleRows / 2, 0, std::max(0, count - visibleRows));
        text(names[size_t(instrument->type)], 12, 40, 170, 15, 10, sub);
        text(juce::String(selected + 1) + " / " + juce::String(count), 222, 40, 86, 15, 10, accent,
             juce::Justification::centredRight);
        for (int index = first; index < std::min(first + visibleRows, count); ++index) {
            const int y = 58 + (index - first) * 21;
            const bool focused = index == selected;
            const bool loaded = index == instrument->presetIndex;
            g.setColour(focused ? opensampl_popup::selected : opensampl_popup::surface);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 19.f, 3.f);
            text(presetName(instrument->type, size_t(index)), 20, y, 166, 19, 12, focused ? accent : ink);
            if (loaded) text("LOADED", 185, y, 55, 19, 8, accent);
            text(presetCategory(instrument->type, size_t(index)), 240, y, 59, 19, 9, sub,
                 juce::Justification::centredRight);
        }
        text("B1 BACK", 12, 215, 73, 16, 10, sub);
        text("WHEEL SELECT", 96, 215, 102, 16, 10, sub);
        text("PUSH / B3 LOAD", 200, 215, 108, 16, 10, accent, juce::Justification::centredRight);
        return;
    }
    text(presetName(instrument->type, size_t(instrument->presetIndex)), 12, 44, 175, 18, 13, accent);
    const auto& values = instrument->controls;
    text("SLIDER OUT " + juce::String(juce::roundToInt(values[outputControl] * 100.f)) + "%",
         188, 44, 120, 18, 10, sub, juce::Justification::centredRight);
    if (bell) {
        const auto& tone = instrument->patch.bell;
        g.setColour(juce::Colour(0xff251a16));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("BELL RESONANCE", 21, 69, 100, 13, 9, accent);
        text(tone.profile->name, 223, 69, 74, 13, 9, sub, juce::Justification::centredRight);
        for (size_t partial = 0; partial < tone.profile->ratios.size(); ++partial) {
            const float x = 23.f + 44.f * tone.profile->ratios[partial];
            const float height = 4.f + 24.f * tone.profile->strengths[partial] *
                (partial < 2 ? 1.f : .4f + .6f * tone.brightness);
            g.setColour(accent.withAlpha(partial == 1 ? .96f : .65f));
            g.fillRoundedRectangle(x, 113.f - height, 7.f, height, 2.f);
        }
    } else if (flute) {
        const auto& tone = instrument->patch.flute;
        const auto surface = juce::Colour(0xff1d141b);
        g.setColour(surface);
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        g.setColour(accent.withAlpha(.40f));
        g.drawRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f, 1.f);
        text("WIND COLUMN", 21, 69, 112, 13, 9, accent);
        text("AIR " + juce::String(juce::roundToInt(tone.air * 100.f)) + "%",
             229, 69, 68, 13, 9, sub, juce::Justification::centredRight);
        g.setColour(accent.withAlpha(.23f));
        g.fillRoundedRectangle(22.f, 90.f, 274.f, 19.f, 9.f);
        g.setColour(accent);
        g.drawRoundedRectangle(22.f, 90.f, 274.f, 19.f, 9.f, 1.f);
        for (int hole = 0; hole < 6; ++hole) {
            const float x = 107.f + hole * 27.f;
            g.setColour(surface);
            g.fillEllipse(x, 94.5f, 10.f, 10.f);
            g.setColour(accent.withAlpha(.26f + .68f * (hole < 3 ? tone.body : tone.edge)));
            g.drawEllipse(x, 94.5f, 10.f, 10.f, 1.4f);
        }
        g.fillEllipse(43.f, 95.f, 22.f, 9.f);
    } else if (brass) {
        const auto& tone = instrument->patch.brass;
        g.setColour(juce::Colour(0xff281b18));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("BRASS RESONANCE", 21, 69, 130, 13, 9, accent);
        text("4 VOICES", 208, 69, 89, 13, 9, sub, juce::Justification::centredRight);
        for (int harmonic = 1; harmonic <= 16; ++harmonic) {
            const float rolloff = 1.f / (1.f + harmonic * (.28f + (1.f - tone.color) * .7f));
            const float height = (11.f + 23.f * tone.pressure) * rolloff;
            g.setColour(accent.withAlpha(.85f - harmonic * .028f));
            g.fillRoundedRectangle(21.f + (harmonic - 1) * 17.f, 111.f - height, 11.f, height, 2.f);
        }
    } else if (drum) {
        const auto& voice = instrument->patch.bassDrum;
        g.setColour(juce::Colour(0xff191620));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("808 / PITCH DROP", 21, 69, 146, 13, 9, accent);
        text(juce::String(voice.duration, 2) + " s", 223, 69, 74, 13, 9, sub, juce::Justification::centredRight);
        juce::Path trace;
        for (int x = 0; x <= 270; ++x) {
            const float t = float(x) / 270.f;
            const float y = 107.f - 22.f * std::exp(-18.f * t) * (voice.sweep / 1.62f);
            if (x == 0) trace.startNewSubPath(24.f, y);
            else trace.lineTo(24.f + x, y);
        }
        g.setColour(accent);
        g.strokePath(trace, juce::PathStrokeType(1.5f));
    } else if (morph) {
        const auto& wave = instrument->patch.wavetable;
        for (int osc = 0; osc < 2; ++osc) {
            const float x = 12.f + osc * 151.f;
            const auto& settings = wave.osc[size_t(osc)];
            g.setColour(juce::Colour(0xff171b27));
            g.fillRoundedRectangle(x, 67.f, 145.f, 52.f, 5.f);
            g.setColour(juce::Colour(0xff363b50));
            g.drawHorizontalLine(98, x + 8.f, x + 137.f);
            text(osc == 0 ? "TABLE A" : "TABLE B", int(x) + 7, 69, 60, 13, 9, accent);
            text(juce::String(int(settings.position * 100.f)) + "%  /  " +
                 juce::String(settings.unison) + " VOICES", int(x) + 62, 69, 75, 13, 8, sub,
                 juce::Justification::centredRight);
            juce::Path trace;
            for (int point = 0; point <= 128; ++point) {
                const float y = 98.f - 14.f * wave.bank->sample(0, float(point) / 128.f, settings.position);
                if (point == 0) trace.startNewSubPath(x + 8.f, y);
                else trace.lineTo(x + 8.f + point, y);
            }
            g.setColour(accent.withAlpha(settings.level > 0.f ? 1.f : .38f));
            g.strokePath(trace, juce::PathStrokeType(1.4f));
        }
    } else for (int osc = 0; osc < 3; ++osc) {
        const int x = 12 + osc * 100;
        const float level = values[size_t(osc * 5 + 1)];
        g.setColour(panel);
        g.fillRoundedRectangle(float(x), 69.f, 96.f, 45.f, 5.f);
        static constexpr std::array<const char*,3> operators {{"CARRIER", "MOD A", "MOD B"}};
        text(fm ? juce::String(operators[size_t(osc)]) : "OSC " + juce::String(osc + 1), x + 6, 70, 77, 12, 9, sub);
        juce::Path trace;
        for (int i = 0; i <= 80; ++i) {
            const float phase = float(i % 40) / 40.f;
            const float y = 97.f - 10.f * level * triad3::waveSample(instrument->patch.osc[size_t(osc)].wave,
                phase, .025f, instrument->patch.osc[size_t(osc)].pulseWidth);
            if (i == 0) trace.startNewSubPath(float(x + 8), y);
            else trace.lineTo(float(x + 8 + i), y);
        }
        g.setColour(accent.withAlpha(level > 0.f ? .95f : .35f));
        g.strokePath(trace, juce::PathStrokeType(1.5f));
    }
    if (keys) {
        g.setColour(bg);
        g.fillRect(12, 62, 296, 58);
        for (int key = 0; key < 14; ++key) {
            const float x = 13.f + 21.f * key;
            g.setColour(juce::Colour(0xffe6dccc));
            g.fillRoundedRectangle(x, 64.f, 19.f, 52.f, 2.f);
        }
        for (int key = 0; key < 13; ++key) {
            if (key % 7 == 2 || key % 7 == 6) continue;
            g.setColour(juce::Colour(0xff192025));
            g.fillRoundedRectangle(26.f + 21.f * key, 64.f, 13.f, 30.f, 2.f);
        }
    }
    const int parameterCount = instrumentParameterCount(instrument->type, instrument->presetIndex);
    const int selected = std::clamp(instrumentParameter.load(), 0, parameterCount - 1);
    const int first = selected / 3 * 3;
    for (int knob = 0; knob < 3; ++knob) {
        const int index = first + knob;
        const float value = values[drum ? bassDrumControls[size_t(index)] : size_t(index)];
        const int x = 12 + knob * 100;
        g.setColour(index == selected ? juce::Colour(0xff344543) : panel);
        g.fillRoundedRectangle(float(x), 125.f, 96.f, 70.f, 5.f);
        const char* label = keys ? roomKeysLabels[size_t(index)] : drum ? bassDrumLabels[size_t(index)] : bell ? bellParameters[size_t(index)] : flute ? fluteParameters[size_t(index)] : brass ? brassParameters[size_t(index)] : morph ? morphParameters[size_t(index)] : fm && index < int(fmOperators.size()) ? fmOperators[size_t(index)] : parameters[size_t(index)];
        text("K" + juce::String(knob + 1) + "  " + label,
             x + 6, 129, 84, 15, 8, index == selected ? accent : sub);
        juce::String shown = juce::String(juce::roundToInt(value * 100.f)) + "%";
        static constexpr const char* waves[] = {"Sine", "Triangle", "Saw", "Pulse"};
        if (keys) {
            if (index == 1) shown = juce::String(juce::roundToInt(instrument->patch.amp.release * 1000.f)) + " ms";
        } else if (drum) {
            if (index >= 3 && index <= 5) {
                const float seconds = index == 3 ? instrument->patch.amp.attack :
                    index == 4 ? instrument->patch.bassDrum.duration : instrument->patch.amp.release;
                shown = juce::String(juce::roundToInt(seconds * 1000.f)) + " ms";
            } else if (index == 6) shown = juce::String(octave(value)) + " oct";
            else if (index == 7) shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        } else if (bell) {
            if (index == 0) shown = instrument->patch.bell.profile->name;
            else if (index == 2) shown = juce::String(instrument->patch.bell.ring, 2) + " s";
        } else if (flute) {
            if (index == 3 || index == 4)
                shown = juce::String(juce::roundToInt((index == 3 ? instrument->patch.amp.attack :
                    instrument->patch.amp.release) * 1000.f)) + " ms";
            else if (index == 7)
                shown = juce::String(instrument->patch.flute.vibratoHz, 1) + " Hz";
            else if (index == 8)
                shown = juce::String(juce::roundToInt(instrument->patch.flute.bend * 100.f)) + "%";
            else if (index == 12)
                shown = juce::String(instrument->patch.flute.lfoHz, 2) + " Hz";
            else if (index == 14)
                shown = opensampl_windpipe::targetNames[size_t(instrument->patch.flute.lfoTarget)];
        } else if (brass) {
            if (index == 3 || index == 4) {
                const auto& tone = instrument->patch.brass;
                shown = juce::String(juce::roundToInt((index == 3 ? tone.attack : tone.release) * 1000.f)) + " ms";
            }
        } else if (morph && (index == 4 || index == 10))
            shown = juce::String(opensampl_wavetable::unisonCount(value));
        else if (morph && (index == 2 || index == 8 || index == 14))
            shown = juce::String(octave(value)) + " oct";
        else if (morph && (index == 3 || index == 9))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if (morph && (index == 5 || index == 11))
            shown = juce::String(juce::roundToInt(value * 70.f)) + " ct";
        else if (morph && index < 15) {}
        else if (fm && index == 0)
            shown = value < .5f ? "Parallel" : "Stacked";
        else if (fm && (index == 5 || index == 10))
            shown = juce::String(fmRatio(value), 2) + " : 1";
        else if (fm && (index == 7 || index == 12))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if ((!fm && index < 15 && index % 5 == 0) || (index >= 26 && index < 35 && (index - 26) % 3 == 0))
            shown = waves[waveIndex(value)];
        else if (index == 2 || (!fm && index < 15 && index % 5 == 2))
            shown = juce::String(octave(value)) + " oct";
        else if (index == 3 || (!fm && index < 15 && index % 5 == 3))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if (index == 19)
            shown = juce::String(juce::roundToInt(opensampl_instruments::cutoff(value))) + " Hz";
        else if (index >= 26 && index < 35 && (index - 26) % 3 == 1)
            shown = juce::String(rate(value), 2) + " Hz";
        else if ((index >= 15 && index <= 18 && index != 17) || (index >= 22 && index <= 25 && index != 24))
            shown = juce::String(juce::roundToInt(time(value) * 1000.f)) + " ms";
        text(shown, x + 6, 150, 84, 22, 14, ink);
        g.setColour(juce::Colour(0xff48595a));
        g.fillRect(x + 7, 181, 82, 4);
        g.setColour(accent);
        g.fillRect(x + 7, 181, juce::roundToInt(82.f * value), 4);
    }
    text("WHEEL PARAMS", 12, 199, 106, 13, 9, sub);
    text(juce::String(first / 3 + 1) + " / " + juce::String(parameterCount / 3), 229, 199, 79, 13, 9, sub, juce::Justification::centredRight);
    text("B1 BACK", 12, 217, 90, 14, 10, sub);
    text("B2 FACTORY", 98, 217, 90, 14, 10, accent);
    text("SHIFT+B3 USER", 200, 217, 108, 14, 10, sub);
}
