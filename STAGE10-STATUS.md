Stage 10 — clip-relative MIDI note-on timestamps (WIP)

- When recording in Arranger mode, pad note-on timestamps are derived from the selected pattern clip start, rather than the looping midiTick.
- When a recorded note exceeds the sequence length, the selected clip and sequence extend in bars up to the existing 256-bar limit.
- Reusing a pattern clip positions the stopped transport at the requested Arranger location.
- SHIFT+PAD4 and SHIFT+TAP TEMPO remain unchanged.

NOT YET IMPLEMENTED: continuous expansion during rests, note-off boundary expansion, final long-take validation, or a complete ARM64/hardware test.
