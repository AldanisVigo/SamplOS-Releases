// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include <tuple>

namespace {
using Tick = int64_t;
struct Span { Tick start, end, shift; bool duplicate = false; };
constexpr size_t maxEvents = 65536;

template <typename Point, typename Time>
auto pointRange(const std::vector<Point>& points, Tick begin, Tick end, Time time) {
    const auto lower = [&](Tick tick) {
        return std::lower_bound(points.begin(), points.end(), tick,
            [&](const Point& point, Tick position) { return time(point) < position; });
    };
    return std::make_pair(lower(begin), lower(end));
}
}

void OpenSamplApp::openSectionEditor(int firstBar, int endBar, int destinationBar, SectionAction action) {
    sectionStart = firstBar;
    sectionEnd = endBar;
    sectionDestination = destinationBar;
    sectionField = 0;
    sectionAction = action;
    sectionEditStatus.clear();
    sectionEditConfirm = false;
    sectionEditorOpen = true;
}

bool OpenSamplApp::applySectionEdit(SectionAction operation, int firstBar, int endBar, int destinationBar) {
    if (!canDeleteArrangerTrack() || mixExportActive.load() || mixExportRequested.load() ||
        firstBar < 0 || endBar <= firstBar || endBar > 256 || destinationBar < 0 || destinationBar >= 256 ||
        (operation == SectionAction::Move && destinationBar >= firstBar && destinationBar <= endBar)) return false;
    const Tick bar = projectBarTicks();
    const Tick first = firstBar * bar, end = endBar * bar, dest = destinationBar * bar;
    const Tick limit = 256 * bar;
    const Tick length = end - first;
    constexpr Tick horizon = std::numeric_limits<Tick>::max();
    const auto spans = [&]() -> std::vector<Span> {
        switch (operation) {
            case SectionAction::Duplicate:
                return {{0, dest, 0}, {first, end, dest - first, true}, {dest, horizon, length}};
            case SectionAction::RippleDelete:
                return {{0, first, 0}, {end, horizon, -length}};
            case SectionAction::RippleInsert:
                return {{0, first, 0}, {first, horizon, length}};
            case SectionAction::Move:
                if (dest < first)
                    return {{0, dest, 0}, {first, end, dest - first},
                            {dest, first, length}, {end, horizon, 0}};
                return {{0, first, 0}, {end, dest, -length},
                        {first, end, dest - end}, {dest, horizon, 0}};
        }
        return {};
    }();
    const auto mapPoint = [&](Tick tick, const auto& append) {
        for (const auto& span : spans)
            if (tick >= span.start && tick < span.end &&
                (span.shift >= limit - tick || !append(tick + span.shift))) return false;
        return true;
    };
    const auto mapRegion = [&](Tick start, Tick finish, const auto& append) {
        for (const auto& span : spans) {
            const auto a = std::max(start, span.start), b = std::min(finish, span.end);
            if (a < b && (span.shift > limit - b || !append(a, b, span.shift, span.duplicate))) return false;
        }
        return true;
    };

    auto updated = playlist;
    for (const auto& clip : playlist.clips()) {
        if (clip.length > std::numeric_limits<Tick>::max() - clip.position) return false;
        bool keepId = true;
        if (!mapRegion(clip.position, clip.position + clip.length, [&](Tick a, Tick b, Tick shift, bool duplicate) {
            auto part = clip;
            const Tick skip = a - clip.position;
            part.position = a + shift;
            part.length = b - a;
            if (skip) {
                if (part.kind == opensampl_playlist::Kind::Audio) {
                    if (!opensampl_playlist::advanceAudioSource(part, skip)) return false;
                } else if (part.loop) {
                    const Tick advance = skip % part.loopLength;
                    const Tick remaining = part.loopLength - part.loopPhase;
                    part.loopPhase = advance < remaining ? part.loopPhase + advance : advance - remaining;
                } else {
                    if (skip > std::numeric_limits<Tick>::max() - part.sourceOffset) return false;
                    part.sourceOffset += skip;
                }
            }
            part.fadeIn = skip ? 0 : std::min(part.fadeIn, part.length);
            part.fadeOut = b < clip.position + clip.length ? 0 : std::min(part.fadeOut, part.length - part.fadeIn);
            if (!duplicate && std::exchange(keepId, false)) return updated.update(clip.id, part);
            return updated.clips().size() < 100000 && updated.add(part) != 0;
        })) return false;
        if (keepId) updated.erase(clip.id);
    }

    decltype(arrangerMarkers) markers;
    for (const auto& [position, name] : arrangerMarkers) {
        if (!mapPoint(position * bar, [&](Tick tick) {
            if (tick >= limit) return false;
            markers.emplace(int(tick / bar), name);
            return true;
        })) return false;
    }

    using Key = std::tuple<uint8_t, uint8_t, uint8_t>;
    const auto keyFor = [](const auto& value) { return Key{value.channel, value.slot, value.parameter}; };
    std::map<Key, std::vector<InsertAutomationPoint>> pointsByTarget;
    for (const auto& point : insertAutomationPoints) pointsByTarget[keyFor(point)].push_back(point);
    const auto pointTick = [](const auto& point) { return point.tick; };
    for (auto& entry : pointsByTarget)
        std::stable_sort(entry.second.begin(), entry.second.end(),
            [&](const auto& a, const auto& b) { return pointTick(a) < pointTick(b); });
    decltype(insertAutomationClips) regions;
    std::map<std::pair<Key, Tick>, InsertAutomationPoint> automation;
    auto nextId = nextInsertAutomationClipId;
    for (const auto& region : insertAutomationClips) {
        bool keepId = true;
        const auto key = keyFor(region);
        const auto& source = pointsByTarget[key];
        const auto [sourceBegin, sourceEnd] = pointRange(source, region.start, region.end, pointTick);
        const bool interpolate = region.slot == mixerAutomationSlot ? region.parameter < Mute :
            !(region.parameter == 3 && (region.channel == 32 ? arrangerInputFxType[region.slot].load() :
                arrangerChannelFxType[region.channel == 33 ? 32 : region.channel][region.slot].load()) ==
                  opensampl_fx::arrangerPitchEffect);
        if (!mapRegion(region.start, region.end, [&](Tick a, Tick b, Tick shift, bool duplicate) {
            if (regions.size() == maxEvents) return false;
            auto copy = region;
            if (duplicate || !std::exchange(keepId, false)) copy.id = nextId++;
            copy.start = a + shift;
            copy.end = b + shift;
            regions.push_back(copy);
            const auto [begin, finish] = pointRange(source, a, b, pointTick);
            const auto add = [&](InsertAutomationPoint point) {
                point.tick += shift;
                automation.insert_or_assign({key, point.tick}, point);
            };
            for (auto it = begin; it != finish; ++it) add(*it);
            const auto boundary = [&](Tick tick) {
                const auto after = std::upper_bound(sourceBegin, sourceEnd, tick,
                    [](Tick t, const auto& point) { return t < point.tick; });
                if (after == sourceBegin) return;
                auto value = *std::prev(after);
                if (interpolate && after != sourceEnd)
                    value.value += (after->value - value.value) * float(tick - value.tick) /
                        float(after->tick - value.tick);
                value.tick = tick;
                add(value);
            };
            if (a > region.start) boundary(a);
            if (b < region.end && interpolate) boundary(b - 1);
            return automation.size() <= maxEvents;
        })) return false;
    }

    auto sortedFlex = flexerEvents;
    std::stable_sort(sortedFlex.begin(), sortedFlex.end(),
        [&](const auto& a, const auto& b) { return pointTick(a) < pointTick(b); });
    decltype(flexerTakes) flexTakes;
    decltype(flexerEvents) flexEvents;
    for (const auto& take : flexerTakes) {
        if (!mapRegion(take.start, take.end, [&](Tick a, Tick b, Tick shift, bool) {
            if (flexTakes.size() == maxEvents) return false;
            const auto [prior, begin] = pointRange(sortedFlex, take.start, a, pointTick);
            const auto [copyBegin, finish] = pointRange(sortedFlex, a, b, pointTick);
            flexTakes.push_back({a + shift, b + shift});
            if (a > take.start) {
                FlexerEvent state {a + shift, -1, -1.f};
                for (auto it = prior; it != begin; ++it) {
                    if (it->pad != -2) state.pad = it->pad;
                    if (it->amount >= 0.f) state.amount = it->amount;
                }
                flexEvents.push_back(state);
            }
            for (auto it = copyBegin; it != finish; ++it)
                flexEvents.push_back({it->tick + shift, it->pad, it->amount});
            return flexEvents.size() <= maxEvents;
        })) return false;
    }

    opensampl_knob_fx::Timeline knobs;
    size_t knobPointCount = 0;
    const auto originalKnobs = std::atomic_load(&knobFxPlayback);
    for (const auto& take : *originalKnobs) {
        if (!mapRegion(take.start, take.end, [&](Tick a, Tick b, Tick shift, bool) {
            if (knobs.size() == opensampl_knob_fx::maxTakes || b + shift > opensampl_knob_fx::maxTick)
                return false;
            opensampl_knob_fx::Take part;
            part.start = a + shift;
            part.end = b + shift;
            part.settings = take.settings;
            const auto [begin, finish] = pointRange(take.points, a - take.start, b - take.start,
                [](const auto& point) { return point.offset; });
            if (a > take.start) {
                for (int knob = 0; knob < opensampl_knob_fx::knobCount; ++knob) {
                    if (!(take.knobs & (1u << knob))) continue;
                    const int amount = begin == take.points.begin() ? take.settings[size_t(knob)].amount :
                        std::prev(begin)->levels[size_t(knob)];
                    part.points.push_back({0, knob, amount, {}});
                }
            }
            for (auto it = begin; it != finish; ++it) {
                auto point = *it;
                point.offset -= a - take.start;
                part.points.push_back(point);
            }
            knobPointCount += part.points.size();
            if (knobPointCount > opensampl_knob_fx::maxPoints) return false;
            if (!part.points.empty()) knobs.push_back(std::move(part));
            return true;
        })) return false;
    }

    decltype(insertAutomationPoints) points;
    points.reserve(automation.size());
    for (const auto& entry : automation) points.push_back(entry.second);
    EditHistoryScope history(*this);
    playlist = std::move(updated);
    arrangerMarkers = std::move(markers);
    insertAutomationClips = std::move(regions);
    insertAutomationPoints = std::move(points);
    nextInsertAutomationClipId = nextId;
    flexerTakes = std::move(flexTakes);
    flexerEvents = std::move(flexEvents);
    if (!originalKnobs->empty() || !knobs.empty()) publishKnobFx(std::move(knobs));
    playlistSelected.store(0);
    playlistFineOffset.store(0);
    playlistMoving.store(false);
    arrangerAudioSelection = false;
    selectedInsertAutomationClip = 0;
    selectedAutomationPointTick = -1;
    flexerSelectedTake = knobFxTake = -1;
    flexerLastPlaybackTick = insertAutomationLastTick = -1;
    publishPlaylist();
    return true;
}

