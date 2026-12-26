# Separate project persistence from app orchestration

Project parsing, serialization, recovery and offline preview rendering
were interleaved with the app's hardware and audio code. Each now has a
dedicated source file under `src/opensampl/`. Callers still go through the
same OpenSamplApp methods, and project loading keeps its validate-before-apply
order.

Loading and saving share the legacy insert counts and chop-region validation.
The harmony catalog lookup and pad palette also serve both project and live
code. Flexer pattern storage and interpolation now live in PatternBank,
with snapshot and replacement methods for persistence. Factory banks and
atomic publication retain their existing behavior.

Verified with the ARM64 Docker build, all 18 native regression binaries,
the 404-test Python suite (23 skipped), and a native save/reopen smoke test
with a disposable synthetic SD-card fixture. Source-inspection tests now
read the modules that own the code they check.
