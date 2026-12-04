# Typed arrangement transport milestone

Added `src/opensampl/arrangement_transport.h`: a host-tested adapter around the existing typed arrangement mixer with play/pause/stop/seek, BPM, position, and interleaved stereo rendering. Added `tests/arrangement_transport_test.cpp` for audio output and transport state transitions.

## Verified
- Host compilation and execution of all arrangement tests, project round-trip test, and Triad-3 smoke test.
- No device build or hardware test.

## Not yet implemented
- OpenSamplApp::render() production callback integration and audio clock synchronization.
- Real pad bank sample mapping into typed drum kits.
- Typed playlist editing UI, audio clip editing and Triad-3 graphical pages.
- Production project save/load hookup and CLAP plugin hosting.

## Integration cautions
- `setArrangement`, `setAudioAsset`, and `seek` must be synchronized with the audio thread. The adapter currently assumes these are called when rendering is stopped.
- The mixer currently evaluates scheduling and automation per sample; benchmark and optimize before using in the device callback.
- Audio assets must be decoded and loaded before playback.
