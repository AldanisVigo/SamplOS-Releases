# OpenSampl pre-release v7 — A–H banks

- Eight banks A–H, 16 physical pads per bank (128 logical pads).
- All 128 slots participate in sample assignment, chopping, playback, lights, mixing, and 8-pattern sequencing.
- `os-bank A` through `os-bank H` and Pads-page wheel cycling across eight banks.
- Project format **7 only**. Previous OpenSampl project versions are intentionally unsupported because no user projects exist.
- Each project stores 128 pad configurations and 8 × 128 × 16 velocity steps.
- Existing WAV samples are decoded in full when assigned; eight banks do **not** imply safe memory usage for 128 long samples. Streaming/cache and hardware RAM validation remain priorities.
- C++ cross-compilation and MPC hardware behavior have not been verified in this environment.
