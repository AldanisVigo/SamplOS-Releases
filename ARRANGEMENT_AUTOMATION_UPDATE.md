# Arrangement Automation Mixer Update

## Implemented and host-tested
- Track gain automation now affects drum, native Triad-3 instrument, and decoded audio clip tracks.
- `track.gain` automation is normalized: 0 = silence, 0.5 = unity, 1 = 2x gain (before track gain).
- The mixer dispatches all crossed sequencer ticks for note events at unusual BPM/sample-rate combinations.
- New regression test `tests/arrangement_gain_automation_test.cpp` checks drum and instrument automation.
- Existing arrangement regression tests pass with `g++ -std=c++17 -O2 -Isrc`.

## Not yet complete
- Not wired to the production MPC Sample audio callback/transport or existing pad banks.
- Typed playlist creation/editing UI and Triad-3 visual pages not implemented.
- CLAP hosting not implemented.
- Device save/load workflow and asset decoding not integrated.
- Full ARM64 build and hardware test not run.

## Testing
Run `g++ -std=c++17 -O2 -Isrc tests/arrangement_gain_automation_test.cpp -o /tmp/arrangement_gain_test && /tmp/arrangement_gain_test` from project root.
