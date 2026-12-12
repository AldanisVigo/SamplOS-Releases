// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/display_type.h"
#include "opensampl/popup_style.h"
#include <iomanip>

void OpenSamplApp::writePadLayers(std::ostream& out, const PadLayers* layers,
                                const ProjectMediaWriter& mediaPath) const {
    out << ' ' << (layers ? int(layers->mode) : -1);
    if (!layers) return;
    for (const auto& layer : layers->layers) {
        out << ' ' << std::quoted(layer.sample ? mediaPath(layer.sample->path.toStdString()) : std::string{})
            << ' ' << layer.start << ' ' << layer.end << ' ' << layer.gain << ' ' << layer.pan
            << ' ' << layer.tune << ' ' << layer.low << ' ' << layer.high
            << ' ' << int(layer.muted) << ' ' << int(layer.reverse);
    }
}

bool OpenSamplApp::readPadLayers(std::istream& in, std::shared_ptr<const PadLayers>& result,
                               const juce::File& projectDirectory) {
    int mode = -1;
    if (!(in >> mode) || mode < -1 || mode > int(LayerPlay::Random)) return false;
    if (mode == -1) return true;
    auto layers = std::make_shared<PadLayers>();
    layers->mode = LayerPlay(mode);
    for (size_t i = 0; i < layers->layers.size(); ++i) {
        auto& layer = layers->layers[i];
        std::string path;
        int muted = 0, reverse = 0;
        if (!(in >> std::quoted(path) >> layer.start >> layer.end >> layer.gain >> layer.pan >>
              layer.tune >> layer.low >> layer.high >> muted >> reverse)) return false;
        const auto within = [](float value, float low, float high) {
            return std::isfinite(value) && value >= low && value <= high;
        };
        if (!within(layer.start, 0.f, 1.f) || !within(layer.end, 0.f, 1.f) || layer.start >= layer.end ||
            !within(layer.gain, 0.f, 2.f) || !within(layer.pan, -1.f, 1.f) ||
            !within(layer.tune, -48.f, 48.f) || layer.low < 0 || layer.high > 127 ||
            layer.low > layer.high || (muted != 0 && muted != 1) || (reverse != 0 && reverse != 1)) return false;
        layer.muted = muted != 0;
        layer.reverse = reverse != 0;
        if (path.empty()) continue;
        if (i == 0) return false;
        const auto file = resolveProjectMedia(path, projectDirectory);
        if (file.isSymbolicLink() || !file.isAChildOf(sdRoot())) return false;
        for (auto parent = file.getParentDirectory(); parent != sdRoot(); parent = parent.getParentDirectory())
            if (parent.isSymbolicLink()) return false;
        layer.sample = decodeProjectPadWav(file);
        if (!layer.sample) return false;
    }
    result = std::move(layers);
    return true;
}

