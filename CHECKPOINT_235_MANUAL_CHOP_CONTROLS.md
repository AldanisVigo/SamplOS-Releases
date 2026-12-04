# OpenSampl 235: Manual Chop controls (host test candidate)

- K1/K3 now edit the selected manual slice's start boundary and update the preceding slice's end boundary.
- Pressing an assigned pad selects its marker for editing and auditions the slice.
- Chop reopening retains the active manual session and its slice assignments.
- Chop playhead rendering uses the original source pad when capturing.
- Previously playing assigned pads are gated off on audition of a different pad.

Host regression: 274 tests, 13 skipped, 0 failed.
ARM64 build and MPC Sample physical behavior are **not** verified.
Known caveat: source playback and slice audition still share pad voices, so uninterrupted source playback and LED timing need hardware verification.
