# SamplOS changelog

## v0.1.0-beta.157-instruments.35

- **Manual attribution addresses.** The Plugin Manager and Credits and attribution pages now show `Sample Mods (https://samplemods.com)` and `CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/)` next to their links.

## v0.1.0-beta.157-instruments.34

- **Arranger clip notes.** Short and first notes near the clip edge are now drawn at every zoom level.
- **Safer project saves.** Card saves now verify the remote size and project header, and stop an empty project from replacing the card copy.
- **Desktop Studio recovery.** SamplOS Studio saves a recovery snapshot at quit and every 10 seconds while there are unsaved edits. Card sync keeps newer Mac projects and keeps replaced copies in `SamplOS/Recovery/Previous/`.
- **Studio Controller.** Held pads stay pressed across pressure messages, and Note Repeat is available from the desktop app with the `N` key.

## v0.1.0-beta.157-instruments.33

- **Tab cycling.** Press Minus or Plus from Main to slide between the seven tabs while the header stays fixed. Double-tap SHIFT after editing to resume cycling from the current tab.
- **Insert previews.** The insert picker shows interface previews for built-in and compatible installed effects.
- **Feature index and user manual.** Added a feature-by-feature index to the manual, refreshed illustrations from the current renderer, documented overlooked workflows and compatibility limits, and improved formatting in the browser and on-device editions.
- **Shifted Sample Edit shortcuts.** Hold SHIFT after opening Sample Edit with SHIFT + CHOP. Pads 2–5 open Layers, Mute Targets, Link To and Mute Group. Pad 1 opens the per-pad LFO.
- **Display readability.** Clearer page tabs, larger Browser and Projects filenames, a selection-aware filename scroll, a brighter Main waveform, larger bar labels, and distinct Arranger playback and edit cursors.
- **Display redraws.** Reuse the Main waveform and tab strip between frames. Read transport progress from the published timeline end, including nonzero loop starts.
- **Arranger and project responsiveness.** Reduced repeated work in transport updates, waveform and automation drawing, MIDI event lookup and PCM publication. Larger projects reuse repeated sample loads and use indexed clip playback.
- **Browser and playback.** Improved pad and project auditions, folder navigation and background waveform preview loading. Reduced WAV decoding work on large projects.
- **Pad Layers labels.** The level range now uses a plain hyphen so the complete 0–200% legend renders on the hardware font.

## v0.1.0-beta.157-instruments.31

- **Plugin Manager.** Browse Sample Mods, inspect artwork and supported destinations, and download compatible releases directly to the SD card using shared USB internet.
- **Community plug-ins.** Use compatible bundles in live Knob FX or mixer inserts, route supported effects to pads, and load native SDK instruments from the instrument browser.
- **Arrangement edits.** Explode drum tracks by pad, show child clip activity in collapsed folders, and nudge or erase selected clips together.
- **Live Knob FX.** Assigned effects remain audible after closing the panel. Recorded Arranger clips still control their assigned knobs during playback.
- **Built-in effect parameters.** Select a knob and press B2 Params to edit controls such as delay time, reverb decay, or Soft Clipper ceiling and output. B3 Defaults resets the selected effect. Save the project to keep the edits.
- **Flatten Pad.** Bake the pad’s live Knob FX and effect tails into its new WAV. Flatten removes the pad from the affected knobs. Master assignments switch to all 127 other pads. Undo and redo restore the WAV assignment and routes together.
- **Knob FX routing and takes.** Assign effects to multiple pads across banks. Select and move recorded Knob FX clips directly in Arranger.
- **Browser and Arranger.** Folder scans run in the background, long WAVs can stream from disk, and large arrangements open and draw more responsively.

## v0.1.0-beta.157-instruments.29

