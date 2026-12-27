// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <utility>

namespace kfx = opensampl_knob_fx;

void kfx::write(std::ostream& out, const std::array<Setting, knobCount>& settings, const Timeline& timeline) {
    out << "KNOB_FX_V2";
    for (const auto setting : settings) out << ' ' << setting.packed();
    out << ' ' << timeline.size() << '\n';
    for (const auto& take : timeline) {
        out << take.start << ' ' << take.end;
        for (const auto setting : take.settings) out << ' ' << setting.packed();
        out << ' ' << take.points.size() << '\n';
        for (const auto& point : take.points)
            out << point.offset << ' ' << point.knob << ' ' << point.amount << '\n';
    }
}

bool kfx::read(std::istream& in, std::array<Setting, knobCount>& settings, Timeline& timeline, int savedKnobs) {
    if (savedKnobs != 2 && savedKnobs != knobCount) return false;
    const auto readSetting = [&](Setting& setting) {
        int64_t value = 0;
        if (!(in >> value) || value < 0) return false;
        setting = Setting::unpack(value);
        return setting.valid();
    };
    size_t count = 0;
    for (int i = 0; i < savedKnobs; ++i)
        if (!readSetting(settings[size_t(i)])) return false;
    if (!(in >> count) || count > maxTakes) return false;
    size_t total = 0;
    for (size_t i = 0; i < count; ++i) {
        Take take;
        size_t points = 0;
        if (!(in >> take.start >> take.end) || take.start < 0 || take.end <= take.start ||
            take.end > maxTick) return false;
        for (int i = 0; i < savedKnobs; ++i)
            if (!readSetting(take.settings[size_t(i)])) return false;
        if (!(in >> points) || !points || points > maxPoints - total) return false;
        total += points;
        take.points.reserve(points);
        for (size_t j = 0; j < points; ++j) {
            Point point;
            if (!(in >> point.offset >> point.knob >> point.amount) || point.offset < 0 ||
                point.offset >= take.end - take.start || point.knob < 0 || point.knob >= savedKnobs ||
                point.amount < 0 || point.amount > 127 ||
                (!take.points.empty() && point.offset < take.points.back().offset)) return false;
            take.points.push_back(point);
        }
        timeline.push_back(std::move(take));
    }
    return true;
}

void OpenSamplApp::publishKnobFx(kfx::Timeline takes) {
    for (auto& take : takes) {
        std::array<int, kfx::knobCount> levels {};
        for (size_t i = 0; i < levels.size(); ++i) levels[i] = take.settings[i].amount;
        take.knobs = 0;
        for (auto& point : take.points) {
            take.knobs |= 1u << point.knob;
            levels[size_t(point.knob)] = point.amount;
            point.levels = levels;
        }
    }
    std::atomic_store(&knobFxPlayback, std::make_shared<const kfx::Timeline>(std::move(takes)));
}

void OpenSamplApp::resetKnobFx() {
    knobFxOpen.store(false);
    knobFxEditing.store(false);
    knobFxParamEditing.store(false);
    knobFxTouched.store(0);
    knobFxRecording = knobFxDelete = knobFxFull = false;
    knobFxLaneSelected = knobFxEditorFromLane = false;
    knobFxTake = -1;
    knobFxPending = {};
    knobFxStaged.clear();
    for (auto& setting : knobFxSettings) setting.store(kfx::Setting{}.packed());
    for (auto& parameters : knobFxParameters) parameters.store(kfx::Off, {});
    publishKnobFx({});
}

void OpenSamplApp::closeKnobFxGesture() {
    if (!knobFxPending.points.empty()) {
        knobFxStaged.push_back(std::move(knobFxPending));
        if (--knobFxTakesRemaining == 0) knobFxFull = true;
    }
    knobFxPending = {};
}

void OpenSamplApp::finishKnobFxTake() {
    closeKnobFxGesture();
    if (!knobFxStaged.empty()) {
        auto takes = *std::atomic_load(&knobFxPlayback);
        takes.reserve(takes.size() + knobFxStaged.size());
        for (auto& take : knobFxStaged) takes.push_back(std::move(take));
        knobFxTake = int(takes.size()) - 1;
        knobFxStaged.clear();
        publishKnobFx(std::move(takes));
    }
    knobFxTouched.store(0);
}

