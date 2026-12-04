# Checkpoint 233 — Manual Chop behavior revision
- CHOP entry defaults to Manual, resets to zero slices and unselects markers.
- First Pad 1 press starts source and establishes slice 1 at sample start.
- Subsequent consecutive unused pads close the prior slice and start a new one at the source playhead.
- Assigned pads audition without inserting boundaries; LEDs follow assigned count.
- SHIFT+B1 opens Clear All Slices confirmation; B1 clears, B3 cancels.
- Manual waveform draws explicit slice starts, not implicit start/end or 16 defaults.

Validation: 274 Python tests executed, 13 skipped, one legacy source-text assertion failed because it expects the old one-line CHOP handler. ARM64 compile and hardware validation not completed. Note: source playback when auditioning Pad 1 may still need device-level adjustment; project save/load for manual assignments is not verified.
