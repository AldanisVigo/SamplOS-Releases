# Checkpoint 82 — Arranger Input Monitor / Master Foundation

- Mixer channel 33 (IN): K1 input monitoring gain 0–2, K2 pan -1..+1, B2 mute, B3 toggle live input monitoring.
- Mixer channel 34 (MST): K1 master level 0–2, applied before the existing global master output.
- Live input monitoring is OFF by default to avoid speaker feedback. Recorded WAV capture is dry, independent of monitoring.
- Input meter reads monitored audio, not raw input when monitoring is off.
- No insert FX on Input or Master yet; no independent audio routing for simultaneous overlapping WAV clips yet.
- Hardware ARM64 compilation and MPC Sample playback not verified here. Run ./hardware-build-check.sh before deployment.
