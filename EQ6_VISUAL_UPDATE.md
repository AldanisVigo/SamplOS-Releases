# EQ 6 — visual six-band parametric EQ (device test build)

- New effect type 15, `EQ 6`, added after Delay. Existing Tilt EQ remains effect type 3.
- Six independent stereo peaking bands with frequency (30 Hz–18 kHz), gain (-18 to +18 dB), and Q (0.35–9.8). All bands default to 0 dB.
- Full-screen logarithmic response-style graph with six colored band nodes, selected-band ring, grid and parameter readout.
- Encoder rotates through 18 parameters in groups of frequency/gain/Q per band; SHIFT + encoder adjusts the selected parameter. Encoder press exits the detail view.
- Biquad coefficients are calculated once per audio callback for active EQ 6 inserts, not per audio sample.
- The displayed curve is an approximation of the six-band response, not a measured FFT or mathematically exact biquad magnitude response.
- No touch/drag gesture: MPC Sample hardware uses encoder navigation. No spectrum analyzer in this iteration.
- DSP and device build require verification on the MPC Sample; avoid shipping without audio, stability and performance tests.
