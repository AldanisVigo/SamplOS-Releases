# OpenSampl hardware readiness — 2026-11-19

Status: DEVELOPMENT CHECKPOINT — NOT hardware-ready.

## This update
- Tracks note-on identity and 1/64-tick absolute timestamp per pad.
- Updates recorded MIDI note duration on pad release, including durations across bar boundaries (capped at 1024 ticks).
- Preserves note-length changes in the MIDI editor undo history.

## Verified in this environment
- Python unit suite: 96 run, 13 skipped, 0 failed.
- C++ MIDI grid and pattern isolation standalone tests compile and run with -Werror.
- ZIP integrity verified.

## Release blockers
- Full JUCE/Docker build was not available in this environment.
- Hardware editing workflows for select, multi-select, copy/paste, strum, randomize, flip, chop and nudge remain incomplete; many are only exposed via os-midi command.
- Sample editor pitch-preserving stretch, parametric EQ and full ADSR remain incomplete.
- Real-time polyphony, timing, note-off behavior and song transitions need actual-device validation.
- Note duration quantization currently snaps release length; sample-accurate recording and note-off timestamps are not implemented.

Do not overwrite a working installation with this checkpoint.