void OpenSamplApp::serviceKnobFxTake() {
    if (!knobFxRecording) return;
    if (!playing.load()) {
        finishKnobFxTake();
        knobFxRecording = false;
        return;
    }
    const auto seek = arrangerSeekTick.load();
    const auto tick = seek >= 0 ? seek : midiAbsoluteTick.load();
    if (!knobFxPending.points.empty()) {
        if (tick < knobFxLastTick) {
            const auto settings = knobFxPending.settings;
            const auto knobs = knobFxPending.knobs;
            closeKnobFxGesture();
            if (!knobFxFull && tick >= 0 && tick < kfx::maxTick) {
                knobFxPending = {tick, tick + 1, settings, {}, knobs};
                for (size_t knob = 0; knob < settings.size(); ++knob)
                    if ((knobs & (1u << knob)) && knobFxPointsRemaining) {
                        knobFxPending.points.push_back(
                            {0, int(knob), kfx::Setting::unpack(knobFxSettings[knob].load()).amount});
                        --knobFxPointsRemaining;
                    }
                knobFxFull = knobFxPointsRemaining == 0;
            }
        } else knobFxPending.end = std::clamp<int64_t>(tick + 1, knobFxPending.end, kfx::maxTick);
    }
    knobFxLastTick = tick;
}

void OpenSamplApp::selectKnobFxTake(int index) {
    const auto takes = std::atomic_load(&knobFxPlayback);
    knobFxTake = takes->empty() ? -1 : std::clamp(index, 0, int(takes->size()) - 1);
    knobFxPoint = 0;
    if (knobFxTake >= 0) {
        const auto tick = (*takes)[size_t(knobFxTake)].start;
        playlistCursorBar.store(std::clamp(int(tick / projectBarTicks()), 0, 255));
        playlistFineOffset.store(int(tick % projectBarTicks()));
    }
}

