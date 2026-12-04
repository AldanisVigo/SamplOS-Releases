# Checkpoint 111 — Persistent typed pad/track bus foundation

Added optional `PadBusProcessor` to `DrumRenderer`. Voices with a valid source pad are accumulated into a fixed-size `(track,pad)` bus, then processed once per frame before their results enter the track bus. Active bus keys receive silent input after the voice ends to support persistent FX tails. `clearPadBusTails()` and `reset()` clear active keys. Legacy per-voice callback remains available; the new bus callback is opt-in.

This is **not** a connection to the existing live pad insert DSP. No hardware/device-target build was run. The fixed-size buffers are members, not per-frame allocations. The active-key scan has a predictable upper bound of 8192 slots per frame and should be profiled before hardware deployment.

Validation: focused C++ `arrangement_pad_kit_test` compiled and passed, including post-voice silent-tail callback and explicit tail clear.
