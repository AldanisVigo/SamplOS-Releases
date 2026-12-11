// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "opensampl/shared_fx_selection.h"
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>

namespace {
using namespace opensampl_fx;
struct EffectChoice { int type = 0, preset = 0; };
struct FactoryChain {
    const char* name;
    std::array<EffectChoice, 5> effects;
};
constexpr FactoryChain factoryChains[] {
    {"Clean Vocal", {{{9, 2}, {5, 1}, {2, 0}}}},
    {"Tuned Vocal", {{{9, 2}, {5, 1}, {arrangerPitchEffect, 0}, {2, 0}, {arrangerVocalDelayEffect, 0}}}},
    {"Wide Lead Vocal", {{{9, 2}, {5, 0}, {2, 0}, {arrangerDoublerEffect, 0}, {arrangerPingPongEffect, 1}}}},
    {"Punchy Drums", {{{arrangerTransientEffect, 0}, {2, 1}, {8, 0}}}},
    {"Dusty Drum Bus", {{{arrangerBitcrusherEffect, 2}, {arrangerTapeEffect, 1}, {2, 1}}}},
    {"Tight Bass", {{{9, 0}, {2, 2}, {arrangerMultibandEffect, 1}}}},
    {"Clean Guitar", {{{arrangerAmpEffect, 1}, {arrangerConvolutionEffect, 1}}}},
    {"Stack Guitar", {{{arrangerAmpEffect, 2}, {arrangerPingPongEffect, 0}}}},
    {"Rotary Keys", {{{arrangerRotaryEffect, 2}, {arrangerConvolutionEffect, 2}}}},
    {"Ambient Pads", {{{arrangerAutoFilterEffect, 0}, {arrangerPingPongEffect, 1}, {arrangerConvolutionEffect, 3}}}},
    {"Mix Bus Glue", {{{2, 1}, {arrangerTapeEffect, 3}, {8, 0}}}},
    {"Utility Stereo", {{{arrangerUtilityEffect, 0}}}}
};
constexpr const char* signature = "OPENSAMPL_CHANNEL_PRESET_V1";
constexpr const char* extension = ".osmix";
}

void OpenSamplApp::scanMixerPresets() {
    mixerPresets.clear();
    for (size_t i = 0; i < std::size(factoryChains); ++i)
        mixerPresets.push_back({factoryChains[i].name, {}, int(i)});

    const auto root = sampleStorageRoot();
    const auto folder = root.getChildFile("OpenSampl/Mixer Presets");
    if (!root.isSymbolicLink() && !folder.getParentDirectory().isSymbolicLink() && !folder.isSymbolicLink()) {
        auto files = folder.findChildFiles(juce::File::findFiles, false, "*.osmix");
        files.sort();
        for (const auto& file : files)
            if (!file.isSymbolicLink()) mixerPresets.push_back({file.getFileNameWithoutExtension(), file, -1});
    }
    mixerPresetRow = std::clamp(mixerPresetRow, 0, int(mixerPresets.size()) - 1);
}

bool OpenSamplApp::saveMixerPreset() {
    const auto root = sampleStorageRoot();
    const auto folder = root.getChildFile("OpenSampl/Mixer Presets");
    if (!root.isDirectory() || root.isSymbolicLink() || folder.getParentDirectory().isSymbolicLink() ||
        folder.isSymbolicLink() || !folder.createDirectory()) return false;
    const auto name = juce::File::createLegalFileName(juce::String::fromUTF8(mixerPresetName.text.c_str())).trim();
    if (name.isEmpty() || name == "." || name == "..") return false;

    const auto file = folder.getNonexistentChildFile(name, extension, false);
    juce::TemporaryFile temp(file);
    std::ofstream out(temp.getFile().getFullPathName().toStdString());
    out.imbue(std::locale::classic());
    out << signature << '\n' << std::setprecision(std::numeric_limits<float>::max_digits10);
    const size_t channel = mixerPresetChannel == 32 ? 33 : opensampl_routing::fxIndex(mixerPresetChannel);
    for (size_t slot = 0; slot < opensampl_input_fx::inputSlots; ++slot) {
        const auto entry = captureArrangerInsert(channel, slot);
        out << entry.type << ' ' << entry.amount << ' ' << entry.mix << ' ' << entry.bypass;
        const auto append = [&](const auto& values) {
            for (float value : values) out << ' ' << value;
        };
        append(entry.compressor);
        append(entry.eq);
        append(entry.time);
        append(entry.pitch);
        append(entry.advanced);
        out << '\n';
    }
    out.close();
    if (!out.good() || !temp.overwriteTargetFileWithTemporary()) return false;
    scanMixerPresets();
    const auto found = std::find_if(mixerPresets.begin(), mixerPresets.end(), [&](const auto& item) { return item.file == file; });
    if (found != mixerPresets.end()) mixerPresetRow = int(found - mixerPresets.begin());
    return true;
}

