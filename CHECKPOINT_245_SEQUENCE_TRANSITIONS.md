# OpenSampl 245 — sequence transitions (development checkpoint)

- Request a voice flush through the existing audio-thread-owned stopGeneration mechanism before swapping the current sequence's sound kit. No direct UI-thread Voice mutations.
- Request the same flush before assigning chops to a newly created sequence.
- Clear all step events and initialize bar length for the newly allocated chop sequence.
- Capture the active sound kit before duplicating another sequence so the source snapshot reflects live edits.
- Leave CHOP editor behavior unchanged.

Validation: Python unittest suite: 277 tests, 13 skipped, 8 failed (legacy source-format expectations). ARM64 compilation and MPC hardware tests not performed. This is not a device-ready build.
