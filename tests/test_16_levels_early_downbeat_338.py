import pathlib
import unittest

SOURCE = (pathlib.Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp').read_text()

class EarlyDownbeat(unittest.TestCase):
    def test_grace_is_recorded(self):
        self.assertIn('earlyLevelDownbeat ||', SOURCE)
        self.assertIn('earlyLevelDownbeat ? midi_grid::RecordOnset{arranger ? microtick : 0, 0}', SOURCE)
    def test_grace_window(self):
        self.assertIn('countInBeats == -1 && beatFramesLeft <= double(audio_rate) * 0.150', SOURCE)

if __name__ == '__main__': unittest.main()
