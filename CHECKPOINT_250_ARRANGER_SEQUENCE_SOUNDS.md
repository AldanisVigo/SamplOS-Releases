# 250: Arranger sequence-specific sample routing

Root cause: arranger pattern clips and song-mode sequence notes selected their event sequence but startVoice always read global slots[pad] (the last selected kit). Consequently old clips played chops from the new sequence.

Fix: publish immutable per-sequence sound-kit snapshots from the UI thread; when scheduling a pattern clip pass its pattern to startVoice. startVoice uses the sequence's sample, slice range, pitch, mute and reverse, and the renderer uses per-voice ADSR, gain, pan, loop and pad EQ. Existing direct pad audition still uses the selected live kit. Snapshots are shared via atomic shared_ptr, without copying kits or locking in the audio callback.

Known limitations: per-sequence insert FX processing in the legacy pad voice renderer still reads the active global insert settings, not the clip's sequence insert kit. The active sequence snapshot is published when captured/switched/saved, not on every live pad edit; edits made while a clip is playing may need a sequence switch to refresh its published snapshot. ARM64 compile and hardware test are not verified.
