import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class SequencerDirectKnobs(unittest.TestCase):
    def test_direct_tempo_and_length(self):
        self.assertIn('controls[1] = sequenceArrangerMonitoring() ? "K2 SEQ BPM" : "K2 TEMPO"; controls[2] = "K3 LENGTH";', SOURCE)
        section = SOURCE.split('// K2 changes tempo; K3 changes the current pattern', 1)[1].split('if (page.load() != 2)', 1)[0]
        self.assertIn('if (delta) {', section)
        self.assertIn('if (isTempo) {', section)
        self.assertIn('sequenceTempo[size_t(sequence)].store', section)
        self.assertIn('note.pitch = std::clamp(note.pitch + delta, 0, 127);', section)
        self.assertIn('if (gridMode.load())', section)
        self.assertIn('auto& bars = sequenceBars', section)
        self.assertNotIn('shiftHeld.load()', section)
        self.assertNotIn('gridPitchTop.store', section)

if __name__ == '__main__':
    unittest.main()
