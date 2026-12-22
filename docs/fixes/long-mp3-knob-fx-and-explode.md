# Long MP3 recordings, Knob FX take timing, and drum clip folders

## Symptoms

A nine-minute MP3 record side was rejected by the initial five-minute decoder limit, and the device logged bit-reservoir decoder errors. Knob FX takes started at the first knob movement, leaving the beginning of an intended filter take unrecorded. Drum clips could not be split into individual sound tracks.

## Changes

- Increase the MP3 limit for pad loading, project reopening and Arranger MP3 imports to fifteen minutes. A bounded sequence of decoder errors can recover on subsequent input blocks. Keep the existing WAV import limit for ordinary WAV files. The decoder estimates the decoded allocation size for longer files.
- Start the Knob FX transport and take at tick zero, seed configured effects and initial amounts at that tick, and capture later knob movements within the take.
- In the Arranger Cut tool, B3 explodes a drum clip into independent sequences, each containing the notes of one absolute pad. The operation checks sequence slots, available unconfigured tracks and project note limits before applying changes. It copies sample and insert kits, preserves the source clip timing and other uses of the original sequence, and assigns child tracks to a collapsible folder. B2 toggles the folder. The folder affects the timeline display, while each child retains its mixer channel. Membership and collapse state are saved and included in edit history. Source-track mixer inserts are copied to each new track, so nonlinear processors may produce a different summed sound after splitting. Existing source-track automation stays on the source track.

## Verification

The exact reported MP3 was identified as 44.1 kHz stereo, 192 kbps, approximately 549 seconds. A generated mono recording over five minutes is added to the browser regression. The Arranger performance edit regression checks one-pad sequences, preservation of the source, folder visibility and project persistence, and the initial and subsequent Knob FX amounts.

The ARM browser regression decoded the exact reported file within two seconds of its measured 549.46-second duration, loaded the generated long recording onto a pad, and imported it onto the Arranger. The ARM performance-edit regression passed, including saving and reopening an exploded folder and replaying the recorded filter amount from tick zero. The complete ARM build passed 397 tests (7 skipped), all preview renders, and the stripped binary self-test. Physical MPC audition remains a follow-up.
