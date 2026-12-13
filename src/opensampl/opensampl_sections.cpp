// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/display_type.h"
#include "opensampl/opensampl_app.h"
#include "opensampl/popup_style.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include <tuple>
#include <set>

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

namespace {
template <typename Item>
auto automationKey(const Item& item) {
    return std::array<int, 3>{item.channel, item.slot, item.parameter};
}
}

void OpenSamplApp::requestArrangerCopy(const std::vector<uint64_t>& clips, int64_t destination, bool group) {
    ArrangerAutomationCopy copy;
    copy.clips = clips;
    copy.destination = destination;
    copy.group = group;
    std::set<AutomationLaneKey> keys;
    for (const auto id : clips) {
        const auto* parent = playlist.find(id);
        if (!parent) continue;
        for (const auto& region : insertAutomationClips) {
            if (region.channel == parent->track && parent->position < region.end &&
                region.start < parent->position + parent->length) keys.insert(automationKey(region));
        }
    }
    for (const auto& key : keys) copy.lanes.push_back({key});
    if (!copy.lanes.empty()) arrangerAutomationCopy = std::move(copy);
    else if (!finishArrangerCopy(copy) && group) arrangerMultiCopyStatus = copy.error;
}

bool OpenSamplApp::finishArrangerCopy(ArrangerAutomationCopy& copy) {
    const auto fail = [&](const char* error) {
        copy.error = error;
        return false;
    };
    Tick origin = INT64_MAX;
    std::map<int, std::vector<std::pair<Tick, Tick>>> ranges;
    for (const auto id : copy.clips) {
        const auto* parent = playlist.find(id);
        if (!parent) return fail("SOURCE CLIP CHANGED");
        origin = std::min(origin, parent->position);
        if (parent->length > INT64_MAX - parent->position) return fail("CLIP OUT OF RANGE");
        ranges[parent->track].emplace_back(parent->position, parent->position + parent->length);
    }
    if (copy.clips.empty() || copy.destination < 0) return fail("NO COPY DESTINATION");
    const auto shift = copy.destination - origin;
    for (auto& entry : ranges) {
        auto& spans = entry.second;
        std::sort(spans.begin(), spans.end());
        size_t used = 0;
        for (size_t index = 0; index < spans.size(); ++index) {
            const auto span = spans[index];
            if (used && span.first <= spans[used - 1].second)
                spans[used - 1].second = std::max(spans[used - 1].second, span.second);
            else spans[used++] = span;
        }
        spans.resize(used);
    }
    std::vector<InsertAutomationClip> regions;
    std::map<std::pair<AutomationLaneKey, Tick>, InsertAutomationPoint> points;
    auto nextId = nextInsertAutomationClipId;
    const auto pointTick = [](const auto& point) { return point.tick; };
    for (const auto& lane : copy.lanes) {
        if (!lane.selected) continue;
        const auto track = ranges.find(lane.key[0]);
        if (track == ranges.end()) return fail("SOURCE CLIP CHANGED");
        std::vector<InsertAutomationPoint> source;
        for (const auto& point : insertAutomationPoints)
            if (automationKey(point) == lane.key) source.push_back(point);
        std::stable_sort(source.begin(), source.end(), [&](const auto& a, const auto& b) { return a.tick < b.tick; });
        for (const auto& region : insertAutomationClips) {
            if (automationKey(region) != lane.key) continue;
            const auto [sourceBegin, sourceEnd] = pointRange(source, region.start, region.end, pointTick);
            const bool interpolate = region.slot == mixerAutomationSlot ? region.parameter < Mute :
                !(region.parameter == 3 && arrangerChannelFxType[size_t(region.channel)][region.slot].load() ==
                    opensampl_fx::arrangerPitchEffect);
            for (const auto& span : track->second) {
                const Tick begin = std::max(span.first, region.start);
                const Tick end = std::min(span.second, region.end);
                if (begin >= end || sourceBegin == sourceEnd) continue;
                if ((shift > 0 && end > INT64_MAX - shift) || nextId == UINT64_MAX)
                    return fail("AUTOMATION OUT OF RANGE");
                const auto [first, last] = pointRange(source, begin, end, pointTick);
                if (first == last && first == sourceBegin) continue;
                auto dest = region;
                dest.id = nextId++;
                dest.start = begin + shift;
                dest.end = end + shift;
                const auto occupied = [&](const auto& existing) {
                    return automationKey(existing) == lane.key && dest.start < existing.end && existing.start < dest.end;
                };
                if (std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(), occupied))
                    return fail("AUTOMATION DESTINATION OCCUPIED");
                regions.push_back(dest);
                const auto add = [&](InsertAutomationPoint point) {
                    point.tick += shift;
                    points.insert_or_assign({lane.key, point.tick}, point);
                };
                const auto boundary = [&](Tick tick, auto after) {
                    if (after == sourceBegin) return;
                    auto point = *std::prev(after);
                    if (interpolate && after != sourceEnd)
                        point.value += (after->value - point.value) * float(tick - point.tick) /
                            float(after->tick - point.tick);
                    point.tick = tick;
                    add(point);
                };
                if (begin > region.start && (first == last || first->tick != begin)) boundary(begin, first);
                for (auto it = first; it != last; ++it) add(*it);
                if (end < region.end && interpolate && end - 1 > begin &&
                    (last == first || std::prev(last)->tick != end - 1)) boundary(end - 1, last);
                if (insertAutomationClips.size() + regions.size() > maxEvents ||
                    insertAutomationPoints.size() + points.size() > maxEvents)
                    return fail("AUTOMATION LIMIT REACHED");
            }
        }
    }

    if (copy.group) {
        auto copies = playlist.duplicateGroup(copy.clips, copy.destination);
        if (copies.empty()) return fail("DESTINATION OCCUPIED");
        arrangerMultiCopyClips = std::move(copies);
        arrangerMultiCopyFocus = 0;
        arrangerMultiCopyStatus = "COPIED " + juce::String(int(arrangerMultiCopyClips.size())) + " CLIPS";
    } else {
        const auto id = playlist.duplicate(copy.clips.front(), copy.destination);
        if (!id) return fail("CANNOT COPY CLIP");
        playlistSelected.store(id);
    }
    insertAutomationClips.insert(insertAutomationClips.end(), regions.begin(), regions.end());
    for (const auto& point : points) insertAutomationPoints.push_back(point.second);
    nextInsertAutomationClipId = nextId;
    publishPlaylist();
    return true;
}

