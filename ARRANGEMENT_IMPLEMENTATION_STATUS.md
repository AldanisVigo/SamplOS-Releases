# Typed arrangement implementation status — scheduler milestone

## Implemented and host-tested
- Existing typed arrangement model, metadata persistence and playlist clip serialization.
- New `src/opensampl/arrangement_scheduler.h`: deterministic half-open tick-range traversal of pattern note-on/note-off events, looped drum/instrument patterns, audio clip start/stop boundary events, mute/solo gating and per-block automation value dispatch.
- New `tests/arrangement_scheduler_test.cpp`: tests drum loop repeats, instrument notes, audio boundaries, mute, automation and native Triad-3 audio generation.
- Original playlist V1 and existing live sampler path remain unchanged.

## NOT yet implemented
- No actual connection from the new scheduler to the OpenSampl audio callback or hardware transport.
- No multi-track audio clip decoder/mixer, waveform editing or playback.
- No new typed playlist UI or on-device track editor.
- No automation parameter binding to FX or Triad-3.
- No CLAP hosting, instrument instances or synth UI.
- No full ARM64 cross-build or MPC Sample hardware test.

## Important design notes
- The scheduler emits audio clip *boundary events* only, not decoded audio.
- The host must preserve note ownership across clips and dispatch events at accurate sample offsets; it must also handle seek/stop/all-notes-off.
- Automation events are sampled at block start; sample-accurate ramps remain to be implemented.
- No allocations are performed by the scheduler itself during event dispatch, but callbacks may allocate.
- This is a source-level incremental milestone, NOT a finished multi-track workstation.

## Host tests
```sh
g++ -std=c++17 -O2 tests/arrangement_tracks_test.cpp -o /tmp/arrangement_tracks_test && /tmp/arrangement_tracks_test
g++ -std=c++17 -O2 tests/arrangement_scheduler_test.cpp -o /tmp/arrangement_scheduler_test && /tmp/arrangement_scheduler_test
```
