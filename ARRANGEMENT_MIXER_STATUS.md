# Arrangement mixer integration milestone

## Implemented and host-tested
- `src/opensampl/arrangement_audio_mixer.h`: stereo host-side arrangement renderer combining native Triad-3 tracks and predecoded audio assets.
- MIDI note-on/off scheduling, simultaneous audio clips, clip fades, loop/source offsets, track gain/pan, mute/solo, and `track.gain` automation on audio tracks.
- `tests/arrangement_audio_mixer_test.cpp`: instrument+audio mix and mute test.

## Important limitations
- Not wired into `OpenSamplApp::render` or playlist UI. This is **not** a playable new device arrangement yet.
- The caller must decode audio files and pre-register them as `AudioAsset` before rendering; no WAV decoder or disk streaming is included.
- Audio clip time mapping follows project tempo; no independent time stretching or pitch preservation.
- Audio rendering uses linear interpolation; this is not yet a production-grade resampler.
- Automation is currently applied only to audio track gain in this mixer. Other automation destinations, including synth parameters and insert effects, remain pending.
- No CLAP host, track editor UI, project-wide typed clip serialization, or ARM64/hardware validation yet.
- `render` is a host-side integration foundation, not yet verified allocation-free/real-time-safe under all device workloads.

## Host test
`g++ -std=c++17 -O2 -Isrc tests/arrangement_audio_mixer_test.cpp -o /tmp/arrangement_audio_mixer_test && /tmp/arrangement_audio_mixer_test`

## Next required integration
1. Preload/decode clip assets on service thread; publish immutable arrangement and assets to audio callback.
2. Reconcile typed arrangement transport with existing legacy playlist/step sequencer and avoid double-triggering.
3. Route drum events to sampler voices, instrument events to Triad-3, and automation to named parameters.
4. Implement typed track/clip creation and editing UI on 320x240 display; persist complete projects.
5. Run ARM64 and physical MPC Sample tests after core features are in place.
