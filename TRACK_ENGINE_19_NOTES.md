# Track Engine 19 — Transactional Snapshot Publication

Added `src/opensampl/arrangement_publication.h` and `tests/arrangement_publication_test.cpp`.

`publishLegacySong()` converts legacy playlist notes and clips into a typed arrangement, validates the conversion, and publishes an immutable snapshot only on success. Failure leaves the previous revision intact. Invoke only from the control thread; do not call from the audio callback.

Host test: `g++ -std=c++17 -Isrc tests/arrangement_publication_test.cpp -o /tmp/arrangement_publication_test && /tmp/arrangement_publication_test`.

Not yet implemented: automatic edit hooks, switching live playback ownership, automation and recording workflows. Full ARM64 build not verified.
