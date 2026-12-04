# Track Engine 10 — Song to MIDI editor navigation

- On Song screen, SHIFT+SEQ opens the existing MIDI grid only for DRUM or INST tracks.
- If the selected Song clip is a pattern on the active track, its valid pattern number (1-based) is selected before opening the grid.
- AUDIO and AUTO tracks stay on Song; dedicated audio/automation editors are not yet wired.
- Existing Song encoder-push selection, track-type chooser, and grid note selection are unchanged.

Verification: 3 layout tests passed. Full ARM64 build and hardware test not run.
