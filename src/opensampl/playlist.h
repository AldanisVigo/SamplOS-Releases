// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Non-destructive playlist data model. Time is stored in 1/1024-quarter-note ticks.
// The audio engine must snapshot this model outside its real-time callback.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace opensampl_playlist {
constexpr int64_t ticksPerBeat = 1024;
constexpr double minAudioRate = .25, maxAudioRate = 4.0;
enum class Kind : int { Pattern = 0, Audio = 1 };
enum class FadeCurve : int { Linear = 0, EqualPower = 1, Exponential = 2, SCurve = 3 };
struct Clip {
    uint64_t id = 0;
    Kind kind = Kind::Pattern;
    int track = 0;
    std::string source; // Pattern ID or audio file path, resolved by host
    int64_t position = 0, length = 4*ticksPerBeat;
    int64_t sourceOffset = 0, sourceLength = 4*ticksPerBeat;
    bool loop = false;
    int64_t loopLength = 4*ticksPerBeat;
    int64_t fadeIn = 0, fadeOut = 0;
    FadeCurve fadeInCurve = FadeCurve::Linear, fadeOutCurve = FadeCurve::Linear;
    float gain = 1.0f;
    int64_t loopPhase = 0; // loop position at the clip's left edge
    double playbackRate = 1.0;
    double sourceFraction = 0.0; // fractional part of the offset or loop phase
    bool muted = false;
};
// Pattern sources use a one-based sequence number. Older clips may prefix it.
inline int sequenceIndex(std::string_view source) noexcept {
    constexpr std::string_view prefix = "pattern-";
    if (source.substr(0, prefix.size()) == prefix) source.remove_prefix(prefix.size());
    if (source.empty()) return -1;
    int number = 0;
    const auto end = source.data() + source.size();
    const auto parsed = std::from_chars(source.data(), end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end && number >= 1 && number <= 128
        ? number - 1 : -1;
}
inline bool clipUsesSequence(const opensampl_playlist::Clip& clip, const std::string& number) {
    return clip.kind == opensampl_playlist::Kind::Pattern &&
           (clip.source == number || clip.source == "pattern-" + number);
}

// Built with the immutable playback snapshot on the control thread. A
// balanced tree over publication order skips inactive regions without changing
// note trigger order for overlapping clips or allocating in the callback.
struct PlaybackIndex {
    struct PatternEntry {
        size_t index;
        int sequence;
        int64_t first, end;
    };
    std::vector<Clip> clips;
    int64_t endTick = 0;
    bool hasMutedPatterns = false;

    explicit PlaybackIndex(std::vector<Clip> source = {}) : clips(std::move(source)) {
        for (size_t i = 0; i < clips.size(); ++i) {
            const auto& clip = clips[i];
            if (clip.position >= 0 && clip.length > 0)
                endTick = std::max(endTick, clip.position + std::min(clip.length,
                    std::numeric_limits<int64_t>::max() - clip.position));
            if (clip.kind != Kind::Pattern) continue;
            hasMutedPatterns |= clip.muted;
            const int sequence = sequenceIndex(clip.source);
            if (sequence >= 0)
                patterns.push_back({i, sequence, clip.position,
                    clip.position + std::min(clip.length, std::numeric_limits<int64_t>::max() - clip.position)});
        }
        if (!patterns.empty()) build(0, patterns.size());
        byId.resize(clips.size());
        for (size_t i = 0; i < clips.size(); ++i) byId[i] = i;
        std::sort(byId.begin(), byId.end(), [&](size_t a, size_t b) { return clips[a].id < clips[b].id; });
    }
    const Clip* find(uint64_t id) const noexcept {
        const auto found = std::lower_bound(byId.begin(), byId.end(), id,
            [&](size_t index, uint64_t value) { return clips[index].id < value; });
        return found == byId.end() || clips[*found].id != id ? nullptr : &clips[*found];
    }
    template<typename Visitor>
    void visitPatterns(int64_t tick, const Visitor& visit) const {
        if (!nodes.empty()) visitNode(0, tick, visit);
    }

private:
    struct Node {
        int64_t first, end;
        size_t firstPattern, endPattern, right;
    };
    std::vector<PatternEntry> patterns;
    std::vector<size_t> byId;
    std::vector<Node> nodes;
    size_t build(size_t first, size_t end) {
        const size_t index = nodes.size();
        nodes.push_back({patterns[first].first, patterns[first].end, first, end, 0});
        if (end - first <= 4) {
            for (size_t i = first + 1; i < end; ++i) {
                nodes[index].first = std::min(nodes[index].first, patterns[i].first);
                nodes[index].end = std::max(nodes[index].end, patterns[i].end);
            }
        } else {
            const size_t middle = first + (end - first) / 2;
            const size_t left = build(first, middle);
            const size_t right = build(middle, end);
            nodes[index].first = std::min(nodes[left].first, nodes[right].first);
            nodes[index].end = std::max(nodes[left].end, nodes[right].end);
            nodes[index].right = right;
        }
        return index;
    }
    template<typename Visitor>
    void visitNode(size_t index, int64_t tick, const Visitor& visit) const {
        const auto& node = nodes[index];
        if (tick < node.first || tick >= node.end) return;
        if (node.right) {
            visitNode(index + 1, tick, visit);
            visitNode(node.right, tick, visit);
            return;
        }
        for (size_t i = node.firstPattern; i < node.endPattern; ++i) {
            const auto& pattern = patterns[i];
            if (tick >= pattern.first && tick < pattern.end)
                visit(clips[pattern.index], pattern.sequence);
        }
    }
};

inline bool valid(const Clip& c) {
    return c.id && c.track >= 0 && c.track < 64 && c.position >= 0 && c.length > 0 &&
        c.sourceOffset >= 0 && c.sourceLength > 0 && c.loopLength > 0 &&
        c.loopPhase >= 0 && c.loopPhase < c.loopLength &&
        (c.loopPhase == 0 || c.loop) &&
        c.playbackRate >= minAudioRate && c.playbackRate <= maxAudioRate &&
        c.sourceFraction >= 0.0 && c.sourceFraction < 1.0 &&
        (c.kind == Kind::Audio || (c.playbackRate == 1.0 && c.sourceFraction == 0.0)) &&
        c.fadeIn >= 0 && c.fadeOut >= 0 && c.fadeIn <= c.length && c.fadeOut <= c.length &&
        c.fadeIn + c.fadeOut <= c.length && std::isfinite(c.gain) && c.gain >= 0 && c.gain <= 8 &&
        static_cast<int>(c.kind) >= 0 && static_cast<int>(c.kind) <= 1 &&
        static_cast<int>(c.fadeInCurve) >= 0 && static_cast<int>(c.fadeInCurve) <= 3 &&
        static_cast<int>(c.fadeOutCurve) >= 0 && static_cast<int>(c.fadeOutCurve) <= 3 &&
        !c.source.empty() && c.source.size() <= 4096;
}
inline double curve(double x, FadeCurve type) {
    x = std::clamp(x, 0.0, 1.0);
    switch (type) {
        case FadeCurve::EqualPower: return std::sin(x * 1.5707963267948966);
        case FadeCurve::Exponential: return x*x;
        case FadeCurve::SCurve: return x*x*(3-2*x);
        default: return x;
    }
}
inline double envelope(const Clip& c, int64_t localTick) {
    if (c.muted || localTick < 0 || localTick >= c.length) return 0;
    double g = c.gain;
    if (c.fadeIn && localTick < c.fadeIn) g *= curve(double(localTick)/double(c.fadeIn), c.fadeInCurve);
    const auto remaining = c.length - localTick;
    if (c.fadeOut && remaining < c.fadeOut) g *= curve(double(remaining)/double(c.fadeOut), c.fadeOutCurve);
    return g;
}
inline int64_t sourceTick(const Clip& c, int64_t localTick) {
    if (localTick < 0 || localTick >= c.length) return -1;
    const int64_t phase = c.loop ? localTick % c.loopLength : localTick;
    const int64_t remaining = c.loopLength - c.loopPhase;
    const int64_t relative = phase < remaining ? phase + c.loopPhase : phase - remaining;
    const int64_t offset = c.sourceOffset + (c.loop ? relative : localTick);
    return offset < c.sourceLength ? offset : -1;
}
inline double wrapAudioPhase(double phase, int64_t period) noexcept {
    const double length = double(period);
    if (phase >= length || phase < 0.0) {
        phase = std::fmod(phase, length);
        if (phase < 0.0) phase += length;
        if (phase >= length) phase = 0.0;
    }
    return phase;
}
inline double audioSourceTick(const Clip& c, double localTick) noexcept {
    if (localTick < 0.0 || localTick >= double(c.length)) return -1.0;
    const double advance = localTick * c.playbackRate + c.sourceFraction;
    const double offset = double(c.sourceOffset) +
        (c.loop ? wrapAudioPhase(double(c.loopPhase) + advance, c.loopLength) : advance);
    return offset < double(c.sourceLength) ? offset : -1.0;
}
inline bool advanceAudioSource(Clip& c, int64_t timelineTicks) noexcept {
    const double advance = double(timelineTicks) * c.playbackRate + c.sourceFraction;
    const double source = c.loop ? wrapAudioPhase(double(c.loopPhase) + advance, c.loopLength)
                                 : double(c.sourceOffset) + advance;
    if (source < 0.0 || source >= double(std::numeric_limits<int64_t>::max())) return false;
    const auto whole = int64_t(source);
    if (c.loop) c.loopPhase = whole;
    else c.sourceOffset = whole;
    c.sourceFraction = source - double(whole);
    return true;
}
inline bool stretchAudioClip(Clip& c, int64_t length, bool anchorRight) noexcept {
    if (c.kind != Kind::Audio || length <= 0) return false;
    const double rate = c.playbackRate * double(c.length) / double(length);
    if (rate < minAudioRate || rate > maxAudioRate) return false;
    if (anchorRight) {
        const int64_t delta = c.length - length;
        if (delta < -c.position || (delta > 0 && c.position > std::numeric_limits<int64_t>::max() - delta))
            return false;
        c.position += delta;
    }
    c.length = length;
    c.playbackRate = rate;
    c.fadeIn = std::min(c.fadeIn, length);
    c.fadeOut = std::min(c.fadeOut, length - c.fadeIn);
    return true;
}
inline bool overlaps(const Clip& left, const Clip& right) noexcept {
    return left.track == right.track && left.position < right.position + right.length &&
        right.position < left.position + left.length;
}
class Playlist {
public:
    const std::vector<Clip>& clips() const { return items; }
    const Clip* find(uint64_t id) const { auto it = locate(id); return it == items.end() ? nullptr : &*it; }
    uint64_t add(Clip c) {
        c.id = nextId;
        if (!valid(c)) return 0;
        ++nextId; items.push_back(std::move(c)); return nextId-1;
    }
    bool erase(uint64_t id) { auto it=locate(id); if(it==items.end())return false; items.erase(it); return true; }
    template <typename Predicate>
    void eraseMatching(Predicate matches) {
        items.erase(std::remove_if(items.begin(), items.end(), matches), items.end());
    }
    bool update(uint64_t id, const Clip& replacement) {
        auto it=locate(id); if(it==items.end())return false;
        Clip copy=replacement; copy.id=id; if(!valid(copy))return false;
        *it=std::move(copy); return true;
    }
    bool move(uint64_t id, int64_t tick, int track) {
        auto it=locate(id); if(it==items.end())return false;
        Clip c=*it; c.position=tick; c.track=track; return update(id,c);
    }
    // Trim left while preserving the audible source at the new start.
    bool trimLeft(uint64_t id, int64_t delta) {
        auto it=locate(id); if(it==items.end())return false;
        Clip c=*it;
        if(delta < -c.position || delta >= c.length || c.length-delta <= 0) return false;
        if(c.kind != Kind::Audio && delta < 0 && -delta > c.sourceOffset && !c.loop) return false;
        c.position += delta; c.length -= delta;
        if (c.kind == Kind::Audio) {
            if (!advanceAudioSource(c, delta)) return false;
        } else if (c.loop)
            c.loopPhase = (c.loopPhase + delta % c.loopLength + c.loopLength) % c.loopLength;
        else c.sourceOffset += delta;
        c.fadeIn=std::min(c.fadeIn,c.length); c.fadeOut=std::min(c.fadeOut,c.length-c.fadeIn);
        return update(id,c);
    }
    bool resizeRight(uint64_t id, int64_t length) {
        auto it=locate(id); if(it==items.end())return false;
        Clip c=*it; c.length=length;
        if(!c.loop && (length <= 0 || double(length) * c.playbackRate + c.sourceFraction > double(c.sourceLength-c.sourceOffset) + 1e-6)) return false;
        c.fadeIn=std::min(c.fadeIn,length); c.fadeOut=std::min(c.fadeOut,length-c.fadeIn);
        return update(id,c);
    }
    bool slip(uint64_t id, int64_t offset) {
        auto it=locate(id); if(it==items.end())return false;
        Clip c=*it; c.sourceOffset=offset;
        if(!c.loop && double(c.length) * c.playbackRate + c.sourceFraction > double(c.sourceLength-offset) + 1e-6) return false;
        return update(id,c);
    }
    uint64_t duplicate(uint64_t id, int64_t at) {
        const Clip* original=find(id); if(!original)return 0;
        Clip c=*original; c.position=at; return add(c);
    }
    // Copy one selection as a single edit. Each clip keeps its track and
    // its offset from the earliest selected clip. Reject occupied destinations
    // before assigning IDs, so failed copies leave the playlist unchanged.
    std::vector<uint64_t> duplicateGroup(const std::vector<uint64_t>& ids, int64_t destination) {
        if (ids.empty() || destination < 0 || ids.size() > UINT64_MAX - nextId) return {};
        std::vector<Clip> copies;
        copies.reserve(ids.size());
        int64_t origin = INT64_MAX;
        for (const auto& clip : items) {
            if (std::find(ids.begin(), ids.end(), clip.id) == ids.end()) continue;
            origin = std::min(origin, clip.position);
            copies.push_back(clip);
        }
        if (copies.size() != ids.size()) return {};
        std::vector<uint64_t> result;
        result.reserve(copies.size());
        for (auto& clip : copies) {
            const auto offset = clip.position - origin;
            if (offset > INT64_MAX - destination || clip.length > INT64_MAX - destination - offset) return {};
            clip.position = destination + offset;
            const auto occupied = [&](const Clip& other) {
                if (clip.track != other.track) return false;
                return clip.position >= other.position ? clip.position - other.position < other.length
                                                       : other.position - clip.position < clip.length;
            };
            if (std::any_of(items.begin(), items.end(), occupied)) return {};
            clip.id = nextId + result.size();
            result.push_back(clip.id);
        }
        items.reserve(items.size() + copies.size());
        for (auto& clip : copies) items.push_back(std::move(clip));
        nextId += result.size();
        return result;
    }
    bool split(uint64_t id, int64_t tick) {
        auto it=locate(id); if(it==items.end() || tick<=it->position || tick>=it->position+it->length)return false;
        const Clip original=*it; const int64_t first=tick-original.position;
        Clip left=original, right=original;
        left.length=first; right.position=tick; right.length=original.length-first;
        if (original.kind == Kind::Audio) {
            if (!advanceAudioSource(right, first)) return false;
        } else if (original.loop)
            right.loopPhase = (original.loopPhase + first % original.loopLength) % original.loopLength;
        else
            right.sourceOffset = original.sourceOffset + first;
        left.fadeIn=std::min(left.fadeIn,left.length); left.fadeOut=0;
        right.fadeIn=0; right.fadeOut=std::min(right.fadeOut,right.length);
        if(!valid(left)||!valid(right))return false;
        *it=left; right.id=nextId++; items.push_back(std::move(right)); return true;
    }
    uint64_t replaceRegion(const Clip& incoming) {
        // Work on a copy so a failed trim or placement leaves the timeline intact.
        Playlist updated = *this;
        const auto placed = updated.add(incoming);
        if (!placed) return 0;
        const int64_t end = incoming.position + incoming.length;
        for (const auto& original : items) {
            if (!overlaps(original, incoming)) continue;
            uint64_t covered = original.id;
            if (original.position < incoming.position) {
                if (!updated.split(covered, incoming.position)) return 0;
                covered = updated.items.back().id;
            }
            if (original.position + original.length > end && !updated.split(covered, end)) return 0;
            if (!updated.erase(covered)) return 0;
        }
        *this = std::move(updated);
        return placed;
    }
    bool save(std::ostream& out) const {
        const bool stretched = std::any_of(items.begin(), items.end(), [](const Clip& c) {
            return c.playbackRate != 1.0 || c.sourceFraction != 0.0;
        });
        const bool phased = std::any_of(items.begin(), items.end(), [](const Clip& c) { return c.loopPhase != 0; });
        const bool muted = std::any_of(items.begin(), items.end(), [](const Clip& c) { return c.muted; });
        const int version = muted ? 4 : stretched ? 3 : phased ? 2 : 1;
        out << "OPENSAMPL_PLAYLIST " << version << ' ' << nextId << ' ' << items.size() << '\n';
        for(const auto& c:items) {
            out << c.id << ' ' << int(c.kind) << ' ' << c.track << ' ' << std::quoted(c.source) << ' '
                << c.position << ' ' << c.length << ' ' << c.sourceOffset << ' ' << c.sourceLength << ' '
                << int(c.loop) << ' ' << c.loopLength << ' ' << c.fadeIn << ' ' << c.fadeOut << ' '
                << int(c.fadeInCurve) << ' ' << int(c.fadeOutCurve) << ' ' << c.gain;
            if (version >= 2) out << ' ' << c.loopPhase;
            if (version >= 3) {
                const auto precision = out.precision();
                out << ' ' << std::setprecision(std::numeric_limits<double>::max_digits10)
                    << c.playbackRate << ' ' << c.sourceFraction;
                out.precision(precision);
            }
            if (version >= 4) out << ' ' << int(c.muted);
            out << '\n';
        }
        return bool(out);
    }
    bool load(std::istream& in) {
        std::string magic; int version=0; uint64_t newNext=0; size_t count=0;
        if(!(in>>magic>>version>>newNext>>count) || magic!="OPENSAMPL_PLAYLIST" || (version<1 || version>4) || count>100000 || newNext==0)return false;
        std::vector<Clip> fresh; fresh.reserve(count);
        for(size_t i=0;i<count;++i) {
            Clip c; int kind=0, loop=0, inCurve=0, outCurve=0;
            if(!(in>>c.id>>kind>>c.track>>std::quoted(c.source)>>c.position>>c.length>>c.sourceOffset>>c.sourceLength>>loop>>c.loopLength>>c.fadeIn>>c.fadeOut>>inCurve>>outCurve>>c.gain))return false;
            if (version >= 2 && !(in >> c.loopPhase)) return false;
            if (version >= 3 && !(in >> c.playbackRate >> c.sourceFraction)) return false;
            if (version >= 4) {
                int muted = 0;
                if (!(in >> muted) || (muted != 0 && muted != 1)) return false;
                c.muted = muted != 0;
            }
            c.kind=Kind(kind); c.loop=loop!=0; c.fadeInCurve=FadeCurve(inCurve); c.fadeOutCurve=FadeCurve(outCurve);
            if((loop!=0 && loop!=1)||!valid(c)||c.id>=newNext || std::any_of(fresh.begin(),fresh.end(),[&](const Clip& x){return x.id==c.id;}))return false;
            fresh.push_back(std::move(c));
        }
        items=std::move(fresh); nextId=newNext; return true;
    }
private:
    std::vector<Clip> items;
    uint64_t nextId=1;
    std::vector<Clip>::iterator locate(uint64_t id) {return std::find_if(items.begin(),items.end(),[&](const Clip& c){return c.id==id;});}
    std::vector<Clip>::const_iterator locate(uint64_t id) const {return std::find_if(items.begin(),items.end(),[&](const Clip& c){return c.id==id;});}
};
} // namespace opensampl_playlist