- **MP3 samples.** Search and preview WAV and MP3 files, load MP3s onto pads, and import them into Arranger. MP3s up to fifteen minutes are supported.
- **Knob FX recording.** Takes capture the initial assigned effects and amounts from bar 1 beat 1.
- **Explode drum clips.** In Arranger, select a drum clip, press SHIFT + Pad 13, then B3 to create an independent clip per pad in a collapsible folder. Press B2 to collapse or expand it.
- **Sequence audition.** Press SHIFT + PLAY in Piano Roll or Drum Grid to switch between the current sequence alone and the sequence with the Arranger at project tempo.
- **Pad Mixer.** Mix all eight pad banks (A–H), with eight insert slots per pad and the built-in Arranger Mixer effects available on every pad.
- **Expansion search.** SamplOS stores expansion and sample search catalogs on the SD card so subsequent searches can reuse indexed pack, program and sample information.
- **Project previews.** Automatic project previews start off. Enable them with K1 or audition the selected project manually with a pad.
- **On-board manual.** The offline illustrated guide covers the new features and their hardware shortcuts.

## v0.1.0-beta.157-instruments.28

- **Stems and SmartKit.** The installer ZIP includes the worker and all four stem models. Extract the ZIP and copy the `autorun` and `SamplOS` folders to the SD card root. Merge `SamplOS` with the existing folder when updating to preserve projects and recordings.
- **On-board manual.** Press SHIFT + Pad 8 to open Settings, then choose User Manual. The illustrated guide works offline and covers bundled Stems and SmartKit, fractional BPM, and the Piano Roll pad filter and colors.

## v0.1.0-beta.157-instruments.27

- **Fractional BPM.** Project Timing and Sequence Timing have separate whole-BPM and hundredths fields. Use the encoder to enter values such as 90.03 BPM.
- **Piano Roll.** SEQ opens Piano Roll and SHIFT + B1 switches to Drum Grid. In Piano Roll, SHIFT + PAD FX opens the picker. Filter one or more pads and use the matching colors on notes, pad tiles, and MPC pad lights.
- **New-project defaults.** New projects start at 90 BPM with 1/16 Time Correct, record quantize, metronome, and count-in enabled. Saved and recovered projects restore their own settings.
- **Song mode.** Improved note handoffs when moving between sequences.

## v0.1.0-beta.157-instruments.26

- **Live pad erase.** While a sequence plays on Main, hold ERASE and a pad. SamplOS removes that pad’s hits as the playhead reaches them and stops when you release either control.
- **Sample Edit and Trim.** Start and End show exact frames and times, and the waveform shades audio outside the playable range. Turn K1 or K3 to move a marker, hold SHIFT for single-frame movement, and press SHIFT + B3 to crop.
- **Pad Tune and Chop.** Tune opened from the tool grid edits the pad. B3 renders pitch and SHIFT + B3 analyzes key and BPM. Chop keeps the source waveform in view, merges the selected edge, and explains common assignment failures.
- **Background sample edits.** Crop, Normalize, Bit Reduce, and Channels write new WAVs in the background. A finished edit checks its original target before applying.
- **Audio performance and recovery.** Reduced processing overhead for stereo USB and Arranger playback. Improved recovery from interrupted audio transfers and fixed bugs in recording, slice playback, and stereo echo.

## v0.1.0-beta.157-instruments.25

- **USB MIDI and DAW sync.** Play and record notes or chords from a computer over USB-C. Follow the DAW’s MIDI clock and transport, or send sequenced notes to USB-C or TRS MIDI Out.
- **Live MIDI Out.** Play DAW instruments from the pads and 16 Levels, including chords, progressions, ratchets, and arpeggios. Pitch mode follows the selected octave, key, and scale.
- **Arranger MIDI output.** Set a destination and channel per track. Explicitly routed tracks play together as the transport runs. Choose local playback, external playback, or both.
- **Arranger MIDI input.** Give each sequence track its own input port and channel, turn monitoring on or off, and arm multiple tracks for the same take. Recording follows the armed tracks as you move the cursor.
- **MIDI Settings.** Expand MIDI in Settings with B2 or an encoder press to find Clock In, Out, Out Channel, and Live MIDI Out together.
- **Live MIDI sample playback.** Incoming notes use a short fade on abrupt sample starts to reduce clicks.

## v0.1.0-beta.157-instruments.24

- **Copy Automation.** In the Arranger, press B3 to copy a clip or a multi-clip selection. When the clips overlap mixer or insert automation on their tracks, choose which lanes to copy. The footer shows B3 Copy while a clip and an automation lane are selected.
- **Triplet Record Quantize.** In the Sequencer, B3 cycles through straight and triplet divisions. Triplets are marked T, from 1/4T through 1/128T. Projects saved with a triplet division require this release or later.
- **Ratchet recording.** Opening 16 Levels from Main keeps rolls on the selected sequence and source pad when you arm recording, even in a project with an Arranger timeline.
- **Pad and audition playback.** Sample starts and retriggers use a short smoothing ramp to reduce clicks and pops.

