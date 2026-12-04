// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/shared_fx_selection.h"
#include <cmath>
#include <istream>
#include <ostream>

namespace {
template<class T>
void swapSettings(std::atomic<T>& first, std::atomic<T>& second) {
    const auto value = first.load();
    first.store(second.load());
    second.store(value);
}

template<class T, size_t N>
void swapSettings(std::array<T, N>& first, std::array<T, N>& second) {
    for (size_t i = 0; i < N; ++i) swapSettings(first[i], second[i]);
}
}

bool OpenSamplApp::isInsertReorderGesture(const SurfaceEvent& event) const {
    if (page.load() != 3 || !shiftHeld.load() || !event.input.pressed ||
        (!is_button(event.input, SurfaceButton::Minus) && !is_button(event.input, SurfaceButton::Plus)))
        return false;
    if (arrangerMixerOpen.load() || instrumentInsertsVisible())
        return mixerInsertEditorOpen() && !arrangerFxDetailOpen.load() && !arrangerRoutingOpen;
    return mixerInserts.load() && !insertDetail.load();
}

void OpenSamplApp::moveMixerInsert(int direction) {
    if (playing.load() || editTakeActive()) return;
    const bool arranger = arrangerMixerOpen.load() || instrumentInsertsVisible();
    const int channel = mixerInsertEditorChannel();
    if (arranger && (channel < 0 || channel > instrumentFxChannel)) return;
    const bool input = arranger && channel == 32;
    auto& selected = !arranger ? insertSlot : input ? arrangerInputFxSlot : arrangerChannelFxSlot;
    const int slot = selected.load();
    const int count = arranger ? int(opensampl_input_fx::inputSlots) : padInsertSlots;
    const int next = slot + direction;
    if (slot < 0 || slot >= count || next < 0 || next >= count) return;

    if (!arranger) {
        const auto pad = size_t(std::clamp(selectedPad.load(), 0, 127));
        if (insertType[pad][slot].load() == 0) return;
        const auto prepareTimeSlot = [&](int destination, int source) {
            const int type = insertType[pad][source].load();
            auto& state = insertTimeState[pad][destination];
            if (type >= 12 && type <= 14 && !std::atomic_load(&state))
                std::atomic_store(&state, std::make_shared<FxTimeState>());
        };
        prepareTimeSlot(slot, next);
        prepareTimeSlot(next, slot);
        swapSettings(insertType[pad][slot], insertType[pad][next]);
        swapSettings(insertPresetIndex[pad][slot], insertPresetIndex[pad][next]);
        swapSettings(insertEnabled[pad][slot], insertEnabled[pad][next]);
        swapSettings(insertAmount[pad][slot], insertAmount[pad][next]);
        swapSettings(insertMix[pad][slot], insertMix[pad][next]);
        swapSettings(insertExtra[pad][slot], insertExtra[pad][next]);
        swapSettings(eq6Params[pad][slot], eq6Params[pad][next]);
        capturePadInserts(unsigned(pad));
    } else {
        const auto index = input ? size_t(33) : mixerInsertEditorIndex(channel);
        auto& type = input ? arrangerInputFxType[slot] : arrangerChannelFxType[index][slot];
        if (type.load() == 0) return;
        swapSettings(type, input ? arrangerInputFxType[next] : arrangerChannelFxType[index][next]);
        swapSettings(input ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[index][slot],
                     input ? arrangerInputFxBypass[next] : arrangerChannelFxBypass[index][next]);
        swapSettings(input ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[index][slot],
                     input ? arrangerInputFxAmount[next] : arrangerChannelFxAmount[index][next]);
        swapSettings(input ? arrangerInputFxMix[slot] : arrangerChannelFxMix[index][slot],
                     input ? arrangerInputFxMix[next] : arrangerChannelFxMix[index][next]);
        swapSettings(arrangerEq6Params[index][slot], arrangerEq6Params[index][next]);
        swapSettings(arrangerCompressorParams[index][slot], arrangerCompressorParams[index][next]);
        swapSettings(arrangerTimeFxParams[index][slot], arrangerTimeFxParams[index][next]);
        swapSettings(arrangerPitchParams[index][slot], arrangerPitchParams[index][next]);
        swapSettings(arrangerAdvancedParams[index][slot], arrangerAdvancedParams[index][next]);
        // Automation addresses use mixer channel IDs and visible slot indices.
        const auto moveAutomation = [&](auto& entries) {
            for (auto& entry : entries) {
                if (entry.channel != channel) continue;
                if (entry.slot == slot) entry.slot = uint8_t(next);
                else if (entry.slot == next) entry.slot = uint8_t(slot);
            }
        };
        moveAutomation(insertAutomationPoints);
        moveAutomation(insertAutomationClips);
        insertAutomationLastTick = -1;
    }
    selected.store(next);
    if (arranger) arrangerInsertMessage = "MOVED TO SLOT " + juce::String(next + 1);
}

