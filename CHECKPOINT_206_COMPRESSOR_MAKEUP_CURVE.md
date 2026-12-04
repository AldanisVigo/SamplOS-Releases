# Checkpoint 206 — Arranger compressor makeup curve parity

The Arranger Compressor graph now passes the actual makeup gain to the existing shared transfer-curve renderer, converting the DSP linear makeup multiplier (`1 + cp[2] * 3`) into decibels. Previously the graph always passed zero makeup even though DSP applied makeup gain.

Scope: one localized graph argument change in `OpenSamplApp::draw()`. No audio processing, parameter mappings, other effects, or workflows were modified. Live per-insert IN/OUT/GR telemetry and full EQ6 parity are still outstanding. Hardware build/device validation not performed.