bool OpenSamplApp::sectionEditorSurface(const SurfaceEvent& event) {
    if (!sectionEditorOpen) return false;
    const auto kind = event.midi.status & 0xf0;
    if (is_control(event.input, SurfaceControl::MainVolume) || is_button(event.input, SurfaceButton::Stop) ||
        (!event.input.pressed && is_button(event.input, SurfaceButton::NoteRepeat)) ||
        (event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value))))
        return false;
    if (is_button(event.input, SurfaceButton::Shift)) shiftHeld.store(event.input.pressed);
    if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
        if (sectionEditConfirm) sectionEditConfirm = false;
        else sectionEditorOpen = false;
    } else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) {
        if (!sectionEditConfirm) sectionEditConfirm = true;
        else {
            sectionEditConfirm = false;
            if (applySectionEdit(sectionAction, sectionStart, sectionEnd, sectionDestination))
                sectionEditorOpen = false;
            else sectionEditStatus = "Check range, destination or song limit";
        }
    } else if (!sectionEditConfirm) {
        if (event.input.pressed && (is_button(event.input, SurfaceButton::WheelPush) ||
                                   is_button(event.input, SurfaceButton::TopMiddle))) {
            sectionField = (sectionField + 1) % 4;
            if (sectionField == 2 && (sectionAction == SectionAction::RippleDelete ||
                                      sectionAction == SectionAction::RippleInsert)) sectionField = 3;
        }
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
            const int delta = event.input.delta;
            switch (sectionField) {
                case 0: sectionStart = std::clamp(sectionStart + delta, 0, sectionEnd - 1); break;
                case 1: sectionEnd = std::clamp(sectionEnd + delta, sectionStart + 1, 256); break;
                case 2: sectionDestination = std::clamp(sectionDestination + delta, 0, 255); break;
                case 3: sectionAction = SectionAction(std::clamp(int(sectionAction) + delta,
                    int(SectionAction::Duplicate), int(SectionAction::RippleInsert))); break;
            }
            sectionEditStatus.clear();
        }
    }
    return true;
}

