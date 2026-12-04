# Checkpoint 122 — Typed EQ6 coefficient caching

Typed pad EQ6 now computes its six biquad coefficient sets once per 64 processed samples per active track/pad/slot rather than every sample. DSP history remains per stereo band. Changing effect type or bypass resets the refresh counter and filter history. Parameters are picked up within at most 64 processed frames. No dynamic allocation was added to the audio callback.

Delay and reverb are NOT integrated into typed pad buses in this checkpoint. Complete C++ and ARM target build remain outstanding.
