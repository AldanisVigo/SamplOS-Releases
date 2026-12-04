# Checkpoint 162 — bounded WAV disk reader (not yet live streaming)

This checkpoint introduces `src/opensampl/wav_stream_reader.h`, a reusable, background-thread-only random-access WAV PCM decoder. It accepts the source descriptor already recorded by the existing WAV loader and reads only requested frame ranges into interleaved stereo floating point. It handles PCM 16/24/32-bit, IEEE float32, mono/stereo, finite-value sanitation, chunked reads and range validation. The component does not touch the audio callback.

## Status and safety

- Implemented and host-tested: bounded chunk decoding from an existing WAV data chunk, including seeking and invalid-range rejection.
- Not yet implemented: worker scheduling, fixed-size per-voice ring buffers, lock-free cache publication, preloaded attack switching, playback integration, underrun telemetry, or 32-voice arbitration.
- Existing RAM playback remains unchanged; this checkpoint is safe to compare against 161 but **does not reduce sample RAM consumption**.
- The new helper must only be called from a non-realtime loader/worker thread; `readFrames` opens files and resizes vectors.

## Host check

`g++ -std=c++17 -O2 -Wall -Wextra -Werror tests/wav_stream_reader_test.cpp -o /tmp/os-stream-test && /tmp/os-stream-test`

## Next integration gate

Introduce a dedicated streaming worker and fixed-size per-sample read-ahead blocks, publish ready blocks without locks on the audio callback, and add deterministic underrun tests before switching long samples to disk-backed playback. Avoid enabling a hard 32-voice cap until voice stealing and chord sustain have been tested on device.
