# Checkpoint 33 — Main-screen pad clearing

On MAIN, hold ERASE and press a populated pad to open a confirmation dialog. B1 clears its sample assignment; B2 cancels. Neither action deletes the source WAV. Shift+Erase pad-copy is retained. Dialog pad events are consumed without playback or MIDI recording. Clearing a pad publishes the typed drum-kit snapshot and requests legacy voice shutdown on the audio thread.

Validation: `python3 -m pytest -q tests` => 102 passed, 13 skipped, 559 subtests passed. ARM64 compilation and device testing pending.

Project manager and `.osampl` conversion are separate pending work; not included in this checkpoint.
