# OpenSampl 252 — SoundKit declaration order

Moved the Voice struct after the SoundKit alias, resolving the invalid forward type reference reported by ARM64 g++. No changes to CHOP workflow or audio DSP in this checkpoint.
