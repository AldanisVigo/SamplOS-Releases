// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "opensampl/shared_fx_selection.h"
#include <mother-ducky-art.h>

namespace {
namespace routing = opensampl_routing;
juce::String sourceLabel(int channel) {
    if (routing::isSub(channel)) return "SUB " + juce::String(channel - routing::firstMixerBus + 1);
    return "TRACK " + juce::String(channel + 1);
}

float levelFromKnob(uint8_t value) {
    return float(std::min<unsigned>(value, 127)) / 127.f;
}
} // namespace

juce::String OpenSamplApp::arrangerOutputLabel(int destination) const {
    if (routing::isUsbOutput(destination))
        return "USB" + juce::String(routing::usbOutputIndex(destination) + 1);
    if (routing::isSubOutput(destination)) return "SUB " + juce::String(destination);
    return "MASTER";
}

int OpenSamplApp::liveUsbTrack() const {
    const int currentPage = page.load(std::memory_order_relaxed);
    const bool mixer = currentPage == 3 && arrangerMixerOpen.load(std::memory_order_relaxed);
    if (!mixer && currentPage != 7 &&
        !(currentPage == 9 && levelsFromArranger.load(std::memory_order_relaxed)))
        return -1;
    const int track = mixer ? arrangerMixerChannel.load(std::memory_order_relaxed)
                            : playlistTrack.load(std::memory_order_relaxed);
    if (track < 0 || track >= arrangerTrackCount || !allowsPattern(arrangerTrackType(track)))
        return -1;
    return routing::isUsbOutput(arrangerTrackOutput[size_t(track)].load(std::memory_order_relaxed)) ? track : -1;
}

void OpenSamplApp::writeUsbTrackFrame(const routing::Frame& routingFrame, unsigned frame) {
    static_assert(usb_stem_count == routing::usbOutputs);
    static_assert(usb_stem_frames == audio_frames);
    for (size_t output = 0; output < routingFrame.usb.size(); ++output)
        usbTracks.track[output][frame] = std::clamp(routingFrame.usb[output], -1.f, 1.f);
}

opensampl_routing::Routing OpenSamplApp::captureArrangerRouting() const {
    routing::Routing result;
    for (size_t i = 0; i < result.output.size(); ++i) {
        result.output[i] = arrangerTrackOutput[i].load(std::memory_order_relaxed);
        result.trackMute[i] = arrangerMuted[i].load(std::memory_order_relaxed);
        result.trackSolo[i] = arrangerSolo[i].load(std::memory_order_relaxed);
    }
    for (size_t source = 0; source < result.sends.size(); ++source)
        for (size_t r = 0; r < result.sends[source].size(); ++r)
            result.sends[source][r] = arrangerSends[source][r].load(std::memory_order_relaxed);
    for (size_t i = 0; i < result.bus.size(); ++i) {
        auto& bus = result.bus[i];
        bus.gain = arrangerBusGain[i].load(std::memory_order_relaxed);
        bus.pan = arrangerBusPan[i].load(std::memory_order_relaxed);
        bus.muted = arrangerBusMute[i].load(std::memory_order_relaxed);
        bus.solo = arrangerBusSolo[i].load(std::memory_order_relaxed);
        const size_t channel = routing::legacyFxChannels + i;
        for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
            if (arrangerChannelFxType[channel][fx].load(std::memory_order_relaxed) != 0 &&
                !arrangerChannelFxBypass[channel][fx].load(std::memory_order_relaxed)) {
                bus.hasEffects = true;
                break;
            }
        }
    }
    result.update();
    return result;
}

