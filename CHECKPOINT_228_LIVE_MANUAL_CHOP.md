# OpenSampl 228 — Live Manual Chop (host-test candidate)

- SHIFT+B2 in Chop toggles Normal/Manual; B2 alone continues changing editor tabs.
- In Manual mode Pad 1 auditions the currently selected source sample, while Pads 2–16 insert successive slice boundaries using the published playback cursor. Pad input is consumed in this mode to avoid triggering destination pads.
- Fader selects markers; K1/K3 move marker using relative CC changes; encoder push toggles marker selection; SHIFT+encoder zooms when marker selection is cleared.
- SHIFT+B3 removes the selected boundary, merging it with the preceding slice. B3 alone retains chop-to-pads assignment.
- Marker positions and counts use the existing project persistence.
- Host Python regression tests: 274 run, 13 skipped, no failures.
- ARM64/Docker build NOT run: Docker Desktop unavailable in this environment. Physical hardware NOT tested.
- Timing caveat: the live marker uses the audio callback's published padPlayhead, not a timestamped pad MIDI event in the audio thread; hardware timing precision needs validation.
