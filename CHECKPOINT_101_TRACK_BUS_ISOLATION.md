# Checkpoint 101 — Host Arrangement track-bus isolation

The host/offline Arrangement AudioMixer now accumulates native Triad-3, drum pattern, and audio clip samples in separate 64-entry stereo track buses before summing to output. The drum and instrument renderers expose nextBuses() and preserve next() compatibility. Muted voices continue advancing. This is groundwork for per-track insert processing.

Validated locally: arrangement_audio_mixer_test and arrangement_drum_renderer_test compile and pass with g++ -std=c++17.

NOT YET DONE: connect the per-track bus to the live MPC audio callback and per-track insert DSP, and full ARM64 hardware build. Do not deploy as a completed inserts release.
