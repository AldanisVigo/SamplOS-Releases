# OpenSampl OS — v9 test cleanup (NOT hardware-ready)

## Test results in this environment

`python3 -m unittest discover -s tests -q`: **88 tests, 0 failures, 0 errors, 13 skips**.

The skipped tests include native ALSA/systemd integration checks because this host does not provide the corresponding development headers, plus platform-specific tests skipped by the upstream suite. Skips are not passes.

## Changes

- Updated stale 64-pad/v6 source assertions to the current 128-pad, 8-bank, v7-only project model.
- Fixed missing `<cstdint>` include in the USB gadget header, which caused actual C++ fixture compilation errors.
- Added explicit host-dependency preflight skips for native tests rather than letting missing headers appear as product defects. On a correctly provisioned Linux builder these tests still run normally.

## Important limitations

**The full OpenSampl C++ binary has NOT been compiled or hardware-tested in this environment.** JUCE 9.0.5 dependency download failed because this environment cannot reach GitHub; ALSA and systemd development headers are also unavailable. Therefore the passing Python suite is not a release gate. The existing eight-bank engine, sample browser, recording, sequencing and effects still require compilation and hardware verification. Sample RAM usage and the stock-app recovery path are not yet proven safe.

## Recommended Mac build and smoke test

1. Extract the archive on the Mac, then run `./build.sh` from `sample-base/` with Docker Desktop running and internet access to fetch pinned JUCE. This builds ARM64, runs tests, and generates previews.
2. Do not replace or flash stock firmware. If the build succeeds, use the existing reversible `/run/` launch procedure and confirm stock-app recovery works before testing audio.
3. Test one sample in bank A, then H; trigger and stop transport; save/load; test recording only after checking free SD space and input routing.
4. If build fails, preserve the first compiler error and the complete log rather than retrying blind.
