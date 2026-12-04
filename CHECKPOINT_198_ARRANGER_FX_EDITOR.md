# Checkpoint 198 — Arranger FX editor convergence

- Arranger insert slots now display canonical effect names via the explicit legacy-to-canonical mapping.
- Non-compressor arranger detail pages now use an encoder-selected, three-knob bank layout matching the Pad insert editor's interaction model. Values are sourced from the existing arranger amount/mix/time parameter state and remain independently stored per channel/slot.
- Fixed a pre-existing out-of-bounds Pad Mixer palette lookup when Gate (16) or DeEsser (17) is selected by extending the palette to 18 entries.
- Preserved the compressor transfer-curve detail and existing wheel/shift-wheel control mapping.
- Host Python test suite passed. ARM64 Docker compile and hardware test not performed in this environment.
- Remaining: common effect picker and complete typed track-bus integration; full editor component deduplication.
