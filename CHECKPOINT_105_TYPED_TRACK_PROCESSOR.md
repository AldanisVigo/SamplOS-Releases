# Checkpoint 105 — Typed mixer pre-gate track processor hook

The typed arrangement `AudioMixer` now exposes `setTrackProcessorWhileStopped(callback, context)`. The callback receives a track ID and mutable stereo samples after typed instrument, drum and audio clip buses are assembled, before final mute/solo gating. It runs once per valid non-automation track per output sample, including silent and muted tracks, so an eventual stateful insert chain can process tails. Install or change it only while audio is stopped; callbacks must be real-time safe and must not allocate.

Typed audio clips no longer skip bus accumulation when muted; their output is gated after the processor. Invalid track IDs are rejected before indexing the 64-element gain array. The typed mixer test now checks callback invocation and muted-output behavior. Host Python suite: 197 tests passed, 13 skipped; focused C++ mixer test passed.

**Not yet done:** live OpenSampl insert DSP callback wiring, pad post-voice FX parity, ARM64/device build, physical controls or listening test. Typed synth/drum renderers still apply their own audible checks upstream, so muted typed instrument/drum tracks do not yet feed pre-gate processors. This is not complete typed-track FX parity.