bool OpenSamplApp::recallMixerPreset() {
    const auto& selection = mixerPresets[size_t(mixerPresetRow)];
    MixerPreset chain {};
    if (selection.factory >= 0) {
        const auto& effects = factoryChains[size_t(selection.factory)].effects;
        for (size_t slot = 0; slot < effects.size() && effects[slot].type; ++slot)
            chain[slot] = makeChannelFactoryInsert(effects[slot].type, effects[slot].preset);
    } else {
        if (selection.file.isSymbolicLink() || selection.file.getSize() > 16384) return false;
        std::ifstream in(selection.file.getFullPathName().toStdString());
        in.imbue(std::locale::classic());
        std::string version;
        if (!(in >> version) || version != signature) return false;
        const auto normalized = [](float v) { return std::isfinite(v) && v >= 0.f && v <= 1.f; };
        const auto read = [&](auto& values) {
            for (auto& value : values)
                if (!(in >> value) || !normalized(value)) return false;
            return true;
        };
        for (auto& slot : chain) {
            if (!(in >> slot.type >> slot.amount >> slot.mix >> slot.bypass) ||
                slot.type < 0 || slot.type >= arrangerEffectCount ||
                !normalized(slot.amount) || !normalized(slot.mix) ||
                (slot.bypass != 0 && slot.bypass != 1) ||
                !read(slot.compressor) || !read(slot.eq) || !read(slot.time) ||
                !read(slot.pitch) || !read(slot.advanced)) return false;
        }
        if (in >> version) return false;
    }
    const size_t channel = mixerPresetChannel == 32 ? 33 : opensampl_routing::fxIndex(mixerPresetChannel);
    for (size_t slot = 0; slot < chain.size(); ++slot)
        restoreArrangerInsert(channel, slot, chain[slot]);
    arrangerPresetTarget = -1;
    silenceMixFxRequested.store(true);
    return true;
}

bool OpenSamplApp::mixerPresetSurface(const SurfaceEvent& event) {
    const auto button = [&](SurfaceButton id) { return is_button(event.input, id); };
    if (!mixerPresetOpen) {
        if (page.load() != 3 || !arrangerMixerOpen.load() || arrangerFxDetailOpen.load() ||
            !shiftHeld.load() || !button(SurfaceButton::SampleSelect)) return false;
        const int channel = arrangerMixerChannel.load();
        if (channel < 0 || (channel == 34) || channel > opensampl_routing::lastMixerChannel) return false;
        if (event.input.pressed) {
            mixerPresetChannel = channel;
            mixerPresetOpen = true;
            mixerPresetNaming = mixerPresetConfirm = false;
            mixerPresetMessage.clear();
            scanMixerPresets();
        }
        return true;
    }
    if (button(SurfaceButton::Shift)) { shiftHeld.store(event.input.pressed); return true; }
    if (button(SurfaceButton::Stop) || is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (mixerPresetConfirm) {
        if (event.input.pressed && (button(SurfaceButton::TopLeft) || button(SurfaceButton::TopMiddle))) {
            mixerPresetConfirm = false;
            if (button(SurfaceButton::TopMiddle)) {
                if (playing.load() || editTakeActive()) mixerPresetMessage = "STOP TO RECALL A PRESET";
                else mixerPresetMessage = recallMixerPreset() ? "CHANNEL PRESET LOADED" : "COULD NOT READ PRESET";
            }
        }
        return true;
    }
    if (mixerPresetNaming) {
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) mixerPresetName.move(event.input.delta);
        if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value)
            mixerPresetName.tapPad(event.pad, Clock::now(), false);
        if (!event.input.pressed) return true;
        if (button(SurfaceButton::TopLeft)) mixerPresetNaming = false;
        else if (button(SurfaceButton::Erase)) mixerPresetName.erase();
        else if (button(SurfaceButton::TopRight)) {
            mixerPresetName.commit();
            if (saveMixerPreset()) {
                mixerPresetNaming = false;
                mixerPresetMessage = "PRESET SAVED TO SD CARD";
            } else mixerPresetMessage = "ENTER A NAME AND CHECK THE SD CARD";
        }
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        mixerPresetRow = std::clamp(mixerPresetRow + event.input.delta, 0, int(mixerPresets.size()) - 1);
        mixerPresetMessage.clear();
    }
    if (event.input.pressed) {
        if (button(SurfaceButton::TopLeft)) mixerPresetOpen = false;
        else if (button(SurfaceButton::TopRight)) {
            mixerPresetName.reset();
            mixerPresetNaming = true;
            mixerPresetMessage.clear();
        } else if (button(SurfaceButton::TopMiddle) || button(SurfaceButton::WheelPush)) {
            if (playing.load() || editTakeActive()) mixerPresetMessage = "STOP TO RECALL A PRESET";
            else mixerPresetConfirm = true;
        }
    }
    return true;
}

