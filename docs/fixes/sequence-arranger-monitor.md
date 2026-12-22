# Sequence audition with Arranger backing

Piano Roll and Drum Grid intentionally used sequence-only playback, which made it difficult to audition edits against the rest of the song.

SHIFT + PLAY now toggles the grid's listening mode while leaving the sequence editor and its recording destination intact. Combined audition plays the selected sequence's loop and the other Arranger pattern and audio clips on the same project-tempo clock. It skips placed copies of the selected sequence to avoid doubling. PLAY starts from the Arranger cursor or active loop when combined is selected. The mode can be changed while transport is running, and the grid displays the current listening mode. The sequence's stored tempo remains available for solo audition.

The mode defaults to sequence only, and is a session preference. Arranger routing, mute/solo, mixer automation and clip envelopes apply to the backing. Recording from the grid still edits the selected sequence.

## Verification

The ARM64 `build/sequence-arranger-monitor` hardware-event regression passed. It checks both modes with simultaneous pattern and audio clips, duplicate source suppression, tempo, transport continuity, and the grid's recording destination. The Song sequence handoff and 16 Levels recording regression fixtures also passed. Physical MPC listening remains to be checked.