bool OpenSamplApp::knobFxSurface(const SurfaceEvent& event) {
    const auto button = [&](SurfaceButton key) { return event.input.pressed && is_button(event.input, key); };
    const bool opened = knobFxOpen.load();
    if (is_button(event.input, SurfaceButton::KnobFx)) {
        if (!button(SurfaceButton::KnobFx) || shiftHeld.load()) return !shiftHeld.load();
        if (opened) {
            serviceKnobFxTake();
            finishKnobFxTake();
            knobFxRecording = false;
            knobFxOpen.store(false);
            knobFxEditing.store(false);
            knobFxParamEditing.store(false);
            knobFxDelete = false;
        } else if (!editTakeActive() && captureState.load() == 0 && !flexerOpen.load() &&
                   !automationEditorOpen && !lyricsOpen && !sequenceSelector.load()) {
            knobFxEditorFromLane = false;
            knobFxTouched.store(0);
            knobFxOpen.store(true);
        }
        return true;
    }
    if (!opened) {
        if (page.load() != 7 || !knobFxLaneSelected) return false;
        const bool shifted = shiftHeld.load();
        const bool deleteTake = (shifted && button(SurfaceButton::TopLeft)) ||
                                (!shifted && button(SurfaceButton::Erase));
        if (shifted && !deleteTake) return false;
        const auto takes = std::atomic_load(&knobFxPlayback);
        if (takes->empty()) { knobFxLaneSelected = false; return deleteTake; }
        if (button(SurfaceButton::Minus) || button(SurfaceButton::Plus)) {
            selectKnobFxTake(knobFxTake + (button(SurfaceButton::Plus) ? 1 : -1));
            return true;
        }
        if (deleteTake || button(SurfaceButton::WheelPush) || button(SurfaceButton::TopMiddle)) {
            selectKnobFxTake(knobFxTake);
            knobFxEditorFromLane = true;
            knobFxOpen.store(true);
            knobFxEditing.store(true);
            knobFxDelete = deleteTake;
            return true;
        }
        if (button(SurfaceButton::TopLeft) || button(SurfaceButton::TopRight) ||
            button(SurfaceButton::Mute) || button(SurfaceButton::SeqRecord)) return true;
        return false;
    }
    if (is_button(event.input, SurfaceButton::Shift)) return false;
    if (is_button(event.input, SurfaceButton::Stop)) {
        if (button(SurfaceButton::Stop)) {
            serviceKnobFxTake();
            finishKnobFxTake();
            knobFxRecording = false;
        }
        return false;
    }
    if (is_control(event.input, SurfaceControl::MainVolume) ||
        is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::TapTempo)) return false;

    const auto snapshot = std::atomic_load(&knobFxPlayback);
    if (knobFxDelete) {
        if (!shiftHeld.load() && button(SurfaceButton::TopLeft) && knobFxTake >= 0 && size_t(knobFxTake) < snapshot->size()) {
            auto takes = *snapshot;
            takes.erase(takes.begin() + knobFxTake);
            knobFxTake = std::min(knobFxTake, int(takes.size()) - 1);
            if (takes.empty()) knobFxLaneSelected = false;
            knobFxPoint = 0;
            publishKnobFx(std::move(takes));
            knobFxDelete = false;
        } else if (button(SurfaceButton::TopMiddle) || button(SurfaceButton::TopRight)) knobFxDelete = false;
        return true;
    }
    const auto selected = size_t(knobFxSelected);
    auto config = kfx::Setting::unpack(knobFxSettings[selected].load());
    const bool hasParameters = externalKnobFx.hasKnobFxParameters(config.effect);
    if (knobFxParamEditing.load()) {
        if (button(SurfaceButton::TopLeft) || button(SurfaceButton::TopMiddle)) {
            knobFxParamEditing.store(false);
        } else if (button(SurfaceButton::TopRight)) {
            knobFxParameters[selected].store(config.effect, {});
        } else if (event.pad >= 0 && event.pad < 16) {
            if ((event.midi.status & 0xf0) == 0x80 || !event.midi.value)
                return shiftedPadConsumed[size_t(event.pad)].exchange(false);
            if (!shiftHeld.load()) return false;
            shiftedPadConsumed[size_t(event.pad)].store(true);
        } else if (!event.syncing) {
            externalKnobFx.editKnobFxParameter(config.effect, knobFxParameters[selected],
                                               event.input, shiftHeld.load());
        }
        return true;
    }
    if (button(SurfaceButton::TopLeft)) {
        if (knobFxEditing) {
            knobFxEditing = false;
            if (knobFxEditorFromLane) {
                knobFxOpen.store(false);
                knobFxEditorFromLane = false;
            }
        }
        else {
            serviceKnobFxTake();
            finishKnobFxTake();
            knobFxRecording = false;
            knobFxOpen.store(false);
        }
        return true;
    }
    if (!knobFxRecording && !knobFxEditing.load() && hasParameters &&
        button(SurfaceButton::TopMiddle)) {
        knobFxParamEditing.store(true);
        knobFxTouched.fetch_or(1u << selected);
        return true;
    }
    if (!knobFxRecording && (button(SurfaceButton::TopMiddle) ||
        (!knobFxEditing.load() && hasParameters && button(SurfaceButton::TopRight)))) {
        knobFxEditing.store(!knobFxEditing.load());
        knobFxTake = std::clamp(knobFxTake, -1, int(snapshot->size()) - 1);
        if (knobFxTake < 0 && !snapshot->empty()) knobFxTake = 0;
        if (knobFxEditing.load()) page.store(7);
        knobFxPoint = 0;
        return true;
    }
    const int delta = !event.syncing && is_control(event.input, SurfaceControl::Wheel) ? event.input.delta : 0;
    if (knobFxEditing) {
        if (!snapshot->empty() && (button(SurfaceButton::Minus) || button(SurfaceButton::Plus))) {
            knobFxTake = std::clamp(knobFxTake + (button(SurfaceButton::Plus) ? 1 : -1), 0, int(snapshot->size()) - 1);
            knobFxPoint = 0;
            if (knobFxTake >= 0 && !playing.load())
                playlistCursorBar.store(int((*snapshot)[size_t(knobFxTake)].start / projectBarTicks()));
        }
        if (knobFxTake < 0 || size_t(knobFxTake) >= snapshot->size()) return true;
        const auto& selected = (*snapshot)[size_t(knobFxTake)];
        knobFxPoint = std::clamp(knobFxPoint, 0, int(selected.points.size()) - 1);
        if (button(SurfaceButton::TopRight)) { knobFxDelete = true; return true; }
        if (delta && !shiftHeld.load()) {
            knobFxPoint = std::clamp(knobFxPoint + delta, 0, int(selected.points.size()) - 1);
            return true;
        }
        const bool editValue = !event.syncing && is_control(event.input, SurfaceControl::K1);
        const bool editTime = !event.syncing && is_control(event.input, SurfaceControl::K2);
        const bool move = delta && shiftHeld.load();
        const bool erase = button(SurfaceButton::Erase) && selected.points.size() > 1;
        if (editValue || editTime || move || erase) {
            auto takes = *snapshot;
            auto& take = takes[size_t(knobFxTake)];
            if (editValue) take.points[size_t(knobFxPoint)].amount = event.input.value;
            if (editTime) {
                auto point = take.points[size_t(knobFxPoint)];
                take.points.erase(take.points.begin() + knobFxPoint);
                point.offset = (take.end - take.start - 1) * event.input.value / 127;
                const auto where = std::upper_bound(take.points.begin(), take.points.end(), point.offset,
                    [](int64_t offset, const auto& other) { return offset < other.offset; });
                knobFxPoint = int(where - take.points.begin());
                take.points.insert(where, point);
            }
            if (move) {
                const auto length = take.end - take.start;
                take.start = std::clamp<int64_t>(take.start + int64_t(delta) * 256, 0, kfx::maxTick - length);
                take.end = take.start + length;
                if (!playing.load()) playlistCursorBar.store(int(take.start / projectBarTicks()));
            }
            if (erase) take.points.erase(take.points.begin() + knobFxPoint);
            publishKnobFx(std::move(takes));
        }
        return true;
    }
    if (event.pad >= 0 && event.pad < 16 &&
        ((event.midi.status & 0xf0) == 0x80 || !event.midi.value))
        return shiftedPadConsumed[size_t(event.pad)].exchange(false);
    if (event.pad >= 0 && event.pad < 16 && !shiftHeld.load()) return false;
    if (button(SurfaceButton::SeqRecord)) {
        if (knobFxRecording) {
            serviceKnobFxTake();
            finishKnobFxTake();
            knobFxRecording = false;
        } else {
            knobFxTakesRemaining = kfx::maxTakes - snapshot->size();
            knobFxPointsRemaining = kfx::maxPoints;
            for (const auto& take : *snapshot) knobFxPointsRemaining -= take.points.size();
            knobFxFull = !knobFxTakesRemaining || !knobFxPointsRemaining;
            knobFxPending = {};
            knobFxPending.start = 0;
            knobFxPending.end = 1;
            for (size_t knob = 0; knob < knobFxPending.settings.size(); ++knob) {
                const auto setting = kfx::Setting::unpack(knobFxSettings[knob].load());
                knobFxPending.settings[knob] = setting;
                if (setting.effect == kfx::Off || !knobFxPointsRemaining || knobFxFull) continue;
                knobFxPending.knobs |= 1u << knob;
                knobFxPending.points.push_back({0, int(knob), setting.amount});
                --knobFxPointsRemaining;
            }
            knobFxFull = knobFxFull || knobFxPointsRemaining == 0;
            knobFxTouched.store(knobFxPending.knobs);
            knobFxLastTick = 0;
            playlistCursorBar.store(0);
            playlistFineOffset.store(0);
            arrangerSeekTick.store(0);
            page.store(7);
            playlistMode.store(true);
            knobFxRecording.store(true);
            playing.store(true);
        }
        return true;
    }
    if (button(SurfaceButton::WheelPush)) { knobFxSelected = (knobFxSelected + 1) % kfx::knobCount; return true; }
    if (!knobFxRecording) {
        if (delta) {
            const auto effect = externalKnobFx.step(config.effect, delta);
            if (effect != config.effect) knobFxParameters[selected].store(kfx::Off, {});
            config.effect = effect;
            knobFxTouched.fetch_or(1u << selected);
        }
        const bool external = config.effect >= kfx::externalBase;
        if (external) config.target = kfx::master;
        if (!external && button(SurfaceButton::TopRight))
            config.target = config.target == kfx::master ? selectedPad.load() : kfx::master;
        if (event.pad >= 0 && event.pad < 16 && (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
            if (!external) config.target = activeBank.load() * 16 + event.pad;
            shiftedPadConsumed[size_t(event.pad)].store(true);
        }
        knobFxSettings[selected].store(config.packed());
        if (button(SurfaceButton::PadBank)) activeBank.store((activeBank.load() + 1) % 8);
    }
    constexpr std::array controls {SurfaceControl::K1, SurfaceControl::K2, SurfaceControl::K3};
    static_assert(controls.size() == kfx::knobCount);
    for (size_t knob = 0; knob < controls.size(); ++knob) {
        if (event.syncing || !is_control(event.input, controls[knob])) continue;
        knobFxSelected = int(knob);
        auto setting = kfx::Setting::unpack(knobFxSettings[knob].load());
        if (knobFxRecording) serviceKnobFxTake();
        if (knobFxRecording && !knobFxFull && setting.effect != kfx::Off && playing.load()) {
            const auto tick = knobFxLastTick;
            if (tick >= 0 && tick < kfx::maxTick) {
                const unsigned activeKnob = 1u << knob;
                if (!knobFxPending.points.empty() && !(knobFxPending.knobs & activeKnob)) {
                    // A point recorded in the same transport tick still needs
                    // one tick inside its clip. Otherwise the clips abut.
                    knobFxPending.end = std::max(tick,
                        knobFxPending.start + knobFxPending.points.back().offset + 1);
                    closeKnobFxGesture();
                }
                if (knobFxFull) {
                    setting.amount = event.input.value;
                    knobFxSettings[knob].store(setting.packed());
                    knobFxTouched.fetch_or(activeKnob);
                    break;
                }
                auto& take = knobFxPending;
                if (take.points.empty()) {
                    take.start = tick;
                    for (size_t i = 0; i < take.settings.size(); ++i)
                        take.settings[i] = kfx::Setting::unpack(knobFxSettings[i].load());
                }
                take.end = std::max(take.end, tick + 1);
                const auto offset = tick - take.start;
                take.knobs |= activeKnob;
                if (!take.points.empty() && take.points.back().offset == offset &&
                    take.points.back().knob == int(knob)) take.points.back().amount = event.input.value;
                else if (knobFxPointsRemaining) {
                    take.points.push_back({offset, int(knob), event.input.value});
                    knobFxFull = --knobFxPointsRemaining == 0;
                }
            }
        }
        setting.amount = event.input.value;
        knobFxSettings[knob].store(setting.packed());
        knobFxTouched.fetch_or(1u << knob);
    }
    return true;
}

