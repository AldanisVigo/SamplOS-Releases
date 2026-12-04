# Checkpoint 113 — Pad bus lifetime control

Added optional fixed-memory silence retirement to the typed drum renderer's per-track/per-pad bus stage. It observes both dry bus input and post-processor output, retiring a bus only after a configurable number of consecutive silent frames. Default is disabled to avoid truncating late delay echoes. Processor changes invalidate old active bus state, and retriggering reactivates a retired bus. No allocation in audio render.

Host: focused C++ pad kit test passed; Python unittest discovery executed (see local test log). Live pad FX DSP remains unconnected, and ARM hardware build is pending. NOT READY for device testing.
