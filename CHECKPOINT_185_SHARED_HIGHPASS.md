# Checkpoint 185 — Shared High-Pass DSP

Both the Pad Mixer and Arranger Mixer now dispatch High Pass through the same `processHighPass` kernel in `shared_fx_highpass.h`. Each caller retains independent filter state and its existing cutoff-to-coefficient mapping. The arranger's legacy high-pass state is converted to and from the shared low-pass accumulator without allocating in the callback.

This is a partial DSP consolidation, not full FX-engine or editor unification. Host tests do not establish ARM64 compilation or MPC Sample hardware behavior.
