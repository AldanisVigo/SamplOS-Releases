# Checkpoint 202 — Hardware fader parameter and mixer gain controls

- Both Pad and Arranger FX detail editors: wheel navigates selected parameter, including when Shift is held. Physical fader sets selected normalized parameter value (0..127 -> 0..1).
- Pad Mixer main screen: fader controls selected pad gain (0..2).
- Arranger Mixer main screen: fader controls selected track, input, or master gain (0..2).
- Fader is ignored in insert-list screens so it cannot unexpectedly change volume or effect type.
- Other screen fader behaviors remain unchanged.

Validation: Python host suite 253 tests passed, 13 skipped. ARM64 Docker build and hardware testing NOT performed. This checkpoint does NOT yet implement exact shared EQ6 and Compressor UI or the arranger EQ6 DSP/state/telemetry; these remain pending.
