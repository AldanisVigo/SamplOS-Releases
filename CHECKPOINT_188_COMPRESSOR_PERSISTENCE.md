# Checkpoint 188 — Arranger compressor parameter persistence

Project format bumped to OPENSAMPL 25. Saves and loads the five normalized compressor parameters (ratio, knee, makeup, attack, release) across all 34 arranger channel/input/master banks and four insert slots. Validates values before mutating the active project. Existing format 24 files remain readable, initializing missing compressor controls to 0.5. This does not complete unified FX editors/engine. Host tests only; no ARM64 hardware build.
