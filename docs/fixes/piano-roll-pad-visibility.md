# Piano Roll pad visibility and editing

Notes at the same pitch and time could cover each other in the Piano Roll. Cursor selection and Cut could target a different pad's note when several notes overlapped.

## Controls

Open **SHIFT + PAD FX** in Piano Roll. Tap pads to choose which to show, or hold **SHIFT** and tap a pad to isolate it. **PAD BANK** browses all eight banks. **B3** or encoder push applies, **B2** shows every pad, and **B1** cancels. Labels and colours identify the pads, and notes at the same pitch have separate strips. The last chosen pad is the draw target. Tapping a shown pad in the roll changes the target used when notes overlap.

## Scope

The view applies to note drawing, cursor hits, range and box selection, selection-based tools, and tools that also work without a note selection, such as Humanize and Velocity. With one pad shown, Paste writes to that pad. With several pads shown, Paste keeps the clipboard's shown pad assignments. Hidden notes still play. Drum Grid uses its own unfiltered view. The filter is session state and resets when a project is opened or created.

## Verification

The ARM64 regression opens the picker through the surface controls and renders notes that share a pitch and onset. It verifies that a single pad hides the other notes and two pads render separately. It also covers selection across banks, Cut, Draw, Paste, Erase, returning to the Drum Grid, and restoring the all-pads view. The Song Mode handoff regression and stripped application self-test passed. The full suite finished with 397 passed and 7 skipped. The test build at `abacb9f` booted from the SD card on MPC Sample firmware 1.4.0.8. SSH verification matched the running binary hash and confirmed the same responsive process after 49 seconds. The previous Song Mode build is backed up on the card and the known VST2 boot workaround remains in effect. On-device testing of the Piano Roll controls is pending.
