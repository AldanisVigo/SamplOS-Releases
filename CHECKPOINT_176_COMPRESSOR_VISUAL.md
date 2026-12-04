# Checkpoint 176: Arranger compressor visual alignment

The arranger compressor now displays a transfer curve and threshold/ratio/attack/release information in the same graphical language as the pad compressor. The curve uses the arranger compressor's actual fixed 4:1 behavior and amount-derived threshold.

Important: This is visual alignment, NOT full FX parity. The arranger still uses its existing two-parameter compressor DSP, and lacks the pad compressor's adjustable ratio, knee, makeup and live input/output/gain-reduction telemetry. Full parity requires a shared DSP/parameter implementation and persistence changes. No fake meters have been added.

MPC hardware testing and cross-compilation are outstanding.