void OpenSamplApp::drawKnobFx(juce::Graphics& g) {
    const auto red = juce::Colour(0xffff594e);
    const auto ink = juce::Colour(0xfff6ecea);
    const auto dim = juce::Colour(0xffc2a3a1);
    const auto line = juce::Colour(0xff673536);
    const auto shade = juce::Colour(0xff211518);
    const auto label = [&](const juce::String& text, int x, int y, int width, int height, float font,
                           juce::Colour colour, juce::Justification align) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font)));
        g.drawFittedText(text, x, y, width, height, align, 1);
    };
    const auto left = juce::Justification::centredLeft;
    const auto center = juce::Justification::centred;
    opensampl_popup::card(g, {7.f, 43.f, 306.f, 153.f});
    label(knobFxEditing.load() ? "KNOB FX AUTOMATION" :
          knobFxParamEditing.load() ? "KNOB FX PARAMETERS" : "KNOB FX", 17, 48, 204, 20, 16, ink, left);
    g.setColour(line);
    g.drawHorizontalLine(69, 16.f, 304.f);
    const auto takes = std::atomic_load(&knobFxPlayback);
    if (knobFxRecording) {
        g.setColour(red);
        g.fillEllipse(251.f, 54.f, 6.f, 6.f);
        label("REC", 262, 48, 35, 18, 11, red, left);
    }
    if (knobFxDelete) {
        label("Delete this Knob FX take?", 17, 88, 286, 33, 15, ink, center);
        label("B1 Delete    B2 / B3 Cancel", 17, 142, 286, 18, 11, red, left);
        return;
    }
    if (knobFxEditing.load()) {
        if (knobFxTake >= 0 && size_t(knobFxTake) < takes->size()) {
            const auto& take = (*takes)[size_t(knobFxTake)];
            const auto index = std::clamp(knobFxPoint, 0, int(take.points.size()) - 1);
            const auto& point = take.points[size_t(index)];
            label("Take " + juce::String(knobFxTake + 1) + "/" + juce::String(int(takes->size())) +
                  "   Bar " + juce::String(take.start / projectBarTicks() + 1), 17, 72, 142, 16, 10, ink, left);
            label("K" + juce::String(point.knob + 1) + "   " + juce::String(point.amount * 100 / 127) +
                  "%   Point " + juce::String(index + 1), 164, 72, 138, 16, 10, red, juce::Justification::centredRight);
            constexpr float x0 = 20.f, x1 = 300.f, y0 = 94.f, y1 = 141.f;
            g.setColour(shade);
            g.fillRoundedRectangle(x0, y0, x1-x0, y1-y0, 3.f);
            g.setColour(line);
            for (int i = 1; i < 4; ++i)
                g.drawVerticalLine(int(x0 + (x1-x0) * i / 4.f), y0, y1);
            const auto xAt = [&](int64_t tick) {
                return x0 + 3.f + (x1-x0-6.f) * float(tick) / float(std::max<int64_t>(1, take.end-take.start-1));
            };
            const auto yAt = [&](int value) { return y1 - 3.f - (y1-y0-6.f) * value / 127.f; };
            // Build only screen-scale geometry even for long performances.
            juce::Path curve;
            float y = yAt(take.settings[size_t(point.knob)].amount);
            curve.startNewSubPath(xAt(0), y);
            int pixel = -1;
            for (const auto& p : take.points) {
                if (p.knob != point.knob) continue;
                const int x = int(xAt(p.offset));
                if (x != pixel) curve.lineTo(float(x), y);
                y = yAt(p.amount);
                if (x != pixel || &p == &point) curve.lineTo(float(x), y);
                pixel = x;
            }
            curve.lineTo(x1 - 3.f, y);
            g.setColour(red);
            g.strokePath(curve, juce::PathStrokeType(1.35f));
            const auto x = xAt(point.offset);
            const auto selectedY = yAt(point.amount);
            g.setColour(ink);
            g.fillEllipse(x-2.7f, selectedY-2.7f, 5.4f, 5.4f);
        } else label("No recorded takes", 17, 94, 286, 38, 13, dim, center);
        label("K1 Value   K2 Time   ERASE Point   B3 Delete", 17, 143, 286, 16, 10, ink, left);
        label("B1 Live   -/+ Take   Wheel Point   SHIFT+Wheel Move", 17, 163, 286, 19, 9, dim, left);
        return;
    }
    const auto selected = size_t(knobFxSelected);
    const auto config = kfx::Setting::unpack(knobFxSettings[selected].load());
    if (knobFxParamEditing.load()) {
        const auto parameters = knobFxParameters[selected].read(config.effect);
        const bool shifted = shiftHeld.load();
        label("K" + juce::String(knobFxSelected + 1) + "  " + externalKnobFx.name(config.effect),
              17, 74, 196, 19, 13, ink, left);
        label("LIVE MIX " + juce::String(config.amount * 100 / 127) + "%",
              213, 74, 89, 19, 9, dim, juce::Justification::centredRight);
        for (int bank = 0; bank < 2; ++bank) {
            const bool active = bank == int(shifted);
            const int y = 96 + bank * 38;
            for (int knob = 0; knob < 3; ++knob) {
                const int x = 17 + 96 * knob;
                const size_t slot = size_t(bank * 3 + knob);
                juce::String name;
                float value = 0.f;
                const bool mapped = externalKnobFx.knobFxParameterInfo(config.effect, slot, name, value);
                if (mapped && parameters.edited) value = parameters.values[slot];
                g.setColour(active ? line : shade);
                g.fillRoundedRectangle(float(x), float(y), 92.f, 35.f, 3.f);
                label((bank == 0 ? "K" : "SHIFT + K") + juce::String(knob + 1),
                      x + 5, y + 2, 82, 12, 9, active ? ink : dim, left);
                label(mapped ? name : "--", x + 5, y + 15, 52, 18, 10, active ? ink : dim, left);
                if (mapped)
                    label(juce::String(juce::roundToInt(value * 100.f)) + "%", x + 58, y + 15,
                          29, 18, 10, active ? ink : dim, juce::Justification::centredRight);
            }
        }
        label("B1 / B2 Done", 17, 174, 155, 14, 9, ink, left);
        label("B3 Defaults", 177, 174, 125, 14, 9, ink, juce::Justification::centredRight);
        return;
    }
    for (int i = 0; i < kfx::knobCount; ++i) {
        const auto s = kfx::Setting::unpack(knobFxSettings[size_t(i)].load());
        const juce::String target = s.effect >= kfx::externalBase || s.target == kfx::master ? "MASTER" :
            juce::String("PAD ") + juce::String::charToString(juce::juce_wchar('A' + s.target / 16)) +
            juce::String(s.target % 16 + 1);
        const int x = 16 + i * 97;
        const bool focused = i == knobFxSelected;
        g.setColour(focused ? juce::Colour(0xff472224) : shade);
        g.fillRoundedRectangle(float(x), 75.f, 91.f, 83.f, 6.f);
        g.setColour(focused ? red : line);
        g.drawRoundedRectangle(float(x)+.5f, 75.5f, 90.f, 82.f, 6.f, 1.f);
        label("K" + juce::String(i + 1), x+7, 77, 31, 14, 10, focused ? red : dim, left);
        constexpr float from = 3.82f, to = 8.75f, radius = 17.f;
        const float cx = x+45.5f, cy = 108.f;
        juce::Path ring;
        ring.addCentredArc(cx, cy, radius, radius, 0.f, from, to, true);
        g.setColour(line);
        g.strokePath(ring, juce::PathStrokeType(3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (s.amount && s.effect != kfx::Off) {
            juce::Path filled;
            filled.addCentredArc(cx, cy, radius, radius, 0.f, from, from+(to-from)*s.amount/127.f, true);
            g.setColour(red);
            g.strokePath(filled, juce::PathStrokeType(3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        label(s.effect == kfx::Off ? "--" : juce::String(s.amount * 100 / 127) + "%",
              x+24, 101, 43, 14, 9, ink, center);
        label(externalKnobFx.name(s.effect), x+3, 126, 85, 15, 11, ink, center);
        label(target, x+3, 141, 85, 12, 8, focused ? red : dim, center);
    }
    const bool external = config.effect >= kfx::externalBase;
    const bool hasParameters = externalKnobFx.hasKnobFxParameters(config.effect);
    const auto hint = knobFxFull ? juce::String("Take limit reached") :
        config.effect == kfx::Off && !knobFxRecording ?
            "K" + juce::String(knobFxSelected + 1) + " is Off   /   Turn encoder to assign an effect" :
            external ? juce::String("Wheel Effect   Knob Mix   Master") :
                       juce::String("Move or Push to Select   Wheel Effect   SHIFT+Pad Route");
    label(hint, 17, 159, 286, 12, 9, dim, left);
    const auto actions = hasParameters ? "B1 Back   B2 Params   B3 Takes" :
        external ? "B1 Back   B2 Takes" : "B1 Back   B2 Takes   B3 Route";
    label(actions, 17, 174, 177, 14, 9, ink, left);
    label("SEQ REC Take   STOP End", 194, 174, 109, 14, 9, red, juce::Justification::centredRight);
}
