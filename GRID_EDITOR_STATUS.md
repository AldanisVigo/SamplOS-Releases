# OpenSampl Dual Grid — polyphonic playback checkpoint

## Added
- Bounded 128-voice MIDI pool separate from the 128 pad-audition voices.
- Each MIDI note passes pitch and duration to sample playback.
- Note duration uses 256 ticks per 4/4 bar, with 64 ticks per quarter note.
- MIDI note release envelope begins when its specified duration expires.
- STOP deactivates both voice pools.
- Source regression tests cover voice allocation, pitch/duration and STOP.

## Validation
- Python unittest discovery: 96 tests, 83 passed, 13 skipped.
- No full Docker/JUCE build or physical MPC Sample verification in this environment.

## Still blocking a finished release
- Actual pad note-off timestamp capture and note-length recording (currently uses default quantized length).
- Full physical hardware editing workflow for selection, clipboard, transformations and cursor.
- Song Mode boundary and polyphony/audio stress tests.
- MIDI voice stealing and release quality evaluation on real hardware.
- Sample editor: true pitch-preserving stretch, parametric EQ and comprehensive ADSR remain unfinished.

Do not deploy as a finished hardware-tested release.
