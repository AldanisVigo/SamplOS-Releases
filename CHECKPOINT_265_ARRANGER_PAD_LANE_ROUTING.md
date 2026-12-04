# OpenSampl 265 — Arranger source-pad routing (hardware verification pending)

## Change
- Carry the legacy MIDI note's original `lane` into typed `Note.sourcePad`, then scheduled `Event.sourcePad`.
- Resolve typed drum samples using `(source sequence, arranger track, source pad)` rather than `(source sequence, arranger track, MIDI pitch)`.
- Remove the ambiguous-pitch early return that could leave an older typed sample snapshot active.
- Preserve the sequence-specific `sequenceKits` snapshots and existing sequence-mode playback.

## Verification
- Python unittest suite: 302 tests, 13 skipped (local Linux host).
- C++ source-pad smoke test compiled and executed with g++.
- Not ARM64 compiled or MPC Sample audio-tested here.

## Hardware regression
1. Reload project and confirm original drum sequence plays drums.
2. Chop sample to new sequence.
3. Confirm new sequence's piano roll is empty.
4. Play original drum sequence in Arranger: must still play original drums.
5. Repeat with different MIDI pitches and with same pitch on different pads.

## Known scope
Typed legacy arranger pattern source identifiers still support `pattern-1` through `pattern-8`. This checkpoint does not expand that range. The new test is a routing smoke test, not an audible waveform comparison.
