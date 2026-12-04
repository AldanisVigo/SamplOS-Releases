# Track Engine 77 — Held 16 Levels note lengths and Clear All

- Held performance notes (Pitch, Scales, Chords, Progressions) record from actual voice start until pad release, preserving independent strum start times. Velocity and fixed-length modes retain their explicit durations; repeat hits retain a subdivision gate.
- Grid tool SHIFT+K1 now cycles 14 tools, including CLEAR ALL. B1 deletes notes only in the active pattern, regardless of piano-roll or drum-grid presentation, with undo checkpoint.
- Python unit suite passes. Full build blocked in this environment because the pinned JUCE dependency cannot be fetched (DNS unavailable). No hardware testing performed.
