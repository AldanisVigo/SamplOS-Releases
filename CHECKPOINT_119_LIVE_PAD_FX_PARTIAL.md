# Checkpoint 119 — First live typed pad FX connection (partial)

The typed Arranger drum pad bus callback is now connected in the application constructor. Legacy post-voice limiter (type 11) and auto-pan (type 12) algorithms run on typed pad buses using the existing pad insert parameters. DSP envelope and phase are independent per (track, source pad, slot). No heap allocation occurs in the callback.

**Not yet implemented:** typed post-voice EQ6, delay, and reverb; full per-voice FX parity; reset and parameter-change handling for these new state arrays; ARM compilation and device verification. This is not device-ready.
