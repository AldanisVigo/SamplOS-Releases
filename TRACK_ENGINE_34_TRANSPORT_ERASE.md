# Checkpoint 34 — Transport-aware ERASE + Pad

On MAIN with ERASE held and SHIFT released:
- STOPPED: pressing a populated pad opens the existing B1=YES / B2=CANCEL clear-sample confirmation.
- PLAYING: pressing a pad removes that pad's MIDI notes with onsets in the current 1/16-note cell of the running pattern, determined from the audio playhead; it does not unload the sample or open a dialog.
- The pad event is consumed without triggering audio or recording a new note.

The erase operation uses the existing MIDI edit lock, creates an undo checkpoint before modifying notes, and republishes the MIDI snapshot.

The playback erase acts on a pad press (not continuously while held). The 1/16-note erase window is fixed for now; fine-resolution and continuous erase can be added later.

Host regression suite: 102 passed, 13 skipped, 559 subtests passed. ARM64 and hardware behavior not yet verified.
