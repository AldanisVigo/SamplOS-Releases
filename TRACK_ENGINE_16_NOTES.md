# Track Engine 16 — Audio asset preflight

Adds `prepareArrangementAudioWhileStopped()` to validate and decode all distinct WAV sources referenced by typed Audio clips before registering them with the arrangement mixer. Duplicate clip references are decoded once. Failed preflight does not register a partial batch. Per-asset and total decoded-frame budgets prevent unbounded audio memory consumption.

**Important:** This is a control-thread preflight API, not activation of the production audio callback. The device callback MUST be stopped before invoking it; `transport.isPlaying() == false` alone is insufficient. It does not connect the legacy playlist clips to the typed arrangement or implement audio recording. Full ARM64 build and device testing are outstanding.