bool OpenSamplApp::arrangerRoutingSurface(const SurfaceEvent& event) {
    if (page.load() != 3 || !arrangerMixerOpen.load() || arrangerInputInsertsOpen.load()) {
        arrangerRoutingOpen = false;
        arrangerMidiRoutingOpen = false;
        arrangerMidiInputOpen = false;
        return false;
    }
    const int channel = arrangerMixerChannel.load();
    if (!routing::hasSends(channel)) return false;
    if (!arrangerRoutingOpen) {
        if (event.input.pressed && shiftHeld.load() && is_button(event.input, SurfaceButton::TopRight)) {
            arrangerRoutingOpen = true;
            arrangerMidiRoutingOpen = false;
            arrangerMidiInputOpen = false;
            return true;
        }
        return false;
    }
    if (is_button(event.input, SurfaceButton::Shift) || is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::Stop) || is_button(event.input, SurfaceButton::SeqRecord) ||
        is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
        if (arrangerMidiInputOpen) arrangerMidiInputOpen = false;
        else if (arrangerMidiRoutingOpen) arrangerMidiRoutingOpen = false;
        else arrangerRoutingOpen = false;
        return true;
    }
    const bool midiTrack = channel >= 0 && channel < arrangerTrackCount && allowsPattern(arrangerTrackType(channel));
    if (arrangerMidiInputOpen && midiTrack) {
        using Input = opensampl_midi_link::TrackInput;
        const size_t track = size_t(channel);
        auto route = Input(unsigned(arrangerTrackMidiInput[track].load()));
        auto& source = arrangerTrackMidiSource[track];
        auto& armed = arrangerTrackMidiArmed[track];
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
            route.monitor = !route.monitor;
        } else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) {
            if (route.port != Input::Off) armed.store(!armed.load());
        } else if (!event.syncing && event.input.kind == SurfaceInput::Kind::Control) {
            if (is_control(event.input, SurfaceControl::K1)) {
                route.port = Input::Port(int(event.input.value) * 3 / 128);
                if (route.port == Input::Off) armed.store(false);
            } else if (is_control(event.input, SurfaceControl::K2)) {
                route.channel = event.input.value / 8;
            } else if (is_control(event.input, SurfaceControl::K3)) {
                source.store((int(event.input.value) * 128 + 63) / 127);
            } else if (is_control(event.input, SurfaceControl::Wheel)) {
                source.store(std::clamp(source.load() + event.input.delta, 0, 128));
            }
        }
        arrangerTrackMidiInput[track].store(route.packed());
        return true;
    }
    if (arrangerMidiRoutingOpen && midiTrack && event.input.pressed &&
        is_button(event.input, SurfaceButton::TopRight)) {
        arrangerMidiInputOpen = true;
        return true;
    }
    if (midiTrack && event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
        arrangerMidiRoutingOpen = !arrangerMidiRoutingOpen;
        return true;
    }
    if (arrangerMidiRoutingOpen && midiTrack) {
        if (!event.syncing && event.input.kind == SurfaceInput::Kind::Control) {
            using Mode = opensampl_midi_link::TrackRoute::Mode;
            auto& packed = arrangerTrackMidi[size_t(channel)];
            auto route = opensampl_midi_link::TrackRoute(unsigned(packed.load()));
            if (is_control(event.input, SurfaceControl::K1)) route.mode = Mode(event.input.value / 32);
            else if (is_control(event.input, SurfaceControl::K2)) route.din = event.input.value >= 64;
            else if (is_control(event.input, SurfaceControl::K3)) route.channel = event.input.value / 8 + 1;
            else if (is_control(event.input, SurfaceControl::Wheel))
                route.channel = unsigned(std::clamp(int(route.channel) + event.input.delta, 1, 16));
            packed.store(int(route.packed()));
        }
        return true;
    }
    if (!event.syncing && event.input.kind == SurfaceInput::Kind::Control) {
        if (is_control(event.input, SurfaceControl::Wheel)) {
            if (channel < routing::tracks) {
                auto& destination = arrangerTrackOutput[size_t(channel)];
                destination.store(std::clamp(destination.load() + event.input.delta, 0, routing::lastOutput));
            }
        } else {
            int send = -1;
            if (is_control(event.input, SurfaceControl::K1)) send = 0;
            else if (is_control(event.input, SurfaceControl::K2)) send = 1;
            else if (is_control(event.input, SurfaceControl::K3)) send = 2;
            else if (is_control(event.input, SurfaceControl::Fader)) send = 3;
            if (send >= 0) arrangerSends[routing::sendIndex(channel)][size_t(send)].store(levelFromKnob(event.input.value));
        }
    }
    return true;
}

