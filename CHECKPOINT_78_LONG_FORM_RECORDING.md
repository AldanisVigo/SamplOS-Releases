# Checkpoint 78 — Streamed arranger capture

- Arranger recording uses a preallocated 524288-frame stereo SPSC ring (~10.9 seconds at 48kHz) and a dedicated WAV writer thread. The audio callback never performs file I/O or waits on the writer.
- The worker writes stereo 16-bit PCM to `/media/OpenSamplOS/OpenSampl/Recordings` and patches RIFF sizes after Stop. The clip is placed at the pre-recording arranger playhead position on the selected audio track.
- Recording ends on Stop/Sample Record, storage write error, queue overrun, or WAV 4GB limit. Failure prevents adding a misleading clip.
- Standalone Sample Record remains limited to its prior 30-second buffer.
- Existing count-in and headphone warning are preserved.
- 194 host tests run, 13 skipped; ARM64 build and physical MPC tests NOT verified.
- Arranger playback of recorded audio remains dependent on typed arrangement playback activation/verification; not yet verified end-to-end.
