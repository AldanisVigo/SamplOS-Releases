# Checkpoint 124 — Bounded time-FX cleanup

Replaced the synchronous 128-KiB time-effect state reset in the audio callback with a bounded incremental cleanup. Released instances enter a pending state (`track == -2`) and cannot be reused until their stereo buffers have been cleared. Each pad-bus callback clears at most 128 stereo frames from one rotating pool instance; the pool never reallocates and active effect tails are not stolen. The slot's filter/oscillator state is reset on completion.

This is a real-time latency improvement, not a complete effect-tail lifecycle solution: inactive effects still need automatic retirement, and full C++/ARM target compilation is pending. Python regression suite passed; device testing is not authorized.
