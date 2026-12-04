# Checkpoint 112 — Active pad bus optimization

The typed drum renderer's persistent pad/track bus now maintains a fixed-capacity list of active bus indices. Each audio frame clears and processes only active buses, instead of scanning all 8,192 possible pad/track slots twice. First activation adds an index once; `clearPadBusTails()` and `reset()` deactivate those indices. The list is statically allocated and does not allocate in the audio callback.

Host validation: `g++ -std=c++17 -O2 -I src tests/arrangement_pad_kit_test.cpp` compiled and passed, including tail and clear behavior.

**Not yet implemented:** connecting the typed pad bus to live post-voice pad insert DSP, per-track/pad independent DSP state, tail lifetime/retirement policy, and ARM device build. This checkpoint is not ready for device testing.
