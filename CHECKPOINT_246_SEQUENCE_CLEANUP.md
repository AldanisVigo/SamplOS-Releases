# OpenSampl 246 — sequence transition cleanup

- Fresh Send Chops destination clears any orphaned MIDI notes in the unoccupied sequence slot and republishes MIDI.
- Switching sequences or creating a new chop sequence clears held-pad states after requesting an audio-thread voice stop.
- Added two source regression checks.

Validation: 282 tests; 261 passed, 13 skipped, 8 failed (same eight failures as 245). Build blocked: JUCE 9.0.5 download unavailable (DNS github.com). ARM64 and MPC hardware untested.