void OpenSamplApp::drawSectionEditor(juce::Graphics& g) {
    const auto text = [&](const juce::String& value, int y, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(value, 18, y, 284, 24, juce::Justification::centredLeft, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {7.f, 8.f, 306.f, 224.f});
    const auto ink = opensampl_popup::ink, accent = opensampl_popup::accent;
    constexpr const char* actions[] = {"Duplicate and Insert", "Ripple Delete", "Move Section", "Ripple Insert"};
    const bool ripple = sectionAction == SectionAction::RippleDelete || sectionAction == SectionAction::RippleInsert;
    text("Arrange Section", 15, 19.f, ink);
    text("Start bar   " + juce::String(sectionStart + 1), 48, 14.f, sectionField == 0 ? accent : ink);
    text("Through bar   " + juce::String(sectionEnd), 75, 14.f, sectionField == 1 ? accent : ink);
    text(sectionAction == SectionAction::RippleDelete ? "Close the gap on all tracks" :
         sectionAction == SectionAction::RippleInsert ? "Insert empty bars on all tracks" :
         "Before bar   " + juce::String(sectionDestination + 1),
         102, 14.f, ripple ? ink : sectionField == 2 ? accent : ink);
    text(actions[int(sectionAction)], 129, 14.f, sectionField == 3 ? accent : ink);
    text(sectionEditConfirm ? "Apply to all timeline lanes?" :
         sectionEditStatus.isEmpty() ? juce::String("PUSH SELECT   WHEEL CHANGE") : sectionEditStatus,
         166, 12.f, ink);
    text(sectionEditConfirm ? "B1 CANCEL                               B3 CONFIRM" :
         "B1 BACK           B2 FIELD           B3 REVIEW", 202, 12.f, accent);
}
