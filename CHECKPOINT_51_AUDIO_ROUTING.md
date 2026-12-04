# Checkpoint 51 — 16 Levels direct-voice routing candidate

Hardware report: assigned sample plays normally from Main, but all seven 16 Levels modes were silent.

Change: the first scheduled hit of each 16 Levels gesture now uses the same direct sample voice index as a normal Main pad, while additional simultaneous/scheduled hits use the polyphonic voice pool. The direct voice retains its pitch, sequenced gate bypass, and MIDI duration. Recording events still use the source sample's lane and pitch offset.

This is a targeted hardware test candidate, not a confirmed root-cause fix. The C++ audio path cannot be listened to in this environment. Test Pitch first, then Chords (polyphony), Ratchet, Patterns and Piano Roll playback. If still silent, investigate whether the 16 Levels gesture serial reaches the audio callback and whether typed arrangement mode owns audio output.