bool OpenSamplApp::padLayersSurface(const SurfaceEvent& event) {
    if (event.pad >= 0 && event.pad < 16 && !event.midi.value &&
        std::exchange(padLayerConsumed[size_t(event.pad)], false)) return true;
    if (page.load() != 1 || editTab.load() != 2) {
        padLayersOpen = false;
        return false;
    }
    if (!padLayersOpen) {
        if (!shiftHeld.load() || !event.input.pressed || !is_button(event.input, SurfaceButton::TopRight))
            return false;
        padLayersOpen = true;
        padLayerRow = 0;
        return true;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
                                is_button(event.input, SurfaceButton::Sample) ||
                                is_button(event.input, SurfaceButton::Stop))) {
        requestFilePreview();
        padLayersOpen = false;
        if (is_button(event.input, SurfaceButton::Sample)) page.store(0);
        return !is_button(event.input, SurfaceButton::Stop);
    }
    if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
        padLayerConsumed[size_t(event.pad)] = true;
        selectedPad.store(activeBank.load() * 16 + event.pad);
        padLayerRow = 0;
        return true;
    }
    if (is_button(event.input, SurfaceButton::PadBank) && event.input.pressed) {
        const int bank = (activeBank.load() + 1) % 8;
        activeBank.store(bank);
        selectedPad.store(bank * 16);
        padLayerRow = 0;
        return true;
    }
    if (event.syncing) return true;
    if (is_control(event.input, SurfaceControl::Wheel)) {
        padLayerRow = std::clamp(padLayerRow + event.input.delta, 0, 3);
        return true;
    }
    const unsigned pad = unsigned(selectedPad.load());
    const auto& slot = slots[pad];
    const auto prior = std::atomic_load(&slot.layers);
    const auto sample = padLayerRow == 0 ? std::atomic_load(&slot.sample) :
        prior ? prior->layers[size_t(padLayerRow)].sample : nullptr;
    if (!sample || editTakeActive()) return true;
    auto layers = prior ? std::make_shared<PadLayers>(*prior) : std::make_shared<PadLayers>();
    auto& layer = layers->layers[size_t(padLayerRow)];
    const auto value = int(event.input.value);
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
        const auto frames = sample->frames();
        requestChopPreview(sample,
            size_t((padLayerRow == 0 ? slot.start.load() : layer.start) * (frames - 1)),
            std::min(frames, size_t(std::ceil((padLayerRow == 0 ? slot.end.load() : layer.end) * frames))),
            slot.pitch.load() + slot.fineTune.load() / 100.0 + layer.tune,
            padLayerRow == 0 ? slot.reverse.load() : layer.reverse, true, layer.gain);
        return true;
    }
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
        layers->mode = LayerPlay((int(layers->mode) + 1) % 3);
    else if (event.input.pressed && is_button(event.input, SurfaceButton::WheelPush)) layer.muted = !layer.muted;
    else if (is_control(event.input, SurfaceControl::K1)) layer.low = std::min(value, layer.high);
    else if (is_control(event.input, SurfaceControl::K2)) layer.high = std::max(value, layer.low);
    else if (is_control(event.input, SurfaceControl::K3)) layer.gain = value / 127.f;
    else return true;

    // Update the layer configuration without replacing the rest of the pad.
    const int sequence = activePattern.load();
    auto& kit = sequenceKits[size_t(sequence)];
    if (!kit) captureSoundKitPad(sequence, pad, false);
    std::shared_ptr<const PadLayers> published = std::move(layers);
    (*kit)[pad].layers = published;
    std::atomic_store(&slots[pad].layers, std::move(published));
    publishSequenceSoundKit(sequence);
    return true;
}

void OpenSamplApp::drawPadLayers(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const int pad = selectedPad.load();
    const auto& slot = slots[size_t(pad)];
    const auto layers = std::atomic_load(&slot.layers);
    const auto label = [&](const juce::String& value, int x, int y, int width, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, width, 19, juce::Justification::centredLeft, 1);
    };
    const auto padName = juce::String::charToString(juce::juce_wchar('A' + pad / 16)) + juce::String(pad % 16 + 1);
    static constexpr const char* modes[] = {"Cycle", "Velocity / Stack", "Random"};
    label("Layers   /   Pad " + padName, 12, 9, 296, 18.f, ink);
    label(modes[layers ? int(layers->mode) : int(LayerPlay::Velocity)], 12, 34, 296, 12.f, accent);
    for (int i = 0; i < 4; ++i) {
        const auto layer = layers ? layers->layers[size_t(i)] : PadLayer{};
        const auto sample = i == 0 ? std::atomic_load(&slot.sample) : layer.sample;
        const int y = 58 + i * 30;
        if (i == padLayerRow) {
            g.setColour(selected);
            g.fillRoundedRectangle(9.f, float(y), 302.f, 25.f, 3.f);
        }
        label(juce::String(i + 1), 16, y + 3, 21, 12.f, muted);
        label(sample ? sample->name : "Empty", 37, y + 3, 155, 12.f, sample ? ink : muted);
        if (sample) label(layer.muted ? "Muted" : juce::String(layer.low) + "-" + juce::String(layer.high) +
            "   " + juce::String(layer.gain, 2), 196, y + 3, 110, 11.f, accent);
    }
    label("Tap pad    /    Wheel layer    /    Push mute", 12, 179, 296, 11.f, muted);
    label("K1 vel min   K2 vel max   K3 level", 12, 196, 296, 11.f, muted);
    label("B1 Back       B2 Preview       B3 Mode", 12, 215, 296, 12.f, accent);
}
