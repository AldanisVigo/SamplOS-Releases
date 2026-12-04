// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"

#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>

namespace {
constexpr const char* signature = "SAMPLOS_INSTRUMENT_PRESET_V1";
constexpr const char* extension = ".osinst";
}

juce::File OpenSamplApp::instrumentPresetFolder() const {
    const auto root = sampleStorageRoot();
    const auto parent = root.getChildFile("OpenSampl");
    const auto folder = parent.getChildFile("Instrument Presets");
    if (!root.isDirectory() || root.isSymbolicLink() || parent.isSymbolicLink() || folder.isSymbolicLink())
        return {};
    return folder;
}

void OpenSamplApp::scanUserInstrumentPresets() {
    userInstrumentPresets.clear();
    const auto folder = instrumentPresetFolder();
    if (folder.isDirectory()) {
        auto files = folder.findChildFiles(juce::File::findFiles, false, "*.osinst");
        files.sort();
        for (const auto& file : files)
            if (!file.isSymbolicLink()) userInstrumentPresets.push_back(file);
    }
    userInstrumentPresetRow = std::clamp(userInstrumentPresetRow, 0, std::max(0, int(userInstrumentPresets.size()) - 1));
}

bool OpenSamplApp::saveUserInstrumentPreset(const InstrumentAssignment& assignment) {
    const auto folder = instrumentPresetFolder();
    if (folder == juce::File() || !folder.createDirectory()) return false;
    const auto name = juce::File::createLegalFileName(juce::String::fromUTF8(userInstrumentPresetName.text.c_str())).trim();
    if (name.isEmpty() || name == "." || name == "..") return false;

    const auto file = folder.getNonexistentChildFile(name, extension, false);
    juce::TemporaryFile temp(file);
    std::ofstream out(temp.getFile().getFullPathName().toStdString());
    out.imbue(std::locale::classic());
    out << signature << '\n' << int(assignment.type) << ' ' << assignment.presetIndex << '\n'
        << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (float control : assignment.controls) out << control << ' ';
    out << '\n';
    out.close();
    if (!out.good() || !temp.overwriteTargetFileWithTemporary()) return false;
    scanUserInstrumentPresets();
    const auto found = std::find(userInstrumentPresets.begin(), userInstrumentPresets.end(), file);
    if (found != userInstrumentPresets.end()) userInstrumentPresetRow = int(found - userInstrumentPresets.begin());
    return true;
}

bool OpenSamplApp::recallUserInstrumentPreset(int sequence, opensampl_instruments::Instrument currentType) {
    using namespace opensampl_instruments;
    if (userInstrumentPresets.empty()) {
        userInstrumentPresetMessage = "NO USER PRESETS ON SD";
        return false;
    }
    const auto file = userInstrumentPresets[size_t(userInstrumentPresetRow)];
    const auto folder = instrumentPresetFolder();
    auto next = std::make_shared<InstrumentAssignment>();
    const auto read = [&] {
        if (folder == juce::File() || file.getParentDirectory() != folder || file.isSymbolicLink() ||
            !file.existsAsFile() || file.getSize() > 4096) return false;
        std::ifstream in(file.getFullPathName().toStdString());
        in.imbue(std::locale::classic());
        std::string header;
        int type = 0;
        if (!(in >> header >> type >> next->presetIndex) || header != signature ||
            type <= int(Instrument::SampleKit) || type >= int(names.size())) return false;
        next->type = Instrument(type);
        if (next->presetIndex < 0 || size_t(next->presetIndex) >= presetCount(next->type)) return false;
        for (float& value : next->controls)
            if (!(in >> value) || !std::isfinite(value) || value < 0.f || value > 1.f) return false;
        in >> std::ws;
        return in.eof();
    };
    if (!read()) {
        userInstrumentPresetMessage = "COULD NOT READ PRESET";
        return false;
    }
    if (next->type == Instrument::XLand) {
        requestXLandLoad(sequence, next->presetIndex, next->controls);
        userInstrumentPresetMessage = "LOADING XLAND PRESET...";
        return true;
    }
    const auto current = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (!current || currentType != next->type || current->presetIndex != next->presetIndex ||
        current->controls != next->controls)
        sequence = instrumentChangeSequence(sequence);
    if (sequence < 0) {
        userInstrumentPresetMessage = "NO FREE SEQUENCE";
        return false;
    }
    if (current && current->type == next->type) next->mixerInserts = current->mixerInserts;
    next->updatePatch();
    std::atomic_store(&sequenceInstruments[size_t(sequence)], std::shared_ptr<const InstrumentAssignment>(std::move(next)));
    sequenceCreated[size_t(sequence)].store(true);
    instrumentParameter.store(0);
    instrumentPage.store(2);
    return true;
}

