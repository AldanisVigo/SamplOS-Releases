# Checkpoint 155 — Audio stage profiling

Read from SSH: `/run/sample-base/sample-base --ctl os-audio-stages`.

`legacy_callbacks` and `typed_callbacks` count completed callbacks for each path.
For each path, `setup`, `dsp`, and `post` have `peak_us` (worst stage duration)
and `total_us` (cumulative duration). Capture readings before and after
rapid chord triggering; subtract `total_us` and callback counts to estimate
mean time per stage during the test. Peaks are cumulative since app startup.
`os-audio-perf` continues reporting callback budget and overruns.

Legacy `setup` includes note scheduling and parameter snapshots; `dsp`
includes per-frame mixing, voice processing, inserts and master processing;
`post` includes preview capture, playback position and meter publication.
Typed path stages cover parameter snapshots, arrangement rendering and
preview mixing respectively. These are broad stages, not per-effect timings.

Timing instrumentation adds a few clock reads and relaxed atomic updates per
callback. No heap allocation, logging or locks added to the audio callback.
These counters indicate render-time budget misses, not verified ALSA XRUNs.
Full device build and hardware verification still required.
