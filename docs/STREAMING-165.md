# Checkpoint 165 — Immutable WAV attack cache

Adds a bounded 8192-frame stereo attack preload to the streaming primitives. The preload occurs on a loader thread; audio-thread reads are bounds-checked, nonblocking and allocation-free. A cache miss must be served by a separately integrated read-ahead worker (not yet connected to the live voice renderer).

This is **not live streaming playback**. The existing full-RAM voice renderer and its polyphony behavior are unchanged. The remaining implementation is multi-sample/multi-voice scheduling, streaming voice position and cache handoff, underrun policy, and hardware validation. Do not deploy as a streaming replacement yet.

Host test: `g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Isrc tests/wav_attack_cache_test.cpp -o /tmp/os165-attack-test && /tmp/os165-attack-test`.
