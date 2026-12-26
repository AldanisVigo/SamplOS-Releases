from pathlib import Path
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class Regression145(unittest.TestCase):
    def test_chords_use_independent_pool(self):
        self.assertIn('firstStrike && mode != 3 && mode != 4 && mode != 5', SOURCE)
    def test_shift_empty_cell_keeps_selection_active(self):
        block = SOURCE.split('// Snapshot selection before a possible drag', 1)[1].split('return;', 1)[0]
        self.assertIn('if (additive)', block)
        self.assertIn('gridSelectionBeforeDrag.push_back(note.id)', block)
        self.assertIn('gridSelectAnchorTick.store(tick)', block)
        self.assertIn('gridSelecting.store(true)', block)

if __name__ == '__main__': unittest.main()