OpenSamplApp::SavedArrangerInsert OpenSamplApp::captureArrangerInsert(size_t channel, size_t slot) const {
    SavedArrangerInsert saved;
    const bool input = channel == 33;
    saved.type = (input ? arrangerInputFxType[slot] : arrangerChannelFxType[channel][slot]).load();
    saved.amount = (input ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[channel][slot]).load();
    saved.mix = (input ? arrangerInputFxMix[slot] : arrangerChannelFxMix[channel][slot]).load();
    saved.bypass = (input ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[channel][slot]).load();
    const auto read = [](auto& values, const auto& source) {
        for (size_t i = 0; i < values.size(); ++i) values[i] = source[i].load();
    };
    read(saved.compressor, arrangerCompressorParams[channel][slot]);
    read(saved.eq, arrangerEq6Params[channel][slot]);
    read(saved.time, arrangerTimeFxParams[channel][slot]);
    read(saved.pitch, arrangerPitchParams[channel][slot]);
    read(saved.advanced, arrangerAdvancedParams[channel][slot]);
    return saved;
}

void OpenSamplApp::restoreArrangerInsert(size_t channel, size_t slot, const SavedArrangerInsert& saved) {
    const bool input = channel == 33;
    const auto set = [](auto& dest, const auto& values) {
        for (size_t i = 0; i < values.size(); ++i) dest[i].store(values[i]);
    };
    set(arrangerCompressorParams[channel][slot], saved.compressor);
    set(arrangerEq6Params[channel][slot], saved.eq);
    set(arrangerTimeFxParams[channel][slot], saved.time);
    set(arrangerPitchParams[channel][slot], saved.pitch);
    set(arrangerAdvancedParams[channel][slot], saved.advanced);
    (input ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[channel][slot]).store(saved.amount);
    (input ? arrangerInputFxMix[slot] : arrangerChannelFxMix[channel][slot]).store(saved.mix);
    (input ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[channel][slot]).store(saved.bypass != 0);
    (input ? arrangerInputFxType[slot] : arrangerChannelFxType[channel][slot]).store(saved.type);
}

bool OpenSamplApp::arrangerInsertClipboardSurface(const SurfaceEvent& event) {
    if (page.load() != 3 || !mixerInsertEditorOpen() ||
        arrangerFxDetailOpen.load() || !shiftHeld.load()) return false;
    const bool copy = is_button(event.input, SurfaceButton::Erase);
    const bool bypass = is_button(event.input, SurfaceButton::TopRight);
    if (!copy && !bypass && !is_button(event.input, SurfaceButton::WheelPush)) return false;
    if (!event.input.pressed) return true;

    const int channel = mixerInsertEditorChannel();
    if (channel < 0 || channel == 34 || channel > instrumentFxChannel) return true;
    const bool input = channel == 32;
    const size_t index = input ? size_t(33) : mixerInsertEditorIndex(channel);
    const size_t slot = size_t(std::clamp(
        (input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, int(opensampl_input_fx::inputSlots) - 1));
    if (copy) {
        arrangerInsertClipboard = captureArrangerInsert(index, slot);
        arrangerInsertMessage = arrangerInsertClipboard.type ? "COPIED SLOT " + juce::String(int(slot) + 1) : "SLOT IS EMPTY";
    } else if (bypass || !arrangerInsertClipboard.type) {
        const auto insert = captureArrangerInsert(index, slot);
        if (insert.type == 0) {
            arrangerInsertMessage = "SLOT IS EMPTY";
        } else {
            auto& state = input ? arrangerInputFxBypass[slot] : arrangerChannelFxBypass[index][slot];
            state.store(!insert.bypass);
            arrangerInsertMessage.clear();
        }
    } else if (index > 32 && opensampl_knob_fx::externalInsertType(arrangerInsertClipboard.type)) {
        arrangerInsertMessage = "PLUGIN INSERTS REQUIRE A TRACK OR MASTER";
    } else if (playing.load() || editTakeActive()) {
        arrangerInsertMessage = "STOP TO PASTE AN INSERT";
    } else {
        restoreArrangerInsert(index, slot, arrangerInsertClipboard);
        arrangerPresetTarget = -1;
        arrangerInsertMessage = "PASTED TO SLOT " + juce::String(int(slot) + 1);
    }
    return true;
}

bool OpenSamplApp::hasExtendedArrangerInserts() const {
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel)
        for (size_t slot = opensampl_input_fx::trackSlots; slot < opensampl_input_fx::inputSlots; ++slot)
            if (arrangerChannelFxType[channel][slot].load() != 0) return true;
    return false;
}