void OpenSamplApp::drawMixerPresets(juce::Graphics& g) {
    using namespace opensampl_popup;
    screen(g);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour color,
                          juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    text(mixerPresetNaming ? "Name Channel Preset" : "Channel Presets", 12, 4, 296, 26, 18, ink);
    if (mixerPresetNaming) {
        text("B1 BACK", 12, 34, 92, 18, 10, muted);
        text("B3 SAVE", 220, 34, 88, 18, 10, accent, juce::Justification::centredRight);
        card(g, {12.f, 58.f, 296.f, 56.f});
        drawKeypadInput(g, mixerPresetName, "Enter a preset name", {22, 70, 274, 30}, 15.f, ink);
        text(mixerPresetMessage.isEmpty() ? "PAD KEYPAD  /  WHEEL CURSOR" : mixerPresetMessage,
             12, 115, 296, 20, 9, muted);
        drawPhoneKeypad(g, 141, false);
        return;
    }
    if (mixerPresetConfirm) {
        card(g, {12.f, 56.f, 296.f, 132.f});
        text(mixerPresets[size_t(mixerPresetRow)].name, 22, 72, 276, 30, 16, accent);
        text("Replace all eight inserts on the selected channel?", 22, 108, 276, 22, 11, ink);
        text("B1 CANCEL", 22, 151, 130, 19, 10, muted);
        text("B2 REPLACE", 177, 151, 121, 19, 10, accent, juce::Justification::centredRight);
        return;
    }
    constexpr int rows = 6;
    const int first = std::clamp(mixerPresetRow - rows / 2, 0, std::max(0, int(mixerPresets.size()) - rows));
    const auto destination = mixerPresetChannel < 32 ? "TRACK " + juce::String(mixerPresetChannel + 1) :
        mixerPresetChannel == 32 ? juce::String("IN") : mixerPresetChannel == 33 ? juce::String("MASTER") :
        (opensampl_routing::isSub(mixerPresetChannel) ?
        "SUB " + juce::String(mixerPresetChannel - opensampl_routing::firstMixerBus + 1) :
        "RETURN " + juce::String(mixerPresetChannel - opensampl_routing::firstMixerBus - opensampl_routing::subs + 1));
    text(destination, 12, 34, 190, 16, 10, accent);
    text(juce::String(mixerPresetRow + 1) + " / " + juce::String(int(mixerPresets.size())), 220, 34, 88, 16, 10, muted,
         juce::Justification::centredRight);
    for (int i = first; i < std::min(first + rows, int(mixerPresets.size())); ++i) {
        const auto& entry = mixerPresets[size_t(i)];
        const int y = 53 + (i - first) * 22;
        g.setColour(i == mixerPresetRow ? selected : opensampl_popup::surface);
        g.fillRoundedRectangle(12.f, float(y), 296.f, 20.f, 4.f);
        text(entry.name, 20, y, 208, 20, 12, i == mixerPresetRow ? accent : ink);
        text(entry.factory < 0 ? "SD CARD" : "FACTORY", 235, y, 65, 20, 9, muted,
             juce::Justification::centredRight);
    }
    text(mixerPresetMessage.isEmpty() ? "WHEEL TO BROWSE" : mixerPresetMessage, 12, 187, 296, 18, 9, muted);
    text("B1 BACK", 12, 215, 95, 18, 10, muted);
    text("B2 / PUSH RECALL", 99, 215, 133, 18, 10, accent);
    text("B3 SAVE", 238, 215, 70, 18, 10, ink, juce::Justification::centredRight);
}
