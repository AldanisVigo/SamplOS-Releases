# Checkpoint 31 — Browser Pad Audition

Implemented on top of Checkpoint 30 visual folder browser.

- While browser page is active, any pad strike requests an audition of the selected WAV; pad release is ignored. Normal pad trigger/selection/recording is bypassed.
- K3 maps absolute MIDI CC 0..127 to preview level 0..100%, shown in browser footer.
- WAV decoding runs in the service thread and shares the existing bounded WAV parser with pad assignment. Audition never writes to a pad slot.
- A separate audio-callback preview voice mixes into both legacy and typed-arrangement output, without filesystem I/O or locks in the callback.
- A new pad strike restarts the selected sound. Leaving the browser stops preview.
- Preview is limited to WAVs supported by the existing decoder (PCM16/24/32 or float32, mono/stereo, 8–48kHz, <=30s).

Validation: 112 Python unittest tests passed (13 skipped) in the development container. ARM64 compilation and device tests remain outstanding. Run ./hardware-build-check.sh on the Mac before deploying. No device controls were hardware-tested in this checkpoint.
