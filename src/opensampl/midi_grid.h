// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/chop_slice.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace midi_grid {
// One bar of 4/4 at 1/64-note precision; 256 ticks/bar.
constexpr int ticks_per_bar = 256;
constexpr int microticks_per_bar = ticks_per_bar * 16;
constexpr int straight_swing = 50;
constexpr int max_swing = 75;
constexpr int sixteenth_microticks = microticks_per_bar / 16;
constexpr int swing_pair_microticks = 2 * sixteenth_microticks;

// Keep eighth-note boundaries fixed and stretch/compress the two sixteenths.
constexpr int swing_phase(int phase, int percent) {
    const int offbeat = (swing_pair_microticks * percent + 50) / 100;
    if (phase < sixteenth_microticks)
        return phase * offbeat / sixteenth_microticks;
    return offbeat + (phase - sixteenth_microticks) *
        (swing_pair_microticks - offbeat) / sixteenth_microticks;
}

struct RepeatHit { int tick = -1; int duration = 0; };

// Compute each subdivision from its index so triplet rounding cannot drift.
// Return the straight onset for storage and test the swung onset for playback.
constexpr RepeatHit repeatHitAt(int tick, int division, int swing, int gateQuarters = 3) {
    if (tick < 0 || division <= 0) return {};
    const int pair = tick - tick % swing_pair_microticks;
    const auto onset = [division](int64_t index) {
        return int((index * microticks_per_bar + division / 2) / division);
    };
    for (int64_t index = int64_t(pair) * division / microticks_per_bar; ; ++index) {
        const int start = onset(index);
        if (start >= pair + swing_pair_microticks) return {};
        if (start < pair) continue;
        const int playback = pair + swing_phase(start - pair, swing);
        if (playback > tick) return {};
        if (playback == tick) return {start, (onset(index + 1) - start) * gateQuarters / 4};
    }
}

constexpr int max_record_microticks = 256 * (microticks_per_bar * 3 / 2);

// Positive project values are legacy ticks per division. Negative values
// encode subdivisions per whole note, so triplets retain exact spacing.
inline constexpr std::array<int, 13> recordDivisions{{64, -6, 32, -12, 16, -24, 8, -48, 4, -96, 2, -192, 0}};
constexpr bool validRecordDivision(int division, bool triplets = true) {
    if (!triplets && division < 0) return false;
    for (const int choice : recordDivisions)
        if (choice == division) return true;
    return false;
}
constexpr int recordGrid(int division) { return division < 0 ? division : division * 16; }
constexpr int gridLine(int64_t index, int grid) {
    if (grid > 0) return int(index * grid);
    const int denominator = -grid;
    return int((index * microticks_per_bar + (index < 0 ? -denominator / 2 : denominator / 2)) / denominator);
}
constexpr int64_t gridFloorIndex(int64_t tick, int grid) {
    const int64_t numerator = grid > 0 ? tick : tick * -grid;
    const int divisor = grid > 0 ? grid : microticks_per_bar;
    const auto index = (numerator - (numerator < 0 ? divisor - 1 : 0)) / divisor;
    return gridLine(index + 1, grid) <= tick ? index + 1 : index;
}
constexpr int gridCeil(int64_t tick, int grid) {
    const auto index = gridFloorIndex(tick, grid);
    const int floor = gridLine(index, grid);
    return floor == tick ? floor : gridLine(index + 1, grid);
}
constexpr int gridStep(int grid) { return grid ? gridLine(1, grid) : 0; }
constexpr int divisionLabel(int division) { return division < 0 ? -division * 2 / 3 : ticks_per_bar / division; }

struct RecordOnset { int tick; int forward; };
// Quantize a monitored onset onto the nearest grid point. A looping take
// writes a downbeat at zero when the nearest point is just past its end.
inline RecordOnset record_onset(int64_t raw, int grid, int loopLength = 0, int offset = 0) {
    raw = std::clamp<int64_t>(raw, 0, max_record_microticks - 1);
    int64_t snapped = raw;
    if (grid) {
        const int64_t anchor = raw - offset;
        const auto index = gridFloorIndex(anchor, grid);
        const int floor = gridLine(index, grid), next = gridLine(index + 1, grid);
        snapped = offset + (anchor - floor >= next - anchor ? next : floor);
        if (loopLength <= 0 && snapped < 0) snapped = gridCeil(-int64_t(offset), grid) + offset;
        if (loopLength <= 0 && snapped >= max_record_microticks)
            snapped = gridLine(gridFloorIndex(max_record_microticks - 1 - offset, grid), grid) + offset;
    }
    const int forward = int(std::max<int64_t>(0, snapped - raw));
    return {int(loopLength > 0 ? (snapped % loopLength + loopLength) % loopLength : snapped), forward};
}
// A drum pad has a distinct visible piano-roll key within its 16-pad bank.
// The sampler voice still uses its original tuning at this key; editing the
// pitch in piano roll transposes relative to the pad's own key.
constexpr int drum_key_for_pad(int pad) { return 48 + (pad % 16); }
constexpr int sampler_pitch_for_note(int pad, int notePitch) {
    return 60 + notePitch - drum_key_for_pad(pad);
}
inline constexpr int minimumNoteMicroticks = 32; // 1/128 note

