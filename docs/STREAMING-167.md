# Checkpoint 167: independent 32-voice read-ahead scheduler

`src/opensampl/wav_multi_voice_scheduler.h` adds 32 independently requested streaming lanes, two 4096-frame buffers per lane, and one round-robin disk thread. Audio-side `request`, `acquire`, and `release` use atomics only. Each lane caches its own current and following block; leased buffers are never overwritten.

**Not connected to the live legacy mixer.** The source descriptor is currently shared across lanes, so this is one WAV source with 32 independent play positions; multi-file source routing and voice lifecycle integration remain to be implemented. Buffering is approximately 2 MiB per scheduler. This component has no priority-by-deadline logic or underrun recovery beyond a miss; hardware streaming performance is unverified.