void OpenSamplApp::drawArrangerRouting(juce::Graphics& g) {
    const auto panel = opensampl_popup::surface;
    const auto ink = opensampl_popup::ink, dim = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size,
                          juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    opensampl_popup::screen(g);
    const int channel = arrangerMixerChannel.load();
    if (!routing::hasSends(channel)) return;
    const bool midiTrack = channel >= 0 && channel < arrangerTrackCount && allowsPattern(arrangerTrackType(channel));
    if (arrangerMidiRoutingOpen && midiTrack) {
        const auto route = opensampl_midi_link::TrackRoute(unsigned(arrangerTrackMidi[size_t(channel)].load()));
        constexpr const char* modes[] = {"Follow Global", "Local Only", "External Only", "Local + External"};

        const auto row = [&](const char* control, const juce::String& value, int y) {
            g.setColour(panel);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 45.f, 5.f);
            text(control, 22, y + 3, 276, 15, 10, dim);
            text(value, 22, y + 19, 276, 21, 17, accent);
        };
        if (arrangerMidiInputOpen) {
            const auto input = opensampl_midi_link::TrackInput(unsigned(arrangerTrackMidiInput[size_t(channel)].load()));
            const int source = arrangerTrackMidiSource[size_t(channel)].load();
            constexpr const char* ports[] = {"Off", "USB-C MIDI", "TRS MIDI In"};
            text(sourceLabel(channel) + " MIDI INPUT", 12, 8, 296, 26, 20, ink);
            text("B1 BACK", 12, 36, 80, 15, 10, dim);
            text(input.monitor ? "B2 MONITOR ON" : "B2 MONITOR OFF", 104, 36, 120, 15, 10, dim);
            text(arrangerTrackMidiArmed[size_t(channel)].load() ? "B3 DISARM" : "B3 ARM",
                 224, 36, 84, 15, 10, dim, juce::Justification::centredRight);
            row("K1 INPUT PORT", ports[input.port], 57);
            row("K2 INPUT CHANNEL", juce::String(input.channel + 1), 109);
            row("K3 FALLBACK SEQ  /  WHEEL FINE ADJUST",
                source ? "Sequence " + juce::String(source) : juce::String("Auto"), 161);
            text(input.port == opensampl_midi_link::TrackInput::Off ? "Choose an input port to arm" :
                 "SEQ REC records armed tracks in the Arranger", 14, 213, 292, 17, 10, dim);
            return;
        }
        text(sourceLabel(channel) + " MIDI OUTPUT", 12, 8, 296, 26, 20, ink);
        text("B1 BACK", 12, 36, 80, 15, 10, dim);
        text("B2 AUDIO ROUTING", 104, 36, 110, 15, 10, dim);
        text("B3 MIDI INPUT", 214, 36, 94, 15, 10, dim, juce::Justification::centredRight);
        row("K1 PLAYBACK", modes[route.mode], 57);
        row("K2 DESTINATION", route.din ? "TRS MIDI Out" : "USB-C MIDI", 109);
        row("K3 CHANNEL  /  WHEEL FINE ADJUST", juce::String(route.channel), 161);
        text(route.mode == opensampl_midi_link::TrackRoute::Global ? "Uses the main MIDI Out settings" :
             route.mode == opensampl_midi_link::TrackRoute::Local ? "Plays SamplOS on this track" :
             "Applies to sequenced notes on this track", 14, 213, 292, 17, 10, dim);
        return;
    }
    const int destination = channel < routing::tracks ? arrangerTrackOutput[size_t(channel)].load() : 0;
    text(sourceLabel(channel) + " ROUTING", 12, 8, 296, 26, 20, ink);
    text("B1 BACK", 12, 36, 94, 15, 10, dim);
    if (midiTrack) text("B2 MIDI ROUTING", 174, 36, 134, 15, 10, dim, juce::Justification::centredRight);
    g.setColour(panel);
    g.fillRoundedRectangle(12.f, 58.f, 296.f, 44.f, 5.f);
    text("OUTPUT", 22, 61, 88, 16, 10, dim);
    text(arrangerOutputLabel(destination),
         22, 76, 170, 22, 17, accent);
    if (routing::isUsbOutput(destination))
        text(usbInterfaceOutputEnabled.load() ? juce::String("USB INTERFACE ACTIVE")
                 : "DAW MONO " + juce::String(routing::usbOutputIndex(destination) + 3),
             150, 61, 148, 16, 10, accent, juce::Justification::centredRight);
    if (channel < routing::tracks)
        text("WHEEL TO CHANGE", 191, 76, 107, 22, 10, dim, juce::Justification::centredRight);

    constexpr auto centre = juce::Justification::centred;
    constexpr float start = -2.36f, sweep = 4.72f;
    const auto& levels = arrangerSends[routing::sendIndex(channel)];
    for (size_t i = 0; i < levels.size(); ++i) {
        const float x = 48.f + float(i) * 75.f;
        const float value = levels[i].load();
        const float angle = start + value * sweep;
        g.setColour(panel);
        g.fillEllipse(x - 25.f, 127.f, 50.f, 50.f);
        g.setColour(dim.withAlpha(.3f));
        juce::Path track;
        track.addCentredArc(x, 152.f, 23.f, 23.f, 0.f, start, start + sweep, true);
        g.strokePath(track, juce::PathStrokeType(2.f));
        if (value > 0.f) {
            juce::Path arc;
            arc.addCentredArc(x, 152.f, 23.f, 23.f, 0.f, start, angle, true);
            g.setColour(accent);
            g.strokePath(arc, juce::PathStrokeType(2.5f));
        }
        g.setColour(ink);
        g.drawLine(x + std::sin(angle) * 9.f, 152.f - std::cos(angle) * 9.f,
                   x + std::sin(angle) * 19.f, 152.f - std::cos(angle) * 19.f, 2.f);
        text("RETURN " + juce::String(int(i + 1)), int(x) - 34, 181, 68, 16, 10, ink, centre);
        text(value > 0.f ? juce::String(juce::roundToInt(value * 100.f)) + "%" : juce::String("OFF"),
             int(x) - 34, 197, 68, 16, 11, value > 0.f ? accent : dim, centre);
        text(i == 3 ? juce::String("FADER") : "K" + juce::String(int(i + 1)),
             int(x) - 34, 216, 68, 15, 9, dim, centre);
    }
}

