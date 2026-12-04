# Checkpoint 116 — Pad/track FX bus isolation regression

Added `tests/arrangement_pad_bus_isolation_test.cpp` to verify that the same source pad mapped to two distinct typed drum tracks retains separate pad/track bus processing, receives independent tail callbacks, and does not leak output into the other track. The test also checks that reset clears tail processing.

Validation: focused C++ isolation test and existing C++ pad-kit test compiled and passed on host.

Not yet implemented: connecting the pad bus callback to the live legacy pad insert DSP. The current legacy pad DSP is implemented inside the legacy sample rendering path in `opensampl_app.cpp`, and its per-pad state is not yet independently keyed by typed track and pad. Full regression suite, ARM target build, and hardware test have not been performed for this checkpoint.
