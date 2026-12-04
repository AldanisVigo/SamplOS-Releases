# Track Engine 13 — Audio Asset Registration

Added `ArrangementTransport::importWavWhileStopped(assetId, path, maxFrames)` to decode WAV files and register them with the arrangement mixer. The source ID must match an audio clip source. Import is rejected while transport playback is active, and decode failures do not replace registered assets.

This is a setup/control-thread API; **the actual device audio callback must be stopped** before calling it, even if transport.isPlaying() is false. Paused transport alone does not establish callback synchronization. Audio assets are not yet hot-swappable during playback. On-device file browser, project-relative path persistence, recording and UI wiring remain pending.
