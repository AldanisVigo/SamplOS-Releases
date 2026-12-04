# Checkpoint 182 — Shared limiter DSP kernel

Both pad and arranger limiter paths now call `opensampl_fx::processLimiter` in `src/opensampl/shared_fx_limiter.h`. Each caller retains its own envelope and coefficient configuration. The arranger's previous instantaneous peak clamp is replaced by the same linked-envelope limiter algorithm as the pad mixer.

This is **partial** consolidation, not a unified FX catalog, UI, or complete processor. Host Python tests run; no device or ARM64 build verification.
