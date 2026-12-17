# Fractional tempo entry

Project Timing and Sequence Timing previously accepted only whole BPM. Both editors now offer separate whole-BPM and hundredths fields. Push the encoder to cycle from whole BPM to hundredths to time signature. The supported range is 30.00–300.00 BPM, and a new project still starts at 90 BPM.

The project tempo and sequence overrides carry the fraction through playback, recording timing, and the project and recovery files. Follow Project inherits the full project tempo. Whole-BPM values use the existing integer spelling in the project file. A project with a fractional tempo requires a SamplOS build that can read that value.

The ARM64 regression drove the encoder fields, saved and reopened 90.03 BPM at project level and 91.08 BPM as a sequence override, then checked the measured transport tick rate in both Sequence and Arranger playback. It also checked that Follow Project restores inheritance. The Song handoff and MIDI sync tests and the application audio self-test passed.

## MPC SD installation

Build `40bb06d61e4c` includes fractional tempo and the Piano Roll pad palette. The rebuilt ARM64 package passed the Piano Roll, pad-light, fractional-tempo, and audio self-tests before deployment.

The MPC was reachable over its USB IPv6 link using the existing SSH host key. The SD install passed its payload checksums and preserved both launchers, project data, and the disabled VST2 folder. The previous package is backed up at `.samplos-before-fractional-pad.5p2iAP/sample-base` on the card.

SamplOS restarted from the SD launcher. SSH confirmed an active service, responsive control status, and a running executable SHA-256 of `990618edfe8f4eae6603f1c2979c0203e63416d410d6a26c70512b4c63f317dc`. The physical pad colours and encoder steps are ready for testing on the unit.