## v0.1.0-beta.157-instruments.23

- **Chop and Tune.** Chop follows the tapped pad in the selected sequence. Manual markers and unrecorded slice tuning save with the project. Retuning a recorded slice updates matching hits. Marker gestures can be undone in one step.
- **Arranger time edits.** Ripple Insert and Ripple Delete add or remove bars across all tracks. Duplicate and Insert and Move Section share the same range editor.
- **Playback pad lights.** Main and the sequence grid show hits from the selected sequence. Arranger shows hits from every playing sequence.
- **User manual.** Added clearer AI sample generation setup and a Match Samples walkthrough. Updated recording instructions for the USB-C computer connection, rear inputs and built-in mic.

## v0.1.0-beta.157-instruments.22

- **Clearer setup.** Separate steps cover fresh cards, updates, firmware 1.4.0.8, and SampleBoot. Cards the MPC already reads can keep their current format and volume name.
- **SamplOS data folder.** New installs use `SamplOS` for projects, recordings, sample edits, and optional audio packs. On launch, existing data moves to the new folder name only when it is available. Existing project references still resolve. If both folders already exist, both are preserved.

## v0.1.0-beta.157-instruments.21

- **Arranger Multi Copy.** Press SHIFT + PAD BANK to select several audio and pattern clips. B3 copies the group with its track placement and spacing intact. Occupied destinations cancel the copy, and one undo removes the whole group.
- **Aligned track export.** In Arranger, press SHIFT + B3 and choose Aligned Tracks. Track WAVs include inserts and automation. Shared effects returns and a stereo reference mix are included, with every file starting at bar 1.
- **Collect All and Save.** In Projects, press SHIFT + B1 to collect the editable project and its referenced samples, recordings, and imported keygroups into one folder you can move between cards.
- **Project recovery.** SamplOS periodically saves a separate recovery snapshot while transport is stopped. At launch, Recover opens the snapshot as an unsaved project, and Discard clears it.
- **Per-pad Sample Edit LFO.** Hold SHIFT in the Sample Edit grid and tap Pad 1. Each pad has its own LFO, with sine, triangle, and square shapes, pitch, level, pan, and cutoff targets, Hz or tempo-synced rates, and retrigger or free-running phase.
- **Flatten Pad.** Print trim, pitch, varispeed, reverse, fades, gain, pan, envelope, EQ, and LFO into a new WAV. Baked controls reset to neutral so another layer of processing can be added.
- **Chop and timing fixes.** The last Manual Chop slice keeps its Tune pitch when you return to Chop or resume adding markers. Sample pitch edits also follow through to sequence playback. The Arranger click follows the playing pattern clip’s time signature.
- **Plug-in editor artwork.** Plug-in editors can display packaged raster artwork, including updated Channel Strip skins when the plug-in is installed.

## v0.1.0-beta.157-instruments.20.chopsave

- Manual Chop saves the complete marker set for each sequence and source pad, including moved markers and slices never used in recorded notes.
- Cleared marker sets stay cleared after you save and reopen. Older projects can restore the slices their recorded notes use, and those notes keep their original playback ranges.
- Assigned slice pads still open Trim after reopening a saved project. Projects saved with the new workspace format require this version or later.

## v0.1.0-beta.157-instruments.20.chopfix

- In zoomed Manual Chop, turn the encoder to select a field and push and turn to pan. Zoom stays anchored while the playhead moves.
- Pressing CHOP in the Chop editor preserves its workspace. On a newly assigned slice, CHOP opens Trim so the slice stays intact.
- Saves keep region counts and marker tables consistent, and existing projects with this mismatch can reopen using their valid regions.

## v0.1.0-beta.157-instruments.20.sampleboot

- SamplOS uses the SD card it boots from, regardless of volume name. Install it directly or launch it from SampleBoot on a shared card. Projects saved under the old card label still resolve their SD samples.

## v0.1.0-beta.157-instruments.20.manual

