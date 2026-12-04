# Checkpoint 199: Shared arranger effect selection adapter

- Added `shared_fx_selection.h` as a single legacy-ID-to-canonical-name and selection adapter.
- Arranger effect selection via Shift+Wheel now uses the adapter; on-screen names use the same canonical catalog.
- Added C++ regression coverage for wraparound, negative steps, and Gate/DeEsser mapping.
- This does **not** yet add all canonical pad effects to arranger buses, remove the arranger editor implementation, or verify ARM64/device behavior.
