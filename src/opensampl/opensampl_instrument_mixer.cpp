#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/mixer_fader.h"

bool OpenSamplApp::instrumentInsertsVisible() const {
    return page.load() == 3 && !arrangerMixerOpen.load() && mixerInserts.load() &&
        bool(std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]));
}

bool OpenSamplApp::mixerInsertEditorOpen() const {
    return arrangerMixerOpen.load() ? arrangerInputInsertsOpen.load() : instrumentInsertsVisible();
}

int OpenSamplApp::mixerInsertEditorChannel() const {
    return arrangerMixerOpen.load() ? arrangerMixerChannel.load() : instrumentFxChannel;
}

size_t OpenSamplApp::mixerInsertEditorIndex(int channel) {
    return channel == instrumentFxChannel ? instrumentFxIndex : opensampl_routing::fxIndex(channel);
}

void OpenSamplApp::syncInstrumentInsertEditor() {
    if (!instrumentInsertsVisible()) {
        instrumentInsertSequence = -1;
        instrumentInsertSnapshot.reset();
        return;
    }
    const int sequence = activePattern.load();
    const auto instrument = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (!instrument || (instrument == instrumentInsertSnapshot && sequence == instrumentInsertSequence)) return;
    if (sequence != instrumentInsertSequence) {
        arrangerChannelFxSlot.store(0);
        arrangerFxDetailOpen.store(false);
        arrangerFxParameter.store(0);
        arrangerPresetTarget = -1;
        arrangerInsertMoving = false;
        arrangerInsertMessage.clear();
    }
    for (size_t i = 0; i < instrument->mixerInserts.size(); ++i)
        restoreArrangerInsert(instrumentFxIndex, i, instrument->mixerInserts[i]);
    instrumentInsertSequence = sequence;
    instrumentInsertSnapshot = instrument;
}

void OpenSamplApp::publishInstrumentInsertEdits() {
    if (!instrumentInsertsVisible() || instrumentInsertSequence != activePattern.load()) return;
    auto& entry = sequenceInstruments[size_t(instrumentInsertSequence)];
    const auto current = std::atomic_load(&entry);
    if (!current || current != instrumentInsertSnapshot) return;
    auto settings = current->mixerInserts;
    for (size_t i = 0; i < settings.size(); ++i)
        settings[i] = captureArrangerInsert(instrumentFxIndex, i);
    if (settings == current->mixerInserts) return;
    auto edited = std::make_shared<InstrumentAssignment>(*current);
    edited->mixerInserts = settings;
    instrumentInsertSnapshot = std::move(edited);
    std::atomic_store(&entry, instrumentInsertSnapshot);
}

void OpenSamplApp::loadInstrumentFxSlot(opensampl_input_fx::Slot& slot,
                                      const opensampl_instruments::MixerInsert& settings) {
    slot.type = opensampl_input_fx::Type(settings.type);
    slot.amount = settings.amount;
    slot.mix = settings.mix;
    slot.bypass = settings.bypass != 0;
    if (slot.type == opensampl_input_fx::Type::Compressor) {
        slot.ratio = 1.f + settings.compressor[0] * 19.f;
        slot.kneeDb = settings.compressor[1] * 18.f;
        slot.makeup = std::pow(10.f, settings.compressor[2] * 24.f / 20.f);
        slot.attackMs = 1.f + settings.compressor[3] * 99.f;
        slot.releaseMs = 20.f + settings.compressor[4] * 780.f;
    }
    slot.eq6 = settings.eq;
    slot.timeExtra = settings.time;
    slot.pitchControls = settings.pitch;
    slot.advanced = settings.advanced;
}

void OpenSamplApp::prepareInstrumentMixers() {
    for (auto& bus : instrumentMixerBuses) {
        for (size_t slot = 0; slot < bus.prepare.size(); ++slot) {
            const unsigned needed = bus.prepare[slot].exchange(0, std::memory_order_acq_rel);
            if (needed & 1u) bus.chain.preparePitchInsert(slot, float(audio_rate));
            if (needed & 2u) bus.chain.states[slot].advanced.prepareDelay();
        }
    }
}

const opensampl_input_fx::State& OpenSamplApp::instrumentFxDisplayState(size_t slot) const {
    const int bus = instrumentFxMeterBus.load(std::memory_order_acquire);
    return bus >= 0 ? instrumentMixerBuses[size_t(bus)].chain.states[slot] : instrumentFxEmptyDisplay;
}

