# Checkpoint 35: continuous transport erase

On the Home page, hold ERASE and a physical pad while the transport plays.
The pad's MIDI notes are erased as the playhead crosses each 1/16-note cell,
including at loop wrap. Holding multiple pads erases all held lanes. The
service thread performs MIDI edits under `editMutex`, never the audio callback.
Release the pad or ERASE to stop erasing. Pad events are consumed, including
note-off after ERASE is released; they do not trigger samples or record notes.
When the transport is stopped, ERASE+pad still opens the B1=YES/B2=CANCEL
clear-sample-assignment dialog. No dialog appears during playback.

Note: the service pass catches up to 256 cells after a delayed poll. ARM64
compilation and MPC Sample hardware behavior remain to be verified.
