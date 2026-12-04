# Checkpoint 192 — shared time FX compile fix

Replaced invalid `constexpr` access to runtime `st.left.size()` with `State::length - 1`, and added a positive power-of-two compile-time assertion. Both arranger and pad time FX states define `length = 16384`.

Host syntax compile and Python test suite run; ARM64 Docker build not run in this environment.
