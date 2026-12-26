# Mute individual Arranger clips

The Arranger had a track mute, so clips on the same track could only be
silenced together. Push the encoder to select a pattern or audio clip, then
press MUTE to toggle it. Muted clips are dimmed and marked M when space
allows. With no clip selected, MUTE controls the track.

Clip mute is an undoable edit saved with the project. It preserves the clip's
gain, source, and timeline position. Muting during playback retires the
clip's voices and releases the MIDI notes it owns. The bounce and export
renderers respect the same mute state.

The playlist model regression passed for older files and mute round-tripping
with audio stretch. The ARM64 Arranger regressions passed for overlapping
clips, live audio mute and unmute, outgoing MIDI, undo, and the existing
track explosion workflow. Physical MPC verification remains a follow-up.
