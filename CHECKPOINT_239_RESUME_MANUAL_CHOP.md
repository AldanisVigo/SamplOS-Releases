# 239: Resume manual chop and clean overview markers

- Tapping the most recently assigned lit pad restarts the open source segment from that pad's starting marker and re-enables live capture for the next unlit pad.
- Tapping an earlier assigned pad auditions its closed slice and suspends live capture.
- The Main waveform hides separate trim start/end lines when it displays manual chop boundaries, preventing duplicate lines within slices.
- Existing K1/K3 shared-boundary controls and zoom/navigation remain unchanged.

Host Python regression suite passed. ARM64 build and physical device playback/LED timing are not verified.
