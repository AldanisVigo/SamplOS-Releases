# EQ 6 live spectrum analyzer (device-test build)

The EQ 6 graph now overlays a live, post-insert, selected-pad spectrum behind the EQ response curve. The audio callback captures a 2048-sample mono tap in a lock-free atomic ring only when the EQ 6 detail page is visible. A Hann-windowed 2048-point FFT runs in the display thread, not the audio callback. The graph displays a log-frequency spectrum with attack/release smoothing. It measures the audio after the selected pad's insert chain (not the master output), so it can show changes made by the EQ.

Notes: ~23 Hz frequency-bin resolution at 48 kHz; low frequencies below that are not reliably resolved. Stereo channels are summed to mono, so strongly out-of-phase content can cancel. The display is a spectral magnitude estimate, not a calibrated dB meter. No hardware test or full ARM64 build has been performed here.

Test: load a sustained sample on a pad, enable EQ 6 on an insert, open its detail page, play the pad, and verify the blue analyzer changes with the audio. Adjust band frequency and gain and check that the green response curve and blue spectrum move independently. Check idle/quiet state and switch pads.
