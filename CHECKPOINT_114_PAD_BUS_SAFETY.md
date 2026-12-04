# Checkpoint 114 — Pad bus capacity guard

The typed drum renderer now explicitly bounds active pad/track bus index insertion by the fixed capacity. The index is already derived from validated track and pad ranges; this additional guard ensures the index list cannot be overrun if that invariant changes.

This checkpoint does **not** connect the live legacy pad insert DSP. That requires extracting the large legacy post-voice effect block into reusable per-pad/per-track state and wiring it into the typed bus callback, followed by regression and target builds. Not ready for device testing.