bool OpenSamplApp::hasSavedRouting() const {
    for (const auto& destination : arrangerTrackOutput) if (destination.load() != 0) return true;
    for (const auto& sends : arrangerSends)
        for (const auto& send : sends) if (send.load() != 0.f) return true;
    for (size_t i = 0; i < arrangerBusGain.size(); ++i) {
        if (arrangerBusGain[i].load() != 1.f || arrangerBusPan[i].load() != 0.f ||
            arrangerBusMute[i].load() || arrangerBusSolo[i].load()) return true;
        for (const auto& effect : arrangerChannelFxType[routing::legacyFxChannels + i])
            if (effect.load() != 0) return true;
    }
    return false;
}

void OpenSamplApp::saveArrangerRouting(std::ostream& out) const {
    const bool usesUsb = std::any_of(arrangerTrackOutput.begin(), arrangerTrackOutput.end(),
        [](const auto& destination) { return routing::isUsbOutput(destination.load()); });
    out << (usesUsb ? "ARRANGER_ROUTING_V2\n" : "ARRANGER_ROUTING_V1\n");
    for (size_t i = 0; i < arrangerSends.size(); ++i) {
        if (i < arrangerTrackOutput.size()) out << arrangerTrackOutput[i].load() << ' ';
        for (const auto& value : arrangerSends[i]) out << value.load() << ' ';
        out << '\n';
    }
    const auto append = [&](const auto& values) {
        for (const auto& value : values) out << ' ' << value.load();
    };
    for (size_t i = 0; i < arrangerBusGain.size(); ++i) {
        out << arrangerBusGain[i].load() << ' ' << arrangerBusPan[i].load() << ' '
            << int(arrangerBusMute[i].load()) << ' ' << int(arrangerBusSolo[i].load()) << '\n';
        const size_t ch = routing::legacyFxChannels + i;
        for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx) {
            out << arrangerChannelFxType[ch][fx].load() << ' ' << arrangerChannelFxAmount[ch][fx].load() << ' '
                << arrangerChannelFxMix[ch][fx].load() << ' ' << int(arrangerChannelFxBypass[ch][fx].load());
            append(arrangerCompressorParams[ch][fx]);
            append(arrangerEq6Params[ch][fx]);
            append(arrangerTimeFxParams[ch][fx]);
            append(arrangerPitchParams[ch][fx]);
            append(arrangerAdvancedParams[ch][fx]);
            out << '\n';
        }
    }
}

