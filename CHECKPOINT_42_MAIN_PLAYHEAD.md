# Checkpoint 42 — Main screen playhead

- Main screen: slim red sequence progress strip below the OpenSampl logo header.
- Progress reflects the sequence-local transport tick across the selected sequence's configured bar length.
- Main screen encoder scrubs by 1/16-note steps, clamped to the active sequence.
- Audio capture states (recording, stop pending, or save pending) block scrubbing.
- PAD BANK continues to select sample banks independently; sequence selector bank behavior is unchanged.

Validation: host unit/source tests only. ARM64 compile and MPC Sample hardware verification remain pending.
