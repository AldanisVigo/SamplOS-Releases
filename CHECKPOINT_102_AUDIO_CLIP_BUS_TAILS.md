# Checkpoint 102 — Audio clip track-bus accumulation and FX tails

The live callback now accumulates audio clips per Arranger track, processes each track FX chain exactly once per audio frame, and sums the results afterward. Each chain also processes silent frames while Arranger mode is active, allowing time-based FX tails to continue after a clip ends. Muting/soloing a track suppresses its processed bus, including tails.

**Scope:** disk-backed audio clips only. Sequenced sample voices and instrument patterns still use the shared pad path; live pattern-to-track routing is **not yet implemented**. This is not a device-ready release. ARM64 build and hardware tests have not been run.
