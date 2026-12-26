import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class ProgressionsOctaveTest(unittest.TestCase):
    def test_k3_maps_to_progressions(self):
        self.assertIn("(levelsMode.load() == 0 || levelsMode.load() == 3 || levelsMode.load() == 4 || levelsMode.load() == 5 || levelsMode.load() == levelsArpMode) && !event.syncing && is_control(event.input, SurfaceControl::K3)", " ".join(SOURCE.split()))
    def test_chord_root_uses_octave(self):
        self.assertIn("60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + chord.root", SOURCE)
    def test_octave_in_legend(self):
        self.assertIn('"K3 OCTAVE"', SOURCE)
        self.assertIn('if (mode == 0 || mode == 3 || mode == 4 || mode == 5 || arpScreen) paint.text("OCTAVE "', SOURCE)

if __name__ == "__main__": unittest.main()
