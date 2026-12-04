# Checkpoint 177: shared compressor transfer function (partial FX consolidation)

Both the pad voice compressor and arranger track compressor now call `opensampl_fx::compressorGain` from `src/opensampl/shared_compressor.h`, removing the duplicate transfer-function implementation. The arranger keeps its existing fixed ratio and timing and does not yet have full parameter parity or shared effect selection. Other effects remain duplicated. This is an incremental checkpoint, not completion of the requested one-engine refactor.
