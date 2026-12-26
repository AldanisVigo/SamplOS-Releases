import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')

class ArrangerTrim285(unittest.TestCase):
    def test_fine_resolution_and_two_edges(self):
        self.assertIn('constexpr int64_t trimStep = 64;', SOURCE)
        self.assertIn('const int64_t right = c.position + c.length;', SOURCE)
        self.assertIn('c.sourceOffset = newOffset;', SOURCE)
        self.assertIn('c.position = newPosition;', SOURCE)
        self.assertIn('"K3 TRIM END"', SOURCE)
        self.assertIn('"S: TRIM START"', SOURCE)
    def test_loop_region_controls_untouched(self):
        self.assertIn('arrangerLoopEditing.load()', SOURCE)
        self.assertIn('arrangerLoopBars.load()', SOURCE)
