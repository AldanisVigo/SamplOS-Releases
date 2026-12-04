# Checkpoint 109 — Typed drum source-pad identity foundation

Typed drum-kit snapshots now carry the original source pad index (`DrumSample::sourcePad`), rather than losing pad identity when mapping a sample to a (track, pitch) key. The index is -1 for standalone non-pad drum samples. A source pad mapped to multiple tracks/pitches retains its identity.

This is a foundation for post-voice pad FX routing, **not** the actual post-voice pad FX processing. The typed renderer still bypasses the legacy post-voice pad insert loop. Do not claim pad FX parity or deploy for device testing based on this checkpoint.

Validation: C++ arrangement_pad_kit_test passed, including source-pad assertions; pytest 184 passed, 13 skipped, 565 subtests passed. No ARM build or hardware test.

Next: route per-pad voice audio into a pad FX processing stage before track bus summation, with tails and distinct track ownership, then verify parity and device build.
