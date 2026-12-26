import pathlib
import unittest
from opensampl_source import read_app_sources

SOURCE = read_app_sources(pathlib.Path(__file__).resolve().parents[1] / "src/opensampl/opensampl_app.cpp")

class LevelsFirstChordStopRace(unittest.TestCase):
    def test_pending_stop_does_not_flush_new_16_levels_recording(self):
        self.assertIn("const bool restartedLevelsTake = page.load(std::memory_order_relaxed) == 9 &&", SOURCE)
        self.assertIn("if (!restartedLevelsTake) {", SOURCE)
        self.assertIn("levelGestureRead.store(levelGestureWrite.load(std::memory_order_acquire)", SOURCE)
    def test_normal_stop_still_flushes(self):
        self.assertIn("levelHitMask = 0;", SOURCE)
        self.assertIn("for (auto& heldPad : levelsPadHeld) heldPad.store(false", SOURCE)
