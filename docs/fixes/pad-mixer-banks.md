# Pad Mixer navigation across banks

## Symptom and cause

The Pad Mixer appeared restricted to the first pad bank. Its encoder wrapped from pad 16 to pad 1 of the same bank, and the on-screen channel numbers repeated for each bank. Switching a pad while viewing an insert could also leave the previous effect's parameter editor open. The pad mix, insert chains and project storage already supported 128 absolute pad channels.

## Change

The mixer encoder traverses A1 through H16 and updates the physical bank along the way. PAD BANK jumps to the same pad position in the next bank. The eight visible strips and the selected-pad header show their bank prefixes. The display and remote pointer use the absolute selected channel to choose the visible strips.

PAD FX opens the current pad's insert chain. In the insert list, the encoder selects slots and +/- select pads across banks. PAD BANK and physical pad selection also work in inserts, and changing the selected channel closes the previous effect's detail editor. B1 returns from the insert list to the full mixer. Edits continue to use the pad's independent gain, pan, mute, solo and eight insert slots, including their sequence snapshots and existing project persistence.

## Verification

The existing bank, mixer controls, shortcuts, meter and display Python regressions passed (20 tests). The focused ARM64 `build/pad-mixer-banks` regression passed. It exercises hardware events and project save/load for banks B-H, checks that A1 retains its original settings, and covers the last channel (H16) and its eighth insert. It also checks encoder bank boundaries, insert navigation, snapshot updates and physical pad audition/release behavior. On-device navigation and listening remain to be verified.