- Added step-by-step setup for the built-in mic, rear mono and stereo inputs, USB-C audio from a computer, and USB audio interfaces. Covers monitoring, wet and dry capture, and recording to pads or the Arranger.
- Added an Arranger walkthrough from the first beat to a finished mix, including MIDI and audio takes, clip editing, playback and export.
- Added a dedicated MPC Expansions and Keygroups chapter covering SD card setup, kit audition, program loading, layers and keygroup envelopes.
- Expanded the mixer and insert FX guides with signal flow, track routing, sends, effect selection, insert order, Mix and bypass.

## v0.1.0-beta.157-instruments.20

- Load MPC Keygroup (.xpm) instruments from the SD card or MPC Expansions and find them by name in Browser search. Keygroups use the exported note and velocity ranges, tuning, envelopes, and forward loops with crossfades.
- Keygroup chords and progressions release on pad-up. Sample Edit → Envelope starts with the imported settings and applies your edits across 16 Levels.
- Start an Arranger recording on a Mix or Audio track from the stopped transport. After the headphones prompt, press SAMPLE REC again or B3 to start immediately, or after four clicks with Count-In on.
- Pitch Correct shows the selected key and scale, with stable knob response and room for long scale names. Press B2 Auto Key to detect the key from recent playback.
- Sample, keygroup, and expansion searches share an inline cursor and the same blue and green pad lights. Other keypad editors use the same cursor and pad colors.

## v0.1.0-beta.157-instruments.19

- Added per-pad Glide for 808 slides. In Sample Edit → Pad, hold SHIFT and turn K3 to set the glide time from Off to 500 ms. Tap different notes in 16 Levels Pitch or Scales to slide from the previous pitch, even after releasing the first pad.
- Pads flash when notes play on Main and in the Arranger. Set each pad's color with K3 on the Pad tab.
- In Chop, press SHIFT + ERASE to toggle zero-crossing snap for markers and reduce clicks at slice boundaries.
- Browse MPC Expansions on the card with artwork and kit previews. Audition kit sounds on the pads before loading and open imported layers with SHIFT + B3 on the Pad tab. Improved WAV lookup for third-party kits, including filenames with extra spaces and longer WAVs.
- Press SHIFT + B1 in the sample browser to enter a keyword with the pads. Press SHIFT + B3 to match the results to the project's key and tempo. Moving through WAV results previews the highlighted sound.

## v0.1.0-beta.157-instruments.18

- The firmware 1.4 USB Network Remote viewer uses the browser window and has a dedicated Full screen action.
- The viewer draws the native 320 × 240 feed directly at the display's physical pixel size with smoothing disabled.
- The manual covers fullscreen, its black borders, and how to avoid disconnects caused by duplicate viewer tabs.

## v0.1.0-beta.157-instruments.17

- Built-in mic pad takes automatically trim 40 ms after a start-pad tap and 30 ms before a stop-pad tap, with short fades at those edges.
- Built-in mic monitoring is off by default for pad sampling. Enable it manually on the Arranger Mixer’s IN channel.
- SHIFT + SAMPLE opens the IN source picker. SHIFT + CHOP opens the Sample Edit tool grid.
- Start with the encoder and finish with STOP or the encoder to capture the full take without pad-triggered trimming.

## v0.1.0-beta.157-instruments.15

- Increased label size and contrast in Large Text mode on the MPC Sample's 320 × 240 display.
- Made the main action in each control-strip slot easier to read, with the knob or button ID underneath. Holding SHIFT brings alternate actions into the larger row.
- Widened the Stretch tab so its full name fits, and gave grid editing instructions their own line. The grid shows a selected note's pan readout alongside recording status.
- Updated the Text Size instructions in the user manual. Large is the default, and Standard remains available in Settings.

## v0.1.0-beta.157-instruments.14

- Added direct Chop recording into the current sequence. Slice hits share the source pad's grid lane and retain their slice bounds, tuning, and reverse settings.
- B3 assigns slices to separate pads in a shared mute group. Pitched chops audition immediately, and the waveform playhead follows the triggered slice.
- Stretch Length renders pitch and duration together. Lengthening lowers pitch, shortening raises it, and Chop and Tune use the rendered sample.
- Main pad recording starts on a pad tap and ends on another tap or STOP. Updated sample pitch, Tap Tempo, and empty Arranger take handling.
