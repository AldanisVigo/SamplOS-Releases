# Checkpoint 95: Arranger Mixer Event Priority

Fixed Arranger Mixer controls being swallowed by earlier event dispatch.
- Wheel rotation navigates tracks 1–32, Input, Master; while Input Inserts is open, selects FX slots.
- B1 (TopLeft) closes Inserts first, then exits mixer to Arranger.
- INSERTS (PadFx), including SHIFT+INSERTS, toggles the Arranger Inserts view.
- MUTE and SEQ provide alternate exits.
- Pad-bank selection and pad-to-track selection are unchanged.

Run `./hardware-build-check.sh` on Mac before installing. Physical device behavior is unverified.
