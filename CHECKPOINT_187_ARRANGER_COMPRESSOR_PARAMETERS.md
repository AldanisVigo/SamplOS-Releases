# Checkpoint 187 — Arranger compressor parameter controls

Arranger insert compressor detail now exposes seven encoder-selectable controls: Amount, Mix, Ratio, Knee, Makeup, Attack and Release. Shift+wheel edits the selected control. The new normalized per-slot parameter atomics are snapshotted to the arranger DSP Slot on both the legacy and typed audio paths. The displayed transfer curve now uses the actual threshold mapping and selected ratio rather than the old hardcoded 4:1 curve.

Limitations: this is a focused parameter wiring milestone, **not** the completed shared Pad/Arranger editor or full unified FX chain. Compressor parameter persistence has not yet been wired into project serialization. No ARM64 compilation or hardware test was performed. Host Python tests are source/regression checks, not proof of C++ compilation.
