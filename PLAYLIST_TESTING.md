# Playlist integration preview — MPC Sample

This build integrates **pattern clips only**. It is an experimental hardware test,
not the complete FL Studio-style audio arranger.

## Controls

- LOOP opens Playlist (formerly Song page).
- Encoder: cursor bar; SHIFT + encoder: track (1–8).
- B1: add a clip referencing the currently active pattern at cursor/track.
- B2: move selected clip to cursor/track.
- B3: duplicate selected clip at cursor.
- SHIFT+B1: delete selected clip.
- SHIFT+B2: shorten selected clip by one bar.
- SHIFT+B3: toggle playlist playback mode (ON/OFF).
- K1: fade-in metadata, K2: fade-out metadata.
- K3: clip length (1–16 bars); SHIFT+K3: looping on/off.
- PLAY: starts from bar 1; STOP: resets.
- KNOB FX > System: choose slot, B1 save, B2 load.

## Current limitations

- Only pattern clips trigger playback. Audio clips are represented by the
  underlying model but cannot yet be placed or played from the screen.
- Pattern fades and clip gain are stored, but do not yet apply to triggered
  MIDI voices. Audio fades/crossfades, waveform editing and mic tracks are
  not integrated.
- No playlist undo/redo or scrolling beyond 8 visible bars; the cursor can
  navigate up to 256 bars and display scrolls with it.
- MIDI timing is synchronized to the existing audio callback tick clock.
- The existing legacy Song Mode data is retained for old projects, but LOOP
  now displays Playlist instead.
- Existing projects without a playlist block remain readable.

## Verification

- Host C++ playlist model test passed.
- 25 targeted Python tests passed.
- Hardware ARM64 compilation and on-device playback **not verified**.

Run `./hardware-build-check.sh` on your Mac before deploying.
