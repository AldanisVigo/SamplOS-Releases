# Checkpoint 81 — 32-track Arranger Mixer (foundation)

This is an incremental development checkpoint, **not** a complete 32-channel DAW mixer.

Implemented:
- Arranger track type storage and track navigation expanded from 8 to 32.
- Typed arrangement publication expanded to 32 tracks; legacy patterns remain the existing eight identities.
- Arranger recording selects a free audio track among 32 tracks.
- Pad Mixer-inspired eight-channel-per-bank Arranger Mixer. From Arranger, SHIFT+MUTE opens it. Wheel selects channel, K1 gain, K2 pan, B2 mute, B3 solo, B1 back.
- Per-track gain, pan, mute, solo on disk-backed Arranger WAV playback. Existing playback still supports only one active WAV clip at a time.
- Project format version 21 stores 32 track designations and Arranger mixer parameters; loading older versions reads eight designations and defaults the remaining tracks.
- INPUT and MASTER positions are visible but not yet routed as dedicated audio channels.

NOT YET IMPLEMENTED:
- Input gain, live input monitoring, microphone FX, wet/dry recording switch.
- Track insert FX or master FX.
- Concurrent mixing of overlapping audio clips and independent meters for MIDI/pattern tracks.
- Complete 32-track hardware build and device playback verification.

Validation: 194 Python tests (181 passed, 13 skipped); four C++ arrangement unit binaries compiled and executed. Full JUCE ARM64 build NOT run in this environment. Please run ./hardware-build-check.sh before device installation. 