bool OpenSamplApp::readArrangerRouting(std::istream& in, SavedArrangerRouting& saved) const {
    const auto readFloat = [&](float& value, float min, float max) {
        return bool(in >> value) && std::isfinite(value) && value >= min && value <= max;
    };
    const auto readParameters = [&](auto& values) {
        return std::all_of(values.begin(), values.end(), [&](auto& value) { return readFloat(value, 0.f, 1.f); });
    };
    std::string marker;
    if (!(in >> marker) || (marker != "ARRANGER_ROUTING_V1" && marker != "ARRANGER_ROUTING_V2")) return false;
    const int maxOutput = marker == "ARRANGER_ROUTING_V2" ? routing::lastOutput : routing::subs;
    for (size_t i = 0; i < saved.routing.sends.size(); ++i) {
        if (i < saved.routing.output.size()) {
            auto& destination = saved.routing.output[i];
            if (!(in >> destination) || destination < 0 || destination > maxOutput) return false;
        }
        if (!readParameters(saved.routing.sends[i])) return false;
    }
    for (size_t i = 0; i < saved.routing.bus.size(); ++i) {
        auto& bus = saved.routing.bus[i];
        int mute = 0, solo = 0;
        if (!readFloat(bus.gain, 0.f, 2.f) || !readFloat(bus.pan, -1.f, 1.f) ||
            !(in >> mute >> solo) || (mute != 0 && mute != 1) || (solo != 0 && solo != 1)) return false;
        bus.muted = mute != 0;
        bus.solo = solo != 0;
        for (auto& fx : saved.inserts[i]) {
            if (!(in >> fx.type) || fx.type < 0 || fx.type >= opensampl_fx::arrangerEffectCount ||
                !readFloat(fx.amount, 0.f, 1.f) || !readFloat(fx.mix, 0.f, 1.f) ||
                !(in >> fx.bypass) || (fx.bypass != 0 && fx.bypass != 1) ||
                !readParameters(fx.compressor) || !readParameters(fx.eq) || !readParameters(fx.time) ||
                !readParameters(fx.pitch) || !readParameters(fx.advanced)) return false;
        }
    }
    return true;
}

