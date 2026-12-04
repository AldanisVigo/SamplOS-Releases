# Checkpoint 183 — Shared FX dispatch (partial)

Introduced `shared_fx_processor.h` with a single canonical dispatch interface for Drive, Compressor and Limiter. Arranger processing now routes these three through the dispatcher; pad Drive also routes through it. Per-track envelope state remains independent. Pad Compressor and Limiter still call the same underlying shared kernels directly, pending full migration of their metering and bus processing.

**Not complete:** The other effects, unified editor, and FX chain are not yet migrated. No claim of full FX parity or device validation.