void OpenSamplApp::saveExtendedArrangerInserts(std::ostream& out) const {
    out << "EXTENDED_ARRANGER_INSERTS_V1\n";
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) {
        if (channel == 33) continue; // IN already stores all eight slots in the legacy sections.
        for (size_t slot = opensampl_input_fx::trackSlots; slot < opensampl_input_fx::inputSlots; ++slot) {
            const auto saved = captureArrangerInsert(channel, slot);
            if (!saved.type) continue;
            out << channel << ' ' << slot << ' ' << saved.type << ' ' << saved.amount << ' '
                << saved.mix << ' ' << saved.bypass;
            const auto append = [&](const auto& values) {
                for (float value : values) out << ' ' << value;
            };
            append(saved.compressor);
            append(saved.eq);
            append(saved.time);
            append(saved.pitch);
            append(saved.advanced);
            out << '\n';
        }
    }
    out << "END_EXTENDED_ARRANGER_INSERTS\n";
}

bool OpenSamplApp::readExtendedArrangerInserts(std::istream& in, std::vector<ExtendedArrangerInsert>& entries) const {
    std::string word;
    if (!(in >> word) || word != "EXTENDED_ARRANGER_INSERTS_V1") return false;
    std::array<std::array<bool, opensampl_input_fx::inputSlots>, opensampl_routing::fxChannels> seen {};
    const auto valid = [](float value) { return std::isfinite(value) && value >= 0.f && value <= 1.f; };
    const auto read = [&](auto& values) {
        for (auto& value : values) if (!(in >> value) || !valid(value)) return false;
        return true;
    };
    while (in >> word) {
        if (word == "END_EXTENDED_ARRANGER_INSERTS") return true;
        if (word.empty() || word.size() > 2 || word.find_first_not_of("0123456789") != std::string::npos)
            return false;
        ExtendedArrangerInsert entry {};
        entry.channel = size_t(std::stoi(word));
        auto& saved = entry.settings;
        if (entry.channel >= seen.size() || entry.channel == 33 ||
            !(in >> entry.slot >> saved.type >> saved.amount >> saved.mix >> saved.bypass) ||
            entry.slot < opensampl_input_fx::trackSlots || entry.slot >= opensampl_input_fx::inputSlots ||
            seen[entry.channel][entry.slot] || saved.type <= 0 ||
            (saved.type >= opensampl_fx::arrangerEffectCount &&
             (entry.channel > 32 || !opensampl_knob_fx::externalInsertType(saved.type))) ||
            !valid(saved.amount) || !valid(saved.mix) ||
            (saved.bypass != 0 && saved.bypass != 1) || !read(saved.compressor) || !read(saved.eq) ||
            !read(saved.time) || !read(saved.pitch) || !read(saved.advanced)) return false;
        seen[entry.channel][entry.slot] = true;
        entries.push_back(entry);
    }
    return false;
}

void OpenSamplApp::restoreExtendedArrangerInserts(const std::vector<ExtendedArrangerInsert>& entries, bool clearAll) {
    SavedArrangerInsert empty;
    empty.compressor.fill(.5f);
    empty.time.fill(.5f);
    empty.pitch = opensampl_pitch::defaultControls;
    constexpr float frequencies[] = {80.f, 220.f, 600.f, 1700.f, 4700.f, 12000.f};
    for (size_t band = 0; band < std::size(frequencies); ++band) {
        empty.eq[band * 3] = std::log(frequencies[band] / 30.f) / std::log(600.f);
        empty.eq[band * 3 + 1] = .5f;
        empty.eq[band * 3 + 2] = .4f;
    }
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) {
        if (channel == 33) continue;
        for (size_t slot = clearAll ? 0 : opensampl_input_fx::trackSlots; slot < opensampl_input_fx::inputSlots; ++slot)
            restoreArrangerInsert(channel, slot, empty);
    }
    for (const auto& entry : entries) restoreArrangerInsert(entry.channel, entry.slot, entry.settings);
    arrangerPresetTarget = -1;
}