void OpenSamplApp::applyArrangerRouting(const SavedArrangerRouting& saved) {
    for (size_t i = 0; i < arrangerTrackOutput.size(); ++i) arrangerTrackOutput[i].store(saved.routing.output[i]);
    for (size_t i = 0; i < arrangerSends.size(); ++i)
        for (size_t r = 0; r < arrangerSends[i].size(); ++r) arrangerSends[i][r].store(saved.routing.sends[i][r]);
    const auto params = [](auto& destination, const auto& values) {
        for (size_t i = 0; i < values.size(); ++i) destination[i].store(values[i]);
    };
    for (size_t i = 0; i < arrangerBusGain.size(); ++i) {
        const auto& bus = saved.routing.bus[i];
        arrangerBusGain[i].store(bus.gain);
        arrangerBusPan[i].store(bus.pan);
        arrangerBusMute[i].store(bus.muted);
        arrangerBusSolo[i].store(bus.solo);
        arrangerBusPeakL[i].store(0.f);
        arrangerBusPeakR[i].store(0.f);
        const size_t ch = routing::legacyFxChannels + i;
        for (size_t fx = 0; fx < saved.inserts[i].size(); ++fx) {
            const auto& settings = saved.inserts[i][fx];
            arrangerChannelFxAmount[ch][fx].store(settings.amount);
            arrangerChannelFxMix[ch][fx].store(settings.mix);
            arrangerChannelFxBypass[ch][fx].store(settings.bypass != 0);
            params(arrangerCompressorParams[ch][fx], settings.compressor);
            params(arrangerEq6Params[ch][fx], settings.eq);
            params(arrangerTimeFxParams[ch][fx], settings.time);
            params(arrangerPitchParams[ch][fx], settings.pitch);
            params(arrangerAdvancedParams[ch][fx], settings.advanced);
            arrangerChannelFxType[ch][fx].store(settings.type);
        }
    }
    arrangerRoutingOpen = false;
}

void OpenSamplApp::resetArrangerRouting() {
    SavedArrangerRouting saved;
    constexpr float eqFrequencies[] = {80.f, 220.f, 600.f, 1700.f, 4700.f, 12000.f};
    for (auto& bus : saved.inserts) for (auto& fx : bus) {
        fx.compressor.fill(.5f);
        fx.time.fill(.5f);
        fx.pitch = opensampl_pitch::defaultControls;
        for (int band = 0; band < 6; ++band) {
            fx.eq[size_t(band * 3)] = std::log(eqFrequencies[band] / 30.f) / std::log(600.f);
            fx.eq[size_t(band * 3 + 1)] = .5f;
            fx.eq[size_t(band * 3 + 2)] = .4f;
        }
    }
    applyArrangerRouting(saved);
}


void OpenSamplApp::resetMotherDucky() {
    motherDuckyOpen = motherDuckyPickSource = motherDuckyTrackView = false;
    motherDuckyTrackBank = 0;
    motherDuckyTrackTargets.store(0);
    motherDuckySource.store(-1);
    for (auto& mask : motherDuckyTargets) mask.store(0);
    motherDuckyEnabled.store(true);
    motherDuckyDepth.store(80);
    motherDuckyAttack.store(8);
    motherDuckyRelease.store(45);
    motherDuckyColor.store(0);
}

