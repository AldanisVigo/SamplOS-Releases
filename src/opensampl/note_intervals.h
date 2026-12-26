// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/midi_grid.h"

namespace opensampl_note_intervals {

inline constexpr size_t maxProjectNotes = 262144;

inline void setNoteRange(midi_grid::Note& note, int start, int length) {
    note.start = start / 16;
    note.fine = start % 16;
    note.length = (length + 15) / 16;
    note.durationMicro = length;
}

inline int onset(const midi_grid::Note& note) { return note.start * 16 + note.fine; }
inline int duration(const midi_grid::Note& note) { return note.durationMicro > 0 ? note.durationMicro : note.length * 16; }

} // namespace opensampl_note_intervals
