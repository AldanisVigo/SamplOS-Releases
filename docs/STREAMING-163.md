# Checkpoint 163 — Background WAV read-ahead worker

Adds `src/opensampl/wav_read_ahead_worker.h`, a standalone background-thread read-ahead component built on the Checkpoint 162 WAV reader.

- Fixed three-slot, 4096-frame-per-slot stereo decoded buffer cache (96 KiB total), with explicit consumer leases.
- Worker reads requested block and the following block; the real-time caller requests and acquires/relinquishes data through atomics only.
- Cache publication uses release/acquire ordering; a leased slot cannot be overwritten by the worker.
- Read misses increment an underrun counter. The caller must handle misses; it must not wait for disk.
- The worker uses disk I/O and sleeps, so **never invoke its worker operations on the audio thread**.
- The existing RAM sampler is unchanged. This checkpoint does **not** enable live streaming or a 32-voice cap. The class currently serves one WAV descriptor; integrating multiple samples and voice scheduling requires further work.

Host test:
`g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread tests/wav_read_ahead_worker_test.cpp -o /tmp/os163-test && /tmp/os163-test`

Safety gate: do not deploy as a streaming replacement until voice-renderer integration, sample-attack preload, multi-sample worker scheduling, underrun recovery, and device testing are complete.