bool OpenSamplApp::motherDuckySurface(const SurfaceEvent& event) {
    const bool pad = event.pad >= 0 && event.pad < 16;
    const int status = event.midi.status & 0xf0;
    const bool down = status == 0x90 && event.midi.value;
    const bool up = status == 0x80 || (status == 0x90 && !event.midi.value);
    if (pad && up && motherDuckyConsumedPads[size_t(event.pad)]) {
        motherDuckyConsumedPads[size_t(event.pad)] = false;
        return true;
    }
    if (event.pad == 4 && down && shiftHeld.load() &&
        (page.load() == 0 || (page.load() == 3 && arrangerMixerOpen.load())) &&
        !settingsOpen && !instrumentPage.load() && !sequenceSelector.load() &&
        !flexerOpen.load() && !knobFxOpen.load() && !projectLoading.load() &&
        !projectOperationVisible.load() && timingEditor == TimingEditor::Closed &&
        !generateTask.valid() && generateStage == GenerateStage::Closed) {
        motherDuckyOpen = !motherDuckyOpen;
        motherDuckyPickSource = motherDuckySource.load() < 0;
        motherDuckyTrackView = page.load() == 3 || motherDuckySource.load() >= duckTrackSourceBase;
        if (motherDuckyTrackView)
            motherDuckyTrackBank = std::clamp(arrangerMixerChannel.load(), 0, arrangerTrackCount - 1) / 16;
        motherDuckyConsumedPads[4] = true;
        return true;
    }
    if (!motherDuckyOpen) return false;
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Play) || is_button(event.input, SurfaceButton::Stop)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (pad) {
        if (down) {
            motherDuckyConsumedPads[size_t(event.pad)] = true;
            if (motherDuckyTrackView) {
                const int track = motherDuckyTrackBank * 16 + event.pad;
                const int selected = duckTrackSourceBase + track;
                const auto bit = uint32_t(1) << track;
                if (motherDuckyPickSource) {
                    motherDuckyTrackTargets.fetch_and(~bit);
                    motherDuckySource.store(selected);
                    motherDuckyPickSource = false;
                } else if (selected != motherDuckySource.load()) {
                    motherDuckyTrackTargets.fetch_xor(bit);
                }
                return true;
            }
            const int selected = activeBank.load() * 16 + event.pad;
            const auto bit = uint64_t(1) << (selected % 64);
            auto& mask = motherDuckyTargets[size_t(selected / 64)];
            if (motherDuckyPickSource) {
                mask.fetch_and(~bit);
                motherDuckySource.store(selected);
                motherDuckyPickSource = false;
            } else if (selected != motherDuckySource.load()) mask.fetch_xor(bit);
        }
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::K1)) motherDuckyDepth.store(event.input.value);
    if (!event.syncing && is_control(event.input, SurfaceControl::K2)) motherDuckyAttack.store(event.input.value);
    if (!event.syncing && is_control(event.input, SurfaceControl::K3)) {
        auto& parameter = shiftHeld.load() ? motherDuckyColor : motherDuckyRelease;
        parameter.store(event.input.value);
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) motherDuckyOpen = false;
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
        if (shiftHeld.load()) motherDuckyTrackView = !motherDuckyTrackView;
        else motherDuckyPickSource = !motherDuckyPickSource;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) motherDuckyEnabled.store(!motherDuckyEnabled.load());
    if (event.input.pressed && is_button(event.input, SurfaceButton::PadBank)) {
        if (motherDuckyTrackView) motherDuckyTrackBank = 1 - motherDuckyTrackBank;
        else activeBank.store((activeBank.load() + 1) % 8);
    }
    return true;
}

namespace {
void drawDuckingMascot(juce::Graphics& g, float reduction) {
    juce::Graphics::ScopedSaveState saved(g);
    g.addTransform(juce::AffineTransform::translation(16.f, 65.f));
    g.setColour(opensampl_popup::background);
    g.fillRoundedRectangle(0.f, 0.f, 92.f, 87.f, 6.f);
    g.setColour(opensampl_popup::border);
    g.drawRoundedRectangle(.5f, .5f, 91.f, 86.f, 6.f, 1.f);
    g.setColour(juce::Colour(0xff0d0a0c));
    g.fillEllipse(13.f, 72.f, 65.f, 7.f);

    static const auto mascot = juce::ImageFileFormat::loadFrom(motherDuckyArt, sizeof(motherDuckyArt));
    const float crouch = std::sqrt(reduction);
    const float height = 72.f - 20.f * crouch;
    const float width = 72.f + 8.f * crouch;
    // Anchor the feet so compression lowers the head while the stance stays planted.
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImage(mascot, {(92.f - width) * .5f, 79.f - height, width, height},
                juce::RectanglePlacement::stretchToFit);

    if (reduction > .002f) {
        const float x = 8.f + 40.f * crouch;
        const float peak = 4.f + 7.f * crouch;
        juce::Path beat;
        beat.startNewSubPath(x - 6.f, 15.f);
        beat.lineTo(x, 15.f);
        beat.lineTo(x + 4.f, 15.f - peak);
        beat.lineTo(x + 9.f, 15.f + peak);
        beat.lineTo(x + 14.f, 15.f - peak * .5f);
        beat.lineTo(x + 20.f, 15.f);
        beat.lineTo(x + 30.f, 15.f);
        g.setColour(opensampl_popup::accent.withAlpha(.35f + .65f * crouch));
        g.strokePath(beat, juce::PathStrokeType(2.f, juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded));
    }
}
} // namespace

