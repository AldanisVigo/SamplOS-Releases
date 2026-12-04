# Checkpoint 47 — Seven-mode 16 Levels engine

This checkpoint builds on Checkpoint 46. SHIFT+16 LEVELS cycles Pitch, Velocity, Ratchet, Scales, Chords, Progressions, Patterns. A selected source sample is used throughout.

- Pitch: 16 semitone offsets, Pad 8 original.
- Velocity: 16 discrete strike velocities.
- Ratchet: 16 tempo-derived repeat presets (one-shot gestures).
- Scales: C major notes on pads 1-8 and C minor on pads 9-16 (root fixed to C in this version).
- Chords: 16 chord voicings from the source sample.
- Progressions: four sequential triads, selected from four four-chord templates.
- Patterns: 16 one-bar rhythm masks, each plays the source sample.
- An audio-thread-owned fixed-size event scheduler triggers independent voices; generated hits are transferred through a bounded queue to editable MIDI notes while recording and playing.

## Known limitations / testing

- No MPC Sample ARM64 hardware build was run in this environment. Run `./hardware-build-check.sh` on the Mac before deployment.
- Pattern gestures are currently one-bar one-shots, not continuous hold-to-loop switching.
- Scale root is fixed to C, with major/minor groups. Full scale/key selection UI remains future work.
- Progressions use four preset templates rather than a full progression library.
- The existing experimental typed-arrangement audio-owner path bypasses the legacy sampler 16 Levels scheduler; use the normal sampler playback mode.
- The source-level test suite does not replace compilation or hardware audio/recording validation.
