# Checkpoint 193 — shared Gate and DeEsser kernels

- Added shared_fx_dynamics.h with allocation-free stereo-linked Gate and DeEsser functions.
- Arranger insert chain calls the shared functions, retaining its previous detector/envelope state and numerical behavior.
- Appended Gate (ID 16) and DeEsser (ID 17) to the canonical catalog without changing existing Pad Mixer IDs.
- Legacy arranger ID translation now maps Gate/DeEsser to those canonical IDs.
- **Not yet done:** Pad Mixer processing and parameter UI wiring for the new IDs, unified FX editor, or hardware verification.