struct Note {
    int id=0, lane=0, pitch=60, start=0, length=16, velocity=100, pattern=0;
    // Fractional start position: 0..15 substeps per legacy 1/64-note tick.
    int fine=0;
    int durationMicro=0; // optional exact duration in 1/1024-note units (0 = length * 16)
    bool selected=false;
    int pan=0; // -100 left, +100 right relative to the pad or instrument

    // Only live playback uses this marker. Project files and exports retain
    // the note itself, never the transport state of its monitored strike.
    uint64_t monitorUntil = 0;
    unsigned monitorStopGeneration = 0;
    opensampl::ChopSlice chop {};
    bool alreadyMonitored(uint64_t renderedTick, unsigned stopGeneration) const noexcept {
        return monitorUntil && monitorStopGeneration == stopGeneration && renderedTick <= monitorUntil;
    }
};
struct HumanizeAmount {
    int timingMicro = 0;
    int velocity = 0;
    int lengthPercent = 0;
};

inline bool humanizeNote(Note& note, int sequenceEnd, HumanizeAmount amount, uint32_t seed) {
    const int start = note.start * 16 + note.fine;
    if (start < 0 || start >= sequenceEnd) return false;
    // Use onset as the timing key so the notes of a chord move together.
    const auto offset = [seed](uint32_t key, int range) {
        if (range <= 0) return 0;
        uint32_t hash = key ^ seed;
        hash ^= hash >> 16;
        hash *= 0x7feb352du;
        hash ^= hash >> 15;
        hash *= 0x846ca68bu;
        hash ^= hash >> 16;
        return int(hash % uint32_t(2 * range + 1)) - range;
    };
    const int oldLength = note.durationMicro > 0 ? note.durationMicro : note.length * 16;
    const int timingLimit = amount.lengthPercent ? sequenceEnd : std::max(1, sequenceEnd - oldLength + 1);
    const int nextStart = amount.timingMicro ? std::clamp(start + offset(uint32_t(start), amount.timingMicro),
        0, std::max(start, timingLimit - 1)) : start;
    const uint32_t key = uint32_t(note.id) * 0x9e3779b9u;
    const int velocity = std::clamp(note.velocity + offset(key ^ 0x362927adu, amount.velocity), 1, 127);
    const int length = amount.lengthPercent ? int(std::clamp<int64_t>(
        (int64_t(oldLength) * (100 + offset(key ^ 0xa742f833u, amount.lengthPercent)) + 50) / 100,
        1, sequenceEnd - nextStart)) : oldLength;
    if (nextStart == start && velocity == note.velocity && length == oldLength) return false;
    note.start = nextStart / 16;
    note.fine = nextStart % 16;
    note.velocity = velocity;
    if (length != oldLength) {
        note.durationMicro = length;
        note.length = (length + 15) / 16;
    }
    return true;
}

