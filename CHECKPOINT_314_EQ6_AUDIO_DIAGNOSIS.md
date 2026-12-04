# Checkpoint 314 — Arranger EQ6 audio diagnosis

Confirmed by compiling and executing `tests/arranger_eq6_audio_regression_314.cpp` on the host:
- 1 kHz signal with EQ6 band 1 set to -18 dB at 1 kHz yielded output/input RMS amplitude ratio 0.1259.
- The standalone Arranger EQ6 biquad DSP is functional.
- The source contains a typed Arranger track postprocessor calling arrangerChannelFx[trackId].process and an audio-thread snapshot plus coefficient update.
- This does NOT prove that a particular hardware clip reaches the typed track postprocessor or that hardware editor changes update the selected slot.

Next verification on device: track number, selected insert slot, slot type, bypass, wet mix, editor parameter gain, and whether the actual audio callback passes through the corresponding track chain. Compare dry/bypassed and EQ6-active output at the same frequency.

No speculative audio routing changes made. Preserve existing pad FX, arranger loop controls, and clip editing.
