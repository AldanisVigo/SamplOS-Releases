# Track Engine 14 — Audio import coordinator

Added `src/opensampl/arrangement_audio_import.h` and a host regression test.

The control-thread API validates a destination Audio track and clip metadata, loads a WAV through the existing stopped-transport decoder, and creates a clip referencing its asset ID. Invalid requests and failed WAV reads do not create clips.

**Not yet implemented:** MPC Sample file-browser UI wiring, file source-path serialization, live asset handoff, and safe callback stop/restart coordination. The caller must guarantee the device audio callback is stopped, not just that transport playback is paused. This API is not ready for live hardware import. Duplicate IDs are rejected if already referenced by an audio clip; a global asset registry uniqueness check and rollback remain future work.

Tests run: coordinator host C++ regression and three source-layout tests. Full ARM64 build not run.
