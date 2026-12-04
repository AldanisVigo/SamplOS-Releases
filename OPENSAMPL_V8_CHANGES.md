# OpenSampl v8 — Integration safety pass

Built on the v7 eight-bank code. Changes:

- Recording uses a four-state audio-thread acknowledgment protocol (idle, recording, stop requested, safe to save). This prevents writing a WAV while an audio callback may still be modifying the capture buffer. A new recording cannot begin until saving has finished.
- Pattern-triggered voices are not immediately killed by a pad's gate setting when no physical pad is held. Physical pad gate behavior remains unchanged.
- SD browser refresh publishes immutable shared snapshots so UI/command/service readers do not iterate a vector concurrently being changed by a rescan.
- Added four focused source regression tests.

**Validation:** These changes are not compiled or device tested. The full host suite still includes stale v6 tests asserting 64 slots and requires systemd/ALSA development libraries unavailable in this environment. The browser, capture and audio changes need target validation before use in a performance.
