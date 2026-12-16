# Song Mode sequence handoffs

On beta .26, some Song Mode sequence changes sounded like an extra hit or a brief overlap. Arranger playback of the same material sounded clean.

## Cause and fix

Song Mode triggered notes on time, but outgoing voices had no row boundary. A long sample or held note could continue under the next sequence. The Arranger applied a clip envelope that silenced the outgoing clip at its end.

Commit `5a4e5e3` gives every Song Mode row and repeat its own voice identity. When the next segment starts, the audio callback retires outgoing sequenced voices with the existing 48-frame fade, then triggers the downbeat. The segment identity follows linked pads and sample layers and keeps pitch-glide history within the segment. Sequenced MIDI notes are limited to the remaining segment length so their note-offs can precede the new downbeat. Live pads keep their own voice lifetime.

## Verification

The ARM64 playback regression rendered a trimmed row, a repeat, and a switch to a different sequence. It checked that the original and linked voices retire, the incoming downbeat sounds on time, a live pad keeps sounding, and MIDI note-off comes before the new note-on. The existing MIDI playback regression and the stripped application self-test also passed. The Python suite completed with 397 passing and 7 skipped tests.

The SD test build is based on beta .26. MPC hardware verification is pending. If a transition still sounds wrong on the device, record the two rows, their bar ranges, and the affected pad, instrument, or MIDI route. Song Mode and Arranger also have different gain staging, and Song Mode note lengths can depend on the selected sequence BPM. Those are separate follow-up candidates if the reported differences persist.
