# Checkpoint 151 — Voice FX coefficient cache

Cache static compressor, saturation, transient shaper and high-pass parameter transforms once per audio callback per enabled insert. Keep dynamic envelopes, gain curves and sample filtering inside the sample loop. No audio resolution reduction.

Validation: `python3 -m unittest discover -s tests -q` — 236 tests, 13 skipped, 0 failures. Full target C++ build and MPC hardware profiling not performed. Project preview WAV remains unresolved.
