# Typed arrangement drum renderer milestone

Added `arrangement_drum_renderer.h` and integrated it into the offline `AudioMixer` alongside Triad-3 and audio clips. Drum patterns now trigger sample voices by `(trackId, MIDI pitch)` using preloaded stereo PCM. Includes 32-voice stealing, velocity, track pan/gain, mute/solo, sample-rate conversion (linear interpolation), and reset. `tests/arrangement_drum_renderer_test.cpp` validates audio output and mute. All five arrangement host tests compile and pass on the development host.

**Not finished / not device-tested:** The new mixer is still not wired to OpenSampl's production audio callback or legacy pad/sample bank. Drum samples must be assigned by the caller. No realtime-safety proof, no typed playlist editing UI, no full project persistence, no CLAP hosting, and no ARM64 or hardware validation. Do not use this ZIP as a ready-to-install firmware update. Existing playback source remains unchanged.