enum class Scale { Chromatic, Major, Minor, PentatonicMajor, PentatonicMinor };
enum class Flip { X, Y, XY };
class Editor {
public:
    std::vector<Note> notes;
    std::vector<Note> clipboard;
    int playhead=0, key=0, nextId=1, quantizeTicks=16;
    Scale scale=Scale::Chromatic;
    std::vector<std::vector<Note>> undoStack, redoStack;
    bool recordingTake = false; // one undo checkpoint for an entire MIDI recording pass
    static int grid(int denominator) { return denominator==4?64:denominator==8?32:denominator==16?16:denominator==32?8:denominator==64?4:denominator==128?2:0; }
    int snap(int tick) const { return record_onset(int64_t(tick) * 16, recordGrid(quantizeTicks)).tick / 16; }
    void checkpoint() { if (recordingTake) return; if (undoStack.size()==64) undoStack.erase(undoStack.begin()); undoStack.push_back(notes); redoStack.clear(); }
    void beginRecordingTake() { if (!recordingTake) { checkpoint(); recordingTake = true; } }
    void endRecordingTake() { recordingTake = false; }
    bool undo(bool redo=false) {
        auto& from=redo?redoStack:undoStack; auto& to=redo?undoStack:redoStack;
        if(from.empty()) return false;
        to.push_back(notes); notes=std::move(from.back()); from.pop_back(); return true;
    }
    void selectAllInPattern(int pattern) {
        for (auto& note : notes) note.selected = note.pattern == pattern;
    }
    void clearSelection() { for(auto& n:notes) n.selected=false; }
    void selectOne(int id, bool additive=false) { if(!additive) clearSelection(); for(auto& n:notes) if(n.id==id) n.selected=true; }
    void selectRegion(int start,int end,int low,int high,bool additive=false) {
        if(!additive) clearSelection();
        if(start>end) std::swap(start,end);
        if(low>high) std::swap(low,high);
        for(auto& n:notes) if(n.start<end && n.start+n.length>start && n.pitch>=low && n.pitch<=high) n.selected=true;
    }
    int add(int lane,int pitch,int start,int length,int velocity,int pattern=0) {
        checkpoint(); Note n; n.id=nextId++; n.lane=std::clamp(lane,0,127); n.pitch=std::clamp(pitch,0,127);
        n.pattern=std::clamp(pattern,0,127); n.start=std::max(0,start); n.length=std::max(minimumNoteMicroticks / 16,length); n.velocity=std::clamp(velocity,1,127);
        notes.push_back(n); return n.id;
    }
    bool eraseSelected(int pattern = -1) {
        const auto selected = [pattern](const Note& note) {
            return note.selected && (pattern < 0 || note.pattern == pattern);
        };
        if (std::none_of(notes.begin(), notes.end(), selected)) return false;
        checkpoint();
        notes.erase(std::remove_if(notes.begin(), notes.end(), selected), notes.end());
        return true;
    }
    void nudge(int ticks,int semitones=0) { checkpoint(); for(auto& n:notes) if(n.selected) {const int t=std::max(0,(n.start+ticks)*16+n.fine); n.start=t/16; n.fine=t%16; n.pitch=std::clamp(n.pitch+semitones,0,127);} }
    // The earliest note anchors the group. A snapped move lands on the next
    // grid line in its direction without changing the spacing between notes.
    int moveSelected(int microsteps, int pattern, int sequenceEnd, int grid = 0) {
        if (!microsteps) return -1;
        const auto selected = [pattern](const Note& note) { return note.selected && note.pattern == pattern; };
        int first = -1, last = 0;
        for (const auto& note : notes) if (selected(note)) {
            const int start = note.start * 16 + note.fine;
            const int duration = note.durationMicro > 0 ? note.durationMicro : std::max(1, note.length) * 16;
            first = first < 0 ? start : std::min(first, start);
            last = std::max(last, start + duration);
        }
        if (first < 0) return -1;
        const int maxStart = first + std::max(0, sequenceEnd - last);
        int target = std::clamp(first + microsteps, 0, maxStart);
        if (grid) {
            const int anchorTick = microsteps > 0 ? first : gridCeil(first, grid);
            const auto anchor = gridFloorIndex(anchorTick, grid);
            target = gridLine(std::clamp<int64_t>(anchor + microsteps / gridStep(grid), 0,
                                                 gridFloorIndex(maxStart, grid)), grid);
        }
        const int delta = target - first;
        if (delta == 0 || (delta > 0) != (microsteps > 0)) return -1;
        checkpoint();
        for (auto& note : notes) if (selected(note)) {
            const int start = note.start * 16 + note.fine + delta;
            note.start = start / 16;
            note.fine = start % 16;
        }
        return first + delta;
    }
    void resize(int ticks) { checkpoint(); for(auto& n:notes) if(n.selected) n.length=std::max(minimumNoteMicroticks / 16,n.length+ticks); }
    // SHIFT + encoder: edit exact note duration, including sub-tick repeats.
    // Keep legacy tick length in sync with the microtick duration so both
    // playback and the grid rendering see the same edit.
    void resizeSelectedFine(int microsteps, int pattern) {
        if (microsteps == 0) return;
        const bool any = std::any_of(notes.begin(), notes.end(), [pattern](const Note& n) {
            return n.selected && n.pattern == pattern;
        });
        if (!any) return;
        checkpoint();
        for (auto& n : notes) if (n.selected && n.pattern == pattern) {
            const int oldDuration = n.durationMicro > 0 ? n.durationMicro : n.length * 16;
            const int nextDuration = std::max(minimumNoteMicroticks, oldDuration + microsteps);
            n.durationMicro = nextDuration;
            n.length = std::max(1, (nextDuration + 15) / 16);
        }
    }

