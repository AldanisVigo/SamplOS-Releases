import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class LevelsLegendTests(unittest.TestCase):
    def test_mode_specific_legend(self):
        self.assertIn('} else if (pg == 9) {', SOURCE)
        self.assertIn('controls[0] = "K1 ROOT";', SOURCE)
        self.assertIn('"K2 SCALE"', SOURCE)
        self.assertIn('"K2 GENRE"', SOURCE)
        self.assertIn('"K2 MAJ/MIN"', SOURCE)
        self.assertIn('controls[2] = (levelsMode.load(std::memory_order_relaxed) == 0 || levelsMode.load(std::memory_order_relaxed) == 3 || levelsMode.load(std::memory_order_relaxed) == 4 || levelsMode.load(std::memory_order_relaxed) == 5 || arpScreen) ? "K3 OCTAVE" : "K3 -";', SOURCE)
        self.assertIn('levelsOctave.load()', SOURCE)
    def test_legend_above_grid(self):
        page = SOURCE.split('void OpenSamplApp::drawPage(', 1)[1].split('drawPageOverlays(frame);', 1)[0]
        self.assertLess(page.index('drawPageLegend(frame);'), page.index('drawLevelsPage(frame);'))
        self.assertIn('g.fillRect(0,45,320,21)', SOURCE)

if __name__ == "__main__": unittest.main()
