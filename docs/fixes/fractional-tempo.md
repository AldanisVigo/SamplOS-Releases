# Fractional tempo entry

Project Timing and Sequence Timing previously accepted only whole BPM. Both editors now offer separate whole-BPM and hundredths fields. Push the encoder to cycle from whole BPM to hundredths to time signature. The supported range is 30.00–300.00 BPM, and a new project still starts at 90 BPM.

The project tempo and sequence overrides carry the fraction through playback, recording timing, and the project and recovery files. Follow Project inherits the full project tempo. Whole-BPM values use the existing integer spelling in the project file. A project with a fractional tempo requires a SamplOS build that can read that value.

The ARM64 regression drove the encoder fields, saved and reopened 90.03 BPM at project level and 91.08 BPM as a sequence override, then checked the measured transport tick rate in both Sequence and Arranger playback. It also checked that Follow Project restores inheritance. The Song handoff and MIDI sync tests and the application audio self-test passed.
