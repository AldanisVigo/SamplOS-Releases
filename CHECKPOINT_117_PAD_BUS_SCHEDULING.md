# Checkpoint 117 — Typed pad-bus scheduling and integration access

- Added `AudioMixer::setDrumPadBusProcessorWhileStopped` to expose the existing DrumRenderer persistent pad/track bus callback.
- Added optional `includeMuted` scheduling mode (default false, preserving other callers). The typed AudioMixer opts in so muted/non-soloed note events reach voice and FX processing before the final mixer gate.
- Added `arrangement_pad_bus_mixer_integration_test.cpp` verifying pad identity, bus processing, silence after callback, and callback execution while muted.
- Host-compiled and passed: arrangement_pad_bus_mixer_integration_test, arrangement_audio_mixer_test, arrangement_drum_renderer_test.

## Still outstanding
- Wire the actual legacy pad insert DSP to the typed pad-bus callback with independent per-(track,pad) state.
- Full suite, ARM cross-build and device testing have not been performed.
