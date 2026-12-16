# Song Mode sequence handoffs

On beta .26, some Song Mode sequence changes sounded like an extra hit or a brief overlap. Arranger playback of the same material sounded clean.

## Cause and fix

Song Mode triggered notes on time, but outgoing voices had no row boundary. A long sample or held note could continue under the next sequence. The Arranger applied a clip envelope that silenced the outgoing clip at its end.

Commit `5a4e5e3` gives every Song Mode row and repeat its own voice identity. When the next segment starts, the audio callback retires outgoing sequenced voices with the existing 48-frame fade, then triggers the downbeat. The segment identity follows linked pads and sample layers and keeps pitch-glide history within the segment. Sequenced MIDI notes are limited to the remaining segment length so their note-offs can precede the new downbeat. Live pads keep their own voice lifetime.

## Verification

The ARM64 playback regression rendered a trimmed row, a repeat, and a switch to a different sequence. It checked that the original and linked voices retire, the incoming downbeat sounds on time, a live pad keeps sounding, and MIDI note-off comes before the new note-on. The existing MIDI playback regression and the stripped application self-test also passed. The Python suite completed with 397 passing and 7 skipped tests.

The beta .26 test build was installed on a firmware 1.4.0.8 SD card and its payload and Developer Mode launcher passed checksum verification. The card’s pre-existing launcher remained intact. Two temporary RAM launches passed the on-device binary self-test, but the MPC rebooted before the control interface responded and returned to stock. Launching from the SD Developer Mode prompt also led to a reboot before Song Mode could be tested. The on-device checksum and DSP self-test passed, and the startup journal reached plugin sample-region loading. The available logs did not establish a reset cause. The test launcher and payload were moved into a reversible backup on the SD card. The original launcher remained in place, and the stock MPC app was verified running after rollback. The same test build subsequently booted from the SD card after the VST2 folder was renamed. See [SD boot with sample-heavy VST2 instruments](sd-boot-vst-memory.md) for the memory comparison and recovery steps. If a transition still sounds wrong on the device, record the two rows, their bar ranges, and the affected pad, instrument, or MIDI route. Song Mode and Arranger also have different gain staging, and Song Mode note lengths can depend on the selected sequence BPM. Those are separate follow-up candidates if the reported differences persist.
