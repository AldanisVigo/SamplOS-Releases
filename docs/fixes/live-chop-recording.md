# Live multi-pad chopping on Main

Main's SAMPLE REC flow captured a single take for one destination pad. Changing pads meant stopping, saving and restarting the recorder, so a performance could not be chopped into separate pads while the input kept playing.

## Controls and behavior

Press SAMPLE REC on Main to wait for a pad tap. Tapping a pad starts capture from the selected IN source into that pad. While recording, the active pad lights red, pads already chopped in the take light green, and the next pad in sequence lights cyan as a hint. Tapping another pad closes the current slice at that instant and starts a new slice for the tapped pad without stopping input capture. Tapping an earlier pad records a fresh slice and discards that pad's earlier slice. Tapping the active pad, STOP, SAMPLE REC or pushing the encoder finishes the take.

Assign Recording opens with every chopped pad selected and labelled with its slice duration. Multi-pad takes only allow toggling recorded pads; single-pad and encoder-started takes keep the existing whole-take copy behavior. B2 saves each needed slice as its own Recording WAV in `SamplOS/Recordings`, assigns it to its pad under one undo scope, and keeps the existing overwrite confirmation when any destination is occupied. B1 cancels.

The Main recorder keeps built-in mic monitoring off and still trims the first 40 ms and last 30 ms around pad strikes. During live chopping the same cleanup is applied on both sides of every pad switch, with 2 ms edge fades. Slices that become too short after cleanup are skipped; the take errors only when no usable slice remains.

Encoder-started takes, other-screen recording, and SHIFT+Pad 11 Rolling Capture retain their existing behavior. Rolling Capture now stores its single slice through the same slice list.

## Verification

The ARM64 `build/live-chop-recording` hardware-event regression passed. It renders continuous stereo input across three pad chops and verifies exact slice boundaries and audio content, red/green/cyan pad lights, preselected review, per-pad WAV files and sample lengths, overwrite confirmation, re-chopping a pad, B1 cancel, single-slice copying, encoder-started takes, and built-in mic boundary trims.

The full ARM64 application build, Python suite (404 tests, 7 skipped), stripped application self-test and preview renders passed, along with the existing arranger-audio-recording, chop-workspace-navigation, pad-playback-lights and sample-edit-controls regressions. Physical MPC auditioning of live chopping is still pending.
