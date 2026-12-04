# OpenSampl Playlist — Core Model (Stage 1)

This release introduces a **standalone, tested C++ playlist data model**, not a working on-device playlist screen or audio arranger yet. Existing Song Mode and audio playback remain unchanged.

`src/opensampl/playlist.h` implements clip IDs, independent tracks (0–63), pattern/audio clip references, timeline movement, trim/extend, slip, duplicate, split, loop source mapping, gain and fade-in/out envelopes with four curves, and versioned serialization. The model uses 1024 ticks per quarter note. Source audio is never modified.

`tests/playlist_model.cpp` exercises operations and serialization. Host test:

```sh
g++ -std=c++17 -Wall -Wextra -Werror tests/playlist_model.cpp -o /tmp/playlist_test && /tmp/playlist_test
```

## Not yet implemented

The model is not yet wired into `OpenSamplApp`, the hardware controls, the 320x240 display, project slot save/load, or the real-time audio scheduler. Fade curves currently return gain values; they are **not** yet applied to audio output. Crossfades, waveform drawing, snapping, undo/redo, MIDI pattern playback from playlist clips, and audio clip playback are future integration work. Do not deploy this expecting a working playlist UI.
