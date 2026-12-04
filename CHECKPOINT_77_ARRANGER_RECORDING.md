# Checkpoint 77 — Arranger capture foundation

- In Arranger, SAMPLE RECORD opens a blocking headphone warning. B1/Wheel confirms; B2/STOP cancels.
- Confirming selects the current audio track, an existing audio track, or an empty track converted to audio. If all tracks are occupied by non-audio clips, the operation is rejected.
- Input capture begins after the existing four-beat count-in if enabled, using the existing input callback. Count-in is excluded from the WAV.
- SAMPLE RECORD again or STOP ends the take. WAV is saved to `/media/OpenSamplOS/OpenSampl/Recordings`, and an audio clip is inserted at the selected arranger cursor with the recorded duration. No existing clips are deleted.
- This checkpoint still uses the existing **30-second in-memory capture limit**. Long-form disk streaming is NOT implemented.
- Audio clip metadata is published to the typed arrangement bridge, but legacy arranger playback does not render audio clips. Audio playback requires typed arrangement activation/verification; do not claim end-to-end multitrack audio playback until tested.
- ARM64 compilation and device validation are outstanding.
