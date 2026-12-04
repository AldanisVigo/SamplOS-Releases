from pathlib import Path
import unittest

SOURCE = (Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class Regression145(unittest.TestCase):
    def test_chords_use_independent_pool(self):
        self.assertIn('firstStrike && mode != 3 && mode != 4 && mode != 5', SOURCE)
    def test_shift_empty_cell_keeps_selection_active(self):
        block = SOURCE.split('if (additive) {', 1)[1].split('} else {\n                if (hit != notes.rend())',1)[0]
        self.assertIn('gridSelectAnchorTick.store(tick)', block)
        self.assertIn('gridSelecting.store(true)', block)

if __name__ == '__main__': unittest.main()
