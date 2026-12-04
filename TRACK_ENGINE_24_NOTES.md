# Track Engine 24 — staged drum sample routing

Adds `arrangement_pad_kit.h`: builds a typed arrangement drum-kit registry from decoded pad PCM on the control thread, with explicit (track,pitch)->pad mappings. This deliberately does not infer a mapping from MIDI pitch, because the legacy editor separately stores pad lane and pitch. Invalid mappings fail transactionally. Duplicate references to the same pad share one converted PCM copy. The resulting kit owns its PCM independently of future pad edits.

`ArrangementCallbackBridge::publishDrumKit` allows a control thread to stage an immutable registry. The exclusive callback adopts it before rendering. The drum renderer can consume the immutable registry and retains sample ownership in active voices. Existing standalone `assign` API remains for host tests.

Not yet wired to `OpenSamplApp::assignFile`/chop/restore or live kit publishing: doing so requires a verified mapping of legacy note lanes to typed event pitches and a bounded real-time-safe reclamation strategy. The current bridge's shared_ptr exchange can release a previous snapshot on the callback; this must be addressed before production real-time activation. No claim of drum effects/envelopes parity.

Host test: `g++ -std=c++17 -Isrc tests/arrangement_pad_kit_test.cpp -o /tmp/os_kit24 && /tmp/os_kit24`.
