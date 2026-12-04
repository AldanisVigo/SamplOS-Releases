# Track Engine 12 — WAV asset decoder

Added `src/opensampl/arrangement_wav_loader.h` with control-thread-only RIFF/WAVE decoding to the existing `AudioAsset` format. Supports PCM 16/24/32 and IEEE float32, mono/stereo, with size and format validation. No file I/O should be performed on the audio callback.

Tested locally: `g++ -std=c++17 -Isrc tests/arrangement_wav_loader_test.cpp -o /tmp/opensampl_wav_test && /tmp/opensampl_wav_test`; `python3 -m unittest tests.test_layout -q` (3 tests).

Not implemented: UI import controls, asset lifetime/registration in live callback, recording, or full ARM64 build validation.
