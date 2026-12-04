# Checkpoint 154 — audio callback timing telemetry

Adds `os-audio-perf` command for worst-case callback timing on the MPC Sample.

Fields: `callbacks` total observed audio callbacks; `peak_us` longest observed callback processing time; `budget_us` nominal audio block duration; `over_budget` number of callbacks whose measured execution time met/exceeded that nominal duration. These are *deadline risk indicators*, not verified ALSA/kernel XRUN counts. They do not measure audio queue latency outside the render callback.

Timing covers typed arranger and legacy paths, including early returns, using a stack-only scope guard, relaxed atomic counters, and steady_clock reads. No heap allocations or locks are introduced. Counter overhead should be measured on hardware before deciding whether to keep this enabled in release builds.

Run `os-audio-perf` before and after playing very fast chord progressions and compare `over_budget` and `peak_us`. This is an instrumentation checkpoint, not a confirmed crackle fix.
