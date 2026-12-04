# Triad-3 implementation status — foundation build

## Implemented and host-tested
- Native three-oscillator voice engine, eight-voice limit, note on/off and deterministic voice stealing.
- Sine, triangle, band-limited saw and pulse oscillator waveforms; octave/semitone/detune, pulse width, levels.
- Amp and filter ADSR envelopes, three basic LFO sources and modulation of filter cutoff.
- Resonant low-pass state-variable filter, soft-clipped mono output, audio activity reading.
- Standalone C++17 smoke test (tests/triad3_smoke.cpp), compiled and passed on host.

## NOT yet implemented
- Engine is not yet connected to the existing OpenSampl audio callback, MIDI/playlist tracks or controls.
- No on-device OSC/FILTER/ENV/LFO/MOD/FX/PRESETS UI pages yet.
- No CLAP plugin hosting, preset persistence, FX rack, modulation matrix, or polyphonic performance profiling.
- Not ARM64 compiled or tested on MPC Sample hardware.

## Next integration tasks
1. Add an instrument track type and note-event dispatch to the playlist scheduler; define audio-thread ownership.
2. Wire Triad-3 to that track and render its audio into the existing mixer.
3. Build dedicated 320x240 premium synth pages with hardware navigation and parameter binding.
4. Add preset persistence, more modulation routing, onboard FX, and device performance tests.

This archive includes the latest EQ6/compressor source as its base, unchanged except for the added Triad-3 engine/test and this status file.
