# OpenSampl Studio native desktop preview

Build on an Apple silicon Mac with Xcode Command Line Tools. From the repository
root, fetch the pinned JUCE dependency with `python3 tools/dependencies.py`,
then run `./desktop/native/build-opensampl-desktop.sh`. The app is written to
`build/desktop/OpenSampl Desktop.app`. The Electron sources in `desktop/`
are a separate implementation.

The native desktop preview plays supported .osampl arrangements. The current
MPC link synchronizes transport, clip moves, supported note edits, and basic
mixer controls. It does not yet share the full standalone application session.
Sample assignment, instrument selection, kits, recording, and project editing
parity are still open. Shift + Stop leaves Controller Mode on the MPC.

The shared standalone C++ app can compile to a macOS object after isolating
Linux driver headers. The optional storage root and media path conversion in
the standalone loader are preliminary host integration. The desktop entry
point still uses the arrangement-engine preview, and the native session host
and full bidirectional edit protocol have not been integrated or validated.

## Verify original project loading and playback

Build the ARM64 app first with `./hardware-build-check.sh` to prepare the
pinned dependencies and `sample-base-builder` Docker image. Then run the
native-session smoke test against a **disposable copy** of an SD root
containing `OpenSampl/Projects/thanksgiving.osampl` and its referenced audio.

```bash
card_copy=$(mktemp -d /tmp/opensampl-native-session.XXXXXXXX)
cp -R /path/to/SD-root/. "$card_copy/"
docker run --rm --platform linux/arm64 \
    -v "$PWD:/work" -v "$card_copy:/card" sample-base-builder \
    sh -c 'cd /work && make -j4 build/native-session-smoke && build/native-session-smoke /card'
```

This runs the original SamplOS browser, project loader, surface Play and Stop
handlers, audio renderer, arranger drawing, and project saver. It checks that
the saved project uses portable SD media paths and plays after reopening in
a fresh app instance. The test uses an ARM64 container and leaves the original
SD project alone. It does not exercise CoreAudio or the physical MPC link.