void OpenSamplApp::drawMotherDucky(juce::Graphics& g) {
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent;
    const auto text = [&](const juce::String& label, int x, int y, int w, int h, int size, juce::Colour colour) {
        g.setFont(juce::Font(juce::FontOptions(float(size))));
        g.setColour(colour);
        g.drawFittedText(label, x, y, w, h, juce::Justification::centred, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {6.f, 7.f, 308.f, 227.f});
    const auto gold = juce::Colour(0xffffcc65);
    const float reduction = std::clamp(motherDuckyReduction.load(), 0.f, 1.f);
    text("MotherDucky", 17, 15, 203, 25, 22, ink);
    drawDuckingMascot(g, reduction);
    text(motherDuckyEnabled.load() ? "ON" : "BYPASSED", 240, 17, 60, 20, 10, accent);
    const int source = motherDuckySource.load();
    const int bank = activeBank.load();
    const auto padLabel = [](int pad) {
        return juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    };
    const juce::String sourceLabel = source >= duckTrackSourceBase ?
        "TRACK " + juce::String(source - duckTrackSourceBase + 1) :
        source >= 0 ? "PAD " + padLabel(source) : juce::String("OFF");
    const juce::String targetView = motherDuckyTrackView ? "TRACKS" : "PADS";
    text(motherDuckyPickSource ? "PICK TRIGGER  /  " + targetView :
        "TRIGGER " + sourceLabel + "  /  TARGET " + targetView,
        15, 46, 290, 17, 11, motherDuckyPickSource ? gold : muted);
    const auto trackTargets = motherDuckyTrackTargets.load();
    for (int pad = 0; pad < 16; ++pad) {
        const int track = motherDuckyTrackBank * 16 + pad;
        const int id = motherDuckyTrackView ? duckTrackSourceBase + track : bank * 16 + pad;
        const bool target = motherDuckyTrackView ? (trackTargets & (uint32_t(1) << track)) != 0 :
            (motherDuckyTargets[size_t(id / 64)].load() & (uint64_t(1) << (id % 64))) != 0;
        const int x = 116 + (pad % 4) * 47;
        const int y = 66 + (3 - pad / 4) * 22;
        g.setColour(source == id ? gold : target ? opensampl_popup::selected : opensampl_popup::surface);
        g.fillRoundedRectangle(float(x), float(y), 42.f, 19.f, 3.f);
        text(motherDuckyTrackView ? "T" + juce::String(track + 1) : padLabel(id), x, y, 42, 19, 10, source == id ? juce::Colour(0xff2c2324) : target ? accent : ink);
    }
    const int depth = motherDuckyDepth.load() * 100 / 127;
    const int attack = 1 + motherDuckyAttack.load() * 49 / 127;
    const int release = 20 + motherDuckyRelease.load() * 980 / 127;
    text("K1 DEPTH " + juce::String(depth) + "%", 12, 158, 96, 16, 9, ink);
    text("K2 ATTACK " + juce::String(attack) + "ms", 108, 158, 100, 16, 9, ink);
    text("K3 RELEASE " + juce::String(release) + "ms", 208, 158, 104, 16, 9, ink);
    text("SHIFT+K3 COLOR " + juce::String(motherDuckyColor.load() * 100 / 127) + "%",
         12, 172, 296, 13, 9, shiftHeld.load() ? accent : muted);
    g.setColour(opensampl_popup::surface);
    g.fillRoundedRectangle(20.f, 190.f, 280.f, 5.f, 2.f);
    g.setColour(accent);
    g.fillRoundedRectangle(20.f, 190.f, 280.f * reduction, 5.f, 2.f);
    text("B1 BACK", 15, 201, 86, 20, 10, muted);
    text("B2 TRIGGER", 108, 201, 104, 20, 10, gold);
    text("B3 BYPASS", 217, 201, 86, 20, 10, muted);
    text("SHIFT+B2 PADS/TRACKS   |   PAD BANK NEXT", 15, 220, 290, 14, 9, muted);
}