bool OpenSamplApp::instrumentMixerSurface(const SurfaceEvent& event) {
    if (page.load() != 3 || arrangerMixerOpen.load()) return false;
    const auto sequence = size_t(activePattern.load());
    if (!std::atomic_load(&sequenceInstruments[sequence])) return false;
    const auto button = [&](SurfaceButton id) { return is_button(event.input, id); };
    const auto control = [&](SurfaceControl id) { return is_control(event.input, id); };

    if (mixerInserts.load()) {
        if (button(SurfaceButton::PadFx) || (button(SurfaceButton::TopLeft) && !arrangerFxDetailOpen.load())) {
            if (event.input.pressed) {
                if (arrangerInsertMoving && button(SurfaceButton::TopLeft)) {
                    arrangerInsertMoving = false;
                    arrangerInsertMessage.clear();
                } else {
                    mixerInserts.store(false);
                    arrangerFxDetailOpen.store(false);
                }
            }
            return true;
        }
        return false;
    }
    if (button(SurfaceButton::TopLeft) || button(SurfaceButton::TopMiddle) || button(SurfaceButton::PadFx)) {
        if (event.input.pressed) {
            if (button(SurfaceButton::TopLeft) && !shiftHeld.load()) page.store(0);
            else mixerInserts.store(true);
        }
        return true;
    }
    if (control(SurfaceControl::Fader) || control(SurfaceControl::K1)) {
        if (!event.syncing) setInstrumentOutput(sequence, opensampl_fader::gain(float(event.input.value) / 127.f, 1.f));
        return true;
    }
    return control(SurfaceControl::K2) || control(SurfaceControl::K3) || control(SurfaceControl::Wheel) ||
        button(SurfaceButton::WheelPush) || button(SurfaceButton::TopRight);
}

void OpenSamplApp::drawInstrumentMixer(juce::Graphics& g, const InstrumentAssignment& instrument) {
    using namespace opensampl_instruments;
    const auto red = juce::Colour(0xffff425a);
    const auto ink = juce::Colour(0xfff2f3fa);
    const auto dim = juce::Colour(0xffafb1bd);
    const auto fill = juce::Colour(0xff191b24);
    const auto label = [&](const juce::String& text, int x, int y, int width, int height,
                           float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(text, x, y, width, height, juce::Justification::centredLeft, 1);
    };
    g.fillAll(juce::Colour(0xff0b0c11));
    label("SamplOS", 10, 0, 105, 28, 17.f, ink);
    label(juce::String(playlistMode.load() ? bpm.load() : tempoForSequence(audibleSequence())) + " BPM",
          135, 0, 83, 28, 12.f, dim);
    label("INSTRUMENT MIXER", 12, 49, 214, 22, 14.f, ink);
    label(instrumentDisplayName(instrument), 230, 49, 78, 22, 10.f, red);
    g.setColour(red.withAlpha(.55f));
    g.drawHorizontalLine(72, 10, 310);
    const float volume = instrument.controls[outputControl];
    const float fader = opensampl_fader::position(volume, 1.f);
    g.setColour(fill);
    g.fillRoundedRectangle(12.f, 82.f, 296.f, 122.f, 5.f);
    label("CHANNEL VOLUME", 96, 95, 203, 18, 12.f, dim);
    label(volume <= 0.f ? "-INF" : juce::String(20.f * std::log10(volume), 1) + " dB", 96, 114, 203, 36, 24.f, ink);
    label("K1 / FADER", 96, 149, 203, 19, 11.f, dim);
    const float peaks[] = {instrumentMixerPeakL.load(), instrumentMixerPeakR.load()};
    for (int i = 0; i < 2; ++i) {
        const float y = 176.f + float(i) * 10.f;
        g.setColour(juce::Colour(0xff424550));
        g.fillRoundedRectangle(96.f, y, 191.f, 4.f, 2.f);
        g.setColour(red);
        g.fillRoundedRectangle(96.f, y, 191.f * std::clamp(peaks[i], 0.f, 1.f), 4.f, 2.f);
    }
    g.setColour(juce::Colour(0xff424550));
    g.fillRoundedRectangle(53.f, 96.f, 4.f, 94.f, 2.f);
    g.setColour(red);
    g.fillRoundedRectangle(53.f, 190.f - fader * 94.f, 4.f, fader * 94.f, 2.f);
    g.setColour(ink);
    g.fillRoundedRectangle(35.f, 186.f - fader * 94.f, 40.f, 8.f, 2.f);
    label("B1 BACK", 12, 216, 90, 18, 10.f, red);
    label("B2 INSERTS", 216, 216, 92, 18, 10.f, red);
}
