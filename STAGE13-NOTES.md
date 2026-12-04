# Stage 13 — 16 Levels origin-aware recording (source checkpoint)

- Opening 16 Levels from Arranger retains Arranger origin; opening from Sequencer retains Sequencer origin.
- Record pressed on 16 Levels with Arranger origin now calls `prepareArrangerMidiTake()` before arming.
- 16 Levels audio-thread MIDI capture uses clip-relative absolute ticks for Arranger origin; Sequencer origin keeps its original local sequence ticks.
- Draining recorded 16 Levels events extends the selected Arranger clip and sequence when notes exceed current length.
- Existing SHIFT+PAD4 count-in toggle is unchanged.

This checkpoint has NOT been ARM64-compiled or tested on MPC Sample. Check hardware control mappings before deployment. The existing 256-bar ceiling remains.
