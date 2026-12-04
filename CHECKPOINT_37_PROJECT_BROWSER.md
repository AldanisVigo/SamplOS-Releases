# Checkpoint 37 — Named project browser (source checkpoint)

The KNOB FX / SETTINGS page now displays folders and `.osampl` / legacy `.osproj` project files from the SD card. Wheel scrolls, wheel push enters folders, B1 goes back, B2 enters or loads, and B3 opens the project-name editor. In the editor, wheel changes the selected character, wheel push moves to the next character, B1 saves, B2 cancels. A new name is never silently overwritten; duplicates get numeric suffixes.

Existing `.osproj` projects can be selected and loaded, then a separate `.osampl` copy is saved without modifying the legacy file. The working Checkpoint 36 project parser and sample restoration are retained.

Pad preview uses a **companion WAV** with the same base filename in the same folder, e.g. `Beat.osampl` and `Beat.wav`. K3 adjusts preview volume. **Automatic rendering/recording of a project mix preview is NOT implemented yet.** If the companion WAV is absent, pad preview is unavailable. Project files do not contain audio preview data.

This source checkpoint has not been compiled for ARM64 or tested on MPC Sample hardware. The existing `tests/test_project_slots.py` tests intentionally assert the removed eight-slot UI and are obsolete; they should be replaced with new project-browser behavior tests. Run `./hardware-build-check.sh` on the Mac before deployment.
