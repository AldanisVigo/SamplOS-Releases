# Checkpoint 32 — Piano-roll drum lane fix

- Live pad recording, grid step insertion, and note-repeat capture now store a distinct note pitch for each physical pad: MIDI notes 48–63 for pads 1–16 in each bank.
- Piano-roll default viewport displays MIDI notes 48–63 at 16-row zoom.
- Playback maps each note back to its pad's original untransposed tuning; changing pitch in the piano roll transposes relative to that pad.
- Drum grid continues using the independent 128-pad lane identity.
- No project migration or backwards-compatibility code added.
- Host Python suite: 115 tests run, 13 skipped, no failures.
- ARM64 compilation and hardware validation remain pending.
