# MIDI microtiming update

- Legacy grid remains 256 ticks/bar (1/64 note); each tick now has 16 fractional substeps, for 4096 timing positions/bar (1/1024-note spacing).
- K1 in Piano Roll/Drum Grid nudges selected notes by one fractional substep per CC increment. +/- continue to move by visible grid increments.
- Audio scheduler evaluates notes at 4096 positions/bar; note lengths retain existing 1/64-note units.
- Project format 13 saves the new fractional note-start offset. Formats 7-12 remain readable, with fractional offsets defaulting to zero.
- This is musical-time microtiming, not sample-level positioning. At 120 BPM one substep is approximately 1.95 ms.
- No complete ARM64/JUCE build or hardware test was performed in this environment. Run hardware-build-check.sh before deployment.
