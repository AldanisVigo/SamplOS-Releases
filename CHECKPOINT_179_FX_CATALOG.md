# Checkpoint 179 — canonical FX catalog foundation (partial)

Introduced `shared_fx_catalog.h` with the existing Pad Mixer effect IDs and names as the canonical catalog. Pad Mixer labels now read from that catalog. Legacy Arranger Mixer labels use the same central header but remain explicitly marked as legacy. An explicit legacy-to-canonical mapping documents which arranger effects already have a pad counterpart and which (Gate and DeEsser) do not.

**Not yet unified:** Arranger Mixer still executes its existing FX chain, uses legacy IDs and its separate parameter editor. No claim of one-engine parity. This checkpoint is a preparatory, type-safe catalog step only.
