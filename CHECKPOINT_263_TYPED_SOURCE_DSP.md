Checkpoint 263: source-scoped typed limiter, auto-pan and EQ6 state.

Added a bounded, preallocated 512-entry hash table keyed by (source pattern, track, pad), containing four insert slots' limiter envelope, pan oscillator phase, EQ6 biquad history, EQ6 coefficients, refresh counter, and last FX type. The typed source-aware callback uses this state for sourceId >= 0; the legacy live pad bus retains the existing state arrays. No allocation or dynamic resizing occurs in the audio callback. When the pool is exhausted, the affected source insert bus is bypassed rather than inheriting another pattern's DSP history.

Remaining: verify ARM64 compilation and hardware playback; time-FX tails and FX routing still need device validation. Source-level regression tests alone cannot establish real-time audio behavior.
