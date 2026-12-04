# OpenSampl Insert FX – expanded parameter controls

Open Pad FX → Inserts, choose a slot, press encoder to enter details.
Rotate encoder to select a parameter; hold SHIFT and rotate to adjust it.
Four parameter rows are visible at once and scroll with selection.

- Compressor: Threshold (-48 to -6 dB), Mix, Ratio (1:1 to 20:1), Makeup (0–24 dB), Attack (1–100 ms), Release (20–800 ms), Knee (0–18 dB).
- Saturation: Drive, Mix, Type (Vinyl, Tape, Tube, Transformer, Transistor, Digital, Vintage Clip, Soft Clip), Tone, Output (-18 to +6 dB).
- Transient: Attack amount, Mix, Attack time (2–200 ms), Sustain amount, Sustain time (2–800 ms), Output.
- Limiter: Ceiling, Mix, Release. This is a lightweight non-lookahead peak limiter, not a true-peak limiter.
- Auto Pan: Rate, Mix, Depth.
- Reverb: Decay, Mix, Predelay, Damping, Width. This remains a lightweight feedback-reflection algorithm.
- Delay: Time (20–340 ms), Mix, Feedback, Spread, Tone. Time is not yet tempo-synced; maximum time is limited by the current 16,384-sample ring buffer.

**Important limitations:** The saturation modes are distinct lightweight waveshaping approximations, not detailed analog circuit emulations. The transient shaper is an envelope-based approximation, not a clone of any commercial plugin. Existing inserts are split between per-voice and post-voice processing; arbitrary rack ordering is not yet fully implemented. Parameter persistence across saved projects has not been verified. Full ARM64 and physical MPC Sample validation required.
