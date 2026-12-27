# Knob FX parameters and Stutterz capture

Stutterz could sound dry when the performance knob was raised after a transient. The VST2 host stopped calling the effect once the wet mix settled at zero. Stutterz 0.2.0 detects onsets and records its input inside that callback, so it missed signals that arrived during the dry interval.

Assigned external Knob FX now continue processing input at zero wet mix. The host leaves the dry output untouched in that state. This applies to Knob FX instances while assigned and active in the signal path. Mixer inserts retain their existing zero-mix behavior. The typed arrangement output also runs the external master Knob FX chain.

In Knob FX, select the assigned knob with the encoder push or by turning its physical knob. Press **B2 Params**. K1–K3 edit the upper row. Hold **Shift** for the lower row. **B3 Defaults** restores the plugin's starting values. **B1** or **B2** returns to mix control. **B3 Takes** opens the automation editor from the live screen for an effect with editable parameters. Parameter edits save with the project and belong to the selected assignment. Takes still record effect assignments and mix gestures.

The USB-connected MPC reported Stutterz 0.2.0. An isolated ARM VST2 test used that installed binary and fed five bursts while wet mix was zero. Skipping zero-mix callbacks yielded no wet audio on any turn. Feeding the same bursts through the effect yielded wet audio on all five turns. The SamplOS smoke test passed all five captures both in the ARM container and directly on the connected MPC. Run it with `make build/mpc-effect-smoke` followed by `build/mpc-effect-smoke --stutterz /path/to/test-card`, using a test card directory with the Stutterz bundle under `VST2 Plugins`. A separate app integration check exercised both parameter banks with surface events, checked that editor controls did not change the assignment or live mix, reset the parameters, and verified a project save/load round trip. Physical knob sweeps and listening still need a live session with the updated app.

## Short repeats during a running sequence

A second report described the stutter becoming hard to hear while the sequence kept playing. SamplOS remained active with no new crash or audio XRUN. The project's Stutterz settings had Size at 100%, Error at zero, and Sustain at Forever. The installed effect still produced wet audio after four dry-to-wet sweeps. With tempo sync on, maximum Size selects a whole bar. That setting can make Stutterz sound like continued playback of the sequence.

For a steady short repeat, open **B2 Params** and turn **K1 Size** fully left with Shift released. Keep **Shift + K1 Sustain** fully right if the capture should stay active. At 90 BPM and with sync on, minimum Size is a sixteenth note, approximately 167 ms. The same project and installed plugin produced a steady sixteenth-note repeat through four dry-to-wet sweeps in an isolated renderer on the MPC, with all other saved plugin settings preserved. An isolated single-hit test also confirmed that changing Sustain to Forever after the hit does not extend that already-recorded voice. Use a fresh onset after changing Sustain.

## Silence at 100% plugin Mix

Stutterz at 100% internal Mix emits silence while it waits for an onset or after the captured voices expire. With Live Mix also at 100%, that silence replaced the whole master signal. The effect could still be processing normally.

For Stutterz in Knob FX, the host now fades back towards the dry signal when the plugin's Mix is fully wet and it has no audible output. It crossfades to the plugin when output resumes and allows a 50 ms gap before falling back from an active capture. This leaves short breaks in the effect and applies only to the fully wet Stutterz Knob FX assignment.

The Stutterz smoke test first reproduced the mute with the installed 0.2.0 binary. With the host change, a quiet continuous input passed dry before the first onset and again after a short capture expired. The test verified that the capture played between those gaps, and retained the five dry-to-wet tests. The updated test passed in the ARM container and directly on the MPC.

## Re-engaging the live knob

A turn back up after reducing Live Mix could reveal the old capture. The live knob changed the host blend, while Stutterz kept its held sample and waited for a new onset. This was reproduced with a strong held capture followed by a new signal below the automatic onset threshold.

Stutterz now arms a fresh capture when Live Mix falls near zero. Once Live Mix rises and an input signal is present, SamplOS toggles the plugin's documented Retrig G and Retrig F parameters once. The plugin still controls capture length, onset detection, and the playback of captures. The mechanism only uses Knob FX instances that expose both retrigger parameters.

The previous host failed the stale-capture test. The new host took the new capture and passed five subsequent turns with different source levels, the five dry-to-wet capture tests, and the full-Mix fallback check. The combined smoke test passed in the ARM container and on the MPC. The full project suite also completed with 397 passes and 7 skips.