bool OpenSamplApp::userInstrumentPresetSurface(const SurfaceEvent& event, int mode, int sequence,
                                               const InstrumentAssignment& current) {
    const auto button = [&](SurfaceButton id) { return is_button(event.input, id); };
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    if (mode == 6) {
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
            userInstrumentPresetName.move(event.input.delta);
        if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value)
            userInstrumentPresetName.tapPad(event.pad, Clock::now(), false);
        if (!event.input.pressed) return true;
        if (button(SurfaceButton::TopLeft)) instrumentPage.store(5);
        else if (button(SurfaceButton::Erase)) userInstrumentPresetName.erase();
        else if (button(SurfaceButton::TopRight)) {
            userInstrumentPresetName.commit();
            if (saveUserInstrumentPreset(current)) {
                userInstrumentPresetMessage = "PRESET SAVED TO SD";
                instrumentPage.store(5);
            } else userInstrumentPresetMessage = "ENTER A NAME AND CHECK THE SD CARD";
        }
        return true;
    }

    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        userInstrumentPresetRow = std::clamp(userInstrumentPresetRow + event.input.delta,
                                            0, std::max(0, int(userInstrumentPresets.size()) - 1));
        userInstrumentPresetMessage.clear();
    }
    if (event.input.pressed) {
        if (button(SurfaceButton::TopLeft)) {
            xlandDiscard = true;
            instrumentPage.store(2);
        } else if (button(SurfaceButton::TopMiddle) && !xlandLoad.valid()) {
            userInstrumentPresetName.reset();
            userInstrumentPresetMessage.clear();
            instrumentPage.store(6);
        } else if (button(SurfaceButton::TopRight) || button(SurfaceButton::WheelPush)) {
            if (playing.load() || editTakeActive())
                userInstrumentPresetMessage = "STOP TO RECALL A PRESET";
            else if (!xlandLoad.valid()) recallUserInstrumentPreset(sequence, current.type);
        }
    }
    return true;
}

void OpenSamplApp::drawUserInstrumentPresets(juce::Graphics& g, int mode, const InstrumentAssignment& current) {
    using namespace opensampl_popup;
    screen(g);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    text(mode == 6 ? "Name Instrument Preset" : "User Instrument Presets", 12, 6, 296, 26, 18.f, ink);
    text(opensampl_instruments::names[size_t(current.type)], 12, 35, 296, 15, 10.f, muted);
    if (mode == 6) {
        g.setColour(opensampl_popup::surface);
        g.fillRoundedRectangle(12.f, 60.f, 296.f, 38.f, 4.f);
        const auto name = juce::String::fromUTF8(userInstrumentPresetName.text.c_str());
        const int cursor = juce::String::fromUTF8(userInstrumentPresetName.text.data(),
            int(userInstrumentPresetName.cursor)).length();
        text(name.isEmpty() ? "Enter a preset name" : name.substring(0, cursor) + "|" + name.substring(cursor),
             18, 63, 284, 30, 14.f, ink);
        drawPhoneKeypad(g, 114, false);
        text(userInstrumentPresetMessage, 12, 196, 296, 15, 10.f, accent);
        text("B1 CANCEL", 12, 217, 110, 16, 10.f, muted);
        text("B3 SAVE TO SD", 195, 217, 113, 16, 10.f, accent);
        return;
    }
    const int count = int(userInstrumentPresets.size());
    const int first = std::clamp(userInstrumentPresetRow - 3, 0, std::max(0, count - 7));
    for (int index = first; index < std::min(first + 7, count); ++index) {
        const int y = 54 + (index - first) * 20;
        g.setColour(index == userInstrumentPresetRow ? selected : opensampl_popup::surface);
        g.fillRoundedRectangle(12.f, float(y), 296.f, 18.f, 3.f);
        text(userInstrumentPresets[size_t(index)].getFileNameWithoutExtension(),
             19, y, 280, 18, 11.f, index == userInstrumentPresetRow ? accent : ink);
    }
    const auto status = userInstrumentPresetMessage == "LOADING XLAND PRESET..." && xlandStatus.isNotEmpty() ? xlandStatus : userInstrumentPresetMessage;
    text(status.isEmpty() && !count ? "NO USER PRESETS ON SD" : status, 12, 196, 296, 15, 10.f, accent);
    text("B1 BACK", 12, 217, 84, 16, 10.f, muted);
    text("B2 SAVE AS", 102, 217, 96, 16, 10.f, accent);
    text("PUSH / B3 LOAD", 200, 217, 108, 16, 10.f, accent);
}
