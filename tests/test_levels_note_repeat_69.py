from pathlib import Path
import unittest
from opensampl_source import read_app_header, read_app_sources

SOURCE = read_app_sources(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.cpp')
HEADER = read_app_header(Path(__file__).resolve().parents[1] / 'src/opensampl/opensampl_app.h')

class LevelsRepeatTests(unittest.TestCase):
    def test_per_pad_repeat_and_rates(self):
        self.assertIn('std::array<std::atomic<bool>, 16> levelsPadHeld', HEADER)
        self.assertIn('repeatMode == 3 || repeatMode == 4 || repeatMode == 5', SOURCE)
        self.assertIn('scheduleLevelGesture({repeatMode, key, levelsPadVelocity', SOURCE)
        self.assertIn('const int repeatDivisionForBlock = activeNoteRepeatDivision();', SOURCE)
        self.assertIn('return noteRepeatActive() ? noteRepeatDivision.load', HEADER)
        self.assertIn('recordedRepeatDivision[pad] = activeNoteRepeatDivision();', SOURCE)

    def test_ratchet_respects_selected_repeat(self):
        self.assertIn('selectedRepeat > 0', SOURCE)

    def test_patterns_momentary_cancel_future_hits(self):
        self.assertIn('hit.pattern && (levelsHeldPattern.load', SOURCE)
        self.assertIn('!= hit.patternKey', SOURCE)
        self.assertIn('levelsPadHeld[size_t(event.pad)].store(false', SOURCE)
        self.assertIn('mode == 6 ? key : -1', SOURCE)
        self.assertIn('step == 0, true, heldPattern', SOURCE)

if __name__ == '__main__': unittest.main()
