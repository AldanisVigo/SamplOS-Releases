# Piano Roll and new-project defaults

The standalone MPC's SEQ button opens Piano Roll. SHIFT + B1 switches to Drum Grid and back. The shifted button legend names the destination. Returning to the editor with SEQ picks Piano Roll again, including from the Arranger or the sequence selector.

New projects start at 90 BPM with 1/16 Time Correct, record quantize, metronome, and count-in enabled. Sequences follow the project tempo until a sequence tempo is assigned. Starting a new project after opening an existing one applies the same defaults as a fresh launch. Saved projects continue to restore their own tempo, grid division, and recording controls.

## Verification

The Linux ARM64 build passed its audio self-test and seven native suites covering Piano Roll pad filtering and navigation, recording quantize and project persistence, Song mode sequence handoffs, MIDI output and sync, external MIDI recording, 16 Levels ratchet recording, and Arranger audio recording. The Python suite ran 404 tests with 7 skips.

## MPC SD installation

Used SSH to install and verify test build `2fbfdc9ba96f` on the MPC Sample SD card. All payload files passed their checksum checks. The root and nested launchers were preserved, and the external VST2 folder remained disabled. The previous build is backed up on the card under `.samplos-before-seq-defaults.ONN3eF/sample-base`.

After the project was saved, SamplOS was restarted from the SD launcher. The running binary matched the installed SHA-256, the app service was active, and its control status reported 90 BPM. Hardware shortcut and recording-default checks are ready for the user.

## Checking the tempo after recovery

On the MPC, the new build initially reported 90 BPM. After the recovery snapshot loaded, Main and the control interface both showed the 130 BPM stored in that snapshot. Recovered sessions restore project settings just like other loaded projects.

To check the defaults on hardware, open Projects with B2 from Main. In Projects, press SHIFT + B2 and follow the prompts to save any current work and create a new project. The Main header then shows the new project's tempo.
