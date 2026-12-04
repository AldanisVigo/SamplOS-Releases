# Checkpoint 178 — shared compressor processing

Pad mixer and arranger mixer now call the same `opensampl_fx::processCompressor` envelope-following and gain function, not just the same transfer curve. Arranger compressor slots now have explicit ratio, knee, makeup, attack and release fields, defaulting to their previous behavior. This is still a partial FX consolidation: the UI, other FX types, and arranger parameter persistence are not yet unified. No hardware validation performed.
