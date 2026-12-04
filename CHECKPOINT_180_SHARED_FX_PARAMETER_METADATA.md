# Checkpoint 180 — Shared FX parameter metadata (incremental)

Moved the Pad Mixer's effect parameter counts and labels out of `opensampl_app.cpp` into `src/opensampl/shared_fx_parameters.h`. The Pad Mixer now reads these from the canonical `opensampl_fx` namespace, avoiding one more UI-local definition as FX routing is consolidated. Updated source-contract regression tests to inspect the new location.

This does NOT yet switch the Arranger Mixer from its legacy 9-effect chain to the Pad Mixer's 16-effect chain. The Arranger Mixer still has separate DSP and editor state. Do not call this a completed one-engine migration.

Host: `python3 -m unittest discover -s tests -q` — 244 tests, 13 skipped, passed. ARM64 and MPC hardware not tested.
