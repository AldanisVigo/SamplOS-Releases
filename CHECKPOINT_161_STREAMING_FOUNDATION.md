# Checkpoint 161 — WAV streaming foundation (phase 1)

Implemented:
- Store source WAV data offset, byte count, encoding, channel count, bit depth, block alignment and sample rate independently of decoded stereo data.
- Read WAV PCM in bounded 4096-frame chunks instead of allocating a second full-size encoded PCM buffer. Existing PCM/float decoding and output normalization are preserved.
- No disk reads, allocations, or locks were added to the audio callback.

Not implemented yet:
- Background read-ahead worker, ring buffers, preloaded attacks, underrun telemetry, streaming voice renderer, or 32-voice scheduling policy.
- The existing full decoded stereo buffer remains in RAM; this checkpoint is **not** disk streaming.

Validation: Python test suite 240 tests, 227 passed, 13 skipped. ARM64 hardware build cannot run here because Docker Desktop is unavailable. Run `./hardware-build-check.sh` on Mac before deployment. The WAV parser/decoder refactor requires on-device playback regression testing, especially 16/24/32-bit PCM and float WAVs.
