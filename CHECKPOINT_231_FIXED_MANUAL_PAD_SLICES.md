# Checkpoint 231 — Manual Chop fixed pad slices (hardware-test candidate)

- Entering Manual mode resets the session to zero assigned slices and unlit chop pads.
- First Pad 1 press starts source playback; second Pad 1 press captures the first fixed slice.
- Each next unused pad captures its own fixed start/end boundary; previously assigned pads audition without inserting markers.
- Pad LEDs reflect assigned slices only.
- Source sample is snapshotted for audition assignment.
- Automated Python regression: 274 tests passed.
- Native build not verified: JUCE 9.0.5 dependency download unavailable in this environment.
- Hardware timing, continuous preview when source pad overlaps a destination pad, project serialization of manual assignments, and B3 assignment workflow require device validation.
