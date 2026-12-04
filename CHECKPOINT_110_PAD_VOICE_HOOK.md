# Checkpoint 110 — Typed pad voice callback

Added an optional real-time-safe function-pointer callback in the typed drum renderer. It receives the destination track ID, original source pad ID, and mutable stereo samples after the renderer's sample EQ/pan and before track bus summation. Non-pad samples skip the callback. No heap allocation or file I/O is introduced by the hook itself; callers must remain audio-thread safe.

This is **not** live pad insert integration. The existing app's post-voice pad insert chain is not yet connected to this hook. Per-voice processing also does not provide independent persistent effect tails; a track/pad keyed bus stage is still needed for that.

Validation: focused C++ arrangement_pad_kit_test passed; pytest: 184 passed, 13 skipped, 565 subtests passed. No device build or hardware test.

Next: design and implement pad/track keyed accumulation with persistent tail processing, then connect the actual pad FX DSP and validate ordering and isolation.
