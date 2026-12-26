"""Avoid unnecessary shared_ptr atomic loads in the audio callback."""
from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class TimeFxSnapshotTests(unittest.TestCase):
    def test_only_enabled_time_effects_snapshot_shared_state(self):
        begin = SOURCE.index('std::array<std::array<std::shared_ptr<FxTimeState>,padInsertSlots>,128> timeStates;')
        end = SOURCE.index('// Snapshot UI-owned atomics once per buffer.', begin)
        block = SOURCE[begin:end]
        self.assertIn('for (unsigned mask = postInsertMask[pad]; mask; mask &= mask - 1)', block)
        self.assertIn('if (type >= 12 && type <= 14)', block)
        self.assertEqual(block.count('std::atomic_load(&insertTimeState[pad][fx])'), 1)
    def test_tail_processing_not_tied_to_active_voices(self):
        begin = SOURCE.index('std::array<std::array<std::shared_ptr<FxTimeState>,padInsertSlots>,128> timeStates;')
        end = SOURCE.index('// Snapshot UI-owned atomics once per buffer.', begin)
        self.assertNotIn('activeVoiceIndices', SOURCE[begin:end])

if __name__ == '__main__': unittest.main()
