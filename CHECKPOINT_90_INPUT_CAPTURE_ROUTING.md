# Checkpoint 90 — input capture routing verification

- Extracted the actual audio callback's per-frame input FX and dry/wet PCM selection into `src/opensampl/arranger_input_capture.h`, used by the live callback.
- The same processed frame is sent to monitor and (when selected) the streaming Arranger WAV capture; dry mode retains the raw ADC >>16 PCM path.
- Added compiled C++ integration test of dry, wet, bypass, zero input gain, and 256 stereo PCM frames written to disk.
- Updated source contract tests to assert the shared capture helper rather than an obsolete inline expression.

Validation: 197 Python tests, 184 passed, 13 skipped, 0 failed. C++ capture routing integration PASS; C++ DSP integration PASS. ZIP integrity verified.

Limits: the C++ test validates PCM payload writing, not the device's live ALSA capture or complete WAV container writer. ARM64 build not run (Docker unavailable). Do not deploy before a successful `./hardware-build-check.sh` on the development Mac and device smoke test.
