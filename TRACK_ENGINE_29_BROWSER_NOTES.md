# Checkpoint 29 — Storage-aware sample browser

Verified on MPC Sample SSH shell (user supplied):
- Factory WAV library: `/content/Samples`
- Internal user samples: `/data/UserContent/Samples/User`
- SD card: `/media/OpenSamplOS`

Browser now opens at a virtual source selector. Wheel selects entries; wheel push opens folders or loads WAV files. B1 goes up, B2 opens folders, B3 loads the selected WAV. The same folder navigation is used for the audio-track import flow. Only direct children are scanned; no recursive flat list or 1024-file truncation. The browser ignores symlinks and restricts navigation to the selected source root. WAV decoding and audio-track import retain their existing format and duration limits. No factory files are written by browsing.

Diagnostic commands: `os-browser-home`, `os-browser-open`, `os-browser-back`, `os-browse <1-based-index>`, `os-assign <pad>`.

Not yet verified: ARM64 compilation, physical hardware control mapping, factory sample preview/audition. Preview is not newly implemented. Old project/recording persistence paths still refer to `/media/SAMPQOLSD` and are outside this browser-only change.
