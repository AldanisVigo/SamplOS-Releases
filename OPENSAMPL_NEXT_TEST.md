# OpenSampl control-shortcut test build (source)

This is a source-only test package, **not** a verified hardware build or SampQOL-parity release.

## Changes
- Tracks SHIFT held/released state on the surface MIDI channel.
- SHIFT + SAMPLE SELECT requests project save without opening the browser.
- SHIFT + minus undoes the most recent **sequencer step velocity edit**; SHIFT + plus redoes it.
- Undo history is limited to 128 changes and covers MIDI step recording and ERASE on the sequence page. It does **not** yet cover chops, sample assignment, mixer parameters, file operations, or other edits.
- SHIFT + pad 1 or 2 opens the existing mixer/mute prototype; SHIFT + pad 4 opens sample edit; SHIFT + pad 5 opens sequence prototype; SHIFT + pad 8 opens system prototype. These are screen-routing tests only, not implementations of all documented SampQOL functionality.
- Shifted navigation pads are consumed instead of sounding a sample. The matching pad release is consumed too.
- Existing PAD BANK button behavior and MIDI mappings are preserved.

## Test on MPC Sample
1. Back up your existing project and SD card. Build and deploy using your existing known-good workflow.
2. Hold SHIFT and press SAMPLE SELECT: the browser should not open; check the save notice.
3. On sequence page, record a pad strike on a step or erase a step, then SHIFT + minus and SHIFT + plus to undo/redo. This applies only to step edits.
4. Hold SHIFT and press pads 1, 2, 4, 5, 8; verify navigation without triggering samples.
5. Release SHIFT and confirm normal pad triggering and PAD BANK still work.

## Validation
Host Python unit tests pass (some tests skip when hardware/build dependencies are absent). No ARM64 compile or physical device test was performed here. If your build fails, share the compiler output before deploying.