    bool panSelected(int pattern, int value, bool relative = false) {
        bool changed = false;
        for (auto& note : notes) {
            if (note.pattern != pattern || !note.selected) continue;
            const int pan = std::clamp(relative ? note.pan + value : value, -100, 100);
            if (pan == note.pan) continue;
            if (!changed) checkpoint();
            note.pan = pan;
            changed = true;
        }
        return changed;
    }

    void setVelocity(int velocity) { checkpoint(); for(auto& n:notes) if(n.selected) n.velocity=std::clamp(velocity,1,127); }
    void copy() { clipboard.clear(); for(const auto& n:notes) if(n.selected) clipboard.push_back(n); }
    void paste(int at) { paste(at, clipboard); }
    void paste(int at, const std::vector<Note>& source) {
        if (source.empty()) return;
        checkpoint();
        clearSelection();
        int origin = source.front().start;
        for (const auto& note : source) origin = std::min(origin, note.start);
        for (auto note : source) {
            note.id = nextId++;
            note.start = std::max(0, at + note.start - origin);
            note.selected = true;
            notes.push_back(note);
        }
    }
    void flip(Flip direction) {
        checkpoint(); int loT=INT32_MAX,hiT=0,loP=127,hiP=0;
        for(const auto& n:notes) if(n.selected) {loT=std::min(loT,n.start);hiT=std::max(hiT,n.start+n.length);loP=std::min(loP,n.pitch);hiP=std::max(hiP,n.pitch);}
        if(loT==INT32_MAX) return;
        for(auto& n:notes) if(n.selected) {
            if(direction==Flip::X || direction==Flip::XY) n.start=loT+hiT-(n.start+n.length);
            if(direction==Flip::Y || direction==Flip::XY) n.pitch=loP+hiP-n.pitch;
        }
    }
    void strum(int ticks,bool descending=false) {
        checkpoint(); std::vector<Note*> chosen;
        for(auto& n:notes) if(n.selected) chosen.push_back(&n);
        std::stable_sort(chosen.begin(),chosen.end(),[descending](const Note* a,const Note* b){return descending?a->pitch>b->pitch:a->pitch<b->pitch;});
        for(size_t i=0;i<chosen.size();++i) chosen[i]->start=std::max(0,chosen[i]->start+int(i)*ticks);
    }
    void chop(int division) {
        const int ticks=grid(division); if(!ticks) return;
        checkpoint(); std::vector<Note> extra;
        for(auto& n:notes) if(n.selected && n.length>ticks) {
            const int original=n.length; n.length=std::min(ticks,original);
            for(int t=ticks;t<original;t+=ticks) {auto piece=n;piece.id=nextId++;piece.start=n.start+t;piece.length=std::min(ticks,original-t);extra.push_back(piece);}
        }
        notes.insert(notes.end(),extra.begin(),extra.end());
    }
    bool inScale(int pitch) const {
        if(scale==Scale::Chromatic) return true;
        const int interval=((pitch-key)%12+12)%12;
        switch(scale) {
            case Scale::Major: return (0x0ab5u & (1u<<interval))!=0;
            case Scale::Minor: return (0x05adu & (1u<<interval))!=0;
            case Scale::PentatonicMajor: return (0x0295u & (1u<<interval))!=0;
            case Scale::PentatonicMinor: return (0x04a9u & (1u<<interval))!=0;
            default:return true;
        }
    }
    void randomize(unsigned seed,int pitchRange,int velocityRange,int timingRange) {
        checkpoint(); auto next=[&seed](){seed=seed*1664525u+1013904223u;return seed;};
        for(auto& n:notes) if(n.selected) {
            if(pitchRange>0) {
                const int delta=int(next()%unsigned(2*pitchRange+1))-pitchRange;
                int p=std::clamp(n.pitch+delta,0,127);
                for(int i=0;i<128 && !inScale(p);++i) p=(p<127)?p+1:p-1;
                n.pitch=p;
            }
            if(velocityRange>0) n.velocity=std::clamp(n.velocity+int(next()%unsigned(2*velocityRange+1))-velocityRange,1,127);
            if(timingRange>0) {const int delta=int(next()%unsigned(2*timingRange+1))-timingRange;n.start=snap(n.start+delta);}
        }
    }
};
}
