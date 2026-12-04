# Track Engine 17: Legacy Song to Typed Arrangement Validation

Added `src/opensampl/arrangement_playlist_sync.h` and `tests/arrangement_playlist_sync_test.cpp`.

The control-thread converter maps the eight legacy Song track types and clips into an Arrangement, but only if all referenced MIDI patterns have been resolved to real Pattern objects by the host. It rejects incompatible clips and invalid track types rather than silently dropping content. The result is transactional: failures do not publish a partial arrangement.

This checkpoint does NOT activate typed playback, extract notes from legacy pattern data, synchronize edits automatically, or connect audio assets. The next step is a verified pattern-note extractor and control-thread publication path. Do not enable typed playback until those are completed and tested.

Host tests: `g++ -std=c++17 -Isrc -Wall -Wextra -Werror tests/arrangement_playlist_sync_test.cpp -o /tmp/arrangement_playlist_sync_test && /tmp/arrangement_playlist_sync_test`.