bool OpenSamplApp::arrangerAutomationCopySurface(const SurfaceEvent& event) {
    if (!arrangerAutomationCopy || page.load() != 7) return false;
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop)) {
        if (event.input.pressed) arrangerAutomationCopy.reset();
        return false;
    }
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value))) return false;
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    auto& copy = *arrangerAutomationCopy;
    if (is_control(event.input, SurfaceControl::Wheel) && !event.syncing) {
        copy.focus = std::clamp(copy.focus + event.input.delta, 0, int(copy.lanes.size()) - 1);
    } else if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) arrangerAutomationCopy.reset();
        else if (is_button(event.input, SurfaceButton::WheelPush)) {
            auto& lane = copy.lanes[size_t(copy.focus)];
            lane.selected = !lane.selected;
            copy.error.clear();
        } else if (is_button(event.input, SurfaceButton::TopMiddle)) {
            const bool select = std::any_of(copy.lanes.begin(), copy.lanes.end(), [](const auto& lane) { return !lane.selected; });
            for (auto& lane : copy.lanes) lane.selected = select;
            copy.error.clear();
        } else if (is_button(event.input, SurfaceButton::TopRight) && finishArrangerCopy(copy)) {
            arrangerAutomationCopy.reset();
        }
    }
    return true;
}

void OpenSamplApp::drawArrangerAutomationCopy(juce::Graphics& g) {
    const auto& copy = *arrangerAutomationCopy;
    const auto text = [&](const juce::String& label, int y, float size, juce::Colour color) {
        g.setColour(color);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawFittedText(label, 18, y, 284, 20, juce::Justification::centredLeft, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {7.f, 8.f, 306.f, 224.f});
    const auto ink = opensampl_popup::ink, accent = opensampl_popup::accent;
    text("Copy Automation", 15, 19.f, ink);
    text("Choose lanes to include with the clip copy", 40, 12.f, ink);
    constexpr int rows = 5;
    const int count = int(copy.lanes.size());
    const int first = std::clamp(copy.focus - rows + 1, 0, std::max(0, count - rows));
    constexpr const char* mixerLabels[] = {"Volume", "Pan", "Mute", "Solo"};
    for (int i = first; i < std::min(count, first + rows); ++i) {
        const auto& lane = copy.lanes[size_t(i)];
        const auto [track, slot, parameter] = lane.key;
        juce::String label;
        if (slot == mixerAutomationSlot) label = mixerLabels[parameter];
        else {
            const auto effect = opensampl_fx::normalizeArrangerEffect(arrangerChannelFxType[size_t(track)][size_t(slot)].load());
            const auto parameterLabel = parameter < opensampl_fx::arrangerParameterCount(effect)
                ? juce::String(opensampl_fx::arrangerAutomationParameterName(effect, parameter))
                : "Parameter " + juce::String(parameter + 1);
            label = "FX " + juce::String(slot + 1) + " " + opensampl_fx::arrangerEffectName(effect) +
                " / " + parameterLabel;
        }
        text(juce::String(lane.selected ? "[x] " : "[ ] ") + "Track " + juce::String(track + 1) + "  " + label,
             62 + (i - first) * 21, 13.f, i == copy.focus ? accent : ink);
    }
    text(copy.error.isNotEmpty() ? copy.error :
         "PUSH TO TOGGLE   " + juce::String(copy.focus + 1) + "/" + juce::String(count), 174, 12.f, ink);
    text("B1 CANCEL     B2 ALL / NONE     B3 COPY", 202, 12.f, accent);
}
