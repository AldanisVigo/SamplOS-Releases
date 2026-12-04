# Checkpoint 184 — Pad compressor and limiter shared dispatch

Pad voice Compressor and pad bus Limiter now use `opensampl_fx::processShared`, already called by the arranger equivalents. Envelope state is copied back to the existing per-voice/per-pad storage; compressor gain-reduction telemetry is returned by `ProcessorState::reductionDb` so existing meters remain populated. This avoids introducing allocations into the audio callback.

This is an incremental migration, NOT complete FX unification. EQ, delay, reverb, editors, catalogs, and other DSP paths still need consolidation. Host tests are not hardware/ARM64 validation.
