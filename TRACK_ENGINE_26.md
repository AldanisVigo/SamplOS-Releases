# Track Engine 26 — staged drum playback parity

Typed drum-kit snapshots now carry pad trim, reverse, loop, gain, pan, semitone/fine tuning, speed, and ADSR parameters. DrumRenderer applies them on the audio thread without reading mutable pad settings. Conversion and snapshot publication occur on the control thread.

Limitations: legacy pad EQ, inserts, vibrato/modulation, gate semantics, note-off handling, and real-time snapshot retirement remain unverified or incomplete. Changes to pad parameters are captured on the next `publishTypedDrumKit()` call, not necessarily on every control adjustment. Legacy playback remains the default. Full ARM64 build and hardware playback for this checkpoint have not been verified.

Host tests: `g++ -std=c++17 -Isrc tests/arrangement_drum_renderer_test.cpp -o /tmp/drum && /tmp/drum`; similarly `tests/arrangement_drum_parity_test.cpp`; `python3 -m unittest discover -s tests -p test_layout.py -q`.
